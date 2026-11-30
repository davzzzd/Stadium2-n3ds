"""Tabla de identificación de los módulos descomprimidos (ranura 0x8FF00000).

N64Recomp sintetiza una sección por envoltorio PERS-SZP (nombre
frag_8FF00000__rom_<offset>); su content_hash cubre solo 0x100 bytes y hay
módulos distintos con el mismo prefijo y tamaño. Aquí se descomprime cada
envoltorio y se calcula FNV-1a 64 de su cuerpo completo [0, relocOffset), que
dispatch.cpp compara con los bytes recién descomprimidos antes de reubicar.

Uso: python port/tools/gen_fragment_hashes.py <rom> <generated-dir>"""
import pathlib, re, struct, sys

rom = pathlib.Path(sys.argv[1]).read_bytes()
gen = pathlib.Path(sys.argv[2])
inl = (gen / 'recomp_overlays.inl').read_text()
out = gen / 'fragment_hashes.inc'


def yay0(data):
    size, links, chunks = struct.unpack('>III', data[4:16])
    mask, res, bits, left = 16, bytearray(), 0, 0
    while len(res) < size:
        if not left:
            bits, mask, left = struct.unpack('>I', data[mask:mask + 4])[0], mask + 4, 32
        if bits & 0x80000000:
            res.append(data[chunks]); chunks += 1
        else:
            v = struct.unpack('>H', data[links:links + 2])[0]; links += 2
            n = v >> 12
            if n == 0:
                n = data[chunks] + 0x12; chunks += 1
            else:
                n += 2
            start = len(res) - (v & 0xfff) - 1
            for i in range(n):
                res.append(res[start + i])
        bits, left = (bits << 1) & 0xffffffff, left - 1
    return bytes(res)


def fnv1a_64(data):
    h = 0xcbf29ce484222325
    for b in data:
        h = ((h ^ b) * 0x100000001b3) & 0xffffffffffffffff
    return h


rows = re.findall(r'\.funcs = section_(\d+)_frag_8FF00000__rom_([0-9A-F]+)_funcs', inl)
lines = ['/* Generado por tools/gen_fragment_hashes.py: {indice de seccion, FNV-1a 64 del cuerpo}. */']
for index, wrapper in rows:
    w = int(wrapper, 16)
    assert rom[w:w + 8] == b'PERS-SZP' and rom[w + 0x18:w + 0x1c] == b'Yay0', wrapper
    body = yay0(rom[w + 0x18:])
    reloc_offset = struct.unpack('>I', body[0x14:0x18])[0]
    lines.append(f'{{{index}, 0x{fnv1a_64(body[:reloc_offset]):016X}ull}}, /* ROM 0x{w:X} */')
out.write_text('\n'.join(lines) + '\n')
print(len(rows), 'modulos de 0x8FF00000 en', out.name)
