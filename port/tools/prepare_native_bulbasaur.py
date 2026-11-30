"""Bulbasaur de la batalla nativa dentro del ejecutable: los tres archivos de
port/assets/native (bulbasaur.psnm, .psna, .psns) a
port/full/native_bulbasaur_data.h. Antes se leían de la SD
(sdmc:/3ds/PokemonStadium2/native-viewer); si faltaban, la batalla nativa
entera se desactivaba.

    python port/tools/prepare_native_bulbasaur.py
"""
import pathlib

ROOT = pathlib.Path(__file__).resolve().parents[1]
SRC = ROOT / "assets" / "native"
OUT = ROOT / "full" / "native_bulbasaur_data.h"
FILES = [("mesh", "bulbasaur.psnm"), ("animation", "bulbasaur.psna"), ("surface", "bulbasaur.psns")]


def main():
    out = ["/* Generado por port/tools/prepare_native_bulbasaur.py desde port/assets/native. */",
           "#ifndef NATIVE_BULBASAUR_DATA_H", "#define NATIVE_BULBASAUR_DATA_H", "#include <stdint.h>"]
    for name, file in FILES:
        data = (SRC / file).read_bytes()
        # Sin const: las vistas apuntan dentro de los datos, como al leerlos de la SD.
        out.append(f"static uint8_t native_bulbasaur_{name}[{len(data)}] __attribute__((aligned(16)))={{")
        for i in range(0, len(data), 32):
            out.append(",".join(str(b) for b in data[i:i + 32]) + ",")
        out.append("};")
        print(f"{file}: {len(data)} bytes")
    out.append("#endif")
    OUT.write_text("\n".join(out) + "\n", encoding="utf-8")


if __name__ == "__main__":
    main()
