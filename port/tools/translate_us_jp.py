"""Traduce a la versión JP las direcciones USA fijas del port y mide la cobertura.

Uso: python port/tools/translate_us_jp.py map.tsv salida.tsv archivo...
(map.tsv y map.datos.tsv los genera map_us_jp.py.)

Cada dirección 0x80xxxxxx/0x81xxxxxx-0x83xxxxxx encontrada se clasifica:
  funcion   inicio de una función emparejada
  dentro    dentro de una función emparejada con el mismo código (mismo desplazamiento)
  dato      dirección vista en las instrucciones de funciones iguales
  vecino    entre dos datos conocidos con el mismo desplazamiento USA->JP
  revisar   dentro de una función que cambia en la JP, o sin pareja
  ?         no se sabe
"""
import bisect
import collections
import re
import sys

mp, out_path, files = sys.argv[1], sys.argv[2], sys.argv[3:]
funcs = []   # (us, jp or None, same, sec)
for line in open(mp, encoding="utf-8"):
    us, jp, sec, how, same, name = line.rstrip("\n").split("\t")
    funcs.append((int(us, 16), None if jp == "-" else int(jp, 16), same == "igual", sec))
funcs.sort()
starts = [f[0] for f in funcs]
# Tamaños: hasta el siguiente inicio de la misma sección.
data = {}
for line in open(mp.rsplit(".", 1)[0] + ".datos.tsv"):
    u, j, n, tot = line.split()
    data[int(u, 16)] = int(j, 16)
dkeys = sorted(data)


# Módulo del GB Tower (0x815xxxxx, fuera del ELF): alineación palabra a palabra.
gbt = {}
try:
    for line in open(mp.rsplit(".", 1)[0] + ".gbtower.tsv"):
        u, j = line.split()
        gbt[int(u, 16)] = int(j, 16)
except FileNotFoundError:
    pass


def classify(a):
    if 0x81500000 <= a < 0x81500000 + 0x2E950 and gbt:
        return ("gbtower", gbt[a & ~3] + (a & 3)) if (a & ~3) in gbt else ("revisar", None)
    if a in data and not (a in starts):
        return "dato", data[a]
    i = bisect.bisect_right(starts, a) - 1
    if i >= 0:
        us, jp, same, sec = funcs[i]
        nxt = starts[i + 1] if i + 1 < len(starts) else us + 0x10000
        if us == a and jp is not None:
            return "funcion", jp
        if us < a < nxt and a - us < 0x4000 and a < 0x81000000 or (us < a < nxt and a >= 0x81000000 and a - us < 0x4000):
            if jp is not None and same:
                return "dentro", jp + (a - us)
            if a not in data:
                return "revisar", None
    if a in data:
        return "dato", data[a]
    k = bisect.bisect_right(dkeys, a) - 1
    if 0 <= k < len(dkeys) - 1:
        lo, hi = dkeys[k], dkeys[k + 1]
        if data[lo] - lo == data[hi] - hi and hi - lo < 0x2000:
            return "vecino", a + data[lo] - lo
    return "?", None


found = collections.OrderedDict()
for f in files:
    for n, line in enumerate(open(f, encoding="utf-8", errors="replace"), 1):
        for m in re.finditer(r"0[xX](8[0-9A-Fa-f][0-9A-Fa-f]{6})(?![0-9A-Fa-f])|(?:func_|L_|D_|gap_)(8[0-9A-Fa-f][0-9A-Fa-f]{6})(?![0-9A-Fa-f])", line):
            a = int(m.group(1) or m.group(2), 16)
            found.setdefault(a, []).append(f"{f}:{n}")
stats = collections.Counter(); per_file = collections.defaultdict(collections.Counter)
with open(out_path, "w", encoding="utf-8") as out:
    for a, where in found.items():
        kind, j = classify(a)
        stats[kind] += 1
        for w in set(x.rsplit(":", 1)[0] for x in where):
            per_file[w][kind] += 1
        out.write(f"{a:08X}\t{'-' if j is None else f'{j:08X}'}\t{kind}\t{len(where)}\t{where[0]}\n")
total = sum(stats.values())
print(f"direcciones distintas: {total}")
for k, v in stats.most_common():
    print(f"  {k:8} {v:5} ({100 * v / total:.1f} %)")
print("por archivo (revisar+?):")
for f, c in sorted(per_file.items(), key=lambda kv: -(kv[1]["revisar"] + kv[1]["?"]))[:15]:
    print(f"  {f}: {sum(c.values())} direcciones, {c['revisar'] + c['?']} sin traducir")
