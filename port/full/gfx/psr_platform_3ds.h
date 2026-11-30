#ifndef PSR_PLATFORM_3DS_H
#define PSR_PLATFORM_3DS_H

#include <3ds.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#include "recomp.h"

#ifdef __cplusplus
extern "C" {
#endif

#define PSR_RDRAM_SIZE (8u * 1024u * 1024u)
#define PSR_ROM_DIRECTORY "sdmc:/3ds/PokemonStadium"

/* Bump this tag by hand whenever a change is meaningful enough that a
 * hardware boot.log needs to be traceable back to it unambiguously. Combined
 * with __DATE__/__TIME__ (logged alongside it at startup) a stale .3dsx can
 * never be silently mistaken for a fresh one. */

extern volatile bool g_psr_running;
/* True while the HOME Menu (or sleep) has the console: audio is mixed on the
 * game's own core instead of core 1, which the HOME Menu needs
 * (psr_rsp_audio_produced). */
extern volatile bool g_psr_suspended;
extern volatile uint32_t g_psr_keys_held;
extern volatile int16_t g_psr_circle_x;
extern volatile int16_t g_psr_circle_y;

bool psr_platform_init(void);
void psr_platform_shutdown(void);
uint8_t* psr_rdram(void);
bool psr_load_resident_rom(void);
void psr_run_entrypoint(void);
void psr_platform_poll(void);
void psr_log(const char* format, ...) __attribute__((format(printf, 1, 2)));
/* boot.log on the SD card (menu: Session log), off by default: until it is
 * turned on the latest lines stay in memory and go first into the file. */
bool psr_log_file_enabled(void);
void psr_log_set_file_enabled(bool on);
/* Writes every queued boot.log line now (psr_log returns before the SD write). */
void psr_log_flush(void);
void psr_set_stage(const char* stage);
const char* psr_stage(void);
void psr_dump_diagnostics(const char* trigger, bool detailed);
/* Per-boot directory for dumps and RSP captures; created on first use. */
/* Where one ZR press writes its files (a dump-NNN subdirectory once a dump has
 * started, the session root before that). */
const char* psr_dump_directory(void);
/* The run's own directory: boot.log lives here, not in a single dump's. */
const char* psr_session_directory(void);
/* Opens the next dump-NNN directory and returns its index; psr_dump_diagnostics
 * opens one itself when it was not called first. */
unsigned psr_dump_begin(void);
const char* psr_current_stage(void);
uint32_t psr_guest_word(uint8_t* rdram, uint32_t address);
unsigned psr_unaligned_count(void);
/* Guest thread/queue state, written into the ZR diagnostic dump. */
void psr_runtime_dump_threads(FILE* out);

recomp_func_t* psr_generated_function(uint32_t vram);
recomp_func_t* psr_generated_fragment_function(uint16_t section, uint32_t offset);
void psr_dispatch(uint32_t vram, uint8_t* rdram, recomp_context* ctx);
void psr_runtime_shutdown(void);
/* Guest thread, queue and fragment tables; before any other runtime call. */
bool psr_runtime_allocate(void);
void psr_runtime_send_event(uint32_t event);

bool psr_rom_read(uint32_t offset, void* destination, size_t size);
bool psr_rom_copy_to_rdram(uint8_t* rdram, uint32_t rom_offset, uint32_t phys, uint32_t size);
/* The selected ROM checked against the US v1.0 dump (CRC32), in the
 * background and again only when the file changes: 0 not known yet, 1 good,
 * 2 damaged (the launcher warns), 3 could not be checked. */
int psr_rom_integrity(void);
void psr_rom_stats(unsigned* misses, uint64_t* read_ticks);
void psr_runtime_dma_stats(uint64_t* bytes, uint64_t* ticks);
bool psr_flash_read(uint32_t offset, void* destination, size_t size);
bool psr_flash_write(uint32_t offset, const void* source, size_t size);
uint32_t psr_flash_status(void);
/* osEPiWriteIo on the FlashRAM handle: `offset` within the device (0x10000 is
 * the command register), `value` the word written. */
void psr_flash_write_io(uint32_t offset, uint32_t value);
/* Writes pending FlashRAM changes to the SD card; `force` skips the delay that
 * coalesces a save's hundreds of page writes into one file write. */
void psr_flash_flush(bool force);
bool psr_flash_dma(bool write_to_flash, uint32_t device_offset, uint32_t dram_address, uint32_t size,
                   uint8_t* rdram);
uint64_t psr_n64_time(void);
/* Stops the guest clock, retraces and timers (ZR dumps); false resumes. */
void psr_runtime_pause(bool on);
/* GB Tower trace sites hit since the last call (psr_runtime_3ds.c). */
void psr_gbtower_trace_report(void);
bool psr_gbtower_active(void);
/* Main thread: the GB Tower is holding a cartridge whose save is from another
 * release than its ROM on the Nintendo logo. */
bool psr_gbtower_version_hold(void);
unsigned psr_gbtower_visit(void);
/* -1 until quit is confirmed; 255..0 follows the shell fade to black. */
int psr_gbtower_warning_exit_level(void);
void psr_gbtower_rsp_window(unsigned* tasks, unsigned long* us);
bool psr_gbtower_rsp_busy(void);
/* RSP SP_STATUS as the CPU reads it at 0xA4040010 (psr_platform_3ds.c): a
 * write word with the hardware's set/clear encoding, and a task's break. */
void psr_sp_status_write(uint32_t value);
void psr_sp_task_broke(void);
bool psr_runtime_paused(void);
/* Read-only eligibility for the animated 3D shots of the intro. */
bool psr_intro_interp_scene(void);
/* Drain any console writer before replacing the bottom framebuffer. */
void psr_platform_bottom_ui_begin(void);
/* Spanish assets (psr_platform_3ds.c): available with the Spanish ROM on the
 * SD card; switched on or off from the menu before the game starts. */
bool psr_spanish_available(void);
bool psr_spanish_enabled(void);
void psr_spanish_set_enabled(bool on);
/* psr_gpu.c: ROM data DMA'd over [base, base+bytes) replaces any offscreen image
 * the RDP had composed there. */
void psr_gpu_forget_composed(uint32_t base, uint32_t bytes);
/* The same for any other writer, named in the log when it lands on an image
 * the GPU composed ("JPEG", "Yay0"; psr_gpu_forget_composed is "DMA"). */
void psr_gpu_note_write(const char* who, uint32_t base, uint32_t bytes);

#ifdef __cplusplus
}
#endif

#endif
