/* GB Tower con Gambatte: ver ps2_gbnative.h. */
#include "ps2_gbnative.h"
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <new>
#include <ctime>
#include "gambatte.h"
#include "gambatte_log.h"
#include "ps2_gbsgb.h"
extern "C" {
#include "ps2full.h"
#include "ps2_transferpak.h"
}

/* Lo que el núcleo pide a su envoltorio de libretro. */
extern "C" void gambatte_log(enum retro_log_level level, const char *format, ...) { (void)level; (void)format; }
void cartridge_set_rumble(unsigned active) { (void)active; }

namespace {
/* La RDRAM guarda cada palabra en el orden del anfitrión: el byte a está en a ^ 3. */
inline uint8_t rb(const uint8_t *m, uint32_t a) { return m[(a & 0x7fffffu) ^ 3u]; }
inline void wb(uint8_t *m, uint32_t a, uint8_t v) { m[(a & 0x7fffffu) ^ 3u] = v; }
inline uint32_t rd(const uint8_t *m, uint32_t a) { uint32_t v; std::memcpy(&v, m + (a & 0x7ffffcu), 4); return v; }
inline void wh(uint8_t *m, uint32_t a, uint16_t v) { std::memcpy(m + ((a & 0x7ffffeu) ^ 2u), &v, 2); }

enum { PAGES = 0x5538, SRAM_MAX = 0x8000, AUDIO_RING = 16384 };
/* Donde el GB Tower pone la pantalla de 160x144 dentro de su imagen de 320x240
 * (el marco va en (14,8)); las vistas del port (psr_gbview) cuentan con ello. */
enum { GB_X = 62, GB_Y = 48, BORDER_X = 14, BORDER_Y = 8 };
struct Input : gambatte::InputGetter { unsigned now = 0; unsigned operator()() override { return now; } };

gambatte::GB *gb;
Input input;
unsigned slot;
uint32_t guest_sram;             /* la copia de la SRAM del GB Tower en la RDRAM */
uint32_t sram_bytes;
bool has_rtc;
gambatte::video_pixel_t video[160 * 144];
gambatte::uint_least32_t chunk[35112 + 2064];
int16_t ring[AUDIO_RING * 2];
unsigned ring_read, ring_write;
int32_t acc_l, acc_r; unsigned acc_n;
/* Filtro paso alto de ~5 Hz (el condensador de la salida de audio de la GB).
 * Los clics del arranque (de la BIOS de GBC a la pantalla de Game Freak)
 * eran el nivel continuo de los canales con el DAC encendido (-15 cada uno)
 * saltando a 0 al apagarlos el juego: lo quita la salida centrada de los
 * canales (tools/build_full.py). Este filtro lleva a 0, despacio, el poco
 * nivel continuo que queda (~-1000 de 32768). dc_x: la entrada anterior;
 * dc_y: la salida anterior; dc_primed: arranca sin salto. En coma flotante:
 * en enteros, el redondeo de los negativos frenaba la caída en seco. */
float dc_x[2], dc_y[2]; bool dc_primed;
int16_t dc_block(unsigned c, int32_t in) {
    const float x = (float)in;
    if (!dc_primed) { dc_x[0] = dc_x[1] = x; dc_y[0] = dc_y[1] = 0.0f; dc_primed = true; }
    const float y = x - dc_x[c] + 0.99899f * dc_y[c];   /* corte de ~5 Hz a 32768 Hz */
    dc_x[c] = x; dc_y[c] = y;
    return (int16_t)(y > 32767.0f ? 32767 : y < -32768.0f ? -32768 : (int)y);
}
unsigned frames_run;             /* cuadros de Game Boy desde que arrancó el núcleo */
unsigned border_at;              /* el cuadro en que el juego manda su borde (cartuchos de GBC) */
unsigned shown_version, fade_left; /* el borde a la vista y los cuadros de fundido que faltan */
bool border_held;                /* arranque directo: la torre aún dibuja su marco */
bool border_expected;            /* el cartucho tiene Super Game Boy: su borde llegará */
/* ps2_gbn_autosave: la SRAM de Gambatte vista la última vez y cuántas llamadas
 * lleva sin cambiar desde que cambió. */
uint8_t autosave_seen[SRAM_MAX];
unsigned autosave_quiet;
bool autosave_dirty;
/* ROM de arranque de la GBC (ps2_gbn_set_bios). Gambatte la copia sobre su banco
 * 0 y lo repone al escribir el juego en FF50; el getter recibe el Bootloader de
 * Gambatte, cuyo puntero a ese banco va tras sus dos búferes de 0x900 bytes
 * (bootloader.h). Se comprueba que apunte a la BIOS recién copiada antes de
 * usarlo: así se sabe cuándo empieza el juego (el borde del Super Game Boy se
 * cuenta desde ahí). */
uint8_t bios[0x900];
bool bios_ok;
void *bios_loader;
const uint8_t *bios_bank0;
const uint8_t *game_rom;
unsigned bios_frames;            /* cuadros que duró la BIOS (0 sin BIOS o aún en ella) */
bool in_bios;
bool bios_getter(void *loader, bool isgbc, uint8_t *data, uint32_t size) {
    if (!isgbc || !bios_ok || size < sizeof bios) return false;
    std::memcpy(data, bios, sizeof bios);
    bios_loader = loader;
    return true;
}
bool hold_pc_saved;              /* arranque directo: el PC de la CPU GB de la torre, apartado */
uint16_t hold_pc;

uint32_t rtc_seconds(const uint8_t r[5]) { return r[0] + 60u * (r[1] + 60u * (r[2] + 24u * (r[3] | (r[4] & 1u) << 8))); }
void rtc_bytes(uint64_t s, uint8_t r[5]) {
    uint64_t days = s / 86400u;
    r[0] = (uint8_t)(s % 60u); r[1] = (uint8_t)(s / 60u % 60u); r[2] = (uint8_t)(s / 3600u % 24u);
    r[3] = (uint8_t)days; r[4] = (uint8_t)((days >> 8) & 1u) | (days >= 512u ? 0x80u : 0u);
}
/* La SRAM del GB Tower: la página 0xA000 de su tabla apunta al banco activo;
 * el búfer entero empieza un número de bancos antes y coincide con la del
 * cartucho salvo en el banco 0, que Oro/Plata usan como memoria de trabajo
 * desde que arrancan. Vale el inicio cuyos bancos 1-3 coinciden en un 99 %. */
bool sram_at(const uint8_t *m, uint32_t a, const uint8_t *cart, uint32_t bytes) {
    if (a - 0x80000000u > 0x800000u - bytes) return false;
    const uint32_t from = bytes > 0x2000u ? 0x2000u : 0u;
    uint32_t same = 0;
    for (uint32_t i = from; i < bytes; i++) same += rb(m, a + i) == cart[i];
    return same >= (bytes - from) / 100u * 99u;
}
uint32_t find_guest_sram(const uint8_t *m, uint32_t state, const uint8_t *cart, uint32_t bytes) {
    const uint32_t bank_start = rd(m, state + PAGES + (0xA000u >> 10)) + 0xA000u;
    for (uint32_t bank = 0; bank * 0x2000u < bytes; bank++)
        if (sram_at(m, bank_start - bank * 0x2000u, cart, bytes)) return bank_start - bank * 0x2000u;
    /* Con el reloj del MBC3 en 0xA000 (Oro/Plata) esa página no es la SRAM:
     * se busca en toda la RDRAM (alineada a 4) un trozo variado de los bancos
     * 1-3 y se comprueba cada aparición. */
    for (uint32_t off = 0x2000u; off + 4u <= bytes; off += 0x400u) {
        if (cart[off] == cart[off + 1] && cart[off] == cart[off + 2] && cart[off] == cart[off + 3]) continue;
        const uint32_t word = (uint32_t)cart[off] << 24 | (uint32_t)cart[off + 1] << 16 | (uint32_t)cart[off + 2] << 8 | cart[off + 3];
        for (uint32_t a = 0x80000000u + off; a + 4u <= 0x80800000u; a += 4u)
            if (rd(m, a) == word && sram_at(m, a - off, cart, bytes)) return a - off;
        break;
    }
    return 0;
}
/* Velocidad de la torre (ps2_gbn_set_speed): como ella en 0x81508740, cada
 * vuelta corre 1 cuadro a velocidad normal; con Doduo, 1 y 2 alternos (x1,5);
 * con Dodrio, 1, 2 y 4 (x2,33). El sonido se acelera igual: cada muestra de
 * salida es la media de 64 muestras de Gambatte por la velocidad (96 y 149),
 * así la cola recibe un cuadro de sonido por vuelta y suena más agudo, como
 * un avance rápido. */
unsigned speed_mode, speed_phase;
const unsigned speed_avg[3] = {64, 96, 149};
void push_audio(unsigned samples) {
    const unsigned avg = speed_avg[speed_mode];
    for (unsigned i = 0; i < samples; i++) {
        acc_l += (int16_t)(chunk[i] & 0xFFFFu); acc_r += (int16_t)(chunk[i] >> 16);
        if (++acc_n < avg) continue;
        if (((ring_write + 1) & (AUDIO_RING - 1)) != ring_read) {
            ring[ring_write * 2] = dc_block(0, acc_l / (int)avg); ring[ring_write * 2 + 1] = dc_block(1, acc_r / (int)avg);
            ring_write = (ring_write + 1) & (AUDIO_RING - 1);
        }
        acc_l = acc_r = 0; acc_n = 0;
    }
}
}

extern "C" bool ps2_gbn_active(void) { return gb != nullptr; }

/* Una sola instancia de Gambatte para toda la sesión: al salir de la torre
 * no se borra, y la siguiente visita (u otro cartucho) la carga de nuevo
 * (load reinicia todo su estado). Su memoria (~4 MiB, en bloques grandes) se
 * pide una vez: liberarla y pedirla en cada visita dejaba el montón partido
 * y la caché de la ROM tenía que ceder otros 3 MiB cada vez. La pasada del
 * borde del Super Game Boy usa la misma, antes que la partida. */
namespace {
gambatte::GB *spare;
gambatte::GB *gbn_take() { gambatte::GB *g = spare ? spare : new gambatte::GB; spare = nullptr; return g; }
void gbn_give(gambatte::GB *g) { if (!g) return; if (spare) delete g; else spare = g; }
}

/* El borde del Super Game Boy de un cartucho de GBC: lo manda al arrancar en
 * unos 110-125 cuadros (Amarillo, Plata) si la consola es un Super Game Boy.
 * Se arranca aparte como Game Boy + Super Game Boy, sin mostrarlo, hasta que
 * llega (como mucho 300 cuadros), y se descarta. */
namespace {
void border_from_sgb(const uint8_t *rom, uint32_t rom_size, const uint8_t *ram, uint32_t ram_size) {
    gambatte::GB *s = gbn_take();
    Input idle;
    s->setInputGetter(&idle);
    s->setBootloaderGetter(nullptr);   /* sin BIOS, como una instancia nueva */
    if (s->load(rom, rom_size, gambatte::GB::FORCE_DMG) == 0) {
        if (s->savedata_size() == ram_size) std::memcpy(s->savedata_ptr(), ram, ram_size);
        ps2_sgb_reset(true);
        for (unsigned f = 0; f < 300 && !ps2_sgb_border_version(); f++) {
            for (;;) {
                unsigned samples = 35112;
                if (s->runFor(video, 160, chunk, sizeof chunk / sizeof chunk[0], samples) >= 0) break;
            }
            ps2_sgb_frame(static_cast<const uint8_t *>(s->vram_ptr()));
            border_at = f + 1;   /* la partida mostrará el borde en este mismo cuadro */
        }
    }
    gbn_give(s);
}
}

/* Sin memoria para un `new` (sin excepciones, abortaría y la consola vuelve
 * al menú HOME sin más): quien arranca el juego cede lo que pueda (la caché
 * de la ROM) y `new` lo intenta otra vez; si ya no queda nada, aborta como
 * siempre. */
static void gbn_new_handler() {
    if (ps2full_low_memory && ps2full_low_memory(1u << 20)) return;
    std::set_new_handler(nullptr);
}
extern "C" bool ps2_gbn_start(uint8_t *rdram, void (*log)(const char *)) {
    char line[200];
    auto say = [&](const char *fmt, ...) {
        if (!log) return;
        va_list ap; va_start(ap, fmt); std::vsnprintf(line, sizeof line, fmt, ap); va_end(ap); log(line);
    };
    if (gb) return true;
    std::set_new_handler(gbn_new_handler);
    const uint32_t state = ps2_gbtower_state();
    if (!state) { say("GB nativo: el GB Tower no tiene su estado cargado; sigue su emulador"); return false; }
    /* El cartucho que emula: el del Pak con el mismo título y suma global. La
     * tabla da para cada página de 4 KiB la base a la que se suma la dirección
     * GB; mientras corre la ROM de arranque la página 0 es la de esa ROM, así
     * que la cabecera (0x134) se lee con la base de la página 1, que siempre es
     * el banco 0 del cartucho. */
    const uint32_t page0 = rd(rdram, state + PAGES + 4);
    for (unsigned i = 0; i < 2; i++) {
        const uint8_t *rom, *ram; uint32_t rom_size, ram_size;
        if (!ps2_tpak_cart(i, &rom, &rom_size, &ram, &ram_size) || rom_size < 0x150 || ram_size > SRAM_MAX) continue;
        unsigned k = 0x134;
        while (k < 0x150 && rb(rdram, page0 + k) == rom[k]) k++;
        if (k < 0x150) continue;
        const uint32_t sram = find_guest_sram(rdram, state, ram, ram_size);
        /* Con dos cartuchos del mismo juego (P1 y P2) el título no basta: el
         * de la torre es el de la SRAM que coincide. */
        if (!sram) { say("GB nativo: la SRAM del GB Tower no coincide con la del Pak %u", i + 1); continue; }
        /* Como el GB Tower: los cartuchos con Super Game Boy (cabecera 0x146 = 3
         * y licencia 0x33) muestran su borde. Los que también son de GBC
         * (Amarillo, Oro, Plata) se juegan en GBC con sus colores, como la
         * torre, y el borde se toma antes de una Game Boy + Super Game Boy que
         * arranca el cartucho sin mostrarse (en GBC no lo envían). Los de solo
         * Game Boy (Rojo, Azul) van como Game Boy + Super Game Boy, con sus
         * colores. */
        const bool has_sgb = rom[0x146] == 0x03 && rom[0x14B] == 0x33 && rom[0x143] != 0xC0;
        const bool sgb = has_sgb && !(rom[0x143] & 0x80);
        ps2_sgb_clear();
        border_at = 0; frames_run = 0; shown_version = 0; fade_left = 0;
        border_expected = has_sgb;
        if (has_sgb && !sgb) border_from_sgb(rom, rom_size, ram, ram_size);
        gambatte::GB *g = gbn_take();
        g->setInputGetter(&input);
        bios_loader = nullptr; bios_bank0 = nullptr; bios_frames = 0; in_bios = false;
        g->setBootloaderGetter(bios_getter);
        if (g->load(rom, rom_size, sgb ? gambatte::GB::FORCE_DMG : 0) != 0 || g->savedata_size() != ram_size) {
            say("GB nativo: Gambatte no carga el cartucho del Pak %u", i + 1); gbn_give(g); return false;
        }
        if (bios_loader) {
            in_bios = true;
            const uint8_t *bank0; std::memcpy(&bank0, static_cast<uint8_t *>(bios_loader) + 2 * sizeof bios, sizeof bank0);
            if (bank0 && !std::memcmp(bank0, bios, 0x100)) { bios_bank0 = bank0; game_rom = rom; }
        }
        /* Colores de la GBC tal cual, como el GB Tower: la corrección de color
         * de libretro (activa por defecto) los apaga para imitar la pantalla. */
        g->setColorCorrection(false);
        /* Con Super Game Boy cada punto sale con su tono (0-3) como valor y
         * ps2_gbn_draw lo colorea con las paletas del Super Game Boy. */
        if (sgb) for (unsigned p = 0; p < 3; p++) for (unsigned c = 0; c < 4; c++) g->setDmgPaletteColor(p, c, c);
        std::memcpy(g->savedata_ptr(), ram, ram_size);
        std::memcpy(autosave_seen, ram, ram_size); autosave_quiet = 0; autosave_dirty = false;
        ps2_sgb_reset(sgb);
        ps2_gbn_frame_dirty();
        uint8_t rtc[5];
        has_rtc = g->rtcdata_size() == 8 && ps2_tpak_rtc_now(i, rtc);
        if (has_rtc) {
            const uint64_t base = (uint64_t)std::time(nullptr) - rtc_seconds(rtc);
            std::memcpy(g->rtcdata_ptr(), &base, 8);
        }
        gb = g; slot = i; guest_sram = sram; sram_bytes = ram_size;
        ring_read = ring_write = 0; acc_l = acc_r = 0; acc_n = 0; dc_primed = false; input.now = 0;
        say("GB nativo: estructura de la torre en %08X (SRAM en estructura + %X)", (unsigned)state, (unsigned)(sram - state));
        say("GB nativo: Pak %u con Gambatte (%s%s, SRAM %u bytes en %08X%s%s)", i + 1, g->isCgb() ? "CGB" : sgb ? "Super Game Boy" : "DMG",
            ps2_sgb_border_version() ? ", borde del Super Game Boy" : has_sgb ? ", SIN borde" : "",
            (unsigned)ram_size, (unsigned)sram, has_rtc ? ", reloj del cartucho" : "",
            !in_bios ? "" : bios_bank0 ? ", con la BIOS de GBC" : ", con la BIOS de GBC (sin ver su final)");
        return true;
    }
    say("GB nativo: ningun Pak tiene el cartucho que emula el GB Tower; sigue su emulador");
    return false;
}

extern "C" void ps2_gbn_frame(unsigned buttons) {
    if (!gb) return;
    input.now = buttons;
    for (;;) {
        unsigned samples = 35112;
        const long done = gb->runFor(video, 160, chunk, sizeof chunk / sizeof chunk[0], samples);
        push_audio(samples);
        if (done >= 0) break;
    }
    ps2_sgb_frame(static_cast<const uint8_t *>(gb->vram_ptr()));
    frames_run++;
    /* Fin de la BIOS: el juego escribió FF50 y Gambatte repuso su banco 0. */
    if (in_bios && bios_bank0 && !std::memcmp(bios_bank0, game_rom, 0x100)) { in_bios = false; bios_frames = frames_run; }
}

extern "C" void ps2_gbn_set_speed(unsigned mode) {
    if (mode > 2) mode = 0;
    if (mode != speed_mode) { speed_mode = mode; speed_phase = 0; }
}
extern "C" unsigned ps2_gbn_speed_frames(void) {
    static const unsigned cycle[3][3] = {{1, 1, 1}, {1, 2, 1}, {1, 2, 4}};
    static const unsigned len[3] = {1, 2, 3};
    const unsigned n = cycle[speed_mode][speed_phase % len[speed_mode]];
    speed_phase = (speed_phase + 1) % len[speed_mode];
    return n;
}

extern "C" bool ps2_gbn_set_bios(const uint8_t *data, uint32_t size) {
    bios_ok = data && size == sizeof bios;
    if (bios_ok) std::memcpy(bios, data, sizeof bios);
    return bios_ok;
}

/* El borde del Super Game Boy en lugar del marco del GB Tower, en (14,8). Como
 * en la torre (y en SameBoy), el marco que había se funde a negro en 32
 * cuadros y el borde aparece desde negro en otros 32; la pantalla de la Game
 * Boy no se toca. Después se pinta una vez en cada framebuffer. */
namespace {
enum { FRAME_PIXELS = 320 * 240, FADE = 32 };
uint16_t old_frame[FRAME_PIXELS], new_frame[FRAME_PIXELS];
struct { uint32_t framebuffer; unsigned version; } border_drawn[2];
inline uint16_t rh16(const uint8_t *m, uint32_t a) { uint16_t v; std::memcpy(&v, m + ((a & 0x7ffffeu) ^ 2u), 2); return v; }
inline bool gb_screen(unsigned x, unsigned y) { return x >= GB_X && x < GB_X + 160 && y >= GB_Y && y < GB_Y + 144; }
uint16_t darken(uint16_t c, unsigned fade) {
    const unsigned r = c >> 11, g = (c >> 6) & 31, b = (c >> 1) & 31;
    return (uint16_t)((r > fade ? r - fade : 0) << 11 | (g > fade ? g - fade : 0) << 6 | (b > fade ? b - fade : 0) << 1 | 1);
}
void put_frame(uint8_t *rdram, uint32_t framebuffer, const uint16_t *src, unsigned fade) {
    for (unsigned y = 0; y < 240; y++)
        for (unsigned x = 0; x < 320; x++)
            if (!gb_screen(x, y)) wh(rdram, framebuffer + (y * 320u + x) * 2u, darken(src[y * 320 + x], fade));
}
void bar_draw(uint8_t *rdram, uint32_t framebuffer, bool game_on);
void bar_fade(void);
void bar_dirty(void);
}
extern "C" void ps2_gbn_frame_dirty(void) { std::memset(border_drawn, 0, sizeof border_drawn); bar_dirty(); }

extern "C" void ps2_gbn_paint_border(uint8_t *rdram, uint32_t framebuffer, const uint8_t *tower_frame) {
    if (!gb || !shown_version || !framebuffer) return;
    /* La torre funde su marco al abrir y cerrar el menú y al salir: el borde
     * se oscurece lo mismo, medido en un punto del marco (bisel izquierdo)
     * frente a como estaba al entrar Gambatte. */
    unsigned fade = 0;
    if (tower_frame) {
        const uint32_t offset = (100u * 320u + 20u) * 2u;
        const uint16_t now = rh16(rdram, framebuffer + offset);
        uint16_t then; std::memcpy(&then, tower_frame + (offset ^ 2u), 2);
        for (unsigned shift : {11u, 6u, 1u}) {
            const unsigned a = (then >> shift) & 31, b = (now >> shift) & 31;
            if (a > b && a - b > fade) fade = a - b;
        }
    }
    put_frame(rdram, framebuffer, new_frame, fade);
}

/* Filtros de color de la pantalla de la Game Boy (X en el GB Tower): una
 * tabla de los 32768 colores RGBA5551 (índice = color >> 1), hecha al cambiar.
 * 0 Original; 1 Verde (Game Boy); 2 GB Color (la matriz de higan: colores menos
 * saturados, como la pantalla de la GBC); 3 GB Pocket
 * (cada color por su luminancia en la escala de 4 tonos de esa pantalla,
 * interpolada, para que los juegos de color sigan leyéndose). */
namespace {
const char *const filter_names[] = {"Original", "Verde", "GB Color", "GB Pocket"};
enum { FILTERS = sizeof filter_names / sizeof filter_names[0] };
unsigned filter;
uint16_t *filter_lut;
uint16_t rgb5551(unsigned r, unsigned g, unsigned b) { return (uint16_t)((r > 31 ? 31 : r) << 11 | (g > 31 ? 31 : g) << 6 | (b > 31 ? 31 : b) << 1 | 1u); }
void filter_build(void) {
    static const uint8_t ramps[2][4][3] = {
        {{0x0F, 0x38, 0x0F}, {0x30, 0x62, 0x30}, {0x8B, 0xAC, 0x0F}, {0x9B, 0xBC, 0x0F}},   /* Game Boy */
        {{0x18, 0x18, 0x18}, {0x4A, 0x51, 0x38}, {0x8C, 0x92, 0x6B}, {0xC5, 0xCA, 0xA4}},   /* Pocket */
    };
    if (!filter_lut && !(filter_lut = new (std::nothrow) uint16_t[32768])) return;
    for (unsigned i = 0; i < 32768; i++) {
        const unsigned r = i >> 10, g = (i >> 5) & 31, b = i & 31;
        if (filter == 2) { filter_lut[i] = rgb5551((26 * r + 4 * g + 2 * b) / 32, (24 * g + 8 * b) / 32, (6 * r + 4 * g + 22 * b) / 32); continue; }
        const uint8_t (*ramp)[3] = ramps[filter == 1 ? 0 : 1];
        const unsigned y = (r * 77 + g * 150 + b * 29) * 3;   /* 0..3*31*256 */
        const unsigned seg = y / (31 * 256) >= 3 ? 2 : y / (31 * 256), f = y - seg * 31 * 256;   /* f de 31*256 */
        unsigned c[3];
        for (unsigned k = 0; k < 3; k++)
            c[k] = (ramp[seg][k] * (31 * 256 - f) + ramp[seg + 1][k] * f) / (31 * 256) >> 3;
        filter_lut[i] = rgb5551(c[0], c[1], c[2]);
    }
}
inline uint16_t filtered(uint16_t c) { return filter && filter_lut ? filter_lut[(c >> 1) & 0x7FFF] : c; }
}
extern "C" const char *ps2_gbn_next_filter(void) {
    filter = (filter + 1) % FILTERS;
    if (filter) filter_build();
    return filter_names[filter];
}

extern "C" void ps2_gbn_draw(uint8_t *rdram, uint32_t framebuffer) {
    /* El borde se ve cuando el juego lo manda: al llegar (Super Game Boy) o en
     * el cuadro en que lo mandó el arranque aparte (cartuchos de GBC). */
    /* Con la BIOS de GBC el juego (y su borde) empieza cuando ella acaba. */
    const bool game_on = !in_bios || !bios_bank0;
    const unsigned version = border_held || !game_on ? 0
                           : ps2_sgb_enabled() || frames_run >= border_at + bios_frames ? ps2_sgb_border_version() : 0;
    if (version != shown_version) {
        shown_version = version;
        for (unsigned i = 0; i < FRAME_PIXELS; i++) old_frame[i] = rh16(rdram, framebuffer + i * 2u);
        for (unsigned i = 0; i < FRAME_PIXELS; i++) new_frame[i] = 1;   /* negro fuera del borde */
        ps2_sgb_draw_border([](void *, unsigned x, unsigned y, uint16_t color) {
            new_frame[(y + BORDER_Y) * 320 + x + BORDER_X] = color;
        }, nullptr);
        fade_left = 2 * FADE;
        std::memset(border_drawn, 0, sizeof border_drawn);
        if (version) bar_fade();   /* la barra de la torre se funde con el marco */
    }
    if (fade_left) {
        fade_left--;
        if (fade_left >= FADE) put_frame(rdram, framebuffer, old_frame, 2 * FADE - fade_left);
        else put_frame(rdram, framebuffer, new_frame, fade_left);
    } else if (shown_version) {
        unsigned i = border_drawn[0].framebuffer == framebuffer ? 0 : border_drawn[1].framebuffer == framebuffer ? 1
                   : border_drawn[0].version <= border_drawn[1].version ? 0 : 1;
        if (border_drawn[i].framebuffer != framebuffer || border_drawn[i].version != shown_version) {
            put_frame(rdram, framebuffer, new_frame, 0);
            border_drawn[i].framebuffer = framebuffer;
            border_drawn[i].version = shown_version;
        }
    }
    bar_draw(rdram, framebuffer, game_on);
    if (ps2_sgb_enabled()) {
        /* MASK_EN congelada: se sigue mostrando la última imagen. */
        static uint8_t shown[160 * 144];
        if (ps2_sgb_mask() != PS2_SGB_MASK_FREEZE)
            for (unsigned i = 0; i < 160 * 144; i++) shown[i] = (uint8_t)(video[i] & 3);
        for (uint32_t y = 0; y < 144; y++) {
            const uint32_t row = framebuffer + ((y + GB_Y) * 320u + GB_X) * 2u;
            for (uint32_t x = 0; x < 160; x++) wh(rdram, row + x * 2u, filtered(ps2_sgb_color(x, y, shown[y * 160 + x])));
        }
        return;
    }
    for (uint32_t y = 0; y < 144; y++) {
        const uint32_t row = framebuffer + ((y + GB_Y) * 320u + GB_X) * 2u;
        const gambatte::video_pixel_t *src = video + y * 160;
        for (uint32_t x = 0; x < 160; x++) {
            const unsigned p = src[x];
#if defined(VIDEO_RGB565)
            const uint16_t out = (uint16_t)((p >> 11) << 11 | ((p >> 6) & 31u) << 6 | (p & 31u) << 1 | 1u);
#else
            const uint16_t out = (uint16_t)(((p >> 19) & 31u) << 11 | ((p >> 11) & 31u) << 6 | ((p >> 3) & 31u) << 1 | 1u);
#endif
            wh(rdram, row + x * 2u, filtered(out));
        }
    }
}

/* Las barras del GB Tower bajo la pantalla, medidas en su imagen: mientras
 * carga, "Cargando..." en las filas 193-208 (x 78-206), encima del rótulo GAME
 * BOY; luego "a Menú" en las 209-223 (x 110-174; "to Menu" en inglés, x 107-178: se toma 96-189), encima del logotipo. Se
 * guarda la franja 193-223 vista con la primera y, cuando aparece la segunda,
 * su zona se repinta con lo guardado: el marco queda sin ninguna barra.
 *
 * En el arranque directo, la barra "Cargando..." baja una fila cada cuadro de
 * la torre hasta las filas 207-223 y, en el cuadro siguiente, pasa a ser
 * "a Menú" (más ancha si hay velocidades). Se vigila la bajada (bar_track) y
 * se compone la barra ya abajo (bar): la última imagen de la barra bajando,
 * movida a su sitio, sobre el marco de la primera imagen con la barra abajo.
 * Esa barra se queda en el marco al parar la N64 y hasta el fundido al borde
 * del Super Game Boy; sin borde (Cristal) se quita al acabar la ROM de arranque
 * de Gambatte, como la torre la quita al acabar la suya (clean_band). */
namespace {
enum { BAND_X0 = 70, BAND_X1 = 230, BAND_Y0 = 193, BAND_Y1 = 224, BAND_W = BAND_X1 - BAND_X0, BAND_PIXELS = (BAND_Y1 - BAND_Y0) * BAND_W,
       LOAD_X0 = 78, LOAD_X1 = 207, LOAD_Y1 = 209, MENU_X0 = 96, MENU_X1 = 190, MENU_Y0 = 209,
       LOW_H = 17, LOW_Y0 = BAND_Y1 - LOW_H };
uint16_t band[BAND_PIXELS];
bool band_saved;
inline uint16_t rh(const uint8_t *m, uint32_t a) { uint16_t v; std::memcpy(&v, m + ((a & 0x7ffffeu) ^ 2u), 2); return v; }
inline uint32_t px(uint32_t fb, unsigned x, unsigned y) { return fb + (y * 320u + x) * 2u; }
inline uint16_t &saved(unsigned x, unsigned y) { return band[(y - BAND_Y0) * BAND_W + x - BAND_X0]; }
inline unsigned at(unsigned x, unsigned y) { return (y - BAND_Y0) * BAND_W + x - BAND_X0; }
/* Píxeles del rectángulo distintos de la franja guardada. */
unsigned changed(const uint8_t *m, uint32_t fb, unsigned x0, unsigned x1, unsigned y0, unsigned y1) {
    unsigned n = 0;
    for (unsigned y = y0; y < y1; y++)
        for (unsigned x = x0; x < x1; x++) n += rh(m, px(fb, x, y)) != saved(x, y);
    return n;
}
uint32_t top_sum;   /* las 40 primeras filas cuando se guardó: otra pantalla si cambian */
unsigned top_stable;   /* llamadas seguidas con esas filas iguales (fundido acabado) */
uint32_t top_of(const uint8_t *m, uint32_t fb) {
    uint32_t h = 2166136261u;
    for (unsigned i = 0; i < 320 * 40; i++) h = (h ^ rh(m, fb + i * 2u)) * 16777619u;
    return h;
}
void save_band(const uint8_t *m, uint32_t fb) {
    for (unsigned y = BAND_Y0; y < BAND_Y1; y++)
        for (unsigned x = BAND_X0; x < BAND_X1; x++) saved(x, y) = rh(m, px(fb, x, y));
    top_sum = top_of(m, fb);
    band_saved = true;
}

/* La barra que baja: cand es la última imagen de la franja con "Cargando..."
 * bajando, con el borde de abajo de la barra en la fila cand_bottom (-1:
 * ninguna aún) y sus columnas en [bar_x0, bar_x1). */
uint16_t cand[BAND_PIXELS], bar[BAND_PIXELS], clean_band[BAND_PIXELS];
int cand_bottom = -1;
unsigned bar_x0, bar_x1;
bool bar_ready;
enum { BAR_NONE, BAR_KEPT, BAR_GONE } bar_mode;   /* tras parar la N64 */
uint32_t bar_cleaned[2];   /* framebuffers ya sin la barra (BAR_GONE) */

/* La última fila (desde LOAD_Y1) en que la imagen difiere de la franja
 * guardada, o -1. */
int bottom_of(const uint8_t *m, uint32_t fb) {
    for (int y = BAND_Y1 - 1; y >= LOAD_Y1; y--)
        for (unsigned x = LOAD_X0; x < LOAD_X1; x++)
            if (rh(m, px(fb, x, (unsigned)y)) != saved(x, (unsigned)y)) return y;
    return -1;
}
/* Píxeles de la barra de cand distintos en la imagen, bajada shift filas. */
unsigned cand_mismatch(const uint8_t *m, uint32_t fb, unsigned shift) {
    unsigned n = 0;
    for (unsigned y = (unsigned)cand_bottom + 1 - LOW_H; y <= (unsigned)cand_bottom; y++)
        for (unsigned x = bar_x0; x < bar_x1; x++) n += rh(m, px(fb, x, y + shift)) != cand[at(x, y)];
    return n;
}
void take_cand(const uint8_t *m, uint32_t fb, int bottom) {
    for (unsigned y = BAND_Y0; y < BAND_Y1; y++)
        for (unsigned x = BAND_X0; x < BAND_X1; x++) cand[at(x, y)] = rh(m, px(fb, x, y));
    cand_bottom = bottom;
    /* Columnas de la barra: las que difieren de lo guardado bajo la fila LOAD_Y1. */
    bar_x0 = LOAD_X1; bar_x1 = LOAD_X0;
    for (unsigned y = LOAD_Y1; y <= (unsigned)bottom; y++)
        for (unsigned x = LOAD_X0; x < LOAD_X1; x++)
            if (cand[at(x, y)] != saved(x, y)) { if (x < bar_x0) bar_x0 = x; if (x + 1 > bar_x1) bar_x1 = x + 1; }
}
/* fb tiene la barra abajo (la de carga ya en su sitio, o la siguiente). */
void compose(const uint8_t *m, uint32_t fb) {
    const unsigned shift = (unsigned)(BAND_Y1 - 1 - cand_bottom);
    for (unsigned y = BAND_Y0; y < BAND_Y1; y++)
        for (unsigned x = BAND_X0; x < BAND_X1; x++) bar[at(x, y)] = clean_band[at(x, y)] = rh(m, px(fb, x, y));
    for (unsigned y = LOW_Y0; y < BAND_Y1; y++)
        for (unsigned x = LOAD_X0; x < LOAD_X1; x++) {
            const bool in_bar = x >= bar_x0 && x < bar_x1;
            /* Fuera de las columnas de la barra lo guardado está limpio en todas
             * las filas; dentro, desde LOAD_Y1 (la barra de carga estaba arriba). */
            clean_band[at(x, y)] = in_bar && y < LOAD_Y1 ? saved(bar_x0 - 1, y) : saved(x, y);
            bar[at(x, y)] = in_bar ? cand[at(x, y - shift)] : clean_band[at(x, y)];
        }
    bar_ready = true;
}
/* Una imagen de la torre con la franja guardada y la pantalla quieta. */
void bar_track(const uint8_t *m, uint32_t fb) {
    if (bar_ready) return;
    const int bottom = bottom_of(m, fb);
    if (bottom < 0) return;
    if (cand_bottom < 0) {
        /* Ya abajo sin haberla visto bajar: no es la de carga (Rojo, Azul). */
        if (bottom < BAND_Y1 - 1) take_cand(m, fb, bottom);
        return;
    }
    if (bottom < cand_bottom) return;
    /* La misma barra, más abajo (los iconos se animan: se tolera un cuarto). */
    const bool same = cand_mismatch(m, fb, (unsigned)(bottom - cand_bottom)) <= (bar_x1 - bar_x0) * LOW_H / 4;
    if (same) take_cand(m, fb, bottom);
    if (bottom == BAND_Y1 - 1) compose(m, fb);
}
void paint_band(uint8_t *m, uint32_t fb, const uint16_t *src) {
    for (unsigned y = BAND_Y0; y < BAND_Y1; y++)
        for (unsigned x = BAND_X0; x < BAND_X1; x++) wh(m, px(fb, x, y), src[at(x, y)]);
}
void bar_dirty(void) { bar_cleaned[0] = bar_cleaned[1] = 0; }
void bar_fade(void) { if (bar_mode == BAR_KEPT) bar_mode = BAR_GONE; }
/* Cada imagen de Gambatte tras parar la N64: sin borde que llegue, la barra
 * se va al acabar la ROM de arranque (o, si el borde no llega en 5 s, igual);
 * ya quitada, se repinta el marco limpio una vez en cada framebuffer (vuelve
 * con el marco guardado tras el menú de la torre). */
void bar_draw(uint8_t *rdram, uint32_t framebuffer, bool game_on) {
    if (bar_mode == BAR_KEPT && game_on && (!border_expected || frames_run >= bios_frames + 300)) bar_mode = BAR_GONE;
    if (bar_mode != BAR_GONE || shown_version || fade_left || !framebuffer) return;
    if (bar_cleaned[0] == framebuffer || bar_cleaned[1] == framebuffer) return;
    paint_band(rdram, framebuffer, clean_band);
    bar_cleaned[bar_cleaned[0] ? 1 : 0] = framebuffer;
}
}
extern "C" void ps2_gbn_frame_reset(void) {
    band_saved = false; top_stable = 0;
    cand_bottom = -1; bar_ready = false; bar_mode = BAR_NONE; bar_dirty();
}
extern "C" unsigned ps2_gbn_frame_stable(void) { return top_stable; }
extern "C" bool ps2_gbn_frame_watch(const uint8_t *rdram, uint32_t fb) {
    if (!fb) return false;
    if (!band_saved) { save_band(rdram, fb); return false; }
    /* "Cargando..." baja (medio segundo) y queda como "a Menú" un segundo antes
     * de que la torre cambie de marco (el borde de Super Game Boy en Amarillo).
     * Listo cuando han cambiado las dos barras y nada fuera de ellas. Lo guardado
     * se renueva con otra pantalla (cambian las filas de arriba) o mientras el
     * logotipo sigue igual (iconos animados de la barra), no a media bajada. */
    if (top_of(rdram, fb) != top_sum) { save_band(rdram, fb); top_stable = 0; return false; }
    top_stable++;
    bar_track(rdram, fb);
    if (bar_ready) return true;   /* la barra de carga, abajo: se queda (ps2_gbn_frame_clean) */
    const unsigned load = changed(rdram, fb, LOAD_X0, LOAD_X1, BAND_Y0, LOAD_Y1);
    const unsigned menu = changed(rdram, fb, MENU_X0, MENU_X1, MENU_Y0, BAND_Y1);
    const unsigned outside = changed(rdram, fb, BAND_X0, LOAD_X0, BAND_Y0, BAND_Y1) + changed(rdram, fb, LOAD_X1, BAND_X1, BAND_Y0, BAND_Y1) +
                             changed(rdram, fb, LOAD_X0, MENU_X0, MENU_Y0, BAND_Y1) + changed(rdram, fb, MENU_X1, LOAD_X1, MENU_Y0, BAND_Y1);
    if (!outside && load > (LOAD_X1 - LOAD_X0) * (LOAD_Y1 - BAND_Y0) / 4 && menu > (MENU_X1 - MENU_X0) * (BAND_Y1 - MENU_Y0) / 4) return true;
    if (!menu && cand_bottom < 0) save_band(rdram, fb);
    return false;
}
extern "C" void ps2_gbn_frame_clean(uint8_t *rdram, uint32_t fb) {
    if (!band_saved) return;
    /* Arranque directo con la bajada vista: la barra de carga, abajo, hasta el
     * borde o el fin de la ROM de arranque (bar_draw); después, sin barra. */
    if (bar_ready) {
        if (bar_mode == BAR_NONE) bar_mode = BAR_KEPT;
        paint_band(rdram, fb, bar_mode == BAR_KEPT ? bar : clean_band);
        return;
    }
    /* El borde de arriba de "a Menú" pisa la fila 208, que en la de carga
     * también estaba tapada: es el filo del marco, del mismo color a su lado. */
    const uint16_t edge = rh(rdram, px(fb, MENU_X0 - 1, MENU_Y0 - 1));
    for (unsigned x = MENU_X0; x < MENU_X1; x++) wh(rdram, px(fb, x, MENU_Y0 - 1), edge);
    for (unsigned y = MENU_Y0; y < BAND_Y1; y++)
        for (unsigned x = MENU_X0; x < MENU_X1; x++) wh(rdram, px(fb, x, y), saved(x, y));
}
extern "C" unsigned ps2_gbn_audio_pending(void) { return (ring_write - ring_read) & (AUDIO_RING - 1); }
extern "C" unsigned ps2_gbn_audio(int16_t *out, unsigned max) {
    unsigned n = 0;
    while (n < max && ring_read != ring_write) {
        out[n * 2] = ring[ring_read * 2]; out[n * 2 + 1] = ring[ring_read * 2 + 1];
        ring_read = (ring_read + 1) & (AUDIO_RING - 1); n++;
    }
    return n;
}

/* Lo que el juego guarda va al Pak (y de ahí a la VC) sin esperar a salir con
 * C arriba: al cerrar con HOME se perdía. Un guardado cambia los
 * bancos 1-3 de la SRAM (el 0 es memoria de trabajo de Oro/Plata y cambia
 * siempre) a lo largo de varios cuadros: se pasa cuando llevan 60 llamadas
 * (un segundo) quietos. */
extern "C" bool ps2_gbn_autosave(uint8_t *rdram) {
    if (!gb || sram_bytes <= 0x2000u) return false;
    const uint8_t *sram = static_cast<const uint8_t *>(gb->savedata_ptr());
    if (std::memcmp(sram + 0x2000, autosave_seen + 0x2000, sram_bytes - 0x2000u)) {
        std::memcpy(autosave_seen, sram, sram_bytes); autosave_quiet = 0; autosave_dirty = true;
        return false;
    }
    if (!autosave_dirty || ++autosave_quiet < 60) return false;
    autosave_dirty = false;
    return ps2_gbn_sync(rdram);
}

extern "C" bool ps2_gbn_finish(uint8_t *rdram) {
    const bool ok = ps2_gbn_sync(rdram);
    ps2_gbn_drop();
    return ok;
}
extern "C" void ps2_gbn_drop(void) {
    gbn_give(gb); gb = nullptr;   /* se queda para la próxima visita */
    border_held = false; hold_pc_saved = false;
    /* ps2_gbt_cpu_paused sigue: lo quita el bucle principal al cerrarse la torre. */
}

/* Arranque directo (ps2_gbnative.h). El estado de la torre (sección 276 +
 * 0x2FC54) vale 6 mientras muestra "Loading..."; en ese estado, cada cuadro
 * mira si el PC guardado de su CPU GB (estructura + 0x53F4) es 0x0100 y, si lo
 * es, baja la barra (~32 cuadros) y pasa al estado 0. Con la CPU en pausa la
 * porción de cuadro en curso aún puede guardar su PC tras la primera llamada:
 * cada llamada aparta el que haya si no es 0x0100. */
enum { GBT_STATE_VAR = 0x2F994 /* JP (USA 0x2FC54) */, GBT_STATE_LOADING = 6, GBT_PC = 0x53F4 };
extern "C" bool ps2_gbn_tower_hold(uint8_t *rdram, bool finish_loading) {
    ps2_gbt_cpu_paused = true;
    const uint32_t st = ps2_gbtower_state(), base = ps2full_section_base(276);
    if (!st || !base) return false;
    const uint16_t pc = rh16(rdram, st + GBT_PC);
    if (finish_loading && pc != 0x0100) { hold_pc = pc; hold_pc_saved = true; wh(rdram, st + GBT_PC, 0x0100); }
    return rd(rdram, base + GBT_STATE_VAR) == GBT_STATE_LOADING;
}
extern "C" void ps2_gbn_tower_release(uint8_t *rdram) {
    const uint32_t st = ps2_gbtower_state();
    if (st && hold_pc_saved) wh(rdram, st + GBT_PC, hold_pc);
    hold_pc_saved = false;
    /* Su pantalla de Game Boy se quedó en el logo de la ROM de arranque, y se ve
     * detrás de su menú (C arriba, semitransparente) y al abrirlo y cerrarlo:
     * su VRAM (0x8000-0x9FFF, páginas 8 y 9 de su tabla) a cero, pantalla lisa. */
    if (st)
        for (uint32_t page = 8; page < 10; page++) {
            const uint32_t at = rd(rdram, st + PAGES + page * 4u) + page * 0x1000u;
            if (at - 0x80000000u > 0x800000u - 0x1000u) continue;
            for (uint32_t i = 0; i < 0x1000u; i++) wb(rdram, at + i, 0);
        }
    /* La CPU GB de la torre sigue en pausa hasta que la torre se cierre
     * (ps2_gbt_cpu_paused, que quita el bucle principal): su ROM de arranque
     * se quedó a medias pero la torre ya dio la carga por acabada, y al seguir
     * desde ahí, al volver de Gambatte (C arriba), Stadium avisaba
     * de que la partida estaba dañada (módulo 74; reproducido en el PC con
     * Amarillo). En pausa no pasa, y su menú (C arriba: Continuar, Salir) no
     * necesita la CPU. */
}
extern "C" void ps2_gbn_hold_border(bool hold) { border_held = hold; }
extern "C" bool ps2_gbn_sync(uint8_t *rdram) {
    if (!gb) return false;
    const uint8_t *sram = (const uint8_t *)gb->savedata_ptr();
    uint8_t rtc[5];
    if (has_rtc) {
        uint64_t base; std::memcpy(&base, gb->rtcdata_ptr(), 8);
        rtc_bytes((uint64_t)std::time(nullptr) - base, rtc);
    }
    /* El GB Tower guardará al salir lo que tiene en la RDRAM: la partida de aquí. */
    for (uint32_t i = 0; i < sram_bytes; i++) wb(rdram, guest_sram + i, sram[i]);
    if (has_rtc) ps2_gbtower_rtc_set(rtc);
    return ps2_tpak_cart_store(slot, sram, sram_bytes, has_rtc ? rtc : nullptr);
}
