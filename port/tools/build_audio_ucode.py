"""Recompila con RSPRecomp el microcódigo de audio de Stadium 2 (ABI "nead").

En Stadium 2 la tarea de audio usa el propio microcódigo como ucode_boot
(0x80000460, 0x1000 bytes): no hay rspboot aparte y el texto ocupa IMEM desde
0x000. Se declaran como destinos indirectos
las direcciones de la tabla de despacho de sus datos (DMEM 0x10..0x3F, un
manejador por opcode) y el resto de direcciones de código que aparecen en ellos.

Uso: python port/tools/build_audio_ucode.py"""
import pathlib, struct, subprocess

root = pathlib.Path(__file__).resolve().parents[2]
rom = ((root / 'Pocket Monsters Stadium GS (J).z64')).read_bytes()
out_dir = root / 'port' / 'recomp'
gen_dir = root / 'port' / 'full' / 'audio'
gen_dir.mkdir(exist_ok=True)


def rom_of(vram):  # sección residente: 0x80000400 en ROM 0x1000
    return vram - 0x80000400 + 0x1000


TEXT, DATA, DATA_SIZE = 0x80000460, 0x800887D0, 0x2E0   # OSTask.ucode / ucode_data
text = rom[rom_of(TEXT):rom_of(TEXT) + 0x1000]
data = rom[rom_of(DATA):rom_of(DATA) + DATA_SIZE]
(out_dir / 'aspmain-s2.bin').write_bytes(text)

halfwords = struct.unpack('>%dH' % (len(data) // 2), data)
targets = sorted({v for v in halfwords if 0x1000 <= v < 0x2000 and v % 4 == 0})
toml = f'''# Generado por tools/build_audio_ucode.py: microcódigo de audio de Stadium 2.
text_offset = 0
text_size = 0x1000
text_address = 0x04001000
rom_file_path = "aspmain-s2.bin"
output_file_path = "../full/audio/aspMain.cpp"
output_function_name = "aspMain"
extra_indirect_branch_targets = [{", ".join("0x%04X" % t for t in targets)}]
'''
(out_dir / 'aspmain-s2.toml').write_text(toml)
exe = root / 'vendor-src' / 'N64Recomp' / 'build_s2' / 'RSPRecomp.exe'
subprocess.run([str(exe), 'aspmain-s2.toml'], cwd=out_dir, check=True)
print(len(targets), 'destinos indirectos;', gen_dir / 'aspMain.cpp')
