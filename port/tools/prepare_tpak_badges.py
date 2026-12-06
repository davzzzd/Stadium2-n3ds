"""Insignias «P1» y «P2» del carrusel del menú del Transfer Pak: el cartucho
lleva encima la del Pak al que está conectado (o las dos).

    python port/tools/prepare_tpak_badges.py [--from referencia.png]

Con --from, la imagen de referencia (los dos círculos gris oscuro con el texto
blanco, sobre fondo claro) pasa a port/assets/tpak-menu/badges/p1.png y
p2.png con transparencia: cada círculo se mide (centro y radio de sus píxeles
oscuros), el interior conserva sus píxeles (el texto blanco no se vuelve
transparente) y el borde se recalcula con su cobertura, sin halo del fondo.

Sin --from, solo convierte esos PNG a port/full/menu/ps2_tpak_badges.h, RGBA
de SIZE píxeles de lado (media por área con el alfa premultiplicado).
"""
import math
import pathlib
import struct
import sys
import zlib

from prepare_tpak_trainers import read_png, resize

ROOT = pathlib.Path(__file__).resolve().parents[1]
DIR = ROOT / "assets" / "tpak-menu" / "badges"
OUT = ROOT / "full" / "menu" / "ps2_tpak_badges.h"
NAMES = ["p1", "p2"]
SIZE = 48


def write_png(path, w, h, px):
    raw = b"".join(b"\0" + bytes(c for p in row for c in p) for row in px)
    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data) & 0xffffffff)
    path.write_bytes(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0)) +
                     chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b""))


def extract(src):
    w, h, px = read_png(src)
    dark = [[sum(px[y][x][:3]) < 3 * 128 for x in range(w)] for y in range(h)]
    cols = [any(dark[y][x] for y in range(h)) for x in range(w)]
    # Los círculos: tramos de columnas con píxeles oscuros, de izquierda a derecha.
    runs, x = [], 0
    while x < w:
        if cols[x]:
            x0 = x
            while x < w and cols[x]: x += 1
            runs.append((x0, x))
        else: x += 1
    runs = [r for r in runs if r[1] - r[0] > w // 8]
    if len(runs) != 2: raise SystemExit(f"{src}: se esperaban dos círculos, hay {len(runs)}")
    for name, (x0, x1) in zip(NAMES, runs):
        ys = [y for y in range(h) if any(dark[y][x] for x in range(x0, x1))]
        y0, y1 = min(ys), max(ys) + 1
        # Los píxeles oscuros sumados dan el color del círculo (los del todo
        # oscuros, sin los del borde ni los del texto).
        acc, n = [0, 0, 0], 0
        for y in range(y0, y1):
            for x in range(x0, x1):
                if sum(px[y][x][:3]) < 3 * 90:
                    for k in range(3): acc[k] += px[y][x][k]
                    n += 1
        ink = tuple(round(a / n) for a in acc)
        cx, cy = (x0 + x1) / 2, (y0 + y1) / 2
        r = ((x1 - x0) + (y1 - y0)) / 4
        side = int(math.ceil(2 * r)) + 2
        ox, oy = cx - side / 2, cy - side / 2
        out = []
        for j in range(side):
            row = []
            for i in range(side):
                fx, fy = ox + i + 0.5, oy + j + 0.5
                d = math.hypot(fx - cx, fy - cy)
                cover = max(0.0, min(1.0, r - d + 0.5))
                sx, sy = int(math.floor(fx)), int(math.floor(fy))
                inside = d < r - 1.5 and 0 <= sx < w and 0 <= sy < h
                rgb = px[sy][sx][:3] if inside else ink
                row.append(tuple(rgb) + (round(cover * 255),))
            out.append(row)
        DIR.mkdir(parents=True, exist_ok=True)
        write_png(DIR / f"{name}.png", side, side, out)
        print(f"{name}: centro ({cx:.1f}, {cy:.1f}), radio {r:.1f}, color {ink} -> {DIR / (name + '.png')}")


def main():
    if "--from" in sys.argv:
        extract(pathlib.Path(sys.argv[sys.argv.index("--from") + 1]))
    out = ["/* Generado por port/tools/prepare_tpak_badges.py desde",
           " * port/assets/tpak-menu/badges: las insignias P1 y P2 del carrusel, RGBA de %d px de lado. */" % SIZE,
           "#ifndef PS2_TPAK_BADGES_H", "#define PS2_TPAK_BADGES_H",
           f"enum {{ TPAK_BADGE={SIZE} }};",
           f"static const unsigned char tpak_badge_rgba[2][{SIZE}*{SIZE}*4]={{"]
    for name in NAMES:
        w, h, px = read_png(DIR / f"{name}.png")
        w, h, px = resize(w, h, px, SIZE)
        assert (w, h) == (SIZE, SIZE), (name, w, h)
        out.append("{")
        flat = [c for row in px for p in row for c in p]
        for i in range(0, len(flat), 32):
            out.append("    " + ",".join(map(str, flat[i:i + 32])) + ",")
        out.append("},")
    out.append("};")
    out.append("#endif")
    OUT.write_text("\n".join(out) + "\n", encoding="utf-8")
    print(f"{OUT}: {SIZE}x{SIZE}")


if __name__ == "__main__":
    main()
