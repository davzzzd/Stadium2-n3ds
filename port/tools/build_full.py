"""Compila el juego completo para PC (pruebas) o para 3DS.

Uso: python port/tools/build_full.py host|arm [-j N]
Los objetos del código generado se reutilizan si el .c no cambió."""
import argparse, concurrent.futures, pathlib, subprocess, sys, shutil

root = pathlib.Path(__file__).resolve().parents[2]
port = root / 'port'
gen = port / 'generated-min'
full = port / 'full'

ap = argparse.ArgumentParser()
ap.add_argument('target', choices=['host', 'arm'])
ap.add_argument('-j', type=int, default=4)
ap.add_argument('--native-battle', action='store_true', help='Separate experimental Bulbasaur battle build')
ap.add_argument('--gen-opt', choices=['Os', 'O2'], default='Os',
                help='ARM optimization of the generated game code (O2: speed, larger text; separate object directory)')
ap.add_argument('--gen-hot', type=pathlib.Path,
                help='ARM: list of generated files compiled with -O2 (hot in a sampled battle); the rest keep -Os')
ap.add_argument('--gpr32', action='store_true',
                help='Experiment: 32-bit guest integer registers (PS2_GPR32); separate objects and output names')
ap.add_argument('--game-prof', action='store_true',
                help='3DS: sample the game thread by recompiled function (PS2_GAME_PROF); separate objects')
args = ap.parse_args()

if args.target == 'host':
    bin_dir = 'C:/devkitPro/msys2/usr/bin/'
    cc, cxx = bin_dir + 'gcc.exe', bin_dir + 'g++.exe'
    common = ['-O1', '-g0', '-fno-strict-aliasing', '-w']
    gen_flags = common
    link_extra = ['-lm']
else:
    bin_dir = 'C:/devkitPro/devkitARM/bin/'
    cc, cxx = bin_dir + 'arm-none-eabi-gcc.exe', bin_dir + 'arm-none-eabi-g++.exe'
    arch = ['-march=armv6k', '-mtune=mpcore', '-mfloat-abi=hard', '-mtp=soft', '-mword-relocations',
            '-ffunction-sections', '-fdata-sections']
    common = ['-Os', '-fno-strict-aliasing', '-w', '-D__3DS__', '-IC:/devkitPro/libctru/include'] + arch
    gen_flags = common
    link_extra = []
if args.native_battle:
    common += ['-DPS2_NATIVE_BATTLE', '-I'+str(port/'build/native-battle')]
    subprocess.run([sys.executable,str(port/'tools/native/export_battle.py')],check=True)
    subprocess.run([sys.executable,str(port/'tools/native/export_effect_flame.py')],check=True)
if args.gpr32:
    common += ['-DPS2_GPR32']
if args.game_prof:
    common += ['-DPS2_GAME_PROF']
gen_flags = gen_flags + ['-Wno-error=implicit-function-declaration', '-Wno-error=int-conversion']
if args.target == 'arm' and args.gen_opt != 'Os':
    gen_flags = [f for f in gen_flags if f != '-Os'] + ['-' + args.gen_opt]
includes = [f'-I{full}', f'-I{gen}', f'-I{port / "include"}']
obj = port / 'build' / 'full' / (f'obj-{args.target}'+('-native' if args.native_battle else '')+('-gpr32' if args.gpr32 else '')+('-prof' if args.game_prof else ''))
obj.mkdir(parents=True, exist_ok=True)
# Objects are reused by date only, so other optimization levels of the
# generated code live in their own directory and are never copied across.
gen_obj = obj / f'gen-{args.gen_opt}' if args.target == 'arm' and args.gen_opt != 'Os' else obj
gen_obj.mkdir(parents=True, exist_ok=True)
hot = set(args.gen_hot.read_text().split()) if args.gen_hot and args.target == 'arm' else set()
hot_obj = obj / 'gen-O2'
hot_flags = [f for f in gen_flags if f != '-Os'] + ['-O2']
if hot: hot_obj.mkdir(parents=True, exist_ok=True)

headers = [*full.glob('*.h'), *full.glob('gfx/*'), *full.glob('menu/*.h'), *full.glob('audio/*'), *full.glob('gbtower/*.cpp'), *full.glob('librecomp/*'), full/'native_controller.inc', full / 'librecomp' / 'sections.h', gen / 'funcs.h', gen / 'recomp_overlays.inl', gen / 'fragment_hashes.inc']
if args.native_battle:
    headers += [*port.glob('native/*.h'),port/'native/native_source_catalog.inc',port/'build/native-battle/native_bulbasaur.inc',full/'native_bulbasaur_data.h',full/'native_graph.inc',full/'native_transform.inc',full/'native_state.inc',full/'native_frontend.inc',full/'native_camera.inc',full/'native_render.inc',full/'native_material.inc',full/'native_scene_render.inc',full/'native_lighting.inc',full/'native_model_effect.inc',full/'native_effect_surface.inc',full/'native_particle.inc',full/'native_particle_draw.inc',full/'native_particle_frame.inc',full/'native_effect_model.inc',full/'native_effect_motion.inc',full/'native_effect_constraint.inc',full/'native_effect_initial.inc',full/'native_effect_prepare.inc',full/'native_effect_initialize.inc',full/'native_effect_update_transform.inc',full/'native_effect_normals.inc',full/'native_effect_frame.inc',full/'native_effect_flame.inc',full/'native_actor_source.inc',full/'native_residency.inc']
def compile_one(src, out, compiler, flags):
    newest = src.stat().st_mtime
    if src.parent != gen:
        newest = max([newest] + [h.stat().st_mtime for h in headers if h.exists()])
    if out.exists() and out.stat().st_mtime >= newest:
        return src, True, ''
    r = subprocess.run([compiler, *flags, *includes, '-c', str(src), '-o', str(out)], capture_output=True, text=True)
    return src, r.returncode == 0, r.stderr[-3000:]

subprocess.run([sys.executable, str(port / 'tools/prepare_full.py'), str(gen)], check=True)
if not (full / 'audio' / 'aspMain.cpp').exists():  # derivado de la ROM, fuera de git
    subprocess.run([sys.executable, str(port / 'tools/build_audio_ucode.py')], check=True)
if not (full / 'gbtower' / 'gbTowerMainA60.cpp').exists():  # derivado de la ROM, fuera de git
    subprocess.run([sys.executable, str(port / 'tools/build_gbtower_ucode.py')], check=True)
hashes = gen / 'fragment_hashes.inc'
if not hashes.exists() or hashes.stat().st_mtime < (gen / 'recomp_overlays.inl').stat().st_mtime:
    subprocess.run([sys.executable, str(port / 'tools/gen_fragment_hashes.py'),
                    str((root / 'Pocket Monsters Stadium GS (J).z64')), str(gen)], check=True)
jobs = []
for name in (gen / 'files.txt').read_text().split():
    if args.native_battle and gen_obj == obj and not args.gpr32 and not args.game_prof:
        # Generated MIPS bodies do not depend on the native renderer macro.
        # Reuse only objects whose own source did not change (wrappers do).
        cached=port/'build/full'/f'obj-{args.target}'/(name+'.o')
        dest=obj/(name+'.o')
        if not dest.exists() and cached.exists() and cached.stat().st_mtime>=(gen/name).stat().st_mtime and 'PS2_NATIVE_BATTLE' not in (gen/name).read_text():
            shutil.copy2(cached,dest)
    if name in hot:
        jobs.append((gen / name, hot_obj / (name + '.o'), cc, hot_flags + ['-std=gnu11']))
    else:
        jobs.append((gen / name, gen_obj / (name + '.o'), cc, gen_flags + ['-std=gnu11']))
runtime_flags = common + ['-std=gnu11', '-Wall']
if args.native_battle:
    for src in [port/'native/native_effect_model.c',port/'native/native_particle.c',port/'native/native_effect_surface.c',port/'native/native_model_effect.c',port/'native/native_lighting.c',port/'native/native_material.c',port/'native/native_render.c',port/'native/native_camera.c',port/'native/native_actor_root.c',port/'native/native_transform_state.c',port/'native/native_scene.c',full/'native_control.c',port/'native/native_controller.c',port/'native/native_tracks.c',full/'native_battle.c',full/'native_benchmark.c',port/'native/native_mesh.c',port/'native/native_animation.c',port/'native/native_surface.c',port/'native/native_pose.c',port/'native/native_keyed.c',port/'native/native_joint.c',port/'native/native_draw.c',port/'native/native_expression.c',port/'native/native_actor.c',port/'native/native_actor_draw.c',port/'native/native_source.c']:
        jobs.append((src,obj/(src.name+'.o'),cc,[f for f in runtime_flags if f!='-Os']+['-O2']))
for src in [full / 'runtime.c', full / 'rdp_soft.c', full / 'psr_gbcart.c', full / 'ps2_transferpak.c',
            full / 'ps2_flash.c', full / 'ps2_saves.c', full / 'ps2_vc.c', port / 'source' / 'ps2_rom.c',
            full / 'ps2_net.c', full / 'ps2_net_udp.c', full / 'ps2_netstate.c']:
    jobs.append((src, obj / (src.name + '.o'), cc, runtime_flags))
# Audio HLE: una tarea por retrace, en el camino caliente; -O2 también en ARM.
jobs.append((full / 'audio_hle.c', obj / 'audio_hle.c.o', cc, [f for f in runtime_flags if f != '-Os'] + ['-O2']))
# Recoloreo de texturas en C (func_80037B08): -O2 y sin contraer a*b+c, como el MIPS.
jobs.append((full / 'native_recolor.c', obj / 'native_recolor.c.o', cc, [f for f in runtime_flags if f != '-Os'] + ['-O2', '-ffp-contract=off']))
# Descompresor Yay0 en C (func_8000B6C0): -O2, en el camino de las cargas.
jobs.append((full / 'native_yay0.c', obj / 'native_yay0.c.o', cc, [f for f in runtime_flags if f != '-Os'] + ['-O2']))
# Bloques Huffman de los fondos JPEG en C (func_8000BEB8): -O2, en las entradas a los menús.
jobs.append((full / 'native_jpeg.c', obj / 'native_jpeg.c.o', cc, [f for f in runtime_flags if f != '-Os'] + ['-O2']))
jobs.append((full / 'native_charmap.c', obj / 'native_charmap.c.o', cc, [f for f in runtime_flags if f != '-Os'] + ['-O2']))
# Precisión real en el cuadro de información del movimiento (envuelve func_80062DD4).
jobs.append((full / 'native_accuracy.c', obj / 'native_accuracy.c.o', cc, runtime_flags))
# Rectángulos texturizados y estela de combate en C (func_80044270, func_82603D70): sin contraer a*b+c.
jobs.append((full / 'native_rect.c', obj / 'native_rect.c.o', cc, [f for f in runtime_flags if f != '-Os'] + ['-O2', '-ffp-contract=off']))
jobs.append((full / 'dispatch.cpp', obj / 'dispatch.cpp.o', cxx, common + ['-std=gnu++20', '-fno-exceptions', '-fno-rtti']))
# Microcódigos del GB Tower recompilados (gbtower/gbTowerMain*.cpp, de tools/build_gbtower_ucode.py).
jobs.append((full / 'gbtower_rsp.cpp', obj / 'gbtower_rsp.cpp.o', cxx,
             [f for f in common if f != '-Os'] + ['-O2', '-std=gnu++20', '-fno-exceptions', '-fno-rtti'] +
             (['-mssse3', '-msse4.1'] if args.target == 'host' else [])))
# Microcódigo de audio recompilado (audio/aspMain.cpp, de tools/build_audio_ucode.py).
jobs.append((full / 'audio_rsp.cpp', obj / 'audio_rsp.cpp.o', cxx,
             [f for f in common if f != '-Os'] + ['-O2', '-std=gnu++20', '-fno-exceptions', '-fno-rtti'] +
             (['-mssse3', '-msse4.1'] if args.target == 'host' else [])))
# GB Tower nativo: Gambatte (vendor-src/gambatte-libretro, GPLv2, fuera de git)
# sin su envoltorio de libretro, y full/ps2_gbnative.cpp.
gambatte = root / 'vendor-src' / 'gambatte-libretro' / 'libgambatte'
gb_flags = ([f for f in common if f != '-Os'] + ['-O2', '-std=gnu++11', '-fno-exceptions', '-fno-rtti', '-include', 'cstdint',
            '-include', 'cstring', '-D__LIBRETRO__', '-DVIDEO_RGB565', f'-I{gambatte / "src"}', f'-I{gambatte / "include"}',
            f'-I{gambatte.parent / "common"}', f'-I{gambatte / "libretro"}', f'-I{gambatte / "libretro-common" / "include"}'])
for name in ['bootloader', 'cpu', 'gambatte', 'initstate', 'interrupter', 'interruptrequester', 'sound',
             'statesaver', 'tima', 'video', 'video_libretro', 'mem/cartridge', 'mem/cartridge_libretro', 'mem/huc3',
             'mem/rtc',
             'sound/duty_unit', 'sound/envelope_unit', 'sound/length_counter', 'video/ly_counter', 'video/lyc_irq',
             'video/next_m0_time', 'video/ppu', 'video/sprite_mapper']:
    jobs.append((gambatte / 'src' / f'{name}.cpp', obj / f'gambatte_{name.replace("/", "_")}.cpp.o', cxx, gb_flags))
# Super Game Boy (full/ps2_gbsgb.cpp): gambatte-memory.cpp con dos ganchos en el
# registro del mando FF00, copiado a obj/ (vendor-src queda intacto). Escribir en
# FF00 pasa los bits al receptor de paquetes; leerlo con P14 y P15 altos da el
# número de mando de MLT_REQ, como un Super Game Boy.
gb_memory = (gambatte / 'src' / 'gambatte-memory.cpp').read_text(encoding='utf-8')
for old, new in [
        ('#include <cstring>\n',
         '#include <cstring>\n\n/* Port: Super Game Boy (full/ps2_gbsgb.cpp). */\n'
         'void (*gambatte_sgb_write)(unsigned char const *io, unsigned data);\n'
         'unsigned (*gambatte_sgb_idle)(void);\n'),
        ('void Memory::updateInput() {\n\tunsigned state = 0xF;\n',
         'void Memory::updateInput() {\n\tunsigned state = (ioamhram_[0x100] & 0x30) == 0x30 && gambatte_sgb_idle ? gambatte_sgb_idle() : 0xF;\n'),
        ('\tcase 0x00:\n\t\tif ((data ^ ioamhram_[0x100]) & 0x30) {',
         '\tcase 0x00:\n\t\tif (gambatte_sgb_write) gambatte_sgb_write(ioamhram_ + 0x100, data);\n'
         '\t\tif ((data ^ ioamhram_[0x100]) & 0x30) {')]:
    if gb_memory.count(old) != 1:
        sys.exit(f'gambatte-memory.cpp: no se encuentra el punto del parche Super Game Boy: {old!r}')
    gb_memory = gb_memory.replace(old, new)
gb_memory_sgb = obj / 'gambatte-memory-sgb.cpp'
obj.mkdir(parents=True, exist_ok=True)
if not gb_memory_sgb.exists() or gb_memory_sgb.read_text(encoding='utf-8') != gb_memory:
    gb_memory_sgb.write_text(gb_memory, encoding='utf-8')
jobs.append((gb_memory_sgb, obj / 'gambatte_gambatte-memory.cpp.o', cxx, gb_flags))
# mem/memptrs.cpp, copiado a obj/ con un cambio: el bloque de la memoria del
# cartucho (~2,1 MiB) no se libera y se vuelve a pedir en cada carga. Se pide
# una vez, con la WRAM de la GBC (8 bancos) para que quepan los dos modos, y
# las cargas siguientes de la misma instancia lo reutilizan si cabe. Con Oro,
# Plata o Cristal cada visita al GB Tower carga dos veces (el borde del Super
# Game Boy y la partida) y, con el montón ocupado entre medias (el
# Laboratorio), la caché de la ROM tenía que ceder otros 3 MiB.
gb_memptrs = (gambatte / 'src' / 'mem' / 'memptrs.cpp').read_text(encoding='utf-8')
old_reset = ('      delete []memchunk_;\n      memchunk_     = new unsigned char[\n         0x4000 \n'
             '         + rombanks * 0x4000ul + 0x4000\n         + rambanks * 0x2000ul \n         + wrambanks * 0x1000ul \n'
             '         + 0x4000];\n')
new_reset = ('      /* Port: el bloque se reutiliza (tools/build_full.py). */\n'
             '      static unsigned char *last_chunk;\n      static unsigned long last_size;\n'
             '      const unsigned long size = 0x4000 + rombanks * 0x4000ul + 0x4000 + rambanks * 0x2000ul\n'
             '         + (wrambanks > 8 ? wrambanks : 8) * 0x1000ul + 0x4000;\n'
             '      if (!memchunk_ || memchunk_ != last_chunk || size > last_size) {\n'
             '         delete []memchunk_;\n         memchunk_ = new unsigned char[size];\n'
             '         last_chunk = memchunk_; last_size = size;\n      }\n')
if gb_memptrs.count(old_reset) != 1:
    sys.exit('memptrs.cpp: no se encuentra el punto del parche de la memoria reutilizada')
gb_memptrs = gb_memptrs.replace(old_reset, new_reset)
gb_memptrs_kept = obj / 'gambatte-memptrs-kept.cpp'
if not gb_memptrs_kept.exists() or gb_memptrs_kept.read_text(encoding='utf-8') != gb_memptrs:
    gb_memptrs_kept.write_text(gb_memptrs, encoding='utf-8')
jobs.append((gb_memptrs_kept, obj / 'gambatte_mem_memptrs.cpp.o', cxx, gb_flags + [f'-I{gambatte / "src" / "mem"}']))
# sound/channel1..4.cpp, copiados a obj/ con la salida centrada: con el DAC
# encendido y en silencio cada canal daba -15 (como el hardware) y, al
# encenderlo o apagarlo el juego, el nivel saltaba de golpe: clics en el
# arranque (de la BIOS de GBC a la pantalla de Game Freak). Centrada, en
# silencio da 0 y la onda va de -volumen a +volumen (la misma amplitud).
gb_square_old = ('\tunsigned long const outLow = outBase * (0 - 15ul);\n'
                 '\tunsigned long const endCycles = cycleCounter_ + cycles;\n\n'
                 '\tfor (;;) {\n'
                 '\t\tunsigned long const outHigh = master_\n'
                 '\t\t                            ? outBase * (envelopeUnit_.getVolume() * 2 - 15ul)\n'
                 '\t\t                            : outLow;\n')
gb_square_new = ('\tunsigned long const endCycles = cycleCounter_ + cycles;\n\n'
                 '\tfor (;;) {\n'
                 '\t\t/* Port: salida centrada (tools/build_full.py). */\n'
                 '\t\tunsigned long const vol = master_ ? envelopeUnit_.getVolume() : 0;\n'
                 '\t\tunsigned long const outLow = outBase * (0 - vol);\n'
                 '\t\tunsigned long const outHigh = outBase * vol;\n')
gb_noise_old = ('\tunsigned long const outLow = outBase * (0 - 15ul);\n'
                '\tunsigned long const endCycles = cycleCounter_ + cycles;\n\n'
                '\tfor (;;) {\n'
                '\t\tunsigned long const outHigh = outBase * (envelopeUnit_.getVolume() * 2 - 15ul);\n')
gb_noise_new = ('\tunsigned long const endCycles = cycleCounter_ + cycles;\n\n'
                '\tfor (;;) {\n'
                '\t\t/* Port: salida centrada (tools/build_full.py). */\n'
                '\t\tunsigned long const vol = master_ ? envelopeUnit_.getVolume() : 0;\n'
                '\t\tunsigned long const outLow = outBase * (0 - vol);\n'
                '\t\tunsigned long const outHigh = outBase * vol;\n')
gb_wave = [('* 2 - 15ul\n\t\t\t\t: 0 - 15ul;', '* 2 - (15ul >> rshift_)\n\t\t\t\t: 0;'),
           ('out = ((sampleBuf_ >> (~wavePos_ << 2 & 4) & 0xF) >> rshift_) * 2 - 15ul;',
            'out = ((sampleBuf_ >> (~wavePos_ << 2 & 4) & 0xF) >> rshift_) * 2 - (15ul >> rshift_);'),
           ('\t\tunsigned long const out = outBase * (0 - 15ul);\n', '\t\tunsigned long const out = 0;\n')]
for ch, pairs in [('channel1', [(gb_square_old, gb_square_new)]), ('channel2', [(gb_square_old, gb_square_new)]),
                  ('channel3', gb_wave), ('channel4', [(gb_noise_old, gb_noise_new)])]:
    text = (gambatte / 'src' / 'sound' / f'{ch}.cpp').read_text(encoding='utf-8')
    for old, new in pairs:
        if text.count(old) != 1:
            sys.exit(f'{ch}.cpp: no se encuentra el punto del parche de la salida centrada: {old[:60]!r}')
        text = text.replace(old, new)
    copy = obj / f'gambatte-{ch}-centered.cpp'
    if not copy.exists() or copy.read_text(encoding='utf-8') != text:
        copy.write_text(text, encoding='utf-8')
    jobs.append((copy, obj / f'gambatte_sound_{ch}.cpp.o', cxx, gb_flags + [f'-I{gambatte / "src" / "sound"}']))
jobs.append((full / 'ps2_gbnative.cpp', obj / 'ps2_gbnative.cpp.o', cxx, gb_flags))
jobs.append((full / 'ps2_gbsgb.cpp', obj / 'ps2_gbsgb.cpp.o', cxx, gb_flags))
if args.target == 'host':
    jobs.append((full / 'host_main.c', obj / 'host_main.c.o', cc, runtime_flags))
    # Intérprete F3DEX2 de Stadium 1 (full/gfx) con rasterizador por software;
    # gfx/host tiene el 3ds.h mínimo de sus pruebas de PC.
    gfx_flags = common + ['-std=gnu11', '-I' + str(full / 'gfx'), '-I' + str(full / 'gfx' / 'host')]
    jobs.append((full / 'gfx_soft.c', obj / 'gfx_soft.c.o', cc, gfx_flags))
    jobs.append((full / 'gfx' / 'psr_jpeg.c', obj / 'psr_jpeg.c.o', cc, gfx_flags))
else:
    jobs.append((full / 'main_3ds.c', obj / 'main_3ds.c.o', cc, runtime_flags))
    # Menú del Transfer Pak de Stadium 1 (full/menu); el dibujo por CPU con -O2.
    jobs.append((full / 'menu' / 'ps2_tpak_menu_3ds.c', obj / 'ps2_tpak_menu_3ds.c.o', cc,
                 [f for f in common if f != '-Os'] + ['-O2', '-std=gnu11', f'-I{full}', '-I' + str(full / 'menu')]))
    jobs.append((port / 'source' / 'ps2_fiber_arm.S', obj / 'ps2_fiber_arm.S.o', cc, arch))
    # Capa gráfica de Stadium 1: F3DEX2 + JPEG + Citro3D, con -O2 como allí.
    gfx_flags = [f for f in common if f != '-Os'] + ['-O2', '-std=gnu11', '-I' + str(full / 'gfx')]
    # psr_gfx/psr_gpu: el camino por triángulo del hilo gráfico (batallas de 3000 triángulos).
    hot_flags = [f for f in gfx_flags if f != '-O2'] + ['-O3', '-fno-math-errno']
    for src in [full / 'gfx' / 'psr_gfx.c', full / 'gfx' / 'psr_jpeg.c', full / 'gfx' / 'psr_gpu.c', full / 'gfx' / 'psr_gbview.c', full / 'gfx3ds_glue.c']:
        jobs.append((src, obj / (src.name + '.o'), cc, hot_flags if src.name in ('psr_gfx.c', 'psr_gpu.c') else gfx_flags))
    # Shader de vértices: picasso -> .shbin -> bin2s -> objeto con stadium_shbin[].
    shbin, shs = obj / 'stadium.shbin', obj / 'stadium_shbin.s'
    pica = full / 'gfx' / 'stadium.v.pica'
    if not shs.exists() or shs.stat().st_mtime < pica.stat().st_mtime:
        subprocess.run(['C:/devkitPro/tools/bin/picasso.exe', '-o', str(shbin), str(pica)], check=True)
        with open(shs, 'w') as f:
            subprocess.run(['C:/devkitPro/tools/bin/bin2s.exe', str(shbin)], stdout=f, check=True)
    jobs.append((shs, obj / 'stadium_shbin.s.o', cc, arch))
    # Pikachu de la pantalla de carga: GIF -> loading_anim.bin (PowerShell,
    # make_loading_anim.ps1; el .bin queda en assets) -> bin2s -> loading_anim_bin[].
    jobs.append((full / 'ps2_loading.c', obj / 'ps2_loading.c.o', cc, gfx_flags))
    anim_dir = port / 'assets' / '3ds'
    anim_bin, anim_gif = anim_dir / 'loading_anim.bin', anim_dir / 'src' / 'pikachu-carga.gif'
    anim_ps1 = port / 'tools' / 'make_loading_anim.ps1'
    winpath = lambda a: (lambda s: s[1].upper() + ':' + s[2:] if s[:1] == '/' and s[2:3] == '/' else s)(str(a))
    if not anim_bin.exists() or anim_bin.stat().st_mtime < max(anim_gif.stat().st_mtime, anim_ps1.stat().st_mtime):
        subprocess.run(['powershell', '-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', winpath(anim_ps1)], check=True)
    anim_s = obj / 'loading_anim_bin.s'
    if not anim_s.exists() or anim_s.stat().st_mtime < anim_bin.stat().st_mtime:
        with open(anim_s, 'w') as f:
            subprocess.run(['C:/devkitPro/tools/bin/bin2s.exe', str(anim_bin)], stdout=f, check=True)
    jobs.append((anim_s, obj / 'loading_anim_bin.s.o', cc, arch))

failed = []
with concurrent.futures.ThreadPoolExecutor(args.j) as pool:
    for i, (src, ok, err) in enumerate(pool.map(lambda j: compile_one(*j), jobs), 1):
        if not ok:
            failed.append(src.name)
            print(f'ERROR {src.name}\n{err}', flush=True)
        if i % 25 == 0:
            print(f'{i}/{len(jobs)}', flush=True)
if failed:
    sys.exit(f'Fallaron: {failed}')

objects = [str(j[1]) for j in jobs]
if args.target == 'host':
    out = port / 'build' / 'full' / ('stadium2-native-battle-host.exe' if args.native_battle else 'stadium2-full-host.exe')
    if args.gpr32: out = out.with_name(out.stem + '-gpr32' + out.suffix)
    cmd = [cxx, *objects, '-o', str(out), *link_extra]
else:
    out = port / 'build' / 'full' / ('stadium2-native-battle.elf' if args.native_battle else 'stadium2-full.elf')
    if args.gpr32: out = out.with_name(out.stem + '-gpr32' + out.suffix)
    cmd = [cxx, *objects, '-specs=3dsx.specs', '-march=armv6k', '-mtune=mpcore', '-mfloat-abi=hard', '-mtp=soft',
           '-Wl,--gc-sections', f'-Wl,-Map,{out.with_suffix(".map")}', '-LC:/devkitPro/libctru/lib', '-lcitro3d', '-lctru', '-lm', '-o', str(out)]
def native(a):
    a = str(a)
    if args.target == 'arm' and len(a) > 3 and a[0] == '/' and a[2] == '/':
        return a[1].upper() + ':' + a[2:]
    return a.replace('-Map,/d/', '-Map,D:/') if args.target == 'arm' else a
cmd = [native(a) for a in cmd]
rsp = obj / 'link.rsp'
rsp.write_text('\n'.join(f'"{a}"' if ' ' in a else a for a in cmd[1:]))
r = subprocess.run([cmd[0], f'@{rsp}'], capture_output=True, text=True)
if r.returncode:
    sys.exit('Enlace fallido:\n' + r.stderr[-6000:])
print('Enlazado', out)
if args.target == 'arm':
    tdsx = out.with_suffix('.3dsx')
    # Icono y metadatos (SMDH) para el 3DSX; banner y CIA para el menú HOME.
    sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
    import make_cia
    smdh = make_cia.make_smdh()
    subprocess.run(['C:/devkitPro/tools/bin/3dsxtool.exe', native(out), native(tdsx), f'--smdh={native(smdh)}'], check=True)
    print('3DSX', tdsx)
    cia = make_cia.make_cia(out, smdh)
    if cia:
        print('CIA', cia)
