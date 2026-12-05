"""Lista huecos de código sin símbolo FUNC en las secciones ejecutables del ELF.

Las funciones `static` de libultra (p. ej. proutSprintf) no tienen símbolo y el
juego las usa como punteros; deben declararse como manual_funcs."""
import json, pathlib, struct, sys
root = pathlib.Path(__file__).resolve().parents[2]
import os
# Versión japonesa: ELF JP con tamaños rellenados por elf_fill_sizes.py.
elf = pathlib.Path(os.environ.get('PS2_ELF', str(root / 'pokestadiumgs/build/pokestadiumgs-jp-sized.elf'))).read_bytes()
h = struct.unpack_from('>16sHHIIIIIHHHHHH', elf)
secs = [struct.unpack_from('>IIIIIIIIII', elf, h[6] + i * h[11]) for i in range(h[12])]
shs = secs[h[13]]
sname = lambda o: elf[shs[4] + o:elf.find(b'\0', shs[4] + o)].decode()
funcs = {}
for s in secs:
    if s[1] != 2: continue
    for p in range(s[4], s[4] + s[5], 16):
        _, v, sz, info, o, idx = struct.unpack_from('>IIIBBH', elf, p)
        if info & 0xf == 2 and sz and idx < len(secs): funcs.setdefault(idx, []).append((v, sz))
# Regiones de .text que no son código de CPU: microcódigo RSP de unk_220C0.s.
NOT_CPU = [(0x800213E0, 0x800219E0)]   # JP (USA 0x800214C0-0x80021AC0)
gaps = []
for idx, s in enumerate(secs):
    name = sname(s[0])
    if s[1] != 1 or not (s[2] & 4) or not (name == '.text' or name.startswith('.fragment')): continue
    fs = sorted(set(funcs.get(idx, [])))
    cursor = fs[0][0] if fs else s[3]
    if name.startswith('.fragment'): cursor = max(cursor, s[3] + 0x20)  # cabecera
    end_code = fs[-1][0] + fs[-1][1] if fs else s[3]
    for v, sz in fs + [(end_code, 0)]:
        if v > cursor:
            data = elf[s[4] + cursor - s[3]: s[4] + v - s[3]]
            words = [struct.unpack_from('>I', data, i)[0] for i in range(0, len(data) - len(data) % 4, 4)]
            nz = [w for w in words if w]
            inside_rsp = any(a <= cursor < b for a, b in NOT_CPU)
            if nz and 0x03e00008 in words and not inside_rsp:  # contiene jr $ra
                gaps.append({'section': name, 'vram': cursor, 'size': v - cursor})
        cursor = max(cursor, v + sz)
if len(sys.argv) == 1: json.dump(gaps, sys.stdout, indent=1)


def split(gap):
    """Divide un hueco en funciones: termina tras `jr $ra` + retardo si ninguna rama previa salta más allá."""
    s = next(x for x in secs if sname(x[0]) == gap['section'])
    base = s[4] - s[3]
    out, start, far, pc, end = [], None, 0, gap['vram'], gap['vram'] + gap['size']
    while pc < end:
        w = struct.unpack_from('>I', elf, base + pc)[0]
        if start is None:
            if w == 0: pc += 4; continue
            start, far = pc, pc
        op = w >> 26
        if op in (1, 4, 5, 6, 7, 20, 21, 22, 23) or (op == 17 and (w >> 21) & 31 == 8):
            far = max(far, pc + 4 + (((w & 0xffff) ^ 0x8000) - 0x8000) * 4)
        if w == 0x03e00008 and far <= pc + 8:
            out.append({'section': gap['section'], 'vram': start, 'size': pc + 8 - start})
            start = None; pc += 8; continue
        pc += 4
    if start is not None:
        out.append({'section': gap['section'], 'vram': start, 'size': end - start})
    return out


if __name__ == '__main__' and len(sys.argv) > 1 and sys.argv[1] == '--toml':
    funcs_out = [f for g in gaps for f in split(g)]
    lines = ['# Funciones sin símbolo en el ELF (static de libultra y stubs), generado por find_code_gaps.py']
    for f in funcs_out:
        lines += ['[[input.manual_funcs]]', f'name = "gap_{f["vram"]:08X}"', f'section = "{f["section"]}"',
                  f'vram = 0x{f["vram"]:08X}', f'size = 0x{f["size"]:X}']
    (root / 'port/recomp/full-gaps.toml').write_text('\n'.join(lines) + '\n')
    print(len(funcs_out), 'funciones', file=sys.stderr)
