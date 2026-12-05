#!/usr/bin/env python3
"""Icono (SMDH), banner (CBMD) y CIA del port de 3DS.

    python port/tools/make_cia.py [ELF]

Entradas en port/assets/3ds: icon.png (48x48), banner_logo.png (320x256) y
banner_back.png (192x256), las dos capas del banner, banner.wav (PCM de
16 bits, 3 s como máximo) y app.rsf. El arte se regenera con
port/tools/make_banner_art.ps1.

Herramientas que no trae devkitPro, en .tools/3ds:
    makerom/makerom.exe                      github.com/3DSGuy/Project_CTR
    bannertool/windows-x86_64/bannertool.exe github.com/Epicpkmn11/bannertool
"""
import pathlib
import struct
import subprocess
import sys
import wave
import zlib

TITLE = 'ポケモンスタジアム金銀'   # versión japonesa
DESCRIPTION = 'Pocket Monsters Stadium: Kin Gin'   # versión japonesa (el título en kanji se queda)
AUTHOR = 'dave_schobert'

root = pathlib.Path(__file__).resolve().parents[2]
assets = root / 'port' / 'assets' / '3ds'
build = root / 'port' / 'build' / 'full'
SMDHTOOL = pathlib.Path('C:/devkitPro/tools/bin/smdhtool.exe')
MAKEROM = root / '.tools' / '3ds' / 'makerom' / 'makerom.exe'
BANNERTOOL = root / '.tools' / '3ds' / 'bannertool' / 'windows-x86_64' / 'bannertool.exe'


def win(p):
    """Ruta que entienden los .exe nativos (el Python de msys da /d/...)."""
    p = str(p)
    if len(p) > 3 and p[0] == '/' and p[2] == '/':
        return p[1].upper() + ':' + p[2:]
    return p


def run(*cmd):
    subprocess.run([win(c) for c in cmd], check=True)


def make_smdh():
    """icon.png -> icon.smdh. smdhtool recibe ASCII y los textos reales se
    escriben después en UTF-16: así la É no depende de la página de códigos."""
    out = build / 'icon.smdh'
    run(SMDHTOOL, '--create', 'title', 'description', 'author', assets / 'icon.png', out)
    data = bytearray(out.read_bytes())
    if data[:4] != b'SMDH':
        sys.exit('icon.smdh: cabecera inesperada')

    def field(text, size):
        raw = text.encode('utf-16-le')
        if len(raw) > size - 2:
            sys.exit(f'Texto demasiado largo para el SMDH: {text!r}')
        return raw.ljust(size, b'\0')

    entry = field(TITLE, 0x80) + field(DESCRIPTION, 0x100) + field(AUTHOR, 0x80)
    for lang in range(16):
        data[8 + lang * 0x200:8 + (lang + 1) * 0x200] = entry
    out.write_bytes(data)
    return out


def read_png(path):
    """PNG RGBA de 8 bits sin entrelazar -> (ancho, alto, bytes RGBA)."""
    d = path.read_bytes()
    pos, idat = 8, b''
    while pos < len(d):
        n, kind = struct.unpack_from('>I4s', d, pos)
        body = d[pos + 8:pos + 8 + n]
        pos += 12 + n
        if kind == b'IHDR':
            w, h, depth, ctype, _, _, interlace = struct.unpack('>IIBBBBB', body)
            if (depth, ctype, interlace) != (8, 6, 0):
                sys.exit(f'{path.name}: se espera PNG RGBA de 8 bits sin entrelazar')
        elif kind == b'IDAT':
            idat += body
    raw, stride = zlib.decompress(idat), w * 4
    out, prev = bytearray(), bytearray(stride)
    for y in range(h):
        f = raw[y * (stride + 1)]
        line = bytearray(raw[y * (stride + 1) + 1:(y + 1) * (stride + 1)])
        for i in range(stride):
            a = line[i - 4] if i >= 4 else 0
            b = prev[i]
            c = prev[i - 4] if i >= 4 else 0
            if f == 1: p = a
            elif f == 2: p = b
            elif f == 3: p = (a + b) >> 1
            elif f == 4:
                pa, pb, pc = abs(b - c), abs(a - c), abs(a + b - 2 * c)
                p = a if pa <= pb and pa <= pc else b if pb <= pc else c
            else: p = 0
            line[i] = (line[i] + p) & 255
        out += line
        prev = line
    return w, h, bytes(out)


BAYER = (0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5)


def rgba4444(w, h, rgba):
    """Textura PICA RGBA4444: teselas de 8x8 en orden Morton, fila superior
    primero. El tramado ordenado evita las bandas en el degradado."""
    out = bytearray(w * h * 2)
    for y in range(h):
        for x in range(w):
            t = (BAYER[(y & 3) * 4 + (x & 3)] + 0.5) / 16
            r, g, b, a = (min(15, int(v / 17 + t)) for v in rgba[(y * w + x) * 4:(y * w + x) * 4 + 4])
            m = 0
            for bit in range(3):
                m |= ((x >> bit) & 1) << (2 * bit) | ((y >> bit) & 1) << (2 * bit + 1)
            struct.pack_into('<H', out, (((y >> 3) * (w >> 3) + (x >> 3)) * 64 + m) * 2, r << 12 | g << 8 | b << 4 | a)
    return bytes(out)


def lz11(src):
    size = src[1] | src[2] << 8 | src[3] << 16
    out, i = bytearray(), 4
    while len(out) < size:
        flags = src[i]; i += 1
        for bit in range(8):
            if len(out) >= size:
                break
            if not flags & (0x80 >> bit):
                out.append(src[i]); i += 1
                continue
            a, kind = src[i], src[i] >> 4
            if kind == 0:
                n, disp, i = ((a & 15) << 4 | src[i + 1] >> 4) + 0x11, (src[i + 1] & 15) << 8 | src[i + 2], i + 3
            elif kind == 1:
                n, disp, i = ((a & 15) << 12 | src[i + 1] << 4 | src[i + 2] >> 4) + 0x111, (src[i + 2] & 15) << 8 | src[i + 3], i + 4
            else:
                n, disp, i = kind + 1, (a & 15) << 8 | src[i + 1], i + 2
            for _ in range(n):
                out.append(out[-disp - 1])
    return bytes(out)


# Planos del banner, de atrás adelante:
#   (capa, x en el atlas, ancho en el atlas, x0, x1, y0, y1, z)
# La textura es un atlas de 512x256: el logo a la izquierda (320 de ancho) y
# el óvalo a la derecha (192). En la pantalla superior, a z = 0, una unidad
# son unos 9,2 píxeles (medido en capturas de consola). El cuerpo del óvalo
# ocupa el 83 % de su plano (el resto es el resplandor) y el logo casi todo
# el ancho del suyo.
ATLAS_W, ATLAS_H = 512, 256
# z: positivo sale hacia el espectador y negativo se hunde en la pantalla; la
# separación entre los dos planos es lo que da el relieve con el 3D activado.
# La cámara del menú HOME está a unas 57 unidades (medido: a z = +6 todo se ve
# un 12 % más grande), así que la escala en pantalla es 9,2 * 57 / (57 - z)
# píxeles por unidad: 10,3 para el logo y 7,8 para el óvalo. Con estas medidas
# el logo ocupa unos 230 píxeles de ancho y el cuerpo del óvalo unos 225x128.
# El centro vertical baja alrededor de una unidad para quedar entre las barras.
LAYERS = (('banner_back.png', 320, 192, -17.35, 17.35, -11.17, 8.57, -10.0),
          ('banner_logo.png', 0, 320, -11.33, 11.33, -10.06, 8.06, 6.0))


def make_cgfx(template):
    """El CGFX de plantilla de bannertool es un plano con una textura de
    256x128. Se sustituyen su geometría por los dos planos de LAYERS y su
    textura por el atlas; los desplazamientos son los de esa plantilla."""
    cg = bytearray(template)
    u32 = lambda o: struct.unpack_from('<I', cg, o)[0]
    expected = {0xE08: 0x1401, 0xE10: 6, 0xE14: 0x6EC, 0xE48: 0x50, 0xE4C: 0x6BC, 0xE58: 0x14,
                0x1024: 0x80, 0x1028: 0x100, 0x1048: 0x80, 0x104C: 0x100, 0x1050: 0x10000, 0x1054: 0x52C,
                0x14FC: 0x10088}
    if len(cg) != 0x11580 or cg[0x14F8:0x14FC] != b'IMAG' or any(u32(o) != v for o, v in expected.items()):
        sys.exit('La plantilla CGFX de bannertool no es la esperada (¿otra versión?)')

    atlas = bytearray(ATLAS_W * ATLAS_H * 4)
    verts, indices = b'', b''
    for n, (name, ax, aw, x0, x1, y0, y1, z) in enumerate(LAYERS):
        w, h, px = read_png(assets / name)
        if (w, h) != (aw, ATLAS_H):
            sys.exit(f'{name}: debe medir {aw}x{ATLAS_H}')
        for y in range(h):
            o = (y * ATLAS_W + ax) * 4
            atlas[o:o + w * 4] = px[y * w * 4:(y + 1) * w * 4]
        u0, u1 = ax / ATLAS_W, (ax + aw) / ATLAS_W
        for x, y, u, v in ((x0, y0, u0, 0), (x1, y0, u1, 0), (x0, y1, u0, 1), (x1, y1, u1, 1)):
            verts += struct.pack('<5f', x, y, z, u, v)
        indices += bytes(n * 4 + k for k in (0, 1, 2, 1, 3, 2))
    texture = rgba4444(ATLAS_W, ATLAS_H, atlas)

    IDX, VTX, TEX = 0x1500, 0x1510, 0x1600
    out = bytearray(cg[:IDX]).ljust(TEX, b'\0') + texture
    out[IDX:IDX + len(indices)] = indices
    out[VTX:VTX + len(verts)] = verts
    put = lambda o, v: struct.pack_into('<I', out, o, v)
    put(0xE10, len(indices)); put(0xE14, IDX - 0xE14)
    put(0xE48, len(verts)); put(0xE4C, VTX - 0xE4C)
    for o in (0x1024, 0x1048):
        put(o, ATLAS_H); put(o + 4, ATLAS_W)
    put(0x1050, len(texture)); put(0x1054, TEX - 0x1054)
    put(0x14FC, len(out) - 0x14F8)
    put(0xC, len(out))
    # Caja envolvente: centro (0xD98) y tamaño (0xDC8).
    xs = [l[3] for l in LAYERS] + [l[4] for l in LAYERS]
    ys = [l[5] for l in LAYERS] + [l[6] for l in LAYERS]
    zs = [l[7] for l in LAYERS]
    struct.pack_into('<3f', out, 0xD98, *((min(a) + max(a)) / 2 for a in (xs, ys, zs)))
    struct.pack_into('<3f', out, 0xDC8, *(max(a) - min(a) for a in (xs, ys, zs)))
    return bytes(out)


def stereo_wav():
    """El menú HOME solo reproduce el BCWAV del banner si tiene dos canales."""
    out = build / 'banner_stereo.wav'
    with wave.open(win(assets / 'banner.wav'), 'rb') as src:
        ch, width, rate, frames = src.getnchannels(), src.getsampwidth(), src.getframerate(), src.getnframes()
        data = src.readframes(frames)
    if width != 2 or ch not in (1, 2):
        sys.exit('banner.wav: se espera PCM de 16 bits, mono o estéreo')
    if frames > 3 * rate:
        sys.exit('banner.wav: el menú HOME admite 3 segundos como máximo')
    if ch == 1:
        data = b''.join(data[i:i + 2] * 2 for i in range(0, len(data), 2))
    with wave.open(win(out), 'wb') as dst:
        dst.setnchannels(2); dst.setsampwidth(2); dst.setframerate(rate)
        dst.writeframes(data)
    return out


def make_banner():
    out, tmp, cgfx = build / 'banner.bnr', build / 'banner_template.bnr', build / 'banner.cgfx'
    audio = stereo_wav()
    # Primera pasada solo para obtener la plantilla CGFX que lleva bannertool.
    blank = build / 'banner_blank.png'
    chunk = lambda kind, body: struct.pack('>I', len(body)) + kind + body + struct.pack('>I', zlib.crc32(kind + body))
    blank.write_bytes(b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', 256, 128, 8, 6, 0, 0, 0))
                      + chunk(b'IDAT', zlib.compress(bytes((256 * 4 + 1) * 128))) + chunk(b'IEND', b''))
    run(BANNERTOOL, 'makebanner', '-i', blank, '-a', audio, '-o', tmp)
    bnr = tmp.read_bytes()
    cgfx.write_bytes(make_cgfx(lz11(bnr[struct.unpack_from('<I', bnr, 8)[0]:])))
    tmp.unlink(); blank.unlink()
    run(BANNERTOOL, 'makebanner', '-ci', cgfx, '-a', audio, '-o', out)
    return out


def make_cia(elf, smdh=None):
    missing = [str(t) for t in (MAKEROM, BANNERTOOL) if not t.exists()]
    if missing:
        print('CIA omitido, faltan:', ', '.join(missing))
        return None
    elf = pathlib.Path(win(elf))
    cia = elf.with_suffix('.cia')
    run(MAKEROM, '-f', 'cia', '-o', cia, '-elf', elf, '-rsf', assets / 'app.rsf',
        '-icon', smdh or make_smdh(), '-banner', make_banner(), '-exefslogo', '-target', 't')
    return cia


if __name__ == '__main__':
    build.mkdir(parents=True, exist_ok=True)
    elf = sys.argv[1] if len(sys.argv) > 1 else build / 'stadium2-native-battle-gpr32.elf'
    print('CIA', make_cia(elf))
