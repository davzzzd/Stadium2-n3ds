"""Empareja funciones y datos de los ELF USA y JP de pokestadiumgs.

Para el port japonés: traduce direcciones de la versión USA (las que usa el
port) a la japonesa. Las dos compilaciones casi solo difieren en direcciones,
así que se comparan las funciones con los inmediatos de direcciones tapados.

Uso: python port/tools/map_us_jp.py us.elf jp.elf salida.tsv
Escribe una línea por función USA: dirección USA, dirección JP (o -), sección,
cómo se emparejó, y si el código es idéntico salvo direcciones.
Además: salida.datos.tsv con las direcciones de datos deducidas de los pares
lui/addiu, lw, sw... de las funciones idénticas.
"""
import collections
import struct
import sys


def elf(path):
    d = open(path, "rb").read()
    shoff, = struct.unpack(">I", d[0x20:0x24])
    shentsize, shnum, shstrndx = struct.unpack(">3H", d[0x2E:0x34])
    secs = []
    for i in range(shnum):
        name, typ, flags, addr, off, size, link, info, align, entsize = struct.unpack(
            ">10I", d[shoff + i * shentsize:shoff + i * shentsize + 40])
        secs.append(dict(name=name, type=typ, flags=flags, addr=addr, off=off, size=size, link=link))
    strtab = secs[shstrndx]
    for s in secs:
        a = strtab["off"] + s["name"]
        s["name"] = d[a:d.index(b"\0", a)].decode()
    syms = []
    for s in secs:
        if s["type"] != 2:
            continue
        st = secs[s["link"]]
        for k in range(s["size"] // 16):
            nm, val, size, info, other, shndx = struct.unpack(">3IBBH", d[s["off"] + 16 * k:s["off"] + 16 * k + 16])
            a = st["off"] + nm
            name = d[a:d.index(b"\0", a)].decode(errors="replace")
            syms.append(dict(name=name, value=val, size=size, type=info & 15, shndx=shndx))
    return d, secs, syms


def functions(path):
    d, secs, syms = elf(path)
    funcs = collections.defaultdict(dict)   # sección -> {addr: (name, bytes)}
    # Los fragmentos en ensamblador (splat) no llevan tamaño: hasta el siguiente
    # símbolo de la sección (función, datos o fin del código).
    marks = collections.defaultdict(set)
    for s in syms:
        if 0 < s["shndx"] < len(secs) and s["name"]:
            marks[s["shndx"]].add(s["value"])
    for k, sec in enumerate(secs):
        if sec["type"] == 1:
            marks[k].add(sec["addr"] + sec["size"])
    for s in syms:
        if s["type"] != 2 or s["shndx"] >= len(secs) or s["shndx"] == 0:
            continue
        sec = secs[s["shndx"]]
        if sec["type"] != 1:   # PROGBITS
            continue
        size = s["size"] or min(m for m in marks[s["shndx"]] if m > s["value"]) - s["value"]
        o = sec["off"] + s["value"] - sec["addr"]
        funcs[sec["name"]][s["value"]] = (s["name"], d[o:o + size])
    names = {}
    for s in syms:
        if s["type"] in (1, 0) and s["shndx"] and s["shndx"] < len(secs):
            names.setdefault(s["name"], s["value"])
    return funcs, secs, names


ITYPE_ADDR = {0x09, 0x08, 0x0D, 0x20, 0x21, 0x23, 0x24, 0x25, 0x27, 0x28, 0x29, 0x2B, 0x31, 0x35, 0x39, 0x3D,
              0x22, 0x26, 0x2A, 0x2E, 0x37, 0x3F, 0x0A, 0x0B, 0x0C, 0x0E}


def mask(code):
    out = []
    for (w,) in struct.iter_unpack(">I", code[:len(code) & ~3]):
        op = w >> 26
        if op in (2, 3):
            w &= 0xFC000000
        elif op == 0x0F:
            w &= 0xFFFF0000
        elif op in ITYPE_ADDR:
            w &= 0xFFFF0000
        out.append(w)
    return tuple(out)


def section_key(name):
    # .text de main y fragmentos: el nombre de sección ya identifica el fragmento.
    return name


def main():
    usf, ussecs, usnames = functions(sys.argv[1])
    jpf, jpsecs, jpnames = functions(sys.argv[2])
    jpdata = open(sys.argv[2], "rb").read()
    jpsecs_by_name = {s["name"]: s for s in jpsecs if s["type"] == 1}
    out = open(sys.argv[3], "w", encoding="utf-8")
    pairs = {}
    how = {}
    stats = collections.Counter()
    for sec in sorted(usf):
        U = usf[sec]
        J = jpf.setdefault(sec, {})
        jp_by_name = {n: a for a, (n, _) in J.items()}
        jsig = collections.defaultdict(list)
        for a, (n, c) in J.items():
            jsig[mask(c)].append(a)
        usig = collections.Counter(mask(c) for _, c in U.values())
        used = set()
        for a, (n, c) in U.items():
            if not n.startswith(("func_", "D_")) and n in jp_by_name:
                pairs[a] = (sec, jp_by_name[n]); how[a] = "nombre"; used.add(jp_by_name[n])
        for a, (n, c) in U.items():
            if a in pairs:
                continue
            m = mask(c)
            cand = [x for x in jsig.get(m, []) if x not in used]
            if len(cand) == 1 and usig[m] == 1:
                pairs[a] = (sec, cand[0]); how[a] = "firma"; used.add(cand[0])
        # Fragmentos JP que la decompilación aún tiene como binario (sin símbolos):
        # se busca cada función USA (enmascarada) en los bytes de la sección JP.
        if not J and sec in jpsecs_by_name:
            s = jpsecs_by_name[sec]
            raw = jpdata[s["off"]:s["off"] + s["size"]]
            words = mask(raw)
            index = collections.defaultdict(list)
            for k in range(len(words) - 3):
                index[words[k:k + 4]].append(k)
            for a, (n, c) in U.items():
                m = mask(c)
                if len(m) < 4:
                    continue
                hits = [k for k in index.get(m[:4], []) if words[k:k + len(m)] == m]
                if len(hits) == 1:
                    b = s["addr"] + 4 * hits[0]
                    J[b] = (f"bin_{b:08X}", raw[4 * hits[0]:4 * hits[0] + len(c)])
                    pairs[a] = (sec, b); how[a] = "bytes"; used.add(b)
        # Entre parejas ya fijadas, en orden: si el hueco tiene el mismo número de
        # funciones en las dos, se emparejan por posición.
        ua = sorted(U); ja = sorted(J)
        anchors = sorted((a, pairs[a][1]) for a in ua if a in pairs and pairs[a][0] == sec)
        bounds = [(None, None)] + anchors + [(None, None)]
        for (u0, j0), (u1, j1) in zip(bounds, bounds[1:]):
            us_gap = [a for a in ua if (u0 is None or a > u0) and (u1 is None or a < u1) and a not in pairs]
            jp_gap = [a for a in ja if (j0 is None or a > j0) and (j1 is None or a < j1) and a not in used]
            if us_gap and len(us_gap) == len(jp_gap):
                for a, b in zip(us_gap, jp_gap):
                    pairs[a] = (sec, b); how[a] = "orden"; used.add(b)
        for a in ua:
            if a in pairs:
                b = pairs[a][1]
                same = mask(U[a][1]) == mask(J[b][1])
                out.write(f"{a:08X}\t{b:08X}\t{sec}\t{how[a]}\t{'igual' if same else 'distinta'}\t{U[a][0]}\n")
                stats[(how[a], same)] += 1
            else:
                out.write(f"{a:08X}\t-\t{sec}\t-\t-\t{U[a][0]}\n")
                stats[("sin pareja", False)] += 1
    total = sum(stats.values())
    print(f"funciones USA: {total}")
    for k, v in sorted(stats.items(), key=lambda kv: -kv[1]):
        print(f"  {k[0]:10} {'igual' if k[1] else 'distinta/-':10} {v:6} ({100 * v / total:.1f} %)")

    # Datos: pares de inmediatos en funciones iguales salvo direcciones.
    votes = collections.defaultdict(collections.Counter)
    for a, (sec, b) in pairs.items():
        uc, jc = usf[sec][a][1], jpf[sec][b][1]
        if mask(uc) != mask(jc):
            continue
        uw = struct.unpack(f">{len(uc) // 4}I", uc); jw = struct.unpack(f">{len(jc) // 4}I", jc)
        hi_u, hi_j = {}, {}
        for x, y in zip(uw, jw):
            op = x >> 26
            if op in (2, 3):
                tu = (a & 0xF0000000) | ((x & 0x3FFFFFF) << 2)
                tj = (b & 0xF0000000) | ((y & 0x3FFFFFF) << 2)
                votes[tu][tj] += 1
            elif op == 0x0F:
                r = (x >> 16) & 31
                hi_u[r] = (x & 0xFFFF) << 16; hi_j[r] = (y & 0xFFFF) << 16
            elif op in ITYPE_ADDR:
                rs = (x >> 21) & 31
                if rs in hi_u:
                    lu = (hi_u[rs] + ((x & 0xFFFF) ^ 0x8000) - 0x8000) & 0xFFFFFFFF
                    lj = (hi_j[rs] + ((y & 0xFFFF) ^ 0x8000) - 0x8000) & 0xFFFFFFFF
                    if 0x80000000 <= lu < 0x84000000:
                        votes[lu][lj] += 1
    with open(sys.argv[3].rsplit(".", 1)[0] + ".datos.tsv", "w") as f:
        for u in sorted(votes):
            j, n = votes[u].most_common(1)[0]
            f.write(f"{u:08X}\t{j:08X}\t{n}\t{sum(votes[u].values())}\n")
    print(f"direcciones (datos y destinos de jal) deducidas: {len(votes)}")


if __name__ == "__main__":
    main()
