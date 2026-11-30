"""Genera port/full/ps2full_symbols.h con direcciones del ELF verificado que usa el runtime."""
import hashlib, pathlib, struct

root = pathlib.Path(__file__).resolve().parents[2]
NAMES = ['osClockRate', 'osViClock', '__OSGlobalIntMask', '__osExceptionPreamble',
         '__Dom1SpeedParam', '__Dom2SpeedParam', '__CartRomHandle', '__osPiTable',
         'osViModeTable', '__osThreadTail', '__osRunningThread', '__osActiveQueue',
         '__osRunQueue', 'osTvType', 'osResetType', 'osMemSize', 'osRomBase', 'osAppNMIBuffer',
         'osCicId', 'osVersion', 'Main', 'gIdleThread', 'func_80004718',
         '__osFlashHandler', '__osFlashID', '__osFlashVersion', '__osEventStateTab', 'osViClock']
elf = (root / 'pokestadiumgs/build/pokestadiumgs-us.elf').read_bytes()
rom = (root / 'Pokemon Stadium 2 (USA).z64').read_bytes()
assert hashlib.md5(rom).hexdigest() == '1561c75d11cedf356a8ddb1a4a5f9d5d'
h = struct.unpack_from('>16sHHIIIIIHHHHHH', elf)
sections = [struct.unpack_from('>IIIIIIIIII', elf, h[6] + i * h[11]) for i in range(h[12])]
syms = {}
for s in sections:
    if s[1] != 2:
        continue
    strtab = sections[s[6]]
    names = elf[strtab[4]:strtab[4] + strtab[5]]
    for pos in range(s[4], s[4] + s[5], s[9]):
        name, value, size, info, other, index = struct.unpack_from('>IIIBBH', elf, pos)
        name = names[name:names.find(b'\0', name)].decode('ascii')
        if name and value:
            syms.setdefault(name, value)
lines = ['/* Generado por port/tools/gen_full_symbols.py desde el ELF verificado. */',
         '#ifndef PS2FULL_SYMBOLS_H', '#define PS2FULL_SYMBOLS_H']
for name in NAMES:
    if name in syms:
        lines.append(f'#define PS2_SYM_{name} 0x{syms[name]:08X}u')
    else:
        lines.append(f'/* {name}: no esta en el ELF */')
lines.append(f'#define PS2_ELF_SHA256 "{hashlib.sha256(elf).hexdigest()}"')
lines += ['#endif', '']
out = root / 'port/full/ps2full_symbols.h'
out.parent.mkdir(exist_ok=True)
out.write_text('\n'.join(lines))
print('\n'.join(lines))
