# Assets que no se distribuyen

Estos archivos se usaban en el desarrollo pero no tienen una licencia que permita
publicarlos (arte o sonidos de Nintendo/Game Freak, letras comerciales) o su
procedencia no está documentada. El código los incluye como cabeceras generadas, así
que hay que crearlas con archivos propios antes de compilar. Cada script indica en su
cabecera el formato y el tamaño que espera.

| Cabecera (`port/full/...`) | Script (`port/tools/...`) | Entrada |
|---|---|---|
| `menu/ps2_menu_font.h` | `prepare_menu_font.ps1` | letra normal, negrita y la del reloj (TTF); p. ej. Alte Haas Grotesk o VHS Gothic (libres) |
| `menu/ps2_tpak_images.h` | `prepare_tpak_menu_art.ps1` | `assets/tpak-menu/cartridges/<juego>.png`, `covers/<juego>.png`, `buttons/` |
| `menu/ps2_tpak_trainers.h` | `prepare_tpak_trainers.py` | `assets/tpak-menu/trainers/*.png` |
| `menu/ps2_stickers.h` | `prepare_stickers.ps1` | `assets/stickers/` (8 stickers del chat) |
| `menu/ps2_menu_sounds.h` | `prepare_menu_sounds.py` | `assets/tpak-menu/sounds/*.wav` |
| `menu/ps2_menu_window.h` | `prepare_menu_window.ps1` | `assets/tpak-menu/windows/cuadro.png` |
| `menu/ps2_chat_icons.h` | `prepare_chat_icons.ps1` | `assets/tpak-menu/chat/chat_buttons.webp` |
| `menu/ps2_top_logo.h` | `prepare_top_logo.ps1` | `assets/tpak-menu/transferpak_word.png` |
| `menu/ps2_cbutton_icon.h` | `prepare_cbutton_icon.ps1` | `assets/tpak-menu/cbutton_up.png` |

Para el 3DSX y el CIA (`make_cia.py`, `make_loading_anim.ps1`, `make_banner_art.ps1`):

- `assets/3ds/icon.png` (48x48), `banner_logo.png` (320x256), `banner_back.png` (192x256),
  `banner.wav`.
- `assets/3ds/src/pikachu-carga.gif`: animación de la pantalla de carga
  (o directamente `assets/3ds/loading_anim.bin`).

Sí se incluyen, con licencia libre: Press Start 2P (`ps2_pixel_font.h`, OFL 1.1),
los glifos japoneses de Noto Sans JP (`ps2_menu_font_ja.h`, OFL 1.1; se regeneran con
`prepare_menu_font_ja.ps1` y `menu_ja.py`),
Comic Helvetic (`psr_tpak_font.h`) y los iconos de `port/tools/tab_icons` y
`port/tools/net_icons`.

`port/full/gfx/psr_font640.h` es una versión vacía: la fuente redibujada para los menús
de 640x480 deriva de las fuentes del juego. Sin ella se ve la textura original.
