#include "ps2_saves.h"
#include "ps2_transferpak.h"

static uint64_t flash_generation, last_change, last_attempt;
static uint32_t ram_writes;
static bool attempted, last_ok;
enum { QUIET_MS = 2000 };

bool ps2_saves_open(const char *flash_path, Ps2FlashLog log) {
    if (!ps2_flash_open(flash_path, log)) return false;
    flash_generation = 0; ram_writes = 0; last_change = last_attempt = 0;
    attempted = false; last_ok = true; return true;
}
void (*ps2_saves_writing)(bool on);
bool ps2_saves_flush(uint64_t now_ms, bool force) {
    uint64_t gen = ps2_flash_generation();
    uint32_t writes = ps2_tpak_stats().ram_writes;
    if (gen != flash_generation || writes != ram_writes || now_ms < last_change) {
        flash_generation = gen; ram_writes = writes; last_change = now_ms;
    }
    if (!force && (now_ms - last_change < QUIET_MS ||
                   (attempted && now_ms >= last_attempt && now_ms - last_attempt < QUIET_MS))) return last_ok;
    attempted = true; last_attempt = now_ms;
    /* Never persist cartridge changes while native persistence has failed. */
    const bool writing = ps2_saves_writing && (ps2_flash_dirty() || ps2_tpak_dirty());
    if (writing) ps2_saves_writing(true);
    last_ok = ps2_flash_flush();
    if (last_ok) last_ok = ps2_tpak_flush(now_ms, true);
    if (writing) ps2_saves_writing(false);
    return last_ok;
}
bool ps2_saves_close(void) {
    if (!ps2_saves_flush(0, true)) return false;
    if (!ps2_tpak_shutdown()) return false;
    return ps2_flash_close();
}
