"""Reescribe en el sitio las direcciones USA del port por las de la versión JP.

Usa la clasificación de translate_us_jp.py (port-dirs.tsv): solo cambia las
direcciones con traducción (funcion, dentro, dato, vecino, gbtower). Formatos:
0x8XXXXXXX (cualquier caja, con o sin sufijo u), func_8XXXXXXX, L_8XXXXXXX,
D_8XXXXXXX y gap_8XXXXXXX. Las que quedan sin traducir se listan al final.

Uso: python port/tools/apply_jp_addresses.py port-dirs.tsv archivo...
"""
import os
import re
import sys

LOW = int(os.environ.get('JP_MIN', '0x80000000'), 16)   # segunda pasada: JP_MIN=0x84000000

table = {}
pending = {}
for line in open(sys.argv[1], encoding="utf-8"):
    us, jp, kind, n, where = line.rstrip("\n").split("\t")
    if jp != "-":
        table[int(us, 16)] = int(jp, 16)
    elif kind in ("revisar", "?"):
        pending[int(us, 16)] = (kind, where)
pat = re.compile(r"(0[xX]|func_|L_|D_|gap_)(8[0-9A-Fa-f][0-9A-Fa-f]{6})(?![0-9A-Fa-f])")
changed = 0
for path in sys.argv[2:]:
    text = open(path, encoding="utf-8", errors="surrogateescape", newline="").read()

    def sub(m):
        global changed
        a = int(m.group(2), 16)
        if a not in table or a < LOW:
            return m.group(0)
        changed += 1
        digits = f"{table[a]:08X}"
        if m.group(2).islower() or (m.group(2).upper() != m.group(2) and m.group(2).lower() == m.group(2)):
            digits = digits.lower()
        return m.group(1) + digits
    new = pat.sub(sub, text)
    if new != text:
        open(path, "w", encoding="utf-8", errors="surrogateescape", newline="").write(new)
print(f"{changed} direcciones cambiadas; sin traducir: {len(pending)}")
for a, (kind, where) in sorted(pending.items()):
    print(f"  {a:08X} {kind} {where}")
