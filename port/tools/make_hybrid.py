"""ROM híbrida: código de la ROM USA con los archivos de recursos de otro idioma.

El código recompilado del port es el de la ROM USA (NP3E). La española (NP3S),
la francesa (NP3F), la alemana (NP3D) y la italiana (NP3I) son otras compilaciones, pero guardan sus 19 archivos de
recursos (textos, texturas, voces...) en la misma zona [0x1638000, 0x267D000)
y los localizan con la misma tabla de direcciones. El código USA solo conoce
esas direcciones por la tabla, así que basta copiar la zona y la tabla.

Uso: python port/tools/make_hybrid.py USA.z64 Spain|France|Germany|Italy.z64|.n64 salida.z64
El idioma se reconoce por el MD5 de la segunda ROM.
"""
import array
import hashlib
import struct
import sys
import unicodedata

US_MD5 = "1561c75d11cedf356a8ddb1a4a5f9d5d"
ENTRIES = 19
ZONE = (0x1638000, 0x267D000)

# Posiciones en cada ROM:
#   table: tabla de los 19 archivos de recursos.
#   sound: tabla de los archivos de sonido (14 entradas de 16 bytes:
#          desplazamiento desde la base, tamaño, banderas, 0) y su base.
#   banks: descripción de los bancos de sonido (posición de cada clip dentro de
#          su archivo). Mismo tamaño en todas; cambian las posiciones de voces.
#   gb_table: tabla inglesa del juego de caracteres de Game Boy (solo la USA).
ROMS = {
    "USA": dict(md5=US_MD5, table=0x437620, sound=(0x86F40, 0x50F7E0),
                banks=0x4AD450, gb_table=0x97F80),
    "española": dict(md5="b26aafd452c9816e1b7aa0954e75825f", table=0x4385A0,
                     sound=(0x87260, 0x510760), banks=0x4AE3D0),
    "francesa": dict(md5="4748d96916ae2bcc5fc1630515ee2561", table=0x438290,
                     sound=(0x87060, 0x510450), banks=0x4AE0C0),
    "alemana": dict(md5="484f3e696c94980acf3d7068f9acc98f", table=0x438440,
                    sound=(0x871A0, 0x510600), banks=0x4AE270),
    "italiana": dict(md5="5a04d7f1ab9c6b080176567aa7168d3a", table=0x4385C0,
                     sound=(0x87280, 0x510780), banks=0x4AE3F0),
}
BANKS_SIZE = 0x62390
# Las voces del comentarista (clips MORT) son los archivos de sonido 5, 6 y 8.
# Las españolas, francesas e italianas son más pequeñas y caben en el hueco USA. En la
# alemana el 6 y el 8 son más grandes, pero el bloque 5-8 entero (el 7 es
# igual en todas) es más pequeño que el USA: se copia el bloque con las
# posiciones alemanas, que caben antes del archivo 9 USA.
VOICE_FILES = (5, 6, 8)
VOICE_BLOCK = (5, 8)
# Nombres de entrenador (archivo 2, entrada 42). El código USA fija el idioma
# inglés y los pasa al juego de caracteres de Game Boy con la tabla inglesa,
# que no tiene letras acentuadas: con ROLÁN de rival el combate se cuelga.
# Esas letras se cambian por la misma sin acento.
TEXTS, TRAINER_NAMES = 2, 42
# Archivos con módulos de código (PERS-SZP) que el port tiene recompilados y
# reconoce por su contenido (tools/gen_fragment_hashes.py). En el 12, la
# española y la francesa cambian módulos (MI CUARTO, entrada 11, sección 321;
# la francesa también la 19 y la 20): el port no los conoce y el juego se para
# al entrar. Se deja entero el archivo USA.
US_CODE_ARCHIVES = (12,)


def load(path):
    data = open(path, "rb").read()
    magic = data[:4]
    if magic == b"\x37\x80\x40\x12":      # .n64/.v64 con bytes intercambiados
        a = array.array("H", data); a.byteswap(); data = a.tobytes()
    elif magic == b"\x40\x12\x37\x80":    # little-endian
        a = array.array("I", data); a.byteswap(); data = a.tobytes()
    return data


def strip_trainer_accents(rom, archive, gb_table):
    offset, size = struct.unpack(">2I", rom[archive + 16 + 16 * TRAINER_NAMES:archive + 24 + 16 * TRAINER_NAMES])
    bank = archive + offset
    count = struct.unpack(">I", rom[bank:bank + 4])[0]
    known = set(gb_table) - {0}
    for (start,) in struct.iter_unpack(">I", rom[bank + 4:bank + 4 + 4 * count]):
        a = bank + start
        while rom[a]:
            if rom[a] not in known:
                plain = unicodedata.normalize("NFKD", chr(rom[a]))[0].encode("latin-1")[0]
                rom[a] = plain if plain in known else ord("?")
            a += 1


def main():
    if len(sys.argv) != 4:
        sys.exit(__doc__)
    us, xx = load(sys.argv[1]), load(sys.argv[2])
    if hashlib.md5(us).hexdigest() != US_MD5:
        sys.exit(f"La ROM USA no es la esperada (MD5 {US_MD5})")
    md5 = hashlib.md5(xx).hexdigest()
    name = next((n for n, r in ROMS.items() if n != "USA" and r["md5"] == md5), None)
    if not name:
        sys.exit("La segunda ROM no es la española, la francesa, la alemana ni la italiana: "
                 + ", ".join(f"{n} {r['md5']}" for n, r in ROMS.items() if n != "USA"))
    U, X = ROMS["USA"], ROMS[name]
    table = struct.unpack(f">{ENTRIES}I", xx[X["table"]:X["table"] + 4 * ENTRIES])
    lo, hi = ZONE
    outside = [a for a in table if not lo <= a < hi and xx[a:a + 0x1000] != us[a:a + 0x1000]]
    if outside:
        sys.exit(f"Archivos de la {name} fuera de la zona copiada: " + ", ".join(hex(a) for a in outside))
    out = bytearray(us)
    out[lo:hi] = xx[lo:hi]
    out[U["table"]:U["table"] + 4 * ENTRIES] = xx[X["table"]:X["table"] + 4 * ENTRIES]
    us_table = struct.unpack(f">{ENTRIES}I", us[U["table"]:U["table"] + 4 * ENTRIES])
    for i in US_CODE_ARCHIVES:
        start = table[i]
        room = min([a for a in table if a > start] + [hi]) - start
        size = struct.unpack(">I", us[us_table[i] + 8:us_table[i] + 12])[0]
        if size > room:
            sys.exit(f"El archivo {i} USA no cabe en el hueco de la {name}")
        out[start:start + room] = us[us_table[i]:us_table[i] + size] + bytes([0xFF]) * (room - size)
    (ut, ub), (xt, xb) = U["sound"], X["sound"]
    def sound(rom, t, i):
        return struct.unpack(">2I", rom[t + 16 * i:t + 16 * i + 8])
    if all(sound(xx, xt, i)[1] <= sound(us, ut, i)[1] for i in VOICE_FILES):
        for i in VOICE_FILES:
            (uo, usize), (xo, xsize) = sound(us, ut, i), sound(xx, xt, i)
            a = ub + uo
            out[a:a + usize] = xx[xb + xo:xb + xo + xsize] + bytes(usize - xsize)
            out[ut + 16 * i + 4:ut + 16 * i + 8] = struct.pack(">I", xsize)
    else:
        first, last = VOICE_BLOCK
        start = sound(us, ut, first)[0]
        us_end = sound(us, ut, last + 1)[0]
        if sound(xx, xt, first)[0] != start:
            sys.exit(f"Las voces de la {name} no empiezan donde las USA")
        xo, xsize = sound(xx, xt, last)
        end = xo + xsize
        if end > us_end:
            sys.exit(f"Las voces de la {name} no caben en el hueco USA")
        out[ub + start:ub + us_end] = xx[xb + start:xb + end] + bytes(us_end - end)
        for i in range(first, last + 1):
            out[ut + 16 * i:ut + 16 * i + 8] = xx[xt + 16 * i:xt + 16 * i + 8]
    out[U["banks"]:U["banks"] + BANKS_SIZE] = xx[X["banks"]:X["banks"] + BANKS_SIZE]
    strip_trainer_accents(out, table[TEXTS], us[U["gb_table"]:U["gb_table"] + 0x100])
    open(sys.argv[3], "wb").write(out)
    print(f"{sys.argv[3]} ({name}): MD5 {hashlib.md5(out).hexdigest()}")


if __name__ == "__main__":
    main()
