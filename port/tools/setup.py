"""Prepara el árbol para compilar: dependencias fijadas y todo lo que sale de la ROM.

Uso (desde la raíz del repositorio, en Windows con devkitPro, MSYS2 y WSL):
    python port/tools/setup.py --rom ruta/a/baserom.z64
    python port/tools/setup.py --skip-pret        # si el ELF de pret ya existe

Pasos:
  1. Copia y comprueba la ROM USA (MD5 1561c75d11cedf356a8ddb1a4a5f9d5d).
  2. Descarga gambatte-libretro, el fork de N64Recomp y pret/pokestadiumgs en las
     revisiones probadas (vendor-src/ y pokestadiumgs/, fuera de git).
  3. Aplica port/vendor/N64Recomp/patches y compila N64Recomp y RSPRecomp (CMake).
  4. Compila el decomp de pret en WSL para obtener el ELF con los símbolos.
  5. Recompila el juego (port/generated-min) y genera las cabeceras derivadas.
Nada de lo generado debe subirse al repositorio (.gitignore lo excluye)."""
import argparse, hashlib, pathlib, shutil, subprocess, sys

root = pathlib.Path(__file__).resolve().parents[2]
port = root / 'port'
ROM = root / 'Pokemon Stadium 2 (USA).z64'
ROM_MD5 = '1561c75d11cedf356a8ddb1a4a5f9d5d'
DEPS = {  # carpeta: (url, revisión, submódulos que hacen falta)
    'vendor-src/gambatte-libretro': ('https://github.com/libretro/gambatte-libretro.git',
                                     '77f2567d718b8973d02caa2daa8dce4953faf811', []),
    'vendor-src/N64Recomp': ('https://github.com/mstan/N64Recomp.git',
                             '2b949c5', ['lib/rabbitizer', 'lib/ELFIO', 'lib/fmt', 'lib/tomlplusplus', 'lib/sljit']),
    'pokestadiumgs': ('https://github.com/pret/pokestadiumgs.git',
                      'c0e10f23d90cc4f335b654711f13e53c2c07323b', []),
}

def run(cmd, cwd=root, **kw):
    print('>', ' '.join(str(c) for c in cmd), flush=True)
    subprocess.run([str(c) for c in cmd], cwd=cwd, check=True, **kw)

def step_rom(src):
    if src:
        shutil.copyfile(src, ROM)
    if not ROM.exists():
        sys.exit(f'Falta la ROM: copia tu Pokémon Stadium 2 (USA) como "{ROM.name}" o usa --rom')
    if hashlib.md5(ROM.read_bytes()).hexdigest() != ROM_MD5:
        sys.exit('La ROM no es la USA esperada (MD5 distinto). Debe ser big-endian (.z64).')

def step_deps():
    for rel, (url, rev, subs) in DEPS.items():
        d = root / rel
        if not d.exists():
            run(['git', 'clone', url, d])
        run(['git', 'checkout', '--quiet', rev], cwd=d)
        if subs:
            run(['git', 'submodule', 'update', '--init', '--recursive', *subs], cwd=d)

def step_n64recomp():
    d = root / 'vendor-src/N64Recomp'
    for patch in sorted((port / 'vendor/N64Recomp/patches').glob('*.patch')):
        # Ya aplicado si el inverso se puede aplicar.
        if subprocess.run(['git', 'apply', '--reverse', '--check', str(patch)], cwd=d,
                          capture_output=True).returncode == 0:
            continue
        run(['git', 'apply', patch], cwd=d)
    build = d / 'build_s2'
    run(['cmake', '-S', d, '-B', build, '-DCMAKE_BUILD_TYPE=Release'])
    run(['cmake', '--build', build, '--target', 'N64Recomp', 'RSPRecomp', '-j', '8'])

def step_pret():
    d = root / 'pokestadiumgs'
    (d / 'baseroms/us').mkdir(parents=True, exist_ok=True)
    shutil.copyfile(ROM, d / 'baseroms/us/baserom.z64')
    wsl = subprocess.run(['wsl', 'wslpath', '-a', str(d).replace('\\', '/')], capture_output=True,
                         text=True, check=True).stdout.strip()
    run(['wsl', '--cd', wsl, '--exec', 'bash', '-lc', 'VERSION=us make init && make VERSION=us COLOR=0 -j4'])
    if not (d / 'build/pokestadiumgs-us.elf').exists():
        sys.exit('pret no generó build/pokestadiumgs-us.elf')

def step_generate():
    exe = root / 'vendor-src/N64Recomp/build_s2/N64Recomp.exe'
    run([exe, 'full-min.toml'], cwd=port / 'recomp')
    py = sys.executable
    for script in ['gen_full_symbols.py', 'generate_game.py', 'build_audio_ucode.py', 'build_gbtower_ucode.py']:
        run([py, port / 'tools' / script])
    print('\nListo. Faltan los assets del menú que no se distribuyen: ver port/assets/README.md.')

ap = argparse.ArgumentParser()
ap.add_argument('--rom', type=pathlib.Path)
ap.add_argument('--skip-pret', action='store_true')
ap.add_argument('--skip-n64recomp', action='store_true')
a = ap.parse_args()
step_rom(a.rom)
step_deps()
if not a.skip_n64recomp:
    step_n64recomp()
if not a.skip_pret:
    step_pret()
step_generate()
