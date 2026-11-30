"""Sonidos del menú del Transfer Pak: los WAV de port/assets/tpak-menu/sounds
(PCM de 16 bits, mono o estéreo) a port/full/menu/ps2_menu_sounds.h, estéreo
intercalado para el canal de NDSP del menú.

    python port/tools/prepare_menu_sounds.py
"""
import pathlib
import struct
import wave

ROOT = pathlib.Path(__file__).resolve().parents[1]
SRC = ROOT / "assets" / "tpak-menu" / "sounds"
OUT = ROOT / "full" / "menu" / "ps2_menu_sounds.h"
# Nombre en C -> archivo, ganancia en dB.
SOUNDS = [
    ("press", "confirm.wav", 3),      # confirmar: A, START, entrar, cambiar de idioma, enviar
    ("denied", "error.wav", 3),       # un error (también un cartucho sin su ROM o su partida)
    ("move", "cursor.wav", 3),        # mover el cursor (pestañas, opciones, L/R), abrir el teclado
    ("carousel", "carrusel.wav", 0),  # mover el carrusel de cartuchos
    ("key", "key.wav", 4),            # las teclas del teclado del chat
    ("key_del", "key_del.wav", -0.4), # borrar, mayúsculas, enviar y cerrar el teclado (al nivel de key: 4,4 dB más fuerte de origen)
    ("back", "sweep.wav", 3),         # B: volver, cancelar, cerrar, retirar un cartucho, salir de la sala
]


def load(path, gain_db=0):
    with wave.open(str(path)) as w:
        if w.getsampwidth() != 2:
            raise SystemExit(f"{path.name}: hace falta PCM de 16 bits")
        channels, rate, frames = w.getnchannels(), w.getframerate(), w.getnframes()
        data = w.readframes(frames)
    samples = struct.unpack(f"<{len(data) // 2}h", data)
    if channels == 1:
        samples = [s for s in samples for _ in (0, 1)]
    elif channels != 2:
        raise SystemExit(f"{path.name}: {channels} canales")
    if gain_db:
        g = 10 ** (gain_db / 20)
        samples = [max(-32768, min(32767, round(x * g))) for x in samples]
    # El silencio del final se queda: sin él, al cortar un sonido con el
    # siguiente (cursor rápido) se oía un clic.
    return rate, frames, samples


def main():
    out = ["/* Generado por port/tools/prepare_menu_sounds.py desde",
           " * port/assets/tpak-menu/sounds: estéreo intercalado. */",
           "#ifndef PS2_MENU_SOUNDS_H", "#define PS2_MENU_SOUNDS_H", "#include <stdint.h>"]
    for name, file, gain_db in SOUNDS:
        rate, frames, samples = load(SRC / file, gain_db)
        upper = name.upper()
        out.append(f"enum {{ PS2_SND_{upper}_RATE={rate}, PS2_SND_{upper}_FRAMES={frames} }};")
        out.append(f"static const int16_t ps2_snd_{name}[{len(samples)}]={{")
        for i in range(0, len(samples), 16):
            out.append("    " + ",".join(str(s) for s in samples[i:i + 16]) + ",")
        out.append("};")
        print(f"{file}: {frames} cuadros a {rate} Hz")
    out.append("#endif")
    OUT.write_text("\n".join(out) + "\n", encoding="utf-8")


if __name__ == "__main__":
    main()
