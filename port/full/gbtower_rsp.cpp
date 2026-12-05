/* GB Tower: sus microcódigos propios (gbtower/gbTowerMain*.cpp, recompilados por
 * tools/build_gbtower_ucode.py; el tamaño de arranque de la tarea, 0xA10, 0xB30
 * o 0xA60, dice cuál) se ejecutan en cada tarea suya como haría el
 * RSP: ucode_data en DMEM, el OSTask en DMEM 0xFC0 y el código hasta su BREAK.
 * Antes de terminar sube SIG3 en SP_STATUS, que el emulador GB espera
 * (0x8150B45C) antes de volver a tocar sus entradas.
 *
 * Tiene su propia DMEM y tablas: el microcódigo de audio (audio_rsp.cpp) puede
 * estar ejecutándose a la vez en otro núcleo. */
#include <cstdio>
#include <cstdlib>
#include <cstring>

#define dmem gbt_dmem
#define rspReciprocals gbt_rspReciprocals
#define rspInverseSquareRoots gbt_rspInverseSquareRoots
#include "librecomp/rsp.hpp"
#include "librecomp/rsp_vu_impl.hpp"

uint8_t gbt_dmem[0x1000];
extern "C" { uint32_t ps2_gbt_dma_hash = 2166136261u; }   /* audio_rsp.cpp: arnés del PC */
uint16_t gbt_rspReciprocals[512];
uint16_t gbt_rspInverseSquareRoots[512];

#include "gbtower/gbTowerMainA10.cpp"
#include "gbtower/gbTowerMainB30.cpp"
#include "gbtower/gbTowerMainA60.cpp"

extern "C" {
#include "ps2full.h"
}

/* Lo consulta recomp::rsp::write_sp_status (audio_rsp.cpp): solo las
 * escrituras de este microcódigo, en este hilo, llegan al SP_STATUS del juego. */
thread_local bool ps2_gbtower_rsp_running;

static void init_tables() {
    for (uint32_t index = 0; index < 512; index++) {
        uint64_t a = index + 512, b = (uint64_t(1) << 34) / a;
        gbt_rspReciprocals[index] = uint16_t((b + 1) >> 8);
        a = (index + 512) >> ((index % 2 == 1) ? 1 : 0);
        b = uint64_t(1) << 17;
        while (a * (b + 1) * (b + 1) < (uint64_t(1) << 44)) b++;
        gbt_rspInverseSquareRoots[index] = uint16_t(b >> 1);
    }
}

extern "C" bool ps2_gbtower_is_task(const uint8_t *rdram, uint32_t task_addr) {
    const uint32_t task = task_addr & 0x7ffffcu;
    const uint32_t boot = *(const uint32_t *)(rdram + task + 8) & 0x7ffffcu;
    return *(const uint32_t *)(rdram + task) == 2u &&
           *(const uint32_t *)(rdram + boot) == 0x401A6000u && *(const uint32_t *)(rdram + boot + 4) == 0xC800207Cu;
}

extern "C" uint64_t ps2_gbt_sig3_tick;
extern "C" { uint64_t ps2_gbt_frame_ticks, ps2_gbt_frames; }
extern "C" bool ps2_gbtower_task(uint8_t *rdram, uint32_t task_addr) {
    static bool ready;
    static unsigned tasks, failures;
    if (!ready) { init_tables(); ready = true; }
    uint32_t task[16];
    for (unsigned i = 0; i < 16; i++) task[i] = *(uint32_t *)(rdram + ((task_addr + 4 * i) & 0x7ffffcu));
    const uint32_t data = task[6] & 0x7fffffu;
    if (data & 3u || data > 0x800000u - 0xF80u) return false;
    std::memcpy(gbt_dmem, rdram + data, 0xF80);
    std::memcpy(gbt_dmem + 0xFC0, task, 64);
    ps2_sp_status_write(0x5u); /* CLR_HALT | CLR_BROKE: en marcha */
    ps2_gbtower_rsp_running = true;
    RspExitReason (*ucode)(uint8_t *, uint32_t) = task[3] == 0xA10u ? gbTowerMainA10 :
                                                 task[3] == 0xB30u ? gbTowerMainB30 :
                                                 task[3] == 0xA60u ? gbTowerMainA60 : nullptr;
    if (!ucode) {
        if (failures++ < 8) {
            char line[96];
            std::snprintf(line, sizeof line, "GB Tower RSP: microcodigo desconocido de %X bytes", task[3]);
            if (ps2full_diag_log) ps2full_diag_log(line);
            std::fprintf(stderr, "[ps2full] %s\n", line);
        }
        return false;
    }
    const uint64_t t0 = ps2full_ticks ? ps2full_ticks() : 0;
    ps2_gbt_sig3_tick = 0;
    const RspExitReason exit = ucode(rdram, task[4]);
    ps2_gbtower_rsp_running = false;
    if (ps2full_ticks) {
        /* Cada 300 tareas: cuánto dura el microcódigo, cuánto tarda en subir
         * SIG3 (lo que espera la CPU GB) y el intervalo entre cuadros GB. */
        static uint64_t sum, sig3, worst, per[3]; static unsigned n, cnt[3];
        const uint64_t t = ps2full_ticks() - t0;
        const unsigned u = task[3] == 0xA10u ? 0 : task[3] == 0xB30u ? 1 : 2;
        sum += t; if (t > worst) worst = t; per[u] += t; cnt[u]++;
        if (ps2_gbt_sig3_tick > t0) sig3 += ps2_gbt_sig3_tick - t0;
        if (++n == 300) {
#ifdef __3DS__
            const double us = 268.111856;
#else
            const double us = 1000.0;
#endif
            char line[260];
            std::snprintf(line, sizeof line, "GB Tower RSP: %u tareas, media %.0f us (SIG3 a los %.0f us), max %.0f us; %.1f ms entre cuadros GB; A10 %u/%.0f us, B30 %u/%.0f us, A60 %u/%.0f us",
                          n, sum / us / n, sig3 / us / n, worst / us,
                          ps2_gbt_frames ? ps2_gbt_frame_ticks / us / 1000.0 / ps2_gbt_frames : 0.0,
                          cnt[0], cnt[0] ? per[0] / us / cnt[0] : 0.0, cnt[1], cnt[1] ? per[1] / us / cnt[1] : 0.0, cnt[2], cnt[2] ? per[2] / us / cnt[2] : 0.0);
            if (ps2full_diag_log) ps2full_diag_log(line);
#ifdef __3DS__
            else   /* la consola de la pantalla inferior es lenta (dispatch.cpp, diag) */
#endif
            std::fprintf(stderr, "[ps2full] %s\n", line);
            sum = sig3 = worst = 0; n = 0; ps2_gbt_frame_ticks = ps2_gbt_frames = 0;
            per[0] = per[1] = per[2] = 0; cnt[0] = cnt[1] = cnt[2] = 0;
        }
    }
    ps2_sp_status_write(0x2u); /* SET_HALT */
    if (++tasks == 1 && ps2full_diag_log) ps2full_diag_log("GB Tower: primera tarea de su microcodigo RSP");
    if (const char *d = std::getenv("PS2FULL_GBT_DUMP")) /* RDRAM tras la tarea n (depuración en PC) */
        if (tasks == (unsigned)std::strtoul(d, nullptr, 0))
            if (FILE *f = std::fopen("gbt-rdram.bin", "wb")) { std::fwrite(rdram, 1, 0x800000, f); std::fclose(f); }
    if (std::getenv("PS2FULL_GBT_TRACE") && tasks < 6)
        std::fprintf(stderr, "[gbt] tarea %u salida %d datos %08X/%X dram %08X salida %08X/%08X datos %08X/%08X ceder %08X/%08X\n",
                     tasks, (int)exit, task[6], task[7], task[8], task[10], task[11], task[12], task[13], task[14], task[15]);
    if (exit != RspExitReason::Broke) {
        if (failures++ < 8) {
            char line[96];
            std::snprintf(line, sizeof line, "GB Tower RSP: salida %d en la tarea %u", (int)exit, tasks);
            if (ps2full_diag_log) ps2full_diag_log(line);
            std::fprintf(stderr, "[ps2full] %s\n", line);
        }
        return false;
    }
    return true;
}
