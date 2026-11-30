#ifndef PS2_THREADS_H
#define PS2_THREADS_H
#include "ps2_boot.h"
#include "recomp.h"
bool ps2_threads_enabled(void);
void ps2_threads_block(uint32_t,bool,recomp_context *);
void ps2_threads_wake(uint32_t,bool);
void ps2_threads_run(uint8_t *,Ps2BootResult *,Ps2Rom *,recomp_context *,unsigned);
void ps2_game_rom_copy(uint8_t *,recomp_context *);
bool ps2_loop_start(uint32_t);
void ps2_threads_close(void);
void ps2_threads_fault(const char *,uint32_t);
uint32_t ps2_overlay_data_address(uint32_t);
#endif
