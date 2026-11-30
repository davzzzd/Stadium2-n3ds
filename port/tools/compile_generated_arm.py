"""Compila a objetos ARM una lista de archivos generados, en paralelo, para medir tamano."""
import concurrent.futures, pathlib, subprocess, sys

root = pathlib.Path(__file__).resolve().parents[2]
listing, include, out = (pathlib.Path(a) for a in sys.argv[1:4])
jobs = int(sys.argv[4]) if len(sys.argv) > 4 else 6
gen = root / (sys.argv[5] if len(sys.argv) > 5 else 'port/generated')
gcc = 'C:/devkitPro/devkitARM/bin/arm-none-eabi-gcc.exe'
flags = ['-std=c11', '-Os', '-w', '-Wno-error=implicit-function-declaration', '-Wno-error=int-conversion', '-fno-strict-aliasing', '-march=armv6k', '-mtune=mpcore',
         '-mfloat-abi=hard', '-mtp=soft', '-mword-relocations', '-ffunction-sections',
         '-fdata-sections', f'-I{include}', f'-I{gen}']
out.mkdir(parents=True, exist_ok=True)

def build(name):
    target = out / f'{name}.o'
    if target.exists():
        return name, True
    r = subprocess.run([gcc, *flags, '-c', str(gen / name), '-o', str(target)],
                       capture_output=True, text=True)
    return name, r.returncode == 0

names = listing.read_text().split()
failed = []
with concurrent.futures.ThreadPoolExecutor(jobs) as pool:
    for i, (name, ok) in enumerate(pool.map(build, names), 1):
        if not ok:
            failed.append(name)
        if i % 20 == 0:
            print(f'{i}/{len(names)}', flush=True)
print('fallos:', failed)
