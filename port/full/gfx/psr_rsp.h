#ifndef PSR_RSP_H
#define PSR_RSP_H
#include <stdint.h>
#include <stdbool.h>
bool psr_rsp_init(void);
void psr_rsp_audio_producer_begin(void);
void psr_rsp_audio_dma(uint8_t* ram,uint32_t address,uint32_t length);
void psr_rsp_audio_produced(uint8_t* ram,uint32_t address);
/* ZR diagnostics capture the next complete graphics task as well as RDRAM. */
void psr_rsp_capture_next_gfx(void);
void psr_rsp_submit(uint8_t* ram,uint32_t task);
/* Blocks a loading thread until early-completed frames are drawn. */
void psr_rsp_wait_async_idle(void);
/* Timeline ring (G submit, P present, F fragment, V VI, B barrier, J JPEG
 * submit, j JPEG done [us], D cartridge DMA >= 2 KiB [bytes, us], Y Yay0 [bytes, us]). */
void psr_rsp_timeline(char type,uint32_t a,uint32_t b);
void psr_rsp_write_timeline(void);
void psr_rsp_poll(void);
void psr_rsp_shutdown(void);
/* Tasks queued but not yet executed; used by the main loop's heartbeat. */
unsigned psr_rsp_pending(void);
unsigned psr_rsp_gfx_count(void);
unsigned psr_rsp_audio_count(void);
unsigned psr_rsp_audio_produced_count(void);
/* The last two seconds: core 2's busy percent (the game's threads) and audio
 * mixing in ms per second (developer overlay). */
void psr_rsp_core_stats(unsigned* core2_busy, unsigned* synth_ms_per_s);
unsigned psr_rsp_audio_unsubmitted_count(void);
void psr_vi_swap(uint32_t address);
void psr_vi_black(bool black);
void psr_vi_repeat_line(bool repeat);
void psr_vi_mode(unsigned width);
void psr_vi_tick(void);
uint32_t psr_vi_current(void);
#endif
