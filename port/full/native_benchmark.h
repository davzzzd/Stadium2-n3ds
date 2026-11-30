#ifndef PS2_NATIVE_BENCHMARK_H
#define PS2_NATIVE_BENCHMARK_H
#include "native_battle.h"
enum { PS2_NATIVE_BENCH_SAMPLES=32, PS2_NATIVE_BENCH_STRIDE=31, PS2_NATIVE_BENCH_REPS=4,
       PS2_NATIVE_BENCH_CHANNELS=4, PS2_NATIVE_BENCH_CASES=80,
       PS2_BENCH_A=0x80061000u, PS2_BENCH_B=0x80061100u, PS2_BENCH_SCALE=0x80061200u,
       PS2_BENCH_OUT=0x80061300u, PS2_BENCH_ACTOR=0x80060000u, PS2_BENCH_STACK=0x8007f000u };
/* Runner times only a call on the prepared scratch address space. */
typedef bool (*Ps2NativeMathRunner)(uint8_t*,unsigned,int,bool,uint64_t*);
void ps2_native_benchmark_init(const char *directory);
void ps2_native_benchmark_finish(void);
bool ps2_native_benchmark_begin(const Ps2NativePacket *packet); /* Always draws with v4. */
void ps2_native_benchmark_capture(const uint8_t *ram,unsigned kind,uint32_t a,uint32_t b,uint32_t scale,int channel);
void ps2_native_benchmark_record(const uint8_t *ram,const Ps2NativePosePacket *packet,
    bool native_math,uint64_t elapsed,uint64_t frequency,unsigned geometry,
    unsigned omitted,unsigned restored,unsigned packed,unsigned channels,unsigned transforms,Ps2NativeMathRunner runner);
unsigned ps2_native_benchmark_count(void);
unsigned ps2_native_benchmark_error(void);
#endif
