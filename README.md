# Pocket Monsters Stadium: Kin Gin for New 3DS

A native New Nintendo 3DS port of **Pocket Monsters Stadium Kin Gin** (ポケモンスタジアム金銀),
the Japanese release of Pokémon Stadium 2 (N64). The game is recompiled into C with
N64Recomp from the Japanese ROM and runs on a custom runtime, with PICA200 graphics,
HLE audio, a dual-screen Transfer Pak menu in Japanese, a full-speed GB Tower and
two-player online battles.

This branch is the Japanese version. The USA version lives on the `main` branch.

A legally obtained **Japanese Pocket Monsters Stadium Kin Gin ROM** is required. This
repository contains no game code, graphics, sounds or ROMs.

## Features

| | |
|---|---|
| **Fully Japanese** | The whole game runs from the Japanese code and data, with all of its text in Japanese. The Transfer Pak menu is translated too. |
| **Virtual Transfer Pak** | Connect the Japanese Red, Green, Blue, Yellow, Gold, Silver and Crystal versions from ROMs on the SD card, or link your installed Japanese **Virtual Console** saves directly. |
| **Functional GB Tower** | Game Boy games run on a native core, with color filters and a borderless view. |
| **Multiplayer** | Two-player netplay through public rooms, private rooms or a direct local connection, with text chat or stickers. |
| **Stereoscopic 3D** | Battles support the 3D slider. |
| **Its own app** | Installs next to the USA version, with its own SD folder and saves. |

## Download and installation

1. Download the **CIA** or **3DSX** from the releases page.
2. Install the CIA with FBI, or launch the 3DSX from the Homebrew Launcher.
3. Copy your Japanese ROM to `sd:/3ds/PokemonStadium2JP/baserom.z64`.
4. (Optional) Copy your Japanese Game Boy ROMs to `sd:/3ds/PokemonStadium2JP/gb/`.

The ROM must be *Pocket Monsters Stadium Kin Gin* (NP3J, v1.0) in `.z64` (big-endian)
byte order, MD5 `a17aadcc962393d476edc321e59c504b`. Convert `.n64`/`.v64` dumps first.

### SD card layout

```
sd:/3ds/PokemonStadium2JP/
├── baserom.z64            your Japanese ROM (required)
├── gb/                    Game Boy ROMs for the Transfer Pak and GB Tower
│   ├── saves/             .sav files for those ROMs
│   └── gbc_bios.bin       optional Game Boy Color boot ROM
├── stadium2.fla           Stadium save data (created automatically)
├── transferpak.cfg        menu settings (created automatically)
└── dump/                  logs and screenshots
```

Game Boy ROMs are also found in `sd:/roms/gb`, `sd:/roms/gbc` and `sd:/gb`.

## Controls

| 3DS | In game |
|---|---|
| Circle Pad | N64 analog stick (also moves through menus) |
| C-Stick | N64 D-Pad |
| D-Pad | C buttons (C-Up, C-Down, C-Left, C-Right) |
| A / B | A / B |
| ZL | Z |
| L / R | L / R |
| Y | C-Down |
| START | START |
| Touch screen | Open the Transfer Pak menu (pauses the game) |
| ZR | Turn the bottom screen backlight off / on |
| L + X | Save a screenshot (and graphics dumps) to `dump/` |
| HOME | Exit |

In the Mini-Game Park, the D-Pad works as the N64 D-Pad, which those minigames use.

### GB Tower

| 3DS | Action |
|---|---|
| D-Pad / Circle Pad | Game Boy D-Pad |
| A / B | A / B |
| START / SELECT | START / SELECT |
| C-Stick Up | Open the GB Tower menu (also from the touch bar) |
| C-Stick Right | 2x speed |
| X | Next color filter: Original, Green, GB Color, GB Pocket |
| Y | Switch between the tower frame and the borderless, enlarged Game Boy screen |

Saves are written back to the Transfer Pak cartridge (SD save or Virtual Console)
when the game saves. With `gbc_bios.bin` the Game Boy Color boot animation plays.

## Transfer Pak menu

The menu opens at startup, before the game loads, and at any time during play by
tapping the bottom screen. L and R switch tabs:

- **Clock**: the date and time.
- **Select Game Pak**: choose the Game Boy cartridge from a carousel
  (D-Pad, Circle Pad, the touch arrows, or drag with the stylus). The top screen shows
  the cover, the trainer and where the save comes from.
  - **A** (or tap the center cartridge) connects it, **B** removes it.
  - The port pairs the ROM with your installed Japanese **Virtual Console** save of the
    same edition, or with a `.sav` in `gb/saves/`. Without a save the cartridge starts
    empty, and the save file is created the first time the game saves.
  - Green shares the slot of Blue in the carousel.
  - With several VC saves of the same game, **Y** picks the next one.
  - **X** searches ROMs and VC saves again from scratch.
- **Options**
  - **Auto start**: skip the menu next time and start with the saved cartridges.
  - **FPS**: a frame-rate graph on the bottom screen during play.
  - **Log**: detailed logs in `dump/` to help find problems.
- **Netplay**: online battles (see below).

**START** begins; the ROM is prepared while the menu is open, so the game starts
without another loading screen. During play, **Resume**, START or SELECT close the menu.

### Supported Game Boy games

Only Japanese cartridges are accepted, the same as on the original Japanese Stadium:
Pocket Monsters Red, Green, Blue and Pikachu (Yellow), and Gold, Silver and Crystal.

| Virtual Console title | Title ID |
|---|---|
| Red | `0004000000170C00` |
| Green | `0004000000170D00` |
| Blue | `0004000000170E00` |
| Pikachu | `0004000000170F00` |
| Gold | `0004000000172300` |
| Silver | `0004000000172400` |
| Crystal | `0004000000172500` |

## Netplay

Two players battle online in lockstep: both consoles run the game and exchange only
controller input, so both must use the Japanese version, the same `stadium2.fla`
and the same Transfer Pak cartridges. The host shares its save at connection time.

Just like two controllers on a real N64, the **host is Player 1** and controls the
menus. The guest is **Player 2**: they can play their side in battles and minigames,
but menu navigation stays with the host.

1. Open the **Netplay** tab and press **Enable** (the port stays offline until you do).
2. Choose:
   - **Rooms**: the public room list. Each room shows its host, players, language,
     ping and whether you can join. **Y** refreshes, **X** joins a private room.
   - **Host**: create a room with a name, type (**Public**, **Private** or **Local**
     for your home network, which shows your IP) and an optional 4-digit PIN. Pick
     **Text** chat or **Stickers**.
   - **Join**: connect directly to a Local host by IP and port.
3. In the **Pairing Lobby** both players press **A** (Ready) and the game starts.

Rooms go through a small relay server, so no port forwarding is needed. A public
server is set by default; **X** on the Netplay screen changes it. You can run your
own with [`port/tools/lobby`](port/tools/lobby) (`ps2_lobby.c`, UDP port 7800).

## Troubleshooting

| Problem | Solution |
|---|---|
| **"No se pudo preparar el ROM"** | The file must be exactly `baserom.z64`, all lowercase, in `sd:/3ds/PokemonStadium2JP/`. Windows may hide the extension, so check it isn't `baserom.z64.z64`. The ROM must be the Japanese one, 64 MB and in `.z64` byte order. |
| **A Game Boy ROM doesn't show up** | Extract it from its `.zip` first: only `.gb` and `.gbc` files are read. Western cartridges aren't supported in this version. |
| **"FALLO: Pila de hilo" at startup** | The port ran out of memory. This happens after using 3dsDL, which leaves part of the system memory in use. Restart the console and launch the game again. |
| **FBI can't install from a GitHub link ("Failed to verify TLS certificate")** | The 3DS can't verify GitHub's certificate. Copy the CIA to the SD card and install it from there. |

## Reporting problems

Turn on **Options > Log**, reproduce the issue and attach the files from
`sd:/3ds/PokemonStadium2JP/dump/` (and a screenshot with **L + X**) to an issue, with
your console model and the steps to reproduce it.

## Building from source

Requirements: Windows with [devkitPro](https://devkitpro.org) (devkitARM, libctru,
citro3d) in `C:/devkitPro`, MSYS2, CMake, Python 3.10+, Git, and WSL with Ubuntu for
the [pret/pokestadiumgs](https://github.com/pret/pokestadiumgs) decompilation.

```
python port/tools/setup.py --rom path/to/baserom.z64
python port/tools/build_full.py arm --gpr32 -j 8
```

`setup.py` checks the ROM, fetches N64Recomp and pokestadiumgs at tested revisions,
applies the patches in `port/vendor` (N64Recomp, and the pokestadiumgs Japanese
fragments disassembled with their code split from their data), builds the
decompilation for its symbols and generates everything derived from the ROM on your
machine. Menu assets that are not distributed must be supplied: see
[port/assets/README.md](port/assets/README.md). Output goes to `port/build/full/`.

The tools used to move the port from the USA build to the Japanese one are in
`port/tools`: `map_us_jp.py` matches the functions of both builds, `translate_us_jp.py`
and `apply_jp_addresses.py` translate the port's fixed addresses, `elf_fill_sizes.py`
gives the fragment functions their sizes for N64Recomp, and `menu_ja.py` with
`prepare_menu_font_ja.ps1` build the Japanese menu text and glyphs.

## Credits

- [N64Recomp](https://github.com/N64Recomp/N64Recomp) and the
  [mstan fork](https://github.com/mstan/N64Recomp): static recompilation.
- [pret/pokestadiumgs](https://github.com/pret/pokestadiumgs): the decompilation that
  provides the symbols for both releases.
- [PokemonStadiumRecomp](https://github.com/mstan/PokemonStadiumRecomp): the
  Pokémon Stadium 1 port whose 3DS layer this port builds on.
- [ares](https://github.com/ares-emulator/ares) and N64ModernRuntime: RSP vector unit.
- [Noto Sans JP](https://github.com/notofonts/noto-cjk): the Japanese glyphs of the menu.
- Homebrew tools: devkitPro, libctru, citro3d.

## License and legal notice

Licenses are component-specific: see [THIRD_PARTY.md](THIRD_PARTY.md).

This is an unofficial fan project, not affiliated with Nintendo, Creatures or Game
Freak. Pokémon, Pocket Monsters and Pokémon Stadium are trademarks of their
respective owners.
