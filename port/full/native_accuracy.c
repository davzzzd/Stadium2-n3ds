/* Precisión real en el cuadro de información del movimiento (cruceta en la
 * selección de ataque del combate).
 *
 * func_8414327C (motor de combate, sección 242) dibuja el cuadro: tipo, PP,
 * potencia y precisión. Su argumento lleva el bando en +1 y en +4 el
 * desplazamiento de la ranura dentro del Pokémon activo (0x84195208[bando],
 * movimientos en +5). La precisión la lee de la tabla de movimientos con
 * func_80062DD4 y la muestra como precisión * 100 / 255, sin "%". Este
 * envoltorio de func_80062DD4, solo para esa llamada, devuelve la precisión
 * que usaría el chequeo de acierto del motor (func_841284A4) contra el rival
 * activo:
 *
 * - Golpe de un solo KO (efecto 0x26, func_8412A804): 0 si el atacante tiene
 *   menos nivel; si no, +2 por nivel de diferencia, hasta 255.
 * - Trueno (func_84130824): 255 con lluvia, 128 con sol.
 * - Comer Sueños (efecto 8) contra un rival despierto: 0.
 * - Sustituto del rival contra drenadoras (efecto 3) o Comer Sueños: 0.
 * - Fijar Blanco/Telépata sobre el rival (salvo Terremoto, Fisura o Magnitud
 *   contra un rival en el aire), Trueno con lluvia, Ataque X, movimientos que
 *   no fallan (efecto 0x11) y el indicador 0x84187020: 255.
 * - Etapas (func_84124410), salvo con Profecía sobre el rival: precisión del
 *   atacante y luego evasión del rival, por separado y truncando, mínimo 1 y
 *   máximo 255.
 * - Polvo Brillo del rival (efecto de objeto 0x4D): resta su valor.
 *
 * Los movimientos que nunca usan la precisión (sin chequeo de acierto en el
 * guion de su efecto, o que no fallan nunca) muestran "---", como POTENCIA.
 *
 * No se cuentan Protección ni Vuelo/Excavar del rival (dependen del orden del
 * turno) ni la inmunidad de tipo de los golpes de un solo KO. Nada se escribe
 * en la memoria del juego. */
#include <stdio.h>
#include <stdlib.h>
#include "recomp.h"

RECOMP_FUNC void func_80062DD4_original(uint8_t *rdram, recomp_context *ctx);
uint32_t ps2full_section_base(uint32_t section);

#define PANEL_RA 0x84143498u   /* vuelta de la lectura en func_8414327C */
#define BATTLE_SECTION 242
#define BATTLE_VRAM 0x84100000u

static uint32_t battle_var(uint32_t vram) {
    return (uint32_t)section_addresses[BATTLE_SECTION] + (vram - BATTLE_VRAM);
}
static uint32_t battle_ptr(uint8_t *rdram, uint32_t vram, unsigned side) {
    return (uint32_t)MEM_W(4 * side, battle_var(vram));
}
static int valid_ptr(uint32_t p) { return p >= 0x80000400u && p < 0x80800000u; }

/* func_84124410: tabla de proporciones (numerador, denominador) por etapa. */
static unsigned apply_stages(uint8_t *rdram, unsigned acc, unsigned acc_stage, unsigned eva_stage) {
    if (acc_stage < 1 || acc_stage > 13 || eva_stage < 1 || eva_stage > 13) return acc;
    const uint32_t table = battle_var(0x8418542Cu);
    const unsigned i = acc_stage - 1, j = 13 - eva_stage;
    unsigned v = (acc * MEM_BU(2 * i, table)) & 0xFFFFu;
    v = (v / MEM_BU(2 * i + 1, table)) & 0xFFFFu;
    if (v == 0) v = 1;
    v = (v * MEM_BU(2 * j, table)) & 0xFFFFu;
    v = (v / MEM_BU(2 * j + 1, table)) & 0xFFFFu;
    if (v == 0) v = 1;
    return v >= 0x100u ? 0xFFu : v;
}

static unsigned effective_accuracy(uint8_t *rdram, unsigned move, unsigned acc, unsigned side) {
    const unsigned foe = side ^ 1u;
    const uint32_t att = battle_ptr(rdram, 0x84195208u, side), def = battle_ptr(rdram, 0x84195208u, foe);
    const uint32_t att_mon = battle_ptr(rdram, 0x84195200u, side), def_mon = battle_ptr(rdram, 0x84195200u, foe);
    const uint32_t state = (uint32_t)MEM_W(0, battle_var(0x841951F0u));
    if (!valid_ptr(att) || !valid_ptr(def) || !valid_ptr(att_mon) || !valid_ptr(def_mon) || !valid_ptr(state))
        return acc;
    const unsigned effect = MEM_BU(6 * move, 0x8009782Au);
    const unsigned weather = MEM_BU(0x9C4, state);
    if (effect == 0x26) {   /* golpe de un solo KO */
        const unsigned att_level = MEM_BU(0x1D, att_mon), def_level = MEM_BU(0x1D, def_mon);
        if (att_level < def_level) return 0;
        acc = (acc + 2u * (att_level - def_level)) & 0xFFFFu;
        if (acc >= 0x100u) acc = 0xFFu;
    }
    if (move == 0x57 && weather == 2) acc = 0x80;     /* Trueno con sol */
    if (effect == 8 && (MEM_BU(0x24, def_mon) & 7u) == 0) return 0;
    if ((MEM_BU(0x10, def) & 0x10u) && (effect == 3 || effect == 8)) return 0;
    if (MEM_BU(0x11, def) & 0x20u) {                 /* Fijar Blanco */
        if (!((MEM_BU(0xF, def) & 0x40u) && (move == 0x59 || move == 0x5A || move == 0xDE))) return 0xFF;
    }
    if (move == 0x57 && weather == 1) return 0xFF;    /* Trueno con lluvia */
    if (MEM_BU(0x10, att) & 1u) return 0xFF;           /* Ataque X */
    if (effect == 0x11) return 0xFF;
    if (MEM_W(0, battle_var(0x84187020u)) != 0) return 0xFF;
    unsigned acc_stage = MEM_BU(0x23, att), eva_stage = MEM_BU(0x24, def);
#ifndef __3DS__
    /* Prueba en PC: PS2FULL_ACC_STAGES=precisión,evasión (1..13, 7 neutra). */
    if (getenv("PS2FULL_ACC_STAGES")) sscanf(getenv("PS2FULL_ACC_STAGES"), "%u,%u", &acc_stage, &eva_stage);
#endif
    if (!(MEM_BU(0xD, def) & 8u))                       /* Profecía */
        acc = apply_stages(rdram, acc, acc_stage, eva_stage);
    const unsigned item = MEM_BU(1, def_mon);
    if (item != 0 && MEM_BU(3 * item, 0x80097FEDu) == 0x4D) {   /* Polvo Brillo */
        const unsigned cut = MEM_BU(3 * item, 0x80097FEEu);
        acc = acc < cut ? 0 : acc - cut;
    }
    return acc;
}

/* Movimientos que nunca usan la precisión: el guion de su efecto (tabla
 * 0x84185C3C, bytes hasta 0xFF) no lleva el comando 0x07 (chequeo de acierto,
 * func_841284A4), salvo los golpes de un solo KO (efecto 0x26), que tienen su
 * propio chequeo; y los que no fallan nunca (efecto 0x11). */
static int accuracy_unused(uint8_t *rdram, unsigned move) {
    const unsigned effect = MEM_BU(6 * move, 0x8009782Au);
    if (effect == 0x11) return 1;
    if (effect == 0x26 || effect >= 157) return 0;
    const uint32_t script = (uint32_t)MEM_W(4 * effect, battle_var(0x84185C3Cu));
    if (!valid_ptr(script)) return 0;
    for (unsigned i = 0; i < 30; i++) {
        const unsigned cmd = MEM_BU(i, script);
        if (cmd == 0xFF) return 1;
        if (cmd == 0x07) return 0;
    }
    return 0;
}

/* Activo entre la lectura de la precisión y su dibujo en func_8414327C. */
static int hide_accuracy;

RECOMP_FUNC void func_80062DD4(uint8_t *rdram, recomp_context *ctx) {
    const uint32_t ra = (uint32_t)ctx->r31;
    const unsigned move = (unsigned)ctx->r4 & 0xFFu;
    func_80062DD4_original(rdram, ctx);
    if (ra != PANEL_RA) return;
    hide_accuracy = 0;
    if (move == 0 || move >= 0xFC) return;
    if (ps2full_section_base(BATTLE_SECTION) == 0) return;
    /* s0 = argumento de func_8414327C: bando en +1, ranura en +4. */
    const uint32_t panel = (uint32_t)ctx->r16;
    if (!valid_ptr(panel)) return;
    const unsigned side = MEM_BU(1, panel);
    if (side > 1) return;
    const uint32_t att = battle_ptr(rdram, 0x84195208u, side);
    if (!valid_ptr(att) || MEM_BU(MEM_W(4, panel) + 5, att) != move) return;
    const unsigned base = (unsigned)ctx->r2 & 0xFFu;
    hide_accuracy = accuracy_unused(rdram, move);
    ctx->r2 = (int32_t)effective_accuracy(rdram, move, base, side);
#ifndef __3DS__
    if (getenv("PS2FULL_ACC_TRACE"))
        fprintf(stderr, "[acc] bando %u mov %02X base %u etapas %u/%u -> %u\n", side, move, base,
                MEM_BU(0x23, att), MEM_BU(0x24, battle_ptr(rdram, 0x84195208u, side ^ 1u)), (unsigned)ctx->r2);
#endif
}

/* func_8413F498(x, y, 0, número) dibuja la cifra. Para un movimiento que no usa
 * la precisión se dibujan en su lugar los tres guiones que el cuadro ya pone en
 * POTENCIA cuando no hay potencia: func_8413F32C(x - 18/12/6, y, 0xC). */
RECOMP_FUNC void func_8413F498_original(uint8_t *rdram, recomp_context *ctx);
RECOMP_FUNC void func_8413F32C(uint8_t *rdram, recomp_context *ctx);
#define PANEL_NUMBER_RA 0x841434F0u

RECOMP_FUNC void func_8413F498(uint8_t *rdram, recomp_context *ctx) {
    if ((uint32_t)ctx->r31 != PANEL_NUMBER_RA || !hide_accuracy) {
        func_8413F498_original(rdram, ctx);
        return;
    }
    hide_accuracy = 0;
    const int32_t x = (int16_t)ctx->r4, y = (int16_t)ctx->r5;
    for (int dx = 18; dx > 0; dx -= 6) {
        ctx->r4 = (int16_t)(x - dx);
        ctx->r5 = y;
        ctx->r6 = 0xC;
        func_8413F32C(rdram, ctx);
    }
}
