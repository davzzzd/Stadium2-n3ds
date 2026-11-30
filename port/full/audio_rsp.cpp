/* Audio del juego completo: el microcódigo de audio de Stadium 2 (ABI "nead"),
 * recompilado con RSPRecomp en audio/aspMain.cpp, se ejecuta en cada tarea de
 * audio como haría el RSP: ucode_data en DMEM, el OSTask en DMEM 0xFC0 y el
 * código hasta su BREAK. Escribe el PCM en RDRAM; el juego lo entrega luego al
 * AI (runtime.c lo pasa al anfitrión con on_audio). DMEM usa la misma
 * disposición por palabras que la RDRAM, así que las copias son directas. */
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "librecomp/rsp.hpp"

extern thread_local bool ps2_gbtower_rsp_running;
extern "C" void ps2_sp_status_write(uint32_t value);
extern uint8_t gbt_dmem[0x1000];             /* gbtower_rsp.cpp */
extern "C" uint32_t ps2_gbt_dma_hash;

uint8_t dmem[0x1000];
uint16_t rspReciprocals[512];
uint16_t rspInverseSquareRoots[512];

namespace recomp {
namespace rsp {
void trace_dma(bool write, uint32_t mem, uint32_t dram, uint32_t len) {
#ifndef __3DS__
    /* Arnés del GB Tower (PC): hash de todo lo que su microcódigo escribe en RDRAM. */
    static int hash_on = -1; if (hash_on < 0) hash_on = std::getenv("PS2FULL_GBT_HASH") != nullptr;
    if (write && hash_on && ps2_gbtower_rsp_running) {
        uint32_t h = (ps2_gbt_dma_hash ^ dram) * 16777619u;
        for (uint32_t i = 0; i < len; i++) h = (h ^ gbt_dmem[((mem + i) & 0xFFFu) ^ 3u]) * 16777619u;
        ps2_gbt_dma_hash = h;
    }
#endif
    static int on = -1; if (on < 0) on = std::getenv("PS2FULL_GBT_TRACE") != nullptr;
    static unsigned n;
    if (on && ps2_gbtower_rsp_running && n++ < 400) std::fprintf(stderr, "[gbt dma] %s dmem %03X rdram %08X len %X\n", write ? "escribe" : "lee", mem, dram, len);
}
void run_pre_task_hook(uint8_t *, RspContext *, const char *, uint32_t) {}
/* Solo el microcódigo del GB Tower usa las señales de SP_STATUS (SIG3). */
void write_sp_status(uint8_t *, uint32_t value) { if (ps2_gbtower_rsp_running) ps2_sp_status_write(value); }
}  // namespace rsp
}  // namespace recomp

#include "audio/aspMain.cpp"

/* Tablas de VRCP/VRSQ del RSP (como las genera ares). */
static void init_tables() {
    for (uint32_t index = 0; index < 512; index++) {
        uint64_t a = index + 512, b = (uint64_t(1) << 34) / a;
        rspReciprocals[index] = uint16_t((b + 1) >> 8);
        a = (index + 512) >> ((index % 2 == 1) ? 1 : 0);
        b = uint64_t(1) << 17;
        while (a * (b + 1) * (b + 1) < (uint64_t(1) << 44)) b++;
        rspInverseSquareRoots[index] = uint16_t(b >> 1);
    }
}

static bool rsp_task(uint8_t *rdram, uint32_t task_addr) {
    static bool ready;
    static unsigned failures;
    if (!ready) { init_tables(); ready = true; }
    uint32_t task[16];
    for (unsigned i = 0; i < 16; i++) task[i] = *(uint32_t *)(rdram + ((task_addr + 4 * i) & 0x7ffffcu));
    const uint32_t data = task[6] & 0x7fffffu;
    if (data & 3u || data > 0x800000u - 0xF80u) return false;
    std::memcpy(dmem, rdram + data, 0xF80);
    std::memcpy(dmem + 0xFC0, task, 64);
    const RspExitReason exit = aspMain(rdram, task[4]);
    if (exit != RspExitReason::Broke) {
        if (failures++ < 8) std::fprintf(stderr, "[ps2full] audio RSP: salida %d\n", (int)exit);
        return false;
    }
    return true;
}

extern "C" {
#include "audio_hle.h"
#include "ps2full.h"
int ps2_audio_mode = PS2_AUDIO_HLE;
}

/* ---------- PS2_AUDIO_CHECK: HLE contra el microcódigo ----------
 * El HLE corre sobre una copia de la RDRAM y el microcódigo sobre la real (que
 * conserva su resultado). Cada palabra distinta se atribuye al comando que
 * escribe esa dirección de RDRAM: SAVEBUFF (su longitud), ADPCM (32 bytes de
 * estado), RESAMPLE (10) o FILTER (32). */
static uint8_t *shadow;
static unsigned checked, bad_tasks, bad_words, bad_by_op[32], max_delta;
static unsigned owner_op(const uint8_t *ram, const uint32_t task[16], uint32_t addr) {
    uint32_t list = task[12] & 0x7fffffu;
    for (uint32_t o = 0; o + 8 <= task[13]; o += 8) {
        uint32_t w0 = *(const uint32_t *)(ram + list + o), w1 = *(const uint32_t *)(ram + list + o + 4) & 0x7fffffu;
        unsigned op = w0 >> 24, len = 0;
        if (op == 0x15) len = ((w0 >> 12) & 0xfffu) + 7u;
        else if (op == 0x01) len = 32;
        else if (op == 0x05) len = 16;
        else if (op == 0x07 && ((w0 >> 16) & 0xffu) <= 1) len = 32;
        if (len && addr - (w1 & ~7u) < len) return op;
    }
    return 31;
}
static void report(void) {
    std::fprintf(stderr, "[audio check] %u tareas, %u distintas, %u palabras; por comando:", checked, bad_tasks, bad_words);
    for (unsigned i = 0; i < 32; i++) if (bad_by_op[i]) std::fprintf(stderr, " %02X:%u", i, bad_by_op[i]);
    std::fprintf(stderr, " (1F = sin dueño), mayor diferencia %u\n", max_delta);
    max_delta = 0;
}
static bool check_task(uint8_t *rdram, uint32_t task_addr) {
    if (!shadow) shadow = (uint8_t *)std::malloc(0x800000);
    std::memcpy(shadow, rdram, 0x800000);
    audio_hle_task(shadow, task_addr);
    bool ok = rsp_task(rdram, task_addr);
    uint32_t task[16];
    for (unsigned i = 0; i < 16; i++) task[i] = *(uint32_t *)(rdram + ((task_addr + 4 * i) & 0x7ffffcu));
    unsigned diffs = 0;
    for (uint32_t a = 0; a < 0x800000u; a += 4) {
        uint32_t r = *(uint32_t *)(rdram + a), h = *(uint32_t *)(shadow + a);
        if (r == h) continue;
        unsigned op = owner_op(rdram, task, a);
        bad_by_op[op]++;
        for (int k = 0; k < 2; k++) {   /* mayor diferencia entre muestras de 16 bits */
            int d = (int)(int16_t)(r >> (16 * k)) - (int)(int16_t)(h >> (16 * k));
            if (d < 0) d = -d;
            if ((unsigned)d > max_delta) max_delta = (unsigned)d;
        }
        if (diffs < 4 && bad_tasks < 6)
            std::fprintf(stderr, "[audio check] tarea %u: %08X rsp %08X hle %08X (comando %02X)\n", checked, a, r, h, op);
        diffs++;
    }
    checked++;
    if (diffs) { bad_tasks++; bad_words += diffs; }
    if (checked % 300 == 0) report();
    return ok;
}

extern "C" bool ps2_audio_task(uint8_t *rdram, uint32_t task_addr) {
    if (ps2_audio_mode == PS2_AUDIO_RSP) return rsp_task(rdram, task_addr);
    if (ps2_audio_mode == PS2_AUDIO_CHECK) return check_task(rdram, task_addr);
    return audio_hle_task(rdram, task_addr);
}
