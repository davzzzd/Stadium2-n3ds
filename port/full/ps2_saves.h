#ifndef PS2_SAVES_H
#define PS2_SAVES_H
#include "ps2_flash.h"
/* Open before starting the game. Coalesce FlashRAM and GB writes, commit the
 * native save first. This is not an atomic transaction across cartridges. */
bool ps2_saves_open(const char *flash_path, Ps2FlashLog log);
bool ps2_saves_flush(uint64_t now_ms, bool force);
bool ps2_saves_close(void);
/* Opcional: avisa al empezar (true) y al acabar (false) un guardado que de
 * verdad escribe en la SD (el menú lo muestra). Lo llama el hilo que guarda. */
extern void (*ps2_saves_writing)(bool on);
/* Optional locks around the guest-visible save state (ps2_flash_lock_hook,
 * ps2_tpak_lock_hook): a flush on another thread holds them only to copy that
 * state; the file writes run unlocked on the copy. */
#endif
