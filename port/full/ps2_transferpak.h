#ifndef PS2_TRANSFERPAK_H
#define PS2_TRANSFERPAK_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Main/guest thread only. The graphics and audio workers never access carts. */
typedef void (*Ps2TpakLog)(const char *message);
typedef struct {
    uint32_t reads, writes, ram_writes, saves;
} Ps2TpakStats;

/* Missing config means no accessory. Paths in transferpak.cfg are relative
 * to directory, unless absolute. save=vc TITLEID sav.dat selects an installed
 * RBY or English GSC save. writeback=1 enables VC writes (default: SD shadow).
 * GSC writes preserve clock/trainer metadata and SecureValue; no RTC emulation.
 * GSC English SD images require a 44/48-byte VBA/BGB RTC trailer after SRAM.
 * A malformed/unsupported cart stays absent. */
bool ps2_tpak_init(const char *directory, Ps2TpakLog log);
bool ps2_tpak_connect(unsigned slot, const char *rom, const char *save);
/* La partida de la SD de esa ROM: <nombre>.sav en gb/saves si la ROM está en
 * la carpeta gb del port, al lado de la ROM si está en otra (ps2_tpak_init). */
bool ps2_tpak_sd_save_path(const char *rom_path, char *out, size_t size);
/* Menu (ps2_tpak_menu_3ds.c): an installed VC save, as save=vc TITLEID sav.dat. */
bool ps2_tpak_connect_vc(unsigned slot, const char *rom, uint64_t title, bool writeback);
/* Writes the slot's pending save and empties it. False (still connected) if
 * the save could not be written. */
bool ps2_tpak_disconnect(unsigned slot);
typedef struct {
    bool connected, vc, writeback;
    int game;                       /* PsrGbGame */
    uint64_t title;
    char rom_path[512], save_path[512];
    char trainer[12];               /* "" when the save has no readable name */
    unsigned trainer_id;
    bool female;                    /* Cristal: se juega con Kris */
} Ps2TpakInfo;
void ps2_tpak_info(unsigned slot, Ps2TpakInfo *out);
/* Cristal guarda el sexo del jugador en 0x3E3D de la partida (1: Kris). */
enum { PS2_CRYSTAL_GENDER = 0x3E3D };
/* El último guardado de verdad (no los que dejan la partida igual): a qué
 * Pak y adónde fue. Devuelve un número que cambia con cada uno (0: ninguno). */
enum { PS2_TPAK_SAVED_VC = 1, PS2_TPAK_SAVED_SD, PS2_TPAK_SAVED_SD_CLOCK, PS2_TPAK_SAVED_SD_ONLY, PS2_TPAK_SAVE_FAILED };
unsigned ps2_tpak_save_event(unsigned *slot, int *kind);
/* The trainer of a 32 KiB save of `game` (PsrGbGame), as in Ps2TpakInfo. */
void ps2_tpak_trainer(int game, const uint8_t *ram, char name[12], unsigned *id);
uint8_t ps2_tpak_pattern(void);
int32_t ps2_tpak_status(int channel);
int32_t ps2_tpak_read(int channel, uint16_t block, uint8_t out[32]);
int32_t ps2_tpak_write(int channel, uint16_t block, const uint8_t in[32]);
/* now_ms is host time, never the N64 virtual clock. Invalid/incomplete SRAM
 * is not committed, including on forced flush. False leaves it dirty. */
bool ps2_tpak_flush(uint64_t now_ms, bool force);
/* true si algún cartucho propio tiene cambios sin escribir en la SD. */
bool ps2_tpak_dirty(void);
/* RTC MBC3 del cartucho del Pak `index`, avanzado a la hora real (S, M, H, DL, DH).
 * false si no hay cartucho con reloj. */
bool ps2_tpak_rtc_now(unsigned index, uint8_t out[5]);
/* GB Tower nativo (ps2_gbnative.cpp): ROM y SRAM del cartucho del Pak `index`,
 * y la partida (y su reloj, si lo tiene) que se jugó en él; se escribe en la SD
 * o la VC con el siguiente ps2_tpak_flush. */
bool ps2_tpak_cart(unsigned index, const uint8_t **rom, uint32_t *rom_bytes, const uint8_t **ram, uint32_t *ram_bytes);
bool ps2_tpak_cart_store(unsigned index, const uint8_t *ram, uint32_t bytes, const uint8_t rtc[5]);
/* Optional (another thread flushes): held while a cartridge save is copied. */
extern void (*ps2_tpak_lock_hook)(bool lock);
bool ps2_tpak_shutdown(void);
/* ---- Partida en red (ps2_netstate.c) ----
 * Las dos máquinas deben ver los mismos dos Paks: el cartucho de cada jugador
 * en su mando, con la misma SRAM y el mismo reloj.
 * clock_hook: la hora de los relojes MBC3 (segundos Unix); en red, una base
 * común más el reloj virtual del juego. NULL: la hora real.
 * borrow: un cartucho del otro jugador, en memoria y volátil (no se guarda
 * nada). rom apunta dentro de owner, que se libera con owner_free al
 * retirarlo; con false, owner sigue siendo del que llama.
 * move: el cartucho de un Pak pasa al otro con su partida (vacía el destino).
 * session: reinicia el cartucho del Pak (registros) y pone su reloj en rtc a
 * la hora `at`, igual en las dos máquinas. wall: la hora real, sin el gancho. */
extern uint64_t (*ps2_tpak_clock_hook)(void);
bool ps2_tpak_borrow(unsigned index, const uint8_t *rom, uint32_t rom_bytes, const uint8_t ram[0x8000],
                     bool has_rtc, const uint8_t rtc[5], uint64_t at, void *owner, void (*owner_free)(void *));
bool ps2_tpak_move(unsigned from, unsigned to);
bool ps2_tpak_session(unsigned index, bool has_rtc, const uint8_t rtc[5], uint64_t at);
uint64_t ps2_tpak_wall(void);
/* Vuelve a cargar el cartucho del Pak desde su partida (SD o VC) sin guardar
 * lo pendiente: lo que el juego escribió desde el último guardado se pierde. */
bool ps2_tpak_reload(unsigned index);
Ps2TpakStats ps2_tpak_stats(void);
#endif
