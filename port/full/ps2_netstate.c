/* Estado inicial de una partida en red (ps2_netstate.h). */
#include "ps2_netstate.h"
#include "ps2_net.h"
#include "ps2_flash.h"
#include "ps2_transferpak.h"
#include "ps2full.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* El bloque: una cabecera, la partida (solo el anfitrión) y el cartucho del
 * Pak 1 (SRAM y luego la ROM), si hay. Little endian. */
enum {
    MAGIC = 0x54533250u,   /* "P2ST" */
    FORMAT = 1, HEADER = 28, SRAM = 0x8000,
    F_FLASH = 1, F_CART = 2, F_RTC = 4,
};
static uint8_t header[HEADER];
static unsigned me;               /* 0 anfitrión, 1 invitado */
static bool begun;
static uint64_t my_base, base;    /* la hora del anfitrión al conectar */
static bool my_cart, my_rtc_on;
static bool in_session;           /* aplicado y sin terminar */
static uint8_t my_rtc[5];

static void put32(uint8_t *p, uint32_t v) { for (int i = 0; i < 4; i++) p[i] = (uint8_t)(v >> (8 * i)); }
static uint32_t get32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }

void ps2_netstate_begin(unsigned player) {
    me = player ? 1 : 0;
    my_base = ps2_tpak_wall();
    const uint8_t *rom = NULL, *ram = NULL;
    uint32_t rom_bytes = 0, ram_bytes = 0;
    my_cart = ps2_tpak_cart(0, &rom, &rom_bytes, &ram, &ram_bytes) && ram_bytes >= SRAM;
    my_rtc_on = my_cart && ps2_tpak_rtc_now(0, my_rtc);
    if (!my_rtc_on) memset(my_rtc, 0, sizeof my_rtc);
    const bool flash = me == 0 && ps2_flash_active();
    memset(header, 0, sizeof header);
    put32(header, MAGIC);
    header[4] = FORMAT; header[5] = (uint8_t)me;
    header[6] = (uint8_t)((flash ? F_FLASH : 0) | (my_cart ? F_CART : 0) | (my_rtc_on ? F_RTC : 0));
    put32(header + 8, (uint32_t)my_base); put32(header + 12, (uint32_t)(my_base >> 32));
    put32(header + 16, my_cart ? rom_bytes : 0);
    memcpy(header + 20, my_rtc, 5);
    Ps2NetSeg segs[4];
    unsigned n = 0;
    segs[n++] = (Ps2NetSeg){header, HEADER};
    if (flash) segs[n++] = (Ps2NetSeg){ps2_flash_data(), PS2_FLASH_BYTES};
    if (my_cart) { segs[n++] = (Ps2NetSeg){ram, SRAM}; segs[n++] = (Ps2NetSeg){rom, rom_bytes}; }
    ps2_net_blob_send(segs, n);
    begun = true;
}

unsigned ps2_netstate_progress(void) {
    if (!begun) return 0;
    unsigned sent = 0, got = 0;
    if (ps2_net_blob_done(&sent, &got)) return 100;
    const unsigned p = (sent + got) / 2;
    return p > 99 ? 99 : p;
}

uint64_t ps2_netstate_clock(void) {
    const Ps2Status *s = ps2full_status();
    return base + (s ? s->retraces / 60u : 0u);
}

static void say(void (*log)(const char *), const char *fmt, ...) {
    if (!log) return;
    char line[200];
    va_list ap; va_start(ap, fmt); vsnprintf(line, sizeof line, fmt, ap); va_end(ap);
    log(line);
}

bool ps2_netstate_apply(void (*log)(const char *line)) {
    if (!begun) { say(log, "Red: estado inicial sin empezar"); return false; }
    uint32_t bytes = 0;
    uint8_t *blob = ps2_net_blob_take(&bytes);
    if (!blob || bytes < HEADER || get32(blob) != MAGIC || blob[4] != FORMAT || blob[5] == me) {
        say(log, "Red: el estado inicial del otro no vale (%u bytes)", bytes);
        free(blob); return false;
    }
    const unsigned flags = blob[6];
    const uint64_t peer_base = get32(blob + 8) | (uint64_t)get32(blob + 12) << 32;
    const uint32_t rom_bytes = get32(blob + 16);
    uint32_t at = HEADER;
    const uint8_t *flash = NULL, *ram = NULL, *rom = NULL;
    if (flags & F_FLASH) { flash = blob + at; at += PS2_FLASH_BYTES; }
    if (flags & F_CART) { ram = blob + at; at += SRAM; rom = blob + at; at += rom_bytes; }
    if (at != bytes || (me == 1 && !flash) || (me == 0 && flash)) {
        say(log, "Red: el estado inicial del otro no cuadra (%u de %u bytes)", at, bytes);
        free(blob); return false;
    }
    /* El reloj común: la hora del anfitrión más el reloj virtual. */
    base = me == 0 ? my_base : peer_base;
    ps2_tpak_clock_hook = ps2_netstate_clock;
    bool ok = true;
    if (flash && !ps2_flash_borrow(flash)) { say(log, "Red: no se pudo cargar la partida del anfitrion"); ok = false; }
    /* El cartucho de cada jugador en su mando: el anfitrión en el 1 y el
     * invitado en el 2. El propio del invitado pasa de su Pak 1 al 2. */
    const unsigned mine = me, theirs = me ^ 1u;
    if (me == 1 && !ps2_tpak_move(0, 1)) { say(log, "Red: no se pudo pasar el cartucho propio al Pak 2"); ok = false; }
    if (my_cart && !ps2_tpak_session(mine, my_rtc_on, my_rtc, base)) ok = false;
    bool kept = false;
    if (flags & F_CART) {
        if (ps2_tpak_borrow(theirs, rom, rom_bytes, ram, (flags & F_RTC) != 0, blob + 20, base, blob, free)) kept = true;
        else { say(log, "Red: no se pudo conectar el cartucho del otro jugador"); ok = false; }
    } else if (!ps2_tpak_disconnect(theirs)) ok = false;
    if (!kept) free(blob);
    say(log, "Red: estado inicial aplicado: partida %s, Pak 1 %s, Pak 2 %s, reloj %llu",
        me == 0 ? "propia" : "del anfitrion",
        me == 0 ? (my_cart ? "propio" : "vacio") : ((flags & F_CART) ? "del anfitrion" : "vacio"),
        me == 1 ? (my_cart ? "propio" : "vacio") : ((flags & F_CART) ? "del invitado" : "vacio"),
        (unsigned long long)base);
    begun = false;
    in_session = true;
    return ok;
}

bool ps2_netstate_guest(void) { return me == 1; }

void ps2_netstate_end(bool clean, void (*log)(const char *line)) {
    if (!in_session) return;
    in_session = false;
    const unsigned mine = me, theirs = me ^ 1u;
    bool ok = ps2_tpak_disconnect(theirs);
    if (!clean && my_cart && !ps2_tpak_reload(mine)) ok = false;
    if (me == 1 && !ps2_tpak_move(1, 0)) ok = false;
    say(log, "Red: sesion terminada (%s): cartucho del otro retirado%s%s%s", clean ? "despedida" : "conexion perdida",
        !clean && my_cart ? ", el propio recargado desde su ultimo guardado" : "",
        me == 1 && my_cart ? ", el propio vuelve al Pak 1" : "", ok ? "" : " (con errores)");
}
