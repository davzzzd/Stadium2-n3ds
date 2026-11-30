/* Host-only NDSP shim. No claim about actual device playback behavior. */
#ifndef PSR_TEST_3DS_H
#define PSR_TEST_3DS_H
#include <stdint.h>
#include <stdbool.h>
#include <stdlib.h>
/* HID values used by the input mapper, matching libctru services/hid.h. */
enum {
    KEY_A = 1u << 0, KEY_B = 1u << 1, KEY_SELECT = 1u << 2,
    KEY_START = 1u << 3, KEY_DRIGHT = 1u << 4, KEY_DLEFT = 1u << 5,
    KEY_DUP = 1u << 6, KEY_DDOWN = 1u << 7, KEY_R = 1u << 8,
    KEY_L = 1u << 9, KEY_X = 1u << 10, KEY_Y = 1u << 11,
    KEY_ZL = 1u << 14, KEY_ZR = 1u << 15, KEY_TOUCH = 1u << 20,
    KEY_CSTICK_RIGHT = 1u << 24, KEY_CSTICK_LEFT = 1u << 25,
    KEY_CSTICK_UP = 1u << 26, KEY_CSTICK_DOWN = 1u << 27
};
typedef struct { int status; void* data_vaddr; unsigned nsamples; } ndspWaveBuf;
typedef uint32_t u32;
typedef uint16_t u16;
enum { NDSP_WBUF_FREE, NDSP_WBUF_QUEUED, NDSP_WBUF_PLAYING, NDSP_WBUF_DONE, NDSP_OUTPUT_STEREO, NDSP_OUTPUT_MONO,
       NDSP_INTERP_LINEAR, NDSP_FORMAT_STEREO_PCM16, CUR_PROCESS_HANDLE };
#define R_FAILED(result) ((result) < 0)
#ifndef PSR_TEST_NDSP_INIT_RESULT
#define PSR_TEST_NDSP_INIT_RESULT -1
#endif
static inline int ndspInit(void) { return PSR_TEST_NDSP_INIT_RESULT; }
static inline void ndspExit(void) {}
#ifdef PSR_TEST_LINEAR_TRACK
void* psr_test_linear_alloc(size_t n);
void psr_test_linear_free(void* p);
static inline void* linearAlloc(size_t n) { return psr_test_linear_alloc(n); }
static inline void linearFree(void* p) { psr_test_linear_free(p); }
#else
static inline void* linearAlloc(size_t n) { return malloc(n); }
static inline void linearFree(void* p) { free(p); }
#endif
static inline void svcFlushProcessDataCache(int h, uint32_t a, size_t n) { (void)h; (void)a; (void)n; }
static inline int DSP_FlushDataCache(const void* a, u32 n) { (void)a; (void)n; return 0; }
static inline void ndspChnWaveBufAdd(int c, ndspWaveBuf* b) { (void)c; (void)b; }
static inline void ndspSetOutputMode(int m) { (void)m; }
static inline void ndspChnReset(int c) { (void)c; }
static inline void ndspChnWaveBufClear(int c) { (void)c; }
static inline void ndspChnSetInterp(int c, int m) { (void)c; (void)m; }
static inline void ndspChnSetRate(int c, float r) { (void)c; (void)r; }
static inline void ndspChnSetFormat(int c, int f) { (void)c; (void)f; }
static inline void ndspChnSetMix(int c, float* m) { (void)c; (void)m; }
static inline void ndspChnSetPaused(int c, bool p) { (void)c; (void)p; }
static inline u32 ndspChnGetSamplePos(int c) { (void)c; return 0; }
static inline u32 ndspGetFrameCount(void) { return 0; }
static inline bool ndspChnIsPaused(int c) { (void)c; return false; }
static inline u16 ndspChnGetWaveBufSeq(int c) { (void)c; return 0; }
static inline void ndspSetCallback(void (*callback)(void*),void* data) { (void)callback; (void)data; }
/* psr_audio.c's enqueue lock: the host tests run one thread. */
typedef int LightLock;
static inline void LightLock_Init(LightLock* l) { *l = 0; }
static inline void LightLock_Lock(LightLock* l) { (void)l; }
static inline void LightLock_Unlock(LightLock* l) { (void)l; }
/* Timing shims for the phase counters psr_gfx.c/psr_gpu.c report. */
#ifndef SYSCLOCK_ARM11
#define SYSCLOCK_ARM11 268111856ULL
#endif
#ifdef PSR_HOST_REAL_TICKS
/* tools/gfx_profile_host.py: real time in ARM11 ticks, to profile psr_gfx on PC. */
#include <time.h>
static inline uint64_t svcGetSystemTick(void) {
    struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t);
    return ((uint64_t)t.tv_sec * 1000000000ull + (uint64_t)t.tv_nsec) * SYSCLOCK_ARM11 / 1000000000ull;
}
#else
static inline uint64_t svcGetSystemTick(void) { return 0; }
#endif
#ifdef PSR_TEST_CLOCK
extern uint64_t psr_test_time;
static inline uint64_t osGetTime(void) { return psr_test_time; }
#else
static inline uint64_t osGetTime(void) { return 0; }
#endif

#endif
