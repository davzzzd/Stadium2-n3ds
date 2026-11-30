"""Artworks de los entrenadores para la pantalla superior del menú del Transfer
Pak: los PNG con transparencia de port/assets/tpak-menu/trainers (red, gold,
kris) a port/full/menu/ps2_tpak_trainers.h, recortados a sus píxeles opacos y
reducidos a HEIGHT píxeles de alto (media por área, con el alfa
premultiplicado), en RGBA. Solo se guarda la parte de arriba (KEEP del alto):
la pantalla superior los muestra grandes, de la cabeza a la cintura, cortados
por la franja de abajo.

    python port/tools/prepare_tpak_trainers.py
"""
import pathlib
import struct
import zlib

ROOT = pathlib.Path(__file__).resolve().parents[1]
SRC = ROOT / "assets" / "tpak-menu" / "trainers"
OUT = ROOT / "full" / "menu" / "ps2_tpak_trainers.h"
NAMES = ["red", "gold", "kris"]
HEIGHT = 300
KEEP = 0.52


def read_png(path):
    d = path.read_bytes()
    assert d[:8] == b"\x89PNG\r\n\x1a\n", path
    pos, idat = 8, b""
    while pos < len(d):
        n, = struct.unpack(">I", d[pos:pos + 4])
        kind, chunk = d[pos + 4:pos + 8], d[pos + 8:pos + 8 + n]
        pos += 12 + n
        if kind == b"IHDR":
            w, h, depth, ctype, _, _, interlace = struct.unpack(">IIBBBBB", chunk)
        elif kind == b"IDAT":
            idat += chunk
    if depth != 8 or ctype not in (2, 6) or interlace:
        raise SystemExit(f"{path.name}: hace falta PNG RGB/RGBA de 8 bits sin entrelazar")
    bpp = 4 if ctype == 6 else 3
    raw, stride = zlib.decompress(idat), w * bpp
    rows, prev, i = [], bytearray(stride), 0
    for _ in range(h):
        f = raw[i]; i += 1
        line = bytearray(raw[i:i + stride]); i += stride
        for x in range(stride):
            a = line[x - bpp] if x >= bpp else 0
            b = prev[x]
            c = prev[x - bpp] if x >= bpp else 0
            if f == 1: line[x] = (line[x] + a) & 255
            elif f == 2: line[x] = (line[x] + b) & 255
            elif f == 3: line[x] = (line[x] + (a + b) // 2) & 255
            elif f == 4:
                p = a + b - c
                pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
                line[x] = (line[x] + (a if pa <= pb and pa <= pc else b if pb <= pc else c)) & 255
        rows.append(line); prev = line
    px = [[tuple(r[x * bpp:x * bpp + bpp]) + ((255,) if bpp == 3 else ()) for x in range(w)] for r in rows]
    return w, h, px


def crop(w, h, px):
    ys = [y for y in range(h) if any(px[y][x][3] > 8 for x in range(w))]
    xs = [x for x in range(w) if any(px[y][x][3] > 8 for y in ys)]
    x0, x1, y0, y1 = min(xs), max(xs) + 1, min(ys), max(ys) + 1
    return x1 - x0, y1 - y0, [row[x0:x1] for row in px[y0:y1]]


def resize(w, h, px, nh):
    nw = max(1, round(w * nh / h))
    sx, sy = w / nw, h / nh
    out = []
    for j in range(nh):
        y0, y1 = j * sy, (j + 1) * sy
        row = []
        for i in range(nw):
            x0, x1 = i * sx, (i + 1) * sx
            acc = [0.0, 0.0, 0.0, 0.0]; area = 0.0
            for y in range(int(y0), min(h, int(y1 + 0.999))):
                wy = min(y + 1, y1) - max(y, y0)
                if wy <= 0: continue
                for x in range(int(x0), min(w, int(x1 + 0.999))):
                    wx = min(x + 1, x1) - max(x, x0)
                    if wx <= 0: continue
                    r, g, b, a = px[y][x]
                    k = wx * wy; a *= k
                    acc[0] += r * a; acc[1] += g * a; acc[2] += b * a; acc[3] += a; area += k
            a = acc[3] / area if area else 0
            row.append((0, 0, 0, 0) if acc[3] < 1e-6 else
                       (round(acc[0] / acc[3]), round(acc[1] / acc[3]), round(acc[2] / acc[3]), round(a)))
        out.append(row)
    return nw, nh, out


def main():
    out = ["/* Generado por port/tools/prepare_tpak_trainers.py desde",
           " * port/assets/tpak-menu/trainers: RGBA, recortados, a %d px de alto y solo la parte de arriba (%d %%). */" % (HEIGHT, round(KEEP * 100)),
           "#ifndef PS2_TPAK_TRAINERS_H", "#define PS2_TPAK_TRAINERS_H",
           "enum { TPAK_TRAINER_RED, TPAK_TRAINER_GOLD, TPAK_TRAINER_KRIS, TPAK_TRAINERS };"]
    sizes = []
    for name in NAMES:
        w, h, px = crop(*read_png(SRC / f"{name}.png"))
        w, h, px = resize(w, h, px, HEIGHT)
        h = round(h * KEEP); px = px[:h]
        sizes.append((w, h))
        out.append(f"static const unsigned char tpak_trainer_{name}[{w}*{h}*4]={{")
        flat = [c for row in px for p in row for c in p]
        for i in range(0, len(flat), 32):
            out.append("    " + ",".join(map(str, flat[i:i + 32])) + ",")
        out.append("};")
        print(f"{name}: {w}x{h}")
    out.append("static const struct { int w, h; const unsigned char* rgba; } tpak_trainers[TPAK_TRAINERS]={")
    for name, (w, h) in zip(NAMES, sizes):
        out.append(f"    {{{w},{h},tpak_trainer_{name}}},")
    out.append("};")
    out.append("#endif")
    OUT.write_text("\n".join(out) + "\n", encoding="utf-8")


if __name__ == "__main__":
    main()
