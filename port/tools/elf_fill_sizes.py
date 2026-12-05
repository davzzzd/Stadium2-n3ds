"""Copia del ELF con tamaño en los símbolos FUNC de los fragmentos.

El ELF JP de pokestadiumgs sale de ensamblador de splat sin directivas .size,
y N64Recomp no recompila funciones de tamaño 0. En cada sección .fragmentN:
  * las etiquetas internas (.L...: destinos de saltos y de tablas) no son
    funciones: pasan a NOTYPE con tamaño 0;
  * cada función llega como mucho hasta el siguiente símbolo con nombre que no
    sea .L, y se corta tras el último `jr $ra` (+ retardo) a partir del cual ni
    una rama ni una etiqueta .L lleva más allá: lo que sigue son datos (varios
    fragmentos JP llevan sus datos al final del código).
.text se deja como está, igual que en el ELF USA.

Uso: python port/tools/elf_fill_sizes.py entrada.elf salida.elf
"""
import collections
import struct
import sys

BRANCH_OPS = (1, 4, 5, 6, 7, 20, 21, 22, 23)
CUT = False
d = bytearray(open(sys.argv[1], "rb").read())
shoff, = struct.unpack(">I", d[0x20:0x24])
shentsize, shnum, shstrndx = struct.unpack(">3H", d[0x2E:0x34])
secs = [struct.unpack(">10I", d[shoff + i * shentsize:shoff + i * shentsize + 40]) for i in range(shnum)]
stroff = secs[shstrndx][4]
names = [d[stroff + s[0]:d.index(b"\0", stroff + s[0])].decode() for s in secs]


def word(sec, addr):
    o = sec[4] + addr - sec[3]
    return struct.unpack(">I", d[o:o + 4])[0]


fixed = labels = cut = 0
for s in secs:
    if s[1] != 2:   # SYMTAB
        continue
    strtab = secs[s[6]][4]
    entries = []
    for k in range(s[5] // 16):
        o = s[4] + 16 * k
        nm, val, size, info, other, shndx = struct.unpack(">3IBBH", d[o:o + 16])
        name = d[strtab + nm:d.index(b"\0", strtab + nm)].decode(errors="replace")
        entries.append((o, val, size, info, shndx, name))
    marks = collections.defaultdict(set)
    local = collections.defaultdict(set)
    for o, val, size, info, shndx, name in entries:
        if name and 0 < shndx < len(secs):
            (local if name.startswith(".L") else marks)[shndx].add(val)
    for k, sec in enumerate(secs):
        if sec[1] == 1:
            marks[k].add(sec[3] + sec[5])
    for o, val, size, info, shndx, name in entries:
        if info & 15 != 2 or not (0 < shndx < len(secs)) or not names[shndx].startswith(".fragment"):
            continue
        if name.startswith(".L"):
            d[o + 12] = (info & 0xF0) | 0     # NOTYPE
            struct.pack_into(">I", d, o + 8, 0)
            labels += 1
            continue
        if size:
            continue
        sec = secs[shndx]
        limit = min(m for m in marks[shndx] if m > val)
        inner = sorted(x for x in local[shndx] if val < x < limit)
        end, far, pc = limit, val, val
        while pc < limit:
            w = word(sec, pc)
            op = w >> 26
            if op in BRANCH_OPS or (op == 17 and (w >> 21) & 31 == 8):
                far = max(far, pc + 4 + (((w & 0xFFFF) ^ 0x8000) - 0x8000) * 4)
            # Sin recorte: con el código y los datos ya separados en el yaml JP, cortar
            # en un `jr $ra` rompía funciones con tabla de saltos (casos tras él).
            if CUT and w == 0x03E00008 and far <= pc + 8 and not any(x > pc + 4 for x in inner):
                end = pc + 8
                break
            pc += 4
        if end < limit:
            cut += 1
        struct.pack_into(">I", d, o + 8, end - val)
        fixed += 1
open(sys.argv[2], "wb").write(d)
print(f"{fixed} funciones con tamaño ({cut} cortadas antes de datos), {labels} etiquetas .L pasadas a NOTYPE")
