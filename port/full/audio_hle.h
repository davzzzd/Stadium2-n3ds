#ifndef AUDIO_HLE_H
#define AUDIO_HLE_H
#include <stdbool.h>
#include <stdint.h>
/* Ejecuta en C la tarea de audio (OSTask en task_addr) con la ABI "nead". */
bool audio_hle_task(uint8_t *ram, uint32_t task_addr);
extern unsigned audio_hle_unknown;
/* Optional per-command profile: with audio_hle_ticks set, the time and count
 * of each command (by opcode) accumulate here. */
extern uint64_t (*audio_hle_ticks)(void);
extern uint64_t audio_hle_op_ticks[32];
extern uint32_t audio_hle_op_count[32];
/* Antes de que una DMA de cartucho o un Yay0 escriba [dram, dram + size): las
 * voces atascadas cercanas siguen leyendo lo de antes (ver audio_hle.c). */
void audio_hle_before_write(uint32_t dram, uint32_t size);
extern unsigned audio_hle_kept_reads, audio_hle_kept_tasks;
#endif
