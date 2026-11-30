#ifndef PS2_ENTRY_H
#define PS2_ENTRY_H
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
typedef struct { uint32_t target,stack,checkpoints; bool bss_zero,guards_ok; } Ps2EntryResult;
/* Executes only entry.s, stops on its pending jump to Main. */
bool ps2_entry_probe(uint8_t *ram,size_t capacity,Ps2EntryResult *out);
void ps2_entry_yield(void);
#endif