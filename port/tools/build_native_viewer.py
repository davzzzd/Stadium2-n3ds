"""Build the standalone native skeletal viewer and its local test package.

python port/tools/build_native_viewer.py [--dump SNAPSHOT.bin]
The F3DEX2 converter runs on PC only; the ARM executable links no N64 code.
"""
import argparse
import hashlib
import json
import os
import pathlib
import re
import shutil
import subprocess
import sys
import zipfile

root = pathlib.Path(__file__).resolve().parents[2]
port = root / 'port'
out = port / 'build/native-viewer'
out.mkdir(parents=True, exist_ok=True)
env = dict(os.environ, TMPDIR=str(out))
ap = argparse.ArgumentParser()
ap.add_argument('--dump', type=pathlib.Path, default=root/'port/build/gpubench/dumps/s11/dump-9969-0.bin')
ap.add_argument('--rom', type=pathlib.Path, default=root/'Pokemon Stadium 2 (USA).z64')
args = ap.parse_args()
dump = args.dump.resolve()
cc = 'C:/devkitPro/msys2/usr/bin/gcc.exe'
arm = 'C:/devkitPro/devkitARM/bin/arm-none-eabi-'
devtools = 'C:/devkitPro/tools/bin/'


def native(path):
    value = str(path)
    if len(value) > 3 and value[0] == '/' and value[2] == '/':
        return value[1].upper() + ':' + value[2:]
    return value


def run(cmd, **kwargs):
    return subprocess.run([str(x) for x in cmd], cwd=root, env=env, check=True, **kwargs)


common = ['-std=c11', '-O2', '-Wall', '-Wextra', '-Werror', '-Wno-misleading-indentation', '-Iport/native']
exporter = out/'export_pose.exe'
run([cc, *common, '-Wno-unused-function', '-Iport/full/gfx/host', '-Iport/full/gfx', '-Iport/full',
     'port/tools/native/export_pose.c', '-lm', '-o', exporter])
mesh = out/'bulbasaur.psnm'
sources = out/'bulbasaur-sources.bin'
capture = run([exporter, dump, mesh, sources], capture_output=True, text=True)
print(capture.stdout, end='')
manifest = json.loads(capture.stdout)
manifest.update(source_dump=dump.name, source_sha256=hashlib.sha256(dump.read_bytes()).hexdigest(),
                mesh_sha256=hashlib.sha256(mesh.read_bytes()).hexdigest(),
                geometry='complete static pose; original bone transforms and lighting baked offline',
                runtime='native_mesh + native_animation + Citro3D + libctru; no N64 interpreter or game runtime',
                species='Bulbasaur (identified from source screenshot; converter is not a species recognizer)')
manifest.update(viewer_version=6, texture_uv='positive V with Y-inverted Morton upload; padding scale only',
                rotation_interpolation='unit quaternion nlerp with hemisphere alignment')

run([sys.executable, 'port/tools/native/rom_animation.py', '--rom', args.rom.resolve(),
     '--dump', dump, '--sources', sources, '--out', out])
animation = out/'bulbasaur.psna'
manifest['animation'] = json.loads((out/'animation-manifest.json').read_text())
manifest['geometry'] = 'native local vertices and 30-joint hierarchy; original ROM animation clips'
manifest['species'] = 'Bulbasaur; model archive record 1, species ID 1 verified'
test = out/'native_mesh_host.exe'
run([cc, *common, 'port/tests/native_mesh_host.c', 'port/native/native_mesh.c', '-lm', '-o', test])
tests = run([test, mesh], capture_output=True, text=True)
print(tests.stdout, end='')
(out/'tests.log').write_text(tests.stdout)

animation_test = out/'native_animation_host.exe'
run([cc, *common, 'port/tests/native_animation_host.c', 'port/native/native_mesh.c',
     'port/native/native_animation.c', '-lm', '-o', animation_test])
result = run([animation_test, mesh, animation, out/'animation-reference.bin', out], capture_output=True, text=True)
print(result.stdout, end='')
(out/'animation-tests.log').write_text(result.stdout)

assert manifest['white_primitive'], 'Surface exporter requires verified neutral primitive colors'
run([sys.executable, 'port/tools/native/export_surface.py', '--rom', args.rom.resolve(),
     '--dump', dump, '--sources', sources, '--mesh', mesh, '--out', out])
surface = out/'bulbasaur.psns'
manifest['surface'] = json.loads((out/'surface-manifest.json').read_text())
manifest['textures'] = manifest['surface']['textures']
manifest['bytes'] = mesh.stat().st_size
manifest['mesh_sha256'] = hashlib.sha256(mesh.read_bytes()).hexdigest()
manifest['runtime'] = 'native mesh, animation, surface + Citro3D + libctru; no N64 interpreter or game runtime'
manifest['lighting'] = 'live native directional diffuse + ambient; source normals; demo lamp'
manifest['animation']['lighting'] = 'source normals transformed by joint pivots and evaluated live; see surface manifest'
texture_tests = run([test, mesh, '16'], capture_output=True, text=True)
print(texture_tests.stdout, end='')
(out/'texture-tests-v5.log').write_text(texture_tests.stdout)
surface_test = out/'native_surface_host.exe'
run([cc, *common, 'port/tests/native_surface_host.c', 'port/native/native_mesh.c',
     'port/native/native_animation.c', 'port/native/native_surface.c', '-lm', '-o', surface_test])
result = run([surface_test, mesh, animation, surface, out/'surface-reference.bin', out], capture_output=True, text=True)
print(result.stdout, end='')
(out/'surface-tests.log').write_text(result.stdout)

light_test = out/'native_light_host.exe'
run([cc, *common, 'port/tests/native_light_host.c', 'port/native/native_mesh.c',
     'port/native/native_animation.c', 'port/native/native_surface.c', '-lm', '-o', light_test])
result = run([light_test, mesh, animation, surface], capture_output=True, text=True)
print(result.stdout, end='')
(out/'light-equivalence-tests.log').write_text(result.stdout)

# Compile-only export hooks must leave the normal interpreter unchanged.
gfx = (port/'full/gfx/psr_gfx.c').read_text()
before = re.sub(r'\n#ifdef PSR_GFX_NATIVE_EXPORT\n.*?\n#endif', '', gfx, flags=re.S)
before = before.replace('#ifndef PSR_GFX_NATIVE_EXPORT\n', '', 1)
before = before.replace('    }\n#endif\n    PsrVertex v[3]', '    }\n    PsrVertex v[3]', 1)
old = out/'psr_gfx_before.c'
old.write_text(before)
pre_flags = ['-E', '-P', '-Iport/full/gfx/host', '-Iport/full/gfx', '-Iport/full']
normal = run([cc, *pre_flags, 'port/full/gfx/psr_gfx.c'], capture_output=True).stdout
previous = run([cc, *pre_flags, old], capture_output=True).stdout
assert normal == previous, 'Normal interpreter preprocessing changed'
manifest['normal_interpreter_preprocessing_unchanged'] = True

for name, yaw in [('front',270), ('side',0), ('back',90)]:
    run([sys.executable, 'port/tools/native/preview.py', mesh, out/(name+'.png'), '--yaw', yaw])
for i in range(3):
    run([sys.executable, 'port/tools/native/preview.py', out/f'animated-{i}.psnm', out/f'animated-{i}.png', '--yaw', 25])
run([sys.executable, 'port/tools/native/preview.py', out/'rotation-regression.psnm', out/'rotation-regression.png', '--yaw', 25])
for name in ('surface-open','surface-closed','surface-light-opposite'):
    run([sys.executable, 'port/tools/native/preview.py', out/(name+'.psnm'), out/(name+'.png'), '--yaw', 25])

arch = ['-march=armv6k', '-mtune=mpcore', '-mfloat-abi=hard', '-mtp=soft', '-mword-relocations',
        '-ffunction-sections', '-fdata-sections']
flags = [*common, '-D__3DS__', '-IC:/devkitPro/libctru/include', *arch]
objects = []
for name in ['viewer_3ds.c', 'native_mesh.c', 'native_animation.c', 'native_surface.c']:
    obj = out/(name+'.o')
    run([arm+'gcc.exe', *flags, '-c', 'port/native/'+name, '-o', native(obj)])
    objects.append(obj)
light_assembly = run([arm+'objdump.exe', '-dr', '--disassemble=native_surface_light',
                      native(out/'native_surface.c.o')], capture_output=True, text=True).stdout
(out/'arm-light-disassembly.txt').write_text(light_assembly)
assert not re.search(r'R_ARM_(?:CALL|JUMP24|THM_CALL|THM_JUMP24)|\bblx?\s', light_assembly), 'Light hot loop calls another function'
manifest['light_optimization'] = dict(implementation='ordered VFP comparisons; no global fast-math',
    external_calls_in_native_surface_light=0, v5_math_calls_per_vertex=7,
    v5_math_calls_removed_per_frame=7*manifest['vertices'],
    color_equivalence='70 poses x 3 lights, byte-identical to v5 on host; clamp edge cases passed',
    new3ds_v6_timing='measured: median light 0.6150 ms; pose/light/cache 1.3225 ms; see hardware/native-viewer-v6-new3ds-2026-10-19.json')
shbin, assembly, shader_obj = out/'viewer.shbin', out/'viewer.S', out/'viewer.s.o'
run([devtools+'picasso.exe', '-o', native(shbin), 'port/native/viewer.v.pica'])
with assembly.open('w') as f:
    run([devtools+'bin2s.exe', native(shbin)], stdout=f)
assembly.write_text(assembly.read_text().rstrip()+'\n')
run([arm+'gcc.exe', *arch, '-c', native(assembly), '-o', native(shader_obj)])
objects.append(shader_obj)
elf, tdsx = out/'stadium2-native-viewer.elf', out/'stadium2-native-viewer.3dsx'
run([arm+'gcc.exe', *arch, '-specs=3dsx.specs', *[native(x) for x in objects],
     '-Wl,--gc-sections', '-Wl,-Map,'+native(out/'viewer.map'), '-LC:/devkitPro/libctru/lib',
     '-lcitro3d', '-lctru', '-lm', '-o', native(elf)])
symbols = run([arm+'nm.exe', native(elf)], capture_output=True, text=True).stdout
assert not re.search(r'\b(?:psr_gfx_execute|psr_gpu_\w+|rdp_soft_\w+|recomp_\w+|func_[0-9A-Fa-f]{8})\b', symbols)
(out/'viewer-symbols.txt').write_text(symbols)
manifest['arm_has_no_n64_runtime_symbols'] = True
run([devtools+'3dsxtool.exe', native(elf), native(tdsx)])
run([arm+'size.exe', native(elf)])
manifest['arm_3dsx_sha256'] = hashlib.sha256(tdsx.read_bytes()).hexdigest()
(out/'manifest.json').write_text(json.dumps(manifest, indent=2))

package = port/'build/full/native-viewer-test'
folder = package/'3ds/PokemonStadium2/native-viewer'
folder.mkdir(parents=True, exist_ok=True)
shutil.copy2(mesh,folder/mesh.name)
shutil.copy2(animation,folder/animation.name)
shutil.copy2(surface,folder/surface.name)
shutil.copy2(tdsx,folder.parent/tdsx.name)
shutil.copy2(out/'manifest.json',folder/'manifest.json')
(package/'LEEME.txt').write_text('''Visor nativo experimental de Bulbasaur v6 - optimizacion de luz

Copia la carpeta 3ds de este paquete a la raiz de tu SD.
Abre stadium2-native-viewer desde Homebrew Launcher.
El archivo del juego completo conserva su nombre y contenido.

Stick o cruceta: girar. L/R: zoom. A: giro automatico.
B: restablecer. Y: filtro. ZR: captura BMP. START: salir.
X: siguiente clip (7 clips originales). SELECT: pausar/reanudar.
Tocar la pantalla inferior: mover la luz. ZL: forzar parpadeo.
El clip 1 se repite; los otros se detienen al final. B los reinicia.
Capturas y viewer.log se guardan en 3ds/PokemonStadium2/native-viewer/.

Esta version calcula en ARM 30 huesos y anima 1944 vertices directamente.
Requiere bulbasaur.psnm, bulbasaur.psna Y el nuevo bulbasaur.psns.
Si ya tienes v5, basta sustituir stadium2-native-viewer.3dsx.
Desde una version anterior, copia TODA la carpeta 3ds de este paquete.
La luz se recalcula con las normales originales y los huesos animados.
Las expresiones usan seis texturas originales de los ojos. Los seis clips
de una sola reproduccion usan secuencias asociadas por duraciones unicas.
En reposo se usa el parpadeo original de 11 cuadros con intervalo de demo
de 4 segundos. No reproduce todavia el programador de parpadeos del combate.
La luz y su control tactil son del visor. No hay conexion al combate.
El visor no ejecuta el juego ni interpreta comandos de N64 en la consola.
v2 confirmada en New 3DS: texturas correctas y filtro Y funcional.
v3 arranca y anima en New 3DS, pero hay torsiones en las patas.
v4 interpola orientaciones con cuaterniones para corregir esas torsiones.
Tambien fija el contador al ultimo cuadro en los clips que no se repiten.
v4 confirmada en New 3DS: patas corregidas y animaciones fluidas.
Medianas del visor: 59,82 FPS; animacion y vaciado de cache 0,7146 ms.
v5 confirmada en New 3DS: siete clips, seis estados de ojos y lampara movil.
Medianas v5: 58,82 FPS; pose, luz y cache 2,3065 ms (luz incluida: 1,5989 ms).
v6 elimina 13.608 llamadas a min/max por cuadro en el calculo de luz.
Las comparaciones directas conservan los colores; no se usa fast-math global.
v6 medida en New 3DS: luz 0,6150 ms; pose, luz y cache 1,3225 ms.
Respecto a v5: 61,54% menos tiempo de luz, con mediana de 58,82 FPS.
''')
with zipfile.ZipFile(package.with_suffix('.zip'), 'w', zipfile.ZIP_DEFLATED, compresslevel=9) as z:
    for name in ['LEEME.txt', '3ds/PokemonStadium2/stadium2-native-viewer.3dsx',
                 '3ds/PokemonStadium2/native-viewer/bulbasaur.psnm',
                 '3ds/PokemonStadium2/native-viewer/bulbasaur.psna',
                 '3ds/PokemonStadium2/native-viewer/bulbasaur.psns', '3ds/PokemonStadium2/native-viewer/manifest.json']:
        z.write(package/name, name)
with zipfile.ZipFile(package.with_suffix('.zip')) as z:
    assert z.testzip() is None
    assert z.read('3ds/PokemonStadium2/stadium2-native-viewer.3dsx') == tdsx.read_bytes()
    assert z.read('3ds/PokemonStadium2/native-viewer/bulbasaur.psna') == animation.read_bytes()
    assert z.read('3ds/PokemonStadium2/native-viewer/bulbasaur.psns') == surface.read_bytes()
print('Package:', package.with_suffix('.zip'))
