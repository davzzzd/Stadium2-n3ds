/* Menú del Transfer Pak (ps2_tpak_menu.h), traído de Stadium 1
 * (psr_transferpak_3ds.c y psr_tpak_menu.h) sobre el backend de Stadium 2
 * (ps2_transferpak.c), que valida cartuchos y partidas y guarda.
 *
 * Las dos pantallas se componen en búferes BGR8 (psr_tpak_ui.h) y se copian
 * de una vez al formato que tenga cada pantalla: la inferior sigue siendo la
 * consola de texto (RGB565), que el GB Tower usa también para su imagen. */
#include <3ds.h>
#include <dirent.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include "ps2_tpak_menu.h"
#include "psr_gbcart.h"
#include "ps2_vc.h"
#include "../ps2_rom_check.h"
#include "ps2_transferpak.h"
#include "gfx/psr_gfx.h"
#include "gfx/psr_video.h"
#include "ps2_menu_sounds.h"
#include "../ps2_net.h"
#include "../ps2_netstate.h"
#include "../../tools/lobby/ps2_lobby.h"

#define MAX_ROMS 32
#define MAX_VCS 16
#define MAX_PICKS 3   /* partidas VC de un mismo juego entre las que se elige (Y) */
#define SLOTS 2

void (*ps2_menu_saves_hold)(bool hold);
bool (*ps2_menu_game_ready)(void);
void (*ps2_menu_pause_hook)(void);
void (*ps2_menu_top_claim)(void);
void (*ps2_menu_config_ready)(void);
void (*ps2_menu_debug_log_hook)(bool on);
bool (*ps2_menu_gb_native)(void);
static bool gb_native(void) { return ps2_menu_gb_native && ps2_menu_gb_native(); }
unsigned (*ps2_menu_gb_speed)(void);
unsigned (*ps2_menu_gb_speed_top)(void);
void (*ps2_menu_gb_tap_menu)(void);
int (*ps2_menu_gb_ready_ms)(void);
void (*ps2_menu_gb_set_speed)(unsigned speed);
static Ps2TpakLog s_log;
static char s_dir[256];
static void logf_(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void logf_(const char *fmt, ...) {
    if (!s_log) return;
    char line[512];
    va_list ap; va_start(ap, fmt); vsnprintf(line, sizeof line, fmt, ap); va_end(ap);
    s_log(line);
}

/* El juego de cada tarjeta, 0..5, o -1. */
static int game_index(int game) {
    switch (game) {
    case PSR_GB_RED: return 0; case PSR_GB_BLUE: return 1; case PSR_GB_YELLOW: return 2;
    case PSR_GB_GOLD: return 3; case PSR_GB_SILVER: return 4; case PSR_GB_CRYSTAL: return 5;
    default: return -1;
    }
}
static const int game_ids[6] = { PSR_GB_RED, PSR_GB_BLUE, PSR_GB_YELLOW, PSR_GB_GOLD, PSR_GB_SILVER, PSR_GB_CRYSTAL };

/* ---- Estado ---------------------------------------------------------------- */

/* save: su .sav de la SD (ps2_tpak_sd_save_path); sav, si existía al buscar. */
typedef struct { char path[256]; char name[48]; PsrGbInfo info; char save[256]; bool sav; } RomEntry;
/* Una partida de la Consola Virtual. Las inyectadas (otro ID de título) se
 * reconocen por la ROM de su RomFS, que tiene que ser inglesa. */
typedef struct {
    uint64_t title;
    int game;                /* 0..5 */
    bool injected;
    PsrGbInfo rom;           /* la ROM de la RomFS, solo en las inyectadas */
    char trainer[12];
    unsigned trainer_id;
    bool female;             /* Cristal con Kris */
} VcEntry;
static bool s_menu, s_redraw, s_prelaunch = true, s_started, s_options, s_fading, s_fade_to_black;
static bool s_home = true;     /* la pestaña del reloj, la pantalla principal del Pokégear */
/* Las partidas VC se escriben siempre en la VC (ya no hay opción para
 * dejarlas solo en la SD). */
static const bool s_writeback = true;
/* Arrancar sin el menú (Options, Auto start; quick=1 en transferpak.cfg). */
static bool s_quick;
static bool s_debug_log;   /* DEBUG LOG: registros detallados en la SD */
static bool s_screen_full = true;
static int s_language = PS2_LANG_EN;   /* PS2_LANG_*: la ROM de cada idioma */
/* El idioma que se ve en Opciones (las flechas) hasta confirmarlo con A, y si
 * se está preparando la ROM del que se confirmó. */
static int s_lang_pick = -1;
static bool s_lang_changing;
static const char *const s_lang_roms[PS2_LANG_COUNT] = PS2_LANG_ROMS;
static const char *const s_lang_codes[PS2_LANG_COUNT] = PS2_LANG_CODES;
static bool s_bottom_off;      /* ZR apagó la retroiluminación inferior */
static void bottom_power(bool on);
static bool s_start_pending;   /* Start game pulsado con la ROM aún cargándose */
static unsigned s_gb_speed_top;   /* la más alta desbloqueada en la Torre GB (gb_bar_key) */
static bool s_quick_boot;      /* Auto start: el juego empieza sin enseñar el menú */
static bool s_ptmu, s_mcuhwc;  /* la batería de la consola en el reloj del menú */
/* Dos Transfer Paks (P1 y P2) desde el mismo carrusel: s_slot es el Pak del
 * que se habla con el cartucho del centro (el que lo tiene, o al que A lo
 * conectaría), lo pone slot_follow. El carrusel es uno: s_selected[0]. */
static unsigned s_slot;
static int s_selected[SLOTS] = {0, 0};
static Ps2TpakInfo s_info[SLOTS];
static char s_status[64];
static uint64_t s_status_until, s_status_on_show_ms, s_fade_started, s_press_until, s_last_draw;
static int s_nav_focus = 1, s_option_focus, s_nav_direction, s_pressed_button;
static uint64_t s_nav_repeat_at;
static bool s_touching;
static int s_touch_x, s_touch_y, s_touch_last_x, s_touch_last_y;
#define s_selected_game (s_selected[0])

/* La búsqueda publica bajo s_scan_lock. */
static LightLock s_scan_lock;
static RomEntry s_roms[MAX_ROMS];
static unsigned s_nroms;
static VcEntry s_vcs[MAX_VCS];
static unsigned s_nvcs;
static int s_pick[6];        /* la partida VC elegida de cada juego (Y) */
static volatile int s_scan_state;   /* 0 nunca, 1 en marcha, 2 terminada */
static volatile bool s_scan_cancel, s_scan_cancelled;
static bool s_scan_applied, s_connect_pending, s_connecting;
static Thread s_scan_thread;

static void set_status(const char *text) {
    snprintf(s_status, sizeof s_status, "%s", text);
    s_status_until = (!strcmp(text, "Connected as P1.") || !strcmp(text, "Connected as P2.") ||
                      !strcmp(text, "P1 removed.") || !strcmp(text, "P2 removed.") ||
                      !strcmp(text, "ROM and save found.")) ? osGetTime() + 2000u : 0;
    s_status_on_show_ms = 0;
    /* Durante el juego cada mensaje es una burbuja de 3 s desde que se ve. */
    if (!s_prelaunch && text[0]) { s_status_until = 0; s_status_on_show_ms = 3000u; }
    s_redraw = true;
}
static void refresh_info(void) {
    for (unsigned i = 0; i < SLOTS; ++i) ps2_tpak_info(i, &s_info[i]);
}
static const char *base_name(const char *path) {
    const char *slash = strrchr(path, '/');
    return slash ? slash + 1 : path;
}

/* ---- Sonidos del menú: canal 1 de NDSP, el juego usa el 0 ------------------
 * ps2_menu_sounds.h (port/tools/prepare_menu_sounds.py): MOVE al mover el
 * cursor (pestañas, opciones, L/R) y al abrir el teclado, CAROUSEL al mover el
 * carrusel, PRESS al confirmar (A, START, entrar, cambiar de idioma,
 * enviar), BACK con lo de B (volver, cancelar, cerrar, retirar un cartucho,
 * salir de la sala), KEY en las teclas del teclado del chat, KEY_DEL al borrar,
 * con las mayúsculas y en los dos botones de la barra (enviar, cerrar) y
 * DENIED en un error. */

/* Canales 2 a 5 de NDSP: el 0 es el del juego y el 1 el del GB Tower nativo
 * (en el 1, cada sonido del menú reiniciaba el canal con su frecuencia y
 * vaciaba la cola de la Game Boy: al volver, Gambatte iba acelerado). Cada
 * sonido va al siguiente canal y el anterior acaba solo: cortarlo a media
 * onda (cursor rápido) sonaba como un clic. */
enum { UI_PRESS, UI_DENIED, UI_MOVE, UI_CAROUSEL, UI_KEY, UI_KEY_DEL, UI_BACK, UI_SOUNDS, UI_CHANNEL = 2, UI_VOICES = 4 };
static const struct { const int16_t *pcm; unsigned frames, rate; } ui_source[UI_SOUNDS] = {
    {ps2_snd_press, PS2_SND_PRESS_FRAMES, PS2_SND_PRESS_RATE},
    {ps2_snd_denied, PS2_SND_DENIED_FRAMES, PS2_SND_DENIED_RATE},
    {ps2_snd_move, PS2_SND_MOVE_FRAMES, PS2_SND_MOVE_RATE},
    {ps2_snd_carousel, PS2_SND_CAROUSEL_FRAMES, PS2_SND_CAROUSEL_RATE},
    {ps2_snd_key, PS2_SND_KEY_FRAMES, PS2_SND_KEY_RATE},
    {ps2_snd_key_del, PS2_SND_KEY_DEL_FRAMES, PS2_SND_KEY_DEL_RATE},
    {ps2_snd_back, PS2_SND_BACK_FRAMES, PS2_SND_BACK_RATE},
};
static int16_t *ui_samples[UI_SOUNDS];
static ndspWaveBuf ui_wave[UI_VOICES];
static unsigned ui_next;
static bool ui_sound_ok;
static void ui_sounds_init(void) {
    if (R_FAILED(ndspInit())) return;
    ui_sound_ok = true;
    for (unsigned i = 0; i < UI_SOUNDS; ++i) {
        const size_t bytes = ui_source[i].frames * 2u * sizeof(int16_t);
        ui_samples[i] = linearAlloc(bytes);
        if (!ui_samples[i]) continue;
        memcpy(ui_samples[i], ui_source[i].pcm, bytes);
        DSP_FlushDataCache(ui_samples[i], bytes);
    }
    for (int c = UI_CHANNEL; c < UI_CHANNEL + UI_VOICES; ++c) {
        ndspChnReset(c);
        ndspChnSetInterp(c, NDSP_INTERP_LINEAR);
        ndspChnSetFormat(c, NDSP_FORMAT_STEREO_PCM16);
        /* -5 dB (10^(-5/20)): los sonidos chiptune suenan muy fuertes al lado del juego. */
        float mix[12] = {0}; mix[0] = mix[1] = 0.562f; ndspChnSetMix(c, mix);
    }
}
static void ui_sound(unsigned sound) {
    if (!ui_sound_ok || sound >= UI_SOUNDS || !ui_samples[sound]) return;
    /* El canal más antiguo: con cuatro, lo que se corta ya está casi en silencio. */
    const unsigned v = ui_next; ui_next = (ui_next + 1u) % UI_VOICES;
    const int ch = UI_CHANNEL + (int)v;
    ndspChnWaveBufClear(ch);
    ndspChnSetRate(ch, (float)ui_source[sound].rate);
    ndspWaveBuf *wave = &ui_wave[v];
    memset(wave, 0, sizeof *wave);
    wave->data_vaddr = ui_samples[sound];
    wave->nsamples = ui_source[sound].frames;
    ndspChnWaveBufAdd(ch, wave);
}
/* Un error del Transfer Pak: el aviso y su sonido. */
static void set_status(const char *text);
static void deny(const char *text) { set_status(text); ui_sound(UI_DENIED); }

/* ---- Dibujo ---------------------------------------------------------------- */

#include "ps2_tpak_view.h"
#include "ps2_online_view.h"
/* Multiplayer (ps2_tpak_menu.h, ps2_net_view.h): la pestaña, lo elegido (en
 * transferpak.cfg), la lista de salas y la conexión, que main_3ds.c hace paso
 * a paso con ps2_menu_net. */
Ps2MenuNet ps2_menu_net;
static bool s_net_tab, s_net_connected, s_net_ip_tried;
/* La red solo se abre con "Enable" (y se cierra con
 * "Disable"): hasta entonces el port no inicia soc:u ni habla con nadie.
 * Cada arranque empieza sin red. */
static bool s_net_online;
static bool s_room_info;   /* Rooms: la ficha de la sala elegida (A la abre, B la cierra) */
/* Animaciones de Netplay: cuándo cambió cada cosa (menu_view lo detecta). */
enum { NET_ANIM_ENTER_MS = 760,   /* la carga de Rooms (450) y la cascada */ NET_ANIM_CURSOR_MS = 120, NET_ANIM_INFO_OPEN_MS = 180, NET_ANIM_INFO_CLOSE_MS = 140,
       NET_ANIM_CARD_MS = 220, NET_ANIM_ONLINE_MS = 260 };
static uint64_t s_anim_enter_at, s_anim_cursor_at, s_anim_info_at, s_anim_card_at, s_anim_online_at;
/* A y B no actúan en el acto: lo pulsado se ilumina (y las franjas de los
 * bordes salen) y luego se llama a s_flash_fn. s_exit_at: desde cuándo salen
 * las franjas (0: no salen). */
static void (*s_flash_fn)(void);
static uint64_t s_flash_at, s_exit_at;
static unsigned s_exit_ms;
static bool s_anim_from_net;   /* se llegó a la pantalla desde otra de Netplay */
enum { NET_BANDS_MS = 180, NET_EXIT_MS = 150, NET_HOME_OUT_MS = 170, NET_BLACK_MS = 500,
       /* Al entrar en Rooms, Host o Join, la misma pausa con solo el fondo, para que
        * la entrada dure lo que la vuelta (salida 150 + pausa 500 + franjas 180 = 830):
        * destello 120 + salida del inicio 170 + esta pausa + franjas 180. */
       NET_ENTER_PAUSE_MS = 360 };
/* Al volver con B, la pantalla inferior se queda con solo el fondo medio segundo
 * (sin restos de la anterior) y luego entra el inicio. */
static uint64_t s_black_until;
static int s_anim_screen_key = -1, s_anim_cursor_target = -1, s_anim_card_shown = -1, s_anim_card_prev = -1;
static float s_anim_cursor_from;
static bool s_anim_info_shown, s_anim_online_shown;
/* Los relojes se marcan con `now | 1` (0 = sin marcar), que puede ser now + 1:
 * lo transcurrido nunca es negativo. */
static uint64_t net_since(uint64_t now, uint64_t at) { return now > at ? now - at : 0u; }
static float net_anim_t(uint64_t now, uint64_t at, unsigned ms) {
    if (!at || net_since(now, at) >= ms) return 1.0f;
    return (float)net_since(now, at) / (float)ms;
}
static int s_net_screen, s_net_focus, s_net_card, s_net_state, s_net_kind, s_net_room_type;
static int s_net_chat;   /* el chat de las salas que se crean: TPAK_CHAT_TEXT o _STICKERS (net_chat= en transferpak.cfg) */
/* Servidor de salas público (EE. UU.) por defecto, por nombre (DuckDNS) para poder cambiar de VPS
 * sin publicar otra versión; X lo cambia y net_server= en transferpak.cfg manda. Cabe en KB_SERVER_MAX. */
static char s_net_address[40], s_net_server[64] = "stadium2.duckdns.org", s_net_room[PS2_LOBBY_NAME + 1], s_net_pass[PS2_LOBBY_PASS + 1];
static char s_net_player[PS2_LOBBY_PLAYER + 1], s_net_active[PS2_LOBBY_NAME + 1];
static unsigned s_net_port = 7700, s_net_delay = 4;
static char s_net_why[96], s_net_ip[24];
static TpakRoom s_rooms[TPAK_ROOMS_MAX];
static int s_room_count, s_room_sel, s_list_state;
static unsigned s_ping, s_online_rooms, s_online_players;
static uint64_t s_hello_at;   /* el último C_HELLO al servidor (0: mandarlo ya) */
static uint64_t s_list_at;
enum { NET_DELAY_MIN = 2, NET_DELAY_MAX = 8 };
static const char *const s_room_type_codes[3] = { "public", "private", "local" };
static int net_phase(void);
static bool net_busy(void) {
    return s_net_state == PS2_MENU_NET_PREPARING || s_net_state == PS2_MENU_NET_WAITING || s_net_state == PS2_MENU_NET_CONNECTED;
}
/* En el montón: la pantalla superior solo se compone antes de empezar y su
 * búfer se libera entonces (ps2_menu_prelaunch). */
static uint8_t *ui_bottom_back, *ui_top_back;
static bool ui_fade_cached;
static void ui_begin(void) {
    ui_bottom_pixels = ui_bottom_back;
    ui_top_pixels = ui_top_back;
    ui_box(false, 0, 0, 320, 240, s_menu ? TPAK_BG : 0);
    if (s_prelaunch) ui_box(true, 0, 0, 400, 240, 0);
}
/* En pausa, como en Stadium 1: la imagen del juego en la pantalla superior se
 * copia al abrir el menú y se vuelve a dibujar oscurecida mientras está
 * abierto; el menú y la atenuación entran y salen juntos en 200 ms. La
 * pantalla superior puede estar en BGR8 o RGB565 (psr_gpu.c), y con 3D tiene
 * dos ojos. */
#include "psr_menu_transition.h"
static PsrMenuTransition s_pause_transition;
static bool s_pause_closing, s_pause_top_valid, s_pause_stereo;
static uint8_t *s_pause_left, *s_pause_right;
static GSPGPU_FramebufferFormat s_pause_format;
static void ui_pause_release(void) {
    free(s_pause_left); free(s_pause_right);
    s_pause_left = s_pause_right = NULL; s_pause_top_valid = false;
}
static void ui_pause_capture(void) {
    ui_pause_release();
    if (ps2_menu_pause_hook) ps2_menu_pause_hook();
    s_pause_format = gfxGetScreenFormat(GFX_TOP);
    if (s_pause_format != GSP_BGR8_OES && s_pause_format != GSP_RGB565_OES) return;
    const size_t bytes = 400u * 240u * (s_pause_format == GSP_BGR8_OES ? 3u : 2u);
    s_pause_stereo = gfxIs3D();
    s_pause_left = malloc(bytes);
    if (s_pause_stereo) s_pause_right = malloc(bytes);
    if (!s_pause_left || (s_pause_stereo && !s_pause_right)) { ui_pause_release(); return; }
    /* Sin doble búfer, libctru devuelve la imagen que se ve, no la siguiente. */
    gfxSetDoubleBuffering(GFX_TOP, false);
    for (unsigned eye = 0; eye < (s_pause_stereo ? 2u : 1u); ++eye) {
        uint8_t *shown = gfxGetFramebuffer(GFX_TOP, eye ? GFX_RIGHT : GFX_LEFT, NULL, NULL);
        GSPGPU_InvalidateDataCache(shown, bytes);
        memcpy(eye ? s_pause_right : s_pause_left, shown, bytes);
    }
    gfxSetDoubleBuffering(GFX_TOP, true);
    s_pause_top_valid = true;
}
/* La imagen copiada, oscurecida `dim` 0..255. */
static void ui_pause_top(unsigned dim) {
    if (!s_pause_top_valid) return;
    const unsigned keep = 255u - (dim > 255u ? 255u : dim);
    const unsigned n = 400u * 240u;
    for (unsigned eye = 0; eye < (s_pause_stereo ? 2u : 1u); ++eye) {
        uint8_t *dst = gfxGetFramebuffer(GFX_TOP, eye ? GFX_RIGHT : GFX_LEFT, NULL, NULL);
        const uint8_t *src = eye ? s_pause_right : s_pause_left;
        if (s_pause_format == GSP_BGR8_OES) {
            uint8_t lut[256];
            for (unsigned i = 0; i < 256u; ++i) lut[i] = (uint8_t)((i * keep + 127u) / 255u);
            for (unsigned i = 0; i < n * 3u; ++i) dst[i] = lut[src[i]];
            GSPGPU_FlushDataCache(dst, n * 3u);
        } else {
            uint16_t lut5[32], lut6[64];
            for (unsigned i = 0; i < 32u; ++i) lut5[i] = (uint16_t)((i * keep + 127u) / 255u);
            for (unsigned i = 0; i < 64u; ++i) lut6[i] = (uint16_t)((i * keep + 127u) / 255u);
            const uint16_t *s16 = (const uint16_t *)src;
            uint16_t *d16 = (uint16_t *)dst;
            for (unsigned i = 0; i < n; ++i) {
                const uint16_t px = s16[i];
                d16[i] = (uint16_t)(lut5[px >> 11] << 11 | lut6[(px >> 5) & 63u] << 5 | lut5[px & 31u]);
            }
            GSPGPU_FlushDataCache(dst, n * 2u);
        }
    }
    gfxScreenSwapBuffers(GFX_TOP, s_pause_stereo);
}
/* Copia un búfer BGR8 rotado (columnas de 240, de abajo arriba) a la pantalla
 * en su formato, oscurecido por `fade` 0..255. */
/* La pantalla inferior, con dos búferes desde la primera copia del menú (solo
 * el menú dibuja en ella): se escribe en el que no se ve y el cambio llega en
 * el barrido siguiente, sin esperar. Con uno solo, copiar a mitad del
 * barrido dejaba un corte vertical (medio cuadro viejo), muy visible en las
 * animaciones del teclado durante la partida. */
static bool s_bottom_double;
static void ui_copy(gfxScreen_t screen, const uint8_t *src, unsigned width, unsigned fade) {
    const unsigned keep = 255u - (fade > 255u ? 255u : fade), n = width * 240u;
    if (screen == GFX_BOTTOM && !s_bottom_double) { gfxSetDoubleBuffering(GFX_BOTTOM, true); s_bottom_double = true; }
    uint8_t *dst = gfxGetFramebuffer(screen, GFX_LEFT, NULL, NULL);
    const GSPGPU_FramebufferFormat format = gfxGetScreenFormat(screen);
    if (format == GSP_BGR8_OES) {
        if (keep == 255u) memcpy(dst, src, n * 3u);
        else for (unsigned i = 0; i < n * 3u; ++i) dst[i] = (uint8_t)((src[i] * keep + 127u) / 255u);
        GSPGPU_FlushDataCache(dst, n * 3u);
    } else if (format == GSP_RGB565_OES) {
        uint16_t *d = (uint16_t *)dst;
        for (unsigned i = 0; i < n; ++i, src += 3) {
            const unsigned b = src[0] * keep / 255u, g = src[1] * keep / 255u, r = src[2] * keep / 255u;
            d[i] = (uint16_t)((r >> 3) << 11 | (g >> 2) << 5 | (b >> 3));
        }
        GSPGPU_FlushDataCache(dst, n * 2u);
    } else return;
    gfxScreenSwapBuffers(screen, false);
}
/* Al aparecer, el menú sale del negro en medio segundo, lo mismo que tarda
 * el Pikachu de la carga en fundirse (main_3ds.c). */
#define TPAK_INTRO_MS 500u
static uint64_t s_intro_start;
static unsigned intro_fade(uint64_t now) {   /* 255: negro, 0: el menú tal cual */
    if (!s_intro_start || now - s_intro_start >= TPAK_INTRO_MS) return 0;
    return (unsigned)(255u - (now - s_intro_start) * 255u / TPAK_INTRO_MS);
}
/* Antes de empezar el juego se copia justo al empezar el barrido; el bucle
 * del menú no vuelve a esperar ese cuadro (s_presented). Con dos búferes
 * abajo (ui_copy), dos copias en el mismo cuadro escribirían en el que aún
 * se ve: el panel de la partida en red dibuja como mucho una vez cada 17 ms. */
static bool s_presented;
static void ui_present(unsigned fade) {
    if (ps2_menu_top_claim && ((s_prelaunch && ui_top_back) || s_menu)) ps2_menu_top_claim();
    if (!s_prelaunch && s_menu) {
        fade = 255u - s_pause_transition.level;
        ui_pause_top((s_pause_transition.level * 160u + 127u) / 255u);
    }
    if (s_prelaunch) { gspWaitForVBlank(); s_presented = true; }
    if (s_prelaunch && !s_intro_start) s_intro_start = osGetTime();
    const unsigned intro = intro_fade(osGetTime());
    if (intro > fade) fade = intro;
    ui_copy(GFX_BOTTOM, ui_bottom_back, 320u, fade);
    if (s_prelaunch && ui_top_back) ui_copy(GFX_TOP, ui_top_back, 400u, fade);
}

/* ---- Búsqueda de ROM en la SD y partidas de la Consola Virtual ------------- */

/* No se busca en la carpeta de Stadium 1: sus partidas son suyas. */
static const char *const rom_dirs[] = { "gb", "sdmc:/roms/gb", "sdmc:/roms/gbc", "sdmc:/gb" };
static bool read_header(const char *path, PsrGbInfo *info) {
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    /* La cabecera y, para el idioma de Rojo/Azul, el resto de los 64 KiB. */
    static uint8_t header[PSR_GB_LANGUAGE_BYTES];
    const size_t got = fread(header, 1, sizeof header, f);
    fclose(f);
    if (!psr_gb_identify(header, got, info)) return false;
    psr_gb_detect_language(header, got, info);
    return true;
}
/* El juego (0..5) de los títulos VC oficiales que el backend admite: RBY
 * occidentales y GSC ingleses (ps2_vc_matches_rom). */
static int vc_official_game(uint64_t tid) {
    if (!ps2_vc_official(tid)) return -1;
    const uint32_t low = (uint32_t)tid;
    return low >= 0x00172600u ? 3 + (int)(((low - 0x00172600u) >> 8) % 3u) : (int)(((low - 0x00171000u) >> 8) % 3u);
}
/* El principio del sav.dat de un título (hasta el entrenador) y su tamaño. */
#define VC_HEAD (PS2_CRYSTAL_GENDER + 1u)   /* hasta el sexo de Cristal */
static bool vc_peek(uint64_t tid, uint8_t head[VC_HEAD], u64 *size) {
    u32 path[3] = { MEDIATYPE_SD, (u32)tid, (u32)(tid >> 32) };
    const FS_Path binary = { PATH_BINARY, sizeof path, path };
    FS_Archive archive;
    if (R_FAILED(FSUSER_OpenArchive(&archive, ARCHIVE_USER_SAVEDATA, binary))) return false;
    Handle file;
    bool ok = R_SUCCEEDED(FSUSER_OpenFile(&file, archive, fsMakePath(PATH_ASCII, "/sav.dat"), FS_OPEN_READ, 0));
    if (ok) {
        u32 got = 0;
        ok = R_SUCCEEDED(FSFILE_GetSize(file, size)) && *size >= VC_HEAD &&
             R_SUCCEEDED(FSFILE_Read(file, &got, 0, head, VC_HEAD)) && got == VC_HEAD;
        FSFILE_Close(file);
    }
    FSUSER_CloseArchive(archive);
    return ok;
}
/* Una partida VC con su juego y su entrenador: VC_YES; VC_NO si el título no
 * es una VC de Pokémon (definitivo: va a la caché) y VC_UNKNOWN si no se pudo
 * saber (sin partida todavía, por ejemplo: se vuelve a mirar la próxima vez). */
enum { VC_NO, VC_YES, VC_UNKNOWN };
static int vc_entry(uint64_t tid, VcEntry *e) {
    static uint8_t head[VC_HEAD];   /* solo el hilo de la búsqueda */
    u64 size = 0;
    memset(e, 0, sizeof *e);
    e->title = tid;
    e->game = vc_official_game(tid);
    if (e->game < 0) {
        /* Inyectada: 32 KiB (RBY) o 32 KiB y el reloj (GSC), y una ROM inglesa. */
        if ((tid >> 32) != 0x00040000u) return VC_NO;
        if (!vc_peek(tid, head, &size)) return VC_UNKNOWN;
        if (size != PS2_VC_BYTES && size != PS2_VC_GSC_BYTES) return VC_NO;
        if (ps2_vc_rom_info(tid, &e->rom) || !ps2_vc_rom_english(&e->rom)) return VC_NO;
        e->game = game_index(e->rom.game);
        if (e->game < 0 || (e->game >= 3) != (size == PS2_VC_GSC_BYTES)) return VC_NO;
        e->injected = true;
    } else if (!vc_peek(tid, head, &size)) return VC_UNKNOWN;
    ps2_tpak_trainer(game_ids[e->game], head, e->trainer, &e->trainer_id);
    e->female = e->game == 5 && head[PS2_CRYSTAL_GENDER] == 1;
    return VC_YES;
}
/* La caché de la búsqueda (vc-cache.txt): los títulos de la SD que ya se
 * sabe que no son una VC de Pokémon o que no tienen partida, uno por línea
 * en hexadecimal. Saberlo
 * obliga a abrir la partida de cada título instalado (unos 10 s con muchos);
 * con la caché solo se miran los nuevos. X la ignora y la rehace. */
static bool s_scan_full;
/* Más grande que esto no es una VC de Game Boy: las oficiales ocupan 10-12 MiB
 * instaladas (Rojo 10,1 MiB, Cristal 11,5 MiB) y una inyectada de GBC con ROM de
 * 8 MiB no pasaría de ~18. El homebrew y las demos pequeñas pesan lo mismo que
 * una VC, así que no se pueden separar por tamaño: para eso está la caché. */
#define VC_MAX_INSTALL (UINT64_C(32) << 20)
static int u64_cmp(const void *a, const void *b) {
    const uint64_t x = *(const uint64_t *)a, y = *(const uint64_t *)b;
    return x < y ? -1 : x > y;
}
static unsigned vc_cache_load(uint64_t *out, unsigned max) {
    char path[300]; snprintf(path, sizeof path, "%scache/vc-cache.txt", s_dir);
    FILE *f = fopen(path, "r");
    if (!f) return 0;
    char line[40]; unsigned n = 0;
    if (!fgets(line, sizeof line, f) || strncmp(line, "vc-cache 2", 10)) { fclose(f); return 0; }
    while (n < max && fgets(line, sizeof line, f)) {
        unsigned long long v;
        if (sscanf(line, "%llx", &v) == 1) out[n++] = v;
    }
    fclose(f);
    qsort(out, n, sizeof *out, u64_cmp);
    return n;
}
static void vc_cache_save(const uint64_t *ids, unsigned n) {
    char path[300], tmp[310];
    snprintf(path, sizeof path, "%scache/vc-cache.txt", s_dir);
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    FILE *f = fopen(tmp, "w");
    if (!f) return;
    bool ok = fprintf(f, "vc-cache 2\n") > 0;
    for (unsigned i = 0; ok && i < n; ++i) ok = fprintf(f, "%016llX\n", (unsigned long long)ids[i]) > 0;
    ok = !fclose(f) && ok;
    if (ok) { remove(path); ok = !rename(tmp, path); }
    if (!ok) { remove(tmp); logf_("TPAK menu: no se pudo escribir %s", path); }
}
static void scan_main(void *arg) {
    (void)arg;
    const uint64_t start = osGetTime();
    RomEntry *roms = calloc(MAX_ROMS, sizeof *roms);
    static VcEntry vcs[MAX_VCS];
    unsigned nroms = 0, nvcs = 0;
    Result am = 0;
    if (!roms) goto done;
    for (size_t d = 0; d < sizeof rom_dirs / sizeof rom_dirs[0] && !s_scan_cancel; ++d) {
        char dir_path[256];
        if (strchr(rom_dirs[d], ':')) snprintf(dir_path, sizeof dir_path, "%s", rom_dirs[d]);
        else snprintf(dir_path, sizeof dir_path, "%s%s", s_dir, rom_dirs[d]);
        DIR *dir = opendir(dir_path);
        if (!dir) continue;
        struct dirent *e;
        while (nroms < MAX_ROMS && !s_scan_cancel && (e = readdir(dir))) {
            const char *dot = strrchr(e->d_name, '.');
            if (!dot || (strcasecmp(dot, ".gb") && strcasecmp(dot, ".gbc"))) continue;
            RomEntry *r = &roms[nroms];
            snprintf(r->path, sizeof r->path, "%s/%s", dir_path, e->d_name);
            if (!read_header(r->path, &r->info) || game_index(r->info.game) < 0) continue;
            snprintf(r->name, sizeof r->name, "%s", e->d_name);
            struct stat st;
            r->sav = ps2_tpak_sd_save_path(r->path, r->save, sizeof r->save) && !stat(r->save, &st);
            logf_("TPAK menu: ROM %s: %s, %s", r->path, r->info.title, psr_gb_game_name(r->info.game));
            ++nroms;
        }
        closedir(dir);
    }
    if (s_scan_cancel) goto done;
    /* Tiempos de cada parte para el registro: ROM, lista de títulos, títulos. */
    const uint64_t t_roms = osGetTime();
    uint64_t t_list = t_roms;
    am = amInit();
    unsigned skipped = 0, unknown = 0;
    /* Desglose de "titulos" para el registro (ms y cuántos). */
    uint64_t ms_cache = 0, ms_sizes = 0, ms_save = 0, ms_official = 0, ms_other = 0, t_loop_end = 0;
    unsigned n_sized = 0, n_titles = 0, n_official = 0, n_other = 0, n_other_no = 0, n_other_unknown = 0, n_large = 0;
    if (R_SUCCEEDED(am)) {
        u32 count = 0;
        if (R_SUCCEEDED(AM_GetTitleCount(MEDIATYPE_SD, &count)) && count) {
            u64 *ids = malloc(count * sizeof *ids), *known = malloc(count * sizeof *known), *no = malloc(count * sizeof *no);
            u32 got = 0;
            if (ids && known && no && R_SUCCEEDED(AM_GetTitleList(&got, MEDIATYPE_SD, count, ids))) {
                t_list = osGetTime();
                /* Los de la caché que ya no están instalados se olvidan al reescribirla. */
                n_titles = got;
                uint64_t t_phase = osGetTime();
                const unsigned cached = s_scan_full ? 0 : vc_cache_load(known, count);
                ms_cache = osGetTime() - t_phase; t_phase = osGetTime();
                /* Filtro previo por tamaño instalado: una VC de Game Boy (la
                 * oficial o la inyectada) ocupa unos pocos MiB, un juego de 3DS
                 * casi siempre mucho más. AM da el tamaño sin abrir partidas ni
                 * RomFS, así que con muchos juegos en la SD la primera búsqueda
                 * solo mira los títulos pequeños. Pero cuesta ~14 ms por título
                 * (1,6 s con 114 en la consola, 4,4 s con la precarga de la ROM
                 * leyendo a la vez): se pide solo para los que se van a mirar
                 * (las VC oficiales, por su tamaño en el registro, y los que no
                 * están en la caché). Si AM falla, el tamaño queda a cero y se
                 * mira todo como antes. */
                u64 *sizes = calloc(got ? got : 1, sizeof *sizes);
                u64 *want = malloc((got ? got : 1) * sizeof *want);
                u32 *want_at = malloc((got ? got : 1) * sizeof *want_at);
                if (sizes && want && want_at) {
                    u32 nwant = 0;
                    for (u32 i = 0; i < got; ++i)
                        if (ps2_vc_official(ids[i]) || !bsearch(&ids[i], known, cached, sizeof *known, u64_cmp)) {
                            want[nwant] = ids[i]; want_at[nwant++] = i;
                        }
                    AM_TitleInfo info[64];
                    for (u32 i = 0; i < nwant; i += 64) {
                        const u32 n = nwant - i < 64 ? nwant - i : 64;
                        if (R_FAILED(AM_GetTitleInfo(MEDIATYPE_SD, n, want + i, info))) continue;
                        for (u32 k = 0; k < n; ++k) sizes[want_at[i + k]] = info[k].size;
                    }
                    n_sized = nwant;
                }
                free(want); free(want_at);
                ms_sizes = osGetTime() - t_phase;
                unsigned nno = 0, large = 0;
                for (u32 i = 0; i < got && !s_scan_cancel; ++i) {
                    const u64 size = sizes ? sizes[i] : 0;
                    /* Los grandes también van a la caché: así la próxima vez ni se pide su tamaño. */
                    if (!ps2_vc_official(ids[i]) && size > VC_MAX_INSTALL) { no[nno++] = ids[i]; ++large; continue; }
                    if (!ps2_vc_official(ids[i]) && bsearch(&ids[i], known, cached, sizeof *known, u64_cmp)) {
                        no[nno++] = ids[i]; ++skipped; continue;
                    }
                    if (nvcs >= MAX_VCS) continue;
                    const uint64_t t0 = osGetTime();
                    const int r = vc_entry(ids[i], &vcs[nvcs]);
                    const unsigned ms = (unsigned)(osGetTime() - t0);
                    if (ps2_vc_official(ids[i])) { ++n_official; ms_official += ms; }
                    else { ++n_other; ms_other += ms; n_other_no += r == VC_NO; n_other_unknown += r == VC_UNKNOWN; }
                    /* Sin partida también va a la caché: abrir la de un título que no
                     * la tiene cuesta ~100 ms y con 90 títulos así eran 9 s en cada
                     * arranque. Una VC inyectada sin abrir nunca aparece con X. */
                    if (r != VC_YES && !ps2_vc_official(ids[i])) no[nno++] = ids[i];
                    if (r == VC_UNKNOWN) ++unknown;
                    if (r != VC_YES) {
                        if (ms >= 200u) logf_("TPAK menu: titulo %016llX (%llu KiB): %s en %u ms", (unsigned long long)ids[i],
                                              (unsigned long long)(size >> 10), r == VC_NO ? "no es VC" : "sin partida", ms);
                        continue;
                    }
                    const VcEntry *e = &vcs[nvcs++];
                    logf_("TPAK menu: VC %016llX%s: %s, %s %05u, %llu KiB (%u ms)", (unsigned long long)e->title,
                          e->injected ? " (inyectada)" : "", psr_gb_game_name(game_ids[e->game]),
                          e->trainer, e->trainer_id, (unsigned long long)(size >> 10), ms);
                }
                free(sizes);
                n_large = large;
                t_loop_end = osGetTime();
                if (large) logf_("TPAK menu: %u titulos de mas de %u MiB sin mirar (no son VC de GB)",
                                 large, (unsigned)(VC_MAX_INSTALL >> 20));
                qsort(no, nno, sizeof *no, u64_cmp);
                const uint64_t t_save = osGetTime();
                if (!s_scan_cancel && (nno != cached || memcmp(no, known, nno * sizeof *no))) vc_cache_save(no, nno);
                ms_save = osGetTime() - t_save;
            }
            free(ids); free(known); free(no);
        }
        amExit();
    }
done:
    LightLock_Lock(&s_scan_lock);
    if (roms) memcpy(s_roms, roms, sizeof s_roms);
    memcpy(s_vcs, vcs, nvcs * sizeof vcs[0]);
    s_nroms = roms ? nroms : 0; s_nvcs = nvcs;
    LightLock_Unlock(&s_scan_lock);
    free(roms);
    s_scan_cancelled = s_scan_cancel;
    logf_("TPAK menu: busqueda%s: %u ROM, %u partidas VC, %u titulos sin mirar (cache), %u sin partida, am=%08lX, %llu ms%s",
          s_scan_full ? " completa" : "", nroms, nvcs, skipped, unknown, (unsigned long)am,
          (unsigned long long)(osGetTime() - start), s_scan_cancelled ? " (detenida con X)" : "");
    if (t_roms > start)
        logf_("TPAK menu: busqueda por partes: ROM %llu ms, lista de titulos %llu ms, titulos %llu ms",
              (unsigned long long)(t_roms - start), (unsigned long long)(t_list - t_roms),
              (unsigned long long)(osGetTime() - t_list));
    if (t_loop_end)
        logf_("TPAK menu: titulos (%u): cache %llu ms, tamanos de %u en %llu ms, VC oficiales %u en %llu ms, otros abiertos %u en %llu ms "
              "(%u no VC, %u sin partida), %u grandes, %u en cache, guardar cache %llu ms, tras el bucle %llu ms",
              n_titles, (unsigned long long)ms_cache, n_sized, (unsigned long long)ms_sizes, n_official, (unsigned long long)ms_official,
              n_other, (unsigned long long)ms_other, n_other_no, n_other_unknown, n_large, skipped,
              (unsigned long long)ms_save, (unsigned long long)(osGetTime() - t_loop_end));
    s_scan_state = 2;
    s_redraw = true;
}
static void start_scan(bool full) {
    if (s_scan_state == 1) return;
    s_scan_full = full;
    if (s_scan_thread) { threadJoin(s_scan_thread, U64_MAX); threadFree(s_scan_thread); s_scan_thread = NULL; }
    s_scan_applied = false;
    s_scan_cancel = s_scan_cancelled = false;
    s_scan_state = 1;
    /* Por delante de la preparación de la ROM (0x31): mientras dura, el menú
     * espera ("CONNECTING..."); con 0x38 la búsqueda esperaba a la precarga. */
    s_scan_thread = threadCreate(scan_main, NULL, 32u * 1024u, 0x30, -2, false);
    if (!s_scan_thread) { s_scan_state = 2; deny("Could not start search."); }
    s_redraw = true;
}

/* ---- Configuración y conexión ------------------------------------------- */

/* El formato de ps2_tpak_init, con las preferencias del menú aparte
 * (screen, language, fps, game), que el backend ignora. */
static void save_config(void) {
    char path[300];
    snprintf(path, sizeof path, "%stransferpak.cfg", s_dir);
    FILE *f = fopen(path, "w");
    if (!f) { logf_("TPAK menu: no se puede escribir %s", path); return; }
    fprintf(f, "writeback=%d\nlanguage=%s\nfps=%d\nquick=%d\ndebuglog=%d\n", s_writeback ? 1 : 0,
            s_lang_codes[s_language], psr_gpu_fps_overlay() ? 1 : 0, s_quick ? 1 : 0, s_debug_log ? 1 : 0);
    fprintf(f, "net_server=%s\nnet_room=%s\nnet_room_type=%s\nnet_address=%s\nnet_port=%u\nnet_delay=%u\nnet_chat=%d\n", s_net_server,
            s_net_room, s_room_type_codes[s_net_room_type], s_net_address, s_net_port, s_net_delay, s_net_chat);
    /* P1 y P2 (pak2_). game= es el juego del centro del carrusel. */
    for (unsigned i = 0; i < SLOTS; ++i) {
        const Ps2TpakInfo *p = &s_info[i];
        const char *prefix = i ? "pak2_" : "";
        fprintf(f, "%sconnected=%d\n", prefix, p->connected ? 1 : 0);
        if (!i) fprintf(f, "game=%d\n", s_selected_game);
        if (!p->connected) continue;
        fprintf(f, "%srom=%s\n", prefix, p->rom_path);
        if (p->vc) fprintf(f, "%ssave=vc %016llX sav.dat\n", prefix, (unsigned long long)p->title);
        else fprintf(f, "%ssave=sd %s\n", prefix, p->save_path);
    }
    fclose(f);
}
/* El español y el francés son otras ROMs, las híbridas de
 * port/tools/make_hybrid.py. */
/* El motivo por el que la ROM de un idioma no vale (está pero es la original,
 * la USA, otra híbrida, .v64...), o NULL si vale o no está. */
static const char *language_rom_problem(int language) {
    static char text[200];
    if (language == PS2_LANG_EN) return NULL;
    char path[300];
    snprintf(path, sizeof path, "%s%s", s_dir, s_lang_roms[language]);
    const char *why = ps2_rom_check(path, language);
    if (!why || !strcmp(why, "not found.")) return NULL;
    snprintf(text, sizeof text, "%s %s", s_lang_roms[language], why);
    return text;
}
static bool language_rom_found(int language) {
    if (language == PS2_LANG_EN) return true;
    char path[300];
    snprintf(path, sizeof path, "%s%s", s_dir, s_lang_roms[language]);
    const char *why = ps2_rom_check(path, language);
    if (why && strcmp(why, "not found.")) logf_("TPAK menu: %s %s", s_lang_roms[language], why);
    return !why;
}
/* Un transferpak.cfg de antes con writeback=0 dejaría las VC en solo
 * lectura al arrancar: se cambia a 1 antes de conectar los cartuchos. */
static void config_force_writeback(void) {
    char path[300], tmp[310];
    snprintf(path, sizeof path, "%stransferpak.cfg", s_dir);
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    FILE *in = fopen(path, "r");
    if (!in) return;
    static char text[4096];
    const size_t n = fread(text, 1, sizeof text - 1, in);
    const bool whole = feof(in) && !ferror(in);
    fclose(in);
    text[n] = 0;
    char *w = strstr(text, "writeback=0");
    if (!whole || !w || (w != text && w[-1] != '\n')) return;
    w[10] = '1';
    FILE *out = fopen(tmp, "w");
    if (!out) return;
    bool ok = fwrite(text, 1, n, out) == n;
    ok = !fclose(out) && ok;
    if (ok) { remove(path); ok = !rename(tmp, path); }
    if (!ok) remove(tmp);
    logf_("TPAK menu: transferpak.cfg con writeback=0: %s", ok ? "cambiado a 1 (las VC se escriben siempre)" : "no se pudo cambiar");
}
static void load_config(void) {
    char path[300], line[600];
    snprintf(path, sizeof path, "%stransferpak.cfg", s_dir);
    FILE *f = fopen(path, "r");
    if (!f) return;
    int value;
    while (fgets(line, sizeof line, f)) {
        const unsigned i = !strncmp(line, "pak2_", 5) ? 1u : 0u;
        const char *key = line + (i ? 5 : 0);
        if (!i && !strncmp(key, "language=", 9)) {
            for (int l = 0; l < PS2_LANG_COUNT; ++l)
                if (!strncmp(key + 9, s_lang_codes[l], 2)) {
                    s_language = language_rom_found(l) ? l : PS2_LANG_EN;
                    const char *bad = s_language == l ? NULL : language_rom_problem(l);
                    if (bad) set_status(bad);   /* se queda en inglés: que se sepa por qué */
                }
        }
        else if (!i && sscanf(key, "fps=%d", &value) == 1) psr_gpu_set_fps_overlay(value != 0);
        else if (!i && sscanf(key, "quick=%d", &value) == 1) s_quick = value != 0;
        else if (!i && sscanf(key, "debuglog=%d", &value) == 1) s_debug_log = value != 0;
        else if (!i && !strncmp(key, "net_address=", 12)) {
            char a[40] = "";
            if (sscanf(key + 12, "%39s", a) == 1) snprintf(s_net_address, sizeof s_net_address, "%s", a);
        }
        else if (!i && !strncmp(key, "net_server=", 11)) {
            char a[64] = "";
            if (sscanf(key + 11, "%63s", a) == 1) snprintf(s_net_server, sizeof s_net_server, "%s", a);
        }
        else if (!i && !strncmp(key, "net_room=", 9)) {
            /* El nombre puede llevar espacios: hasta el fin de la línea. */
            char a[PS2_LOBBY_NAME + 1] = "";
            snprintf(a, sizeof a, "%s", key + 9);
            a[strcspn(a, "\r\n")] = 0;
            snprintf(s_net_room, sizeof s_net_room, "%s", a);
        }
        else if (!i && !strncmp(key, "net_room_type=", 14)) {
            for (int t = 0; t < 3; ++t) if (!strncmp(key + 14, s_room_type_codes[t], strlen(s_room_type_codes[t]))) s_net_room_type = t;
        }
        else if (!i && sscanf(key, "net_chat=%d", &value) == 1) s_net_chat = value == 1 ? 1 : 0;
        else if (!i && sscanf(key, "net_port=%d", &value) == 1 && value > 0 && value < 65536) s_net_port = (unsigned)value;
        else if (!i && sscanf(key, "net_delay=%d", &value) == 1 && value >= NET_DELAY_MIN && value <= NET_DELAY_MAX) s_net_delay = (unsigned)value;
        else if (!i && sscanf(key, "game=%d", &value) == 1 && value >= 0 && value < TPAK_GAMES) s_selected_game = value;
    }
    fclose(f);
}
static void hold_saves(bool hold) { if (ps2_menu_saves_hold) ps2_menu_saves_hold(hold); }
/* En red cada consola pone un solo Pak (el P1 del anfitrión o el P2 del
 * invitado; el otro es el cartucho prestado del otro jugador): mientras dura
 * la sesión, el carrusel no conecta ni retira. */
static bool net_locked(void) { return s_net_connected || net_busy(); }
#define TPAK_NET_TWO_PAKS "Netplay uses one Transfer Pak. Remove P1 or P2 in the cartridge tab first."
static bool disconnect_pak(unsigned slot) {
    if (slot >= SLOTS || !s_info[slot].connected) return true;
    hold_saves(true);
    const bool ok = ps2_tpak_disconnect(slot);
    hold_saves(false);
    refresh_info();
    if (!ok) deny("Could not write the save.");
    return ok;
}
static bool rom_found(int game) {
    for (unsigned i = 0; i < s_nroms; ++i) if (game_index(s_roms[i].info.game) == game) return true;
    return false;
}
/* Las partidas VC de un juego, las oficiales primero (con s_scan_lock). */
static unsigned game_vcs(int game, VcEntry *out, unsigned max) {
    unsigned n = 0;
    for (int injected = 0; injected < 2; ++injected)
        for (unsigned i = 0; i < s_nvcs && n < max; ++i)
            if (s_vcs[i].game == game && s_vcs[i].injected == (injected != 0)) out[n++] = s_vcs[i];
    return n;
}
/* Entre cuántas partidas VC se elige (Y) del juego del centro. */
static unsigned pick_count(void) {
    if (s_selected_game < 0) return 0;
    VcEntry list[MAX_PICKS];
    LightLock_Lock(&s_scan_lock);
    const unsigned n = game_vcs(s_selected_game, list, MAX_PICKS);
    LightLock_Unlock(&s_scan_lock);
    return n;
}
static bool picked_entry(int game, VcEntry *out) {
    VcEntry list[MAX_PICKS];
    LightLock_Lock(&s_scan_lock);
    const unsigned n = game_vcs(game, list, MAX_PICKS);
    LightLock_Unlock(&s_scan_lock);
    if (!n) return false;
    if (s_pick[game] < 0 || (unsigned)s_pick[game] >= n) s_pick[game] = 0;
    *out = list[s_pick[game]];
    return true;
}
/* La elección sigue a la partida VC del Pak que se acaba de conectar (al
 * arrancar, a la del P1, y si no tiene, a la del P2). */
static void pick_follow(unsigned slot) {
    const Ps2TpakInfo *p = &s_info[slot];
    const int g = p->connected && p->vc ? game_index(p->game) : -1;
    if (g < 0) return;
    VcEntry list[MAX_PICKS];
    LightLock_Lock(&s_scan_lock);
    const unsigned n = game_vcs(g, list, MAX_PICKS);
    LightLock_Unlock(&s_scan_lock);
    for (unsigned i = 0; i < n; ++i) if (list[i].title == p->title) s_pick[g] = (int)i;
}
static void pick_follow_paks(void) { pick_follow(1); pick_follow(0); }
/* El Pak k tiene el juego del centro (con la partida elegida, si se elige). */
static bool pak_has_game(unsigned k) {
    return s_info[k].connected && game_index(s_info[k].game) == s_selected_game;
}
static bool pak_holds(unsigned k) {
    if (!pak_has_game(k)) return false;
    VcEntry e;
    if (pick_count() < 2 || !picked_entry(s_selected_game, &e)) return true;
    return s_info[k].vc && s_info[k].title == e.title;
}
static bool any_pak_holds(void) {
    for (unsigned k = 0; k < SLOTS; ++k) if (pak_holds(k)) return true;
    return false;
}
static bool vc_in_pak(uint64_t title) {
    for (unsigned k = 0; k < SLOTS; ++k) if (s_info[k].connected && s_info[k].vc && s_info[k].title == title) return true;
    return false;
}
static bool sav_in_pak(const char *save) {
    for (unsigned k = 0; k < SLOTS; ++k) if (s_info[k].connected && !s_info[k].vc && !strcmp(s_info[k].save_path, save)) return true;
    return false;
}
/* ¿Queda alguna partida del juego del centro fuera de los dos Paks? La misma
 * cuenta que connect_run: con varias partidas VC, solo la elegida; si no, cada
 * VC que encaje con una ROM y el .sav de cada ROM. Dos de la misma edición
 * (dos VC de Oro, o una VC y un .sav) van una en cada Pak. */
static bool spare_save(void) {
    const int g = s_selected_game;
    if (g < 0 || s_scan_state != 2) return false;
    VcEntry vcs[MAX_VCS], e;
    const bool chosen = pick_count() >= 2 && picked_entry(g, &e);
    bool spare = false;
    LightLock_Lock(&s_scan_lock);
    unsigned nvcs = chosen ? 1u : game_vcs(g, vcs, MAX_VCS);
    if (chosen) vcs[0] = e;
    for (unsigned r = 0; r < s_nroms && !spare; ++r) {
        const RomEntry *rom = &s_roms[r];
        if (game_index(rom->info.game) != g) continue;
        for (unsigned v = 0; v < nvcs && !spare; ++v) {
            const bool fits = vcs[v].injected ? psr_gb_same_cartridge(&rom->info, &vcs[v].rom) : ps2_vc_matches_rom(vcs[v].title, &rom->info);
            spare = fits && !vc_in_pak(vcs[v].title);
        }
        if (!chosen && !spare) spare = rom->sav && !sav_in_pak(rom->save);
    }
    LightLock_Unlock(&s_scan_lock);
    return spare;
}
static int free_pak(void) {
    for (unsigned k = 0; k < SLOTS; ++k) if (!s_info[k].connected) return (int)k;
    return -1;
}
/* El Pak al que A conecta el cartucho del centro: el primero libre (P1, luego
 * P2) si le queda una partida fuera de los Paks; con varias partidas VC y los
 * dos Paks ocupados, el que tiene otra del mismo juego (se cambia). -1 si A
 * lo retira (ya está y no queda otra) o no hay sitio. */
static int connect_target(void) {
    const int f = free_pak();
    if (f >= 0 && spare_save()) return f;
    if (any_pak_holds()) return -1;
    if (f >= 0) return f;   /* lo intenta y dice por qué no puede */
    if (pick_count() >= 2)
        for (int k = SLOTS - 1; k >= 0; --k) if (pak_has_game((unsigned)k)) return k;
    return -1;
}
/* El Pak del que B retira el cartucho del centro: el último que lo tiene. */
static int remove_target(void) {
    for (int k = SLOTS - 1; k >= 0; --k) if (pak_holds((unsigned)k)) return k;
    for (int k = SLOTS - 1; k >= 0; --k) if (pak_has_game((unsigned)k)) return k;
    return -1;
}
/* El Pak del que hablan la pantalla superior y el mensaje. */
static void slot_follow(void) {
    int k = -1;
    for (int i = SLOTS - 1; i >= 0 && k < 0; --i) if (pak_holds((unsigned)i)) k = i;
    if (k < 0) k = connect_target();
    if (k < 0) k = remove_target();
    s_slot = k < 0 ? 0u : (unsigned)k;
}
/* Cada ROM del juego elegido, primero con su partida de la VC instalada (de
 * la misma edición e idioma, que no esté en el otro Pak) y si no con el .sav
 * junto a ella. El backend comprueba cada par y anota por qué no sirve. */
static void draw_menu(void);
static void connect_run(void);
/* Conectar lee la ROM y la partida (y la VC): en otro hilo, para que el
 * menú siga dibujando "Connecting" con sus puntos. Mientras dura, el menú no
 * atiende los botones (ps2_menu_input). */
static Thread s_connect_thread;
static void connect_main(void *arg) {
    (void)arg;
    connect_run();
    __sync_synchronize();
    s_connecting = false; s_redraw = true;
}
static void connect_join(void) {
    if (!s_connect_thread) return;
    threadJoin(s_connect_thread, U64_MAX); threadFree(s_connect_thread); s_connect_thread = NULL;
}
static void menu_connect(void) {
    if (s_connecting || s_scan_state != 2 || gb_native()) return;
    if (net_locked()) { deny("Cartridges can't be changed during netplay."); return; }
    if (connect_target() < 0 && any_pak_holds()) return;
    connect_join();
    s_connecting = true; s_redraw = true;
    s_connect_thread = threadCreate(connect_main, NULL, 64u * 1024u, 0x30, -2, false);
    if (!s_connect_thread) { connect_run(); s_connecting = false; s_redraw = true; }
}
static void connect_run(void) {
    static RomEntry roms[MAX_ROMS];
    VcEntry vcs[MAX_VCS]; unsigned nroms = 0, nvcs;
    LightLock_Lock(&s_scan_lock);
    for (unsigned i = 0; i < s_nroms; ++i) if (game_index(s_roms[i].info.game) == s_selected_game) roms[nroms++] = s_roms[i];
    nvcs = game_vcs(s_selected_game, vcs, MAX_VCS);
    LightLock_Unlock(&s_scan_lock);
    /* Con varias partidas del juego, solo la elegida. */
    const bool chosen = pick_count() >= 2;
    if (chosen && picked_entry(s_selected_game, &vcs[0])) nvcs = 1;
    if (!nroms) { deny("Selected ROM not found."); return; }
    /* X detuvo la búsqueda antes de las partidas VC: se termina y luego se conecta. */
    if (s_scan_cancelled) {
        s_connect_pending = true; start_scan(false); set_status("Searching for ROMs and VC saves...");
        return;
    }
    const int target = connect_target();
    if (target < 0) { deny("P1 and P2 are in use. Remove one: B on its cartridge."); return; }
    const unsigned slot = (unsigned)target;
    if (chosen && nvcs && vc_in_pak(vcs[0].title)) { deny(s_info[0].connected && s_info[0].vc && s_info[0].title == vcs[0].title ?
                                                           "That save is in P1. Switch with Y." : "That save is in P2. Switch with Y."); return; }
    /* Con otro juego u otra partida en ese Pak, se retira (guardando) antes de conectar. */
    if (!disconnect_pak(slot)) return;
    bool connected = false, any_save = false;
    hold_saves(true);
    for (unsigned r = 0; r < nroms && !connected; ++r) {
        for (unsigned v = 0; v < nvcs && !connected; ++v) {
            const VcEntry *e = &vcs[v];
            const bool fits = e->injected ? psr_gb_same_cartridge(&roms[r].info, &e->rom) : ps2_vc_matches_rom(e->title, &roms[r].info);
            if (!fits || vc_in_pak(e->title)) continue;   /* la que ya está en el otro Pak */
            any_save = true;
            connected = ps2_tpak_connect_vc(slot, roms[r].path, e->title, s_writeback);
        }
        /* La partida elegida no cae al .sav de la SD si falla. */
        if (connected || chosen) continue;
        /* gb/saves/<nombre>.sav para las ROM de la carpeta gb del port. */
        char save[512];
        if (!ps2_tpak_sd_save_path(roms[r].path, save, sizeof save)) continue;
        struct stat st;
        if (stat(save, &st) || sav_in_pak(save)) continue;
        any_save = true;
        connected = ps2_tpak_connect(slot, roms[r].path, save);
    }
    hold_saves(false);
    refresh_info();
    pick_follow(slot);
    save_config();
    if (connected) set_status(slot ? "Connected as P2." : "Connected as P1.");
    else deny(any_save ? "Could not connect. See dump/full-diagnostic.log." : "Save not found.");
}
static void menu_leave(bool select_close);
static void menu_remove(void) {
    const int k = remove_target();
    if (k < 0) return;
    if (net_locked()) { deny("Cartridges can't be changed during netplay."); return; }
    if (!disconnect_pak((unsigned)k)) return;
    save_config();
    set_status(k ? "P2 removed." : "P1 removed.");
}
/* El carrusel: la posición se desliza 220 ms (frenando) hacia el juego del
 * centro, o sigue al lápiz mientras se arrastra. Moverlo no conecta ni retira
 * nada: Connect (o A, o tocar el del centro) conecta el del centro. */
#define TPAK_CAR_MS 220u
static float s_car_from, s_car_drag_pos, s_car_drag_start;
static uint64_t s_car_since;
static bool s_car_dragging, s_car_touch;
static float car_pos(uint64_t now) {
    if (s_car_dragging) return s_car_drag_pos;
    const float to = (float)s_selected_game;
    if (!s_car_since || now - s_car_since >= TPAK_CAR_MS) return to;
    const float e = 1.0f - (float)(now - s_car_since) / (float)TPAK_CAR_MS;
    return to + (s_car_from - to) * e * e * e;
}
static void menu_browse(int game) {
    if (game < 0) game = 0;
    if (game >= TPAK_GAMES) game = TPAK_GAMES - 1;
    const uint64_t now = osGetTime();
    if (game == s_selected_game) return;
    s_car_from = car_pos(now); s_car_since = now;
    s_selected_game = game;
    s_status[0] = 0; s_status_until = 0;
    if (s_nav_focus == TPAK_ID_SAVE && pick_count() < 2) s_nav_focus = TPAK_ID_CAROUSEL;
    ui_sound(UI_CAROUSEL);
    s_redraw = true;
}
/* El botón de acción: Remove si el del centro ya está y no le queda otra
 * partida para el Pak libre (connect_target). */
static int menu_action(void) {
    return connect_target() < 0 && any_pak_holds() ? TPAK_ID_REMOVE : TPAK_ID_CONNECT;
}
/* Otra partida del juego del centro: Y, la cruceta en el selector o sus flechas. */
static void menu_pick(int step) {
    const unsigned n = pick_count();
    if (n < 2) return;
    const int g = s_selected_game;
    const int to = s_pick[g] + step;
    if (to < 0 || to >= (int)n) return;
    s_pick[g] = to;
    s_status[0] = 0; s_status_until = 0;
    ui_sound(UI_MOVE);
    s_redraw = true;
}

/* ---- Controles (psr_tpak_menu.h de Stadium 1) ---------------------------- */

/* START: antes del fundido, el ▶ del botón sale por la derecha (acelerando)
 * en TPAK_LAUNCH_MS; s_launch_since sigue puesto hasta que acaba el fundido,
 * para que el ▶ no vuelva en el último cuadro. */
#define TPAK_LAUNCH_MS 260u
static uint64_t s_launch_since;
static float launch_slide(uint64_t now) {
    if (!s_launch_since) return 0.0f;
    const uint64_t t = now - s_launch_since;
    if (t >= TPAK_LAUNCH_MS) return 1.0f;
    const float k = (float)t / (float)TPAK_LAUNCH_MS;
    return k * k;
}
static void menu_leave(bool select_close) {
    if (s_launch_since) return;   /* START ya está saliendo */
    if (select_close) s_start_pending = false;
    /* Conectado en red, la búsqueda no espera: se detiene (ps2_menu_prelaunch). */
    if (s_fading || (!select_close && s_scan_state == 1 && !s_net_connected)) return;
    if (!select_close && net_busy() && !s_net_connected) return;
    /* Start game con la ROM aún preparándose: arranca en cuanto esté lista
     * (ps2_menu_update). */
    if (!select_close && s_prelaunch && ps2_menu_game_ready && !ps2_menu_game_ready()) {
        if (!s_start_pending) { s_start_pending = true; ui_sound(UI_PRESS); set_status("Loading the game..."); }
        return;
    }
    if (!select_close) ui_sound(UI_PRESS);
    if (!select_close) s_options = false;
    if (!select_close && s_prelaunch) save_config();   /* el juego del centro de cada Pak */
    if (!s_prelaunch) {
        /* El menú y la atenuación salen en 200 ms; el juego sigue al acabar
         * (ps2_menu_update). */
        if (s_pause_closing) return;
        s_pause_closing = true;
        psr_menu_transition_set(&s_pause_transition, false, osGetTime());
        s_redraw = true;
        return;
    }
    if (!select_close && !s_options && !s_net_tab) {
        /* El botón está a la vista: primero se va su ▶, y el fundido empieza al
         * acabar (ps2_menu_update). */
        s_launch_since = osGetTime() | 1u; s_redraw = true;
        return;
    }
    s_fading = true; s_fade_to_black = select_close;
    ui_fade_cached = false;
    s_fade_started = osGetTime(); s_redraw = true;
}
/* Los interruptores se deslizan 160 ms, desde donde estuvieran. */
#define TPAK_SWITCH_MS 160u
static uint64_t s_switch_since[TPAK_OPTION_COUNT];
static float s_switch_from[TPAK_OPTION_COUNT];
static bool option_value(unsigned row) {
    return row == TPAK_OPT_FPS ? psr_gpu_fps_overlay() : row == TPAK_OPT_QUICK ? s_quick : row == TPAK_OPT_DEBUG ? s_debug_log : false;
}
static float option_switch_pos(unsigned row, uint64_t now) {
    const float target = option_value(row) ? 1.0f : 0.0f;
    if (!s_switch_since[row] || now - s_switch_since[row] >= TPAK_SWITCH_MS) return target;
    const float e = 1.0f - (float)(now - s_switch_since[row]) / (float)TPAK_SWITCH_MS;
    return target + (s_switch_from[row] - target) * e * e * e;
}
/* El color de cada Pak entra en la pantalla superior en 600 ms al conectar y
 * sale al retirar. */
#define TPAK_TINT_MS 600u
static uint64_t s_tint_since[SLOTS];
static float s_tint_from[SLOTS];
static bool s_tint_connected[SLOTS];
static int s_tint_game[SLOTS] = {-1, -1};
static float menu_tint(unsigned slot, uint64_t now) {
    const float target = s_tint_connected[slot] ? 1.0f : 0.0f;
    if (!s_tint_since[slot] || now - s_tint_since[slot] >= TPAK_TINT_MS) return target;
    const float t = (float)(now - s_tint_since[slot]) / (float)TPAK_TINT_MS;
    return s_tint_from[slot] + (target - s_tint_from[slot]) * t * t * (3.0f - 2.0f * t);
}
static void menu_tint_follow(uint64_t now) {
    for (unsigned i = 0; i < SLOTS; ++i) {
        if (s_info[i].connected == s_tint_connected[i]) continue;
        s_tint_from[i] = menu_tint(i, now); s_tint_since[i] = now; s_tint_connected[i] = s_info[i].connected;
        if (s_info[i].connected) s_tint_game[i] = game_index(s_info[i].game);
    }
}
static void menu_view(TpakView *v);
static bool xf_active(uint64_t now);
static bool s_xf_lock;   /* la transición en curso cambió la pestaña, la pantalla o la ficha: bloquea las teclas */
static unsigned s_pulse_step;   /* el paso del latido ya dibujado */
static bool menu_animating(uint64_t now) {
    menu_tint_follow(now);
    if (s_intro_start && now - s_intro_start < TPAK_INTRO_MS + 20u) return true;   /* el fundido de entrada */
    for (unsigned i = 0; i < SLOTS; ++i) if (s_tint_since[i] && now - s_tint_since[i] < TPAK_TINT_MS + 20u) return true;
    for (unsigned row = 0; row < TPAK_OPTION_COUNT; ++row)
        if (s_switch_since[row] && now - s_switch_since[row] < TPAK_SWITCH_MS + 20u) return true;
    if (s_car_since && now - s_car_since < TPAK_CAR_MS + 20u) return true;
    if (s_launch_since && !s_fading) return true;   /* START saliendo */
    /* Las esquinas del cursor laten con el foco en el carrusel: un cuadro nuevo por paso. */
    if (s_nav_focus == TPAK_ID_CAROUSEL && !s_home && !s_options && !s_net_tab && (unsigned)now / TPAK_PULSE_MS != s_pulse_step) return true;
    /* Los puntos de "Connecting": un cuadro nuevo por punto. */
    static unsigned s_dots_step;
    if (xf_active(now)) return true;
    if (s_flash_fn) return true;   /* el destello o las franjas saliendo */
    if (s_menu && s_prelaunch && tpak_typing()) return true;   /* una descripción de arriba, escribiéndose */
    if (now < s_black_until + 40u) return true;   /* el negro al volver, y el cuadro que lo termina */
    if (s_net_tab && s_menu) {
        TpakView view; menu_view(&view);   /* detecta los cambios */
        if (net_anim_t(now, s_anim_enter_at, NET_ANIM_ENTER_MS) < 1.0f || net_anim_t(now, s_anim_cursor_at, NET_ANIM_CURSOR_MS) < 1.0f ||
            net_anim_t(now, s_anim_info_at, NET_ANIM_INFO_OPEN_MS) < 1.0f || net_anim_t(now, s_anim_card_at, NET_ANIM_CARD_MS) < 1.0f ||
            net_anim_t(now, s_anim_online_at, NET_ANIM_ONLINE_MS) < 1.0f) return true;
    }
    static unsigned s_spin_step;
    if (s_net_tab && ((net_busy() && net_phase() == TPAK_PHASE_JOINING) || (s_net_screen == TPAK_NET_ROOMS && s_list_state != TPAK_LIST_OK && s_list_state != TPAK_LIST_FAILED)) &&
        (unsigned)now / 120u != s_spin_step) { s_spin_step = (unsigned)now / 120u; return true; }
    if ((s_scan_state == 1 || s_connecting || s_connect_pending || s_lang_changing || net_busy() || (s_net_tab && s_list_state == TPAK_LIST_LOADING)) &&
        (unsigned)now / TPAK_DOTS_MS != s_dots_step) {
        s_dots_step = (unsigned)now / TPAK_DOTS_MS; return true;
    }
    /* El mensaje que no cabe en su caja se desplaza. */
    TpakView view; menu_view(&view);
    return tpak_message_scrolls(&view);
}
static bool option_unavailable(unsigned row);
/* Las flechas en Language: el idioma anterior o el siguiente con su ROM en la
 * SD (el inglés siempre está); no cambia nada hasta pulsar A. */
static void lang_step(int dir) {
    if (option_unavailable(TPAK_OPT_LANGUAGE)) { ui_sound(UI_DENIED); return; }
    int l = s_lang_pick < 0 ? s_language : s_lang_pick;
    const int from = l;
    const char *bad = NULL;   /* la primera ROM saltada que está pero no vale */
    do {
        l = (l + dir + PS2_LANG_COUNT) % PS2_LANG_COUNT;
        if (!bad) bad = language_rom_problem(l);
    } while (!language_rom_found(l));
    if (l == from) { set_status(bad ? bad : "baserom-es/-fr/-de/-it.z64 not found."); ui_sound(UI_DENIED); s_redraw = true; return; }
    s_lang_pick = l; s_status[0] = 0; s_status_until = 0;
    if (bad) set_status(bad);
    ui_sound(UI_MOVE); s_redraw = true;
}
/* El idioma (la ROM) se elige antes de empezar. */
static bool option_unavailable(unsigned row) { return row == TPAK_OPT_LANGUAGE && !s_prelaunch; }
static void option_toggle(unsigned row) {
    /* Lo que no se puede elegir ahora suena a error. */
    if (option_unavailable(row)) { ui_sound(UI_DENIED); return; }
    /* El idioma: A confirma el que eligieron las flechas (lang_step). */
    int next_language = s_language;
    if (row == TPAK_OPT_LANGUAGE) {
        if (s_lang_pick < 0 || s_lang_pick == s_language) {
            int other = s_language;
            const char *bad = NULL;
            do {
                other = (other + 1) % PS2_LANG_COUNT;
                if (!bad) bad = language_rom_problem(other);
            } while (!language_rom_found(other));
            if (other == s_language) {
                set_status(bad ? bad : "baserom-es/-fr/-de/-it.z64 not found.");
                ui_sound(UI_DENIED); s_redraw = true;
            } else { set_status("Use left and right to choose a language."); s_redraw = true; }
            return;
        }
        next_language = s_lang_pick;
        s_lang_changing = true;   /* hasta que la ROM del idioma esté lista */
    }
    const uint64_t now = osGetTime();
    s_switch_from[row] = option_switch_pos(row, now); s_switch_since[row] = now;
    switch (row) {
    case TPAK_OPT_LANGUAGE: s_language = next_language; break;
    case TPAK_OPT_FPS: psr_gpu_set_fps_overlay(!psr_gpu_fps_overlay()); break;
    case TPAK_OPT_QUICK: s_quick = !s_quick; break;
    case TPAK_OPT_DEBUG:
        s_debug_log = !s_debug_log;
        if (ps2_menu_debug_log_hook) ps2_menu_debug_log_hook(s_debug_log);
        logf_("TPAK menu: DEBUG LOG %s", s_debug_log ? "activado" : "desactivado");
        break;
    }
    save_config();
    ui_sound(UI_PRESS);
    s_redraw = true;
}
static bool menu_focus_enabled(int focus) {
    if (focus == TPAK_ID_PAK1 || focus == TPAK_ID_PAK2) return true;
    if (focus == TPAK_ID_CAROUSEL || focus == TPAK_ID_CLOCK) return true;
    if (focus == TPAK_ID_SAVE) return false;   /* la partida se elige con Y */
    if (focus == TPAK_ID_CONNECT) {
        if (s_scan_state != 2 || menu_action() != TPAK_ID_CONNECT) return false;
        LightLock_Lock(&s_scan_lock);
        const bool found = rom_found(s_selected_game);
        LightLock_Unlock(&s_scan_lock);
        return found;
    }
    if (focus == TPAK_ID_REMOVE) return menu_action() == TPAK_ID_REMOVE;
    if (focus == TPAK_ID_OPTIONS || focus == TPAK_ID_NET) return true;
    if (focus == TPAK_ID_RESUME) return s_scan_state != 1;
    return false;
}
/* La cruceta recorre la pantalla inferior del Pokégear por filas:
 *   Pak  Opciones  Multiplayer  START / carrusel / partida / Connect-o-Remove
 * En el carrusel, izquierda y derecha lo mueven, y en la partida la cambian
 * (menu_move_focus); la partida solo está con varias en el Pak 1.
 * direction: -1 arriba, 1 abajo, -2 izquierda, 2 derecha. */
static int menu_neighbour(int focus, int direction) {
    static const int row[5] = { TPAK_ID_CLOCK, TPAK_ID_PAK1, TPAK_ID_OPTIONS, TPAK_ID_NET, TPAK_ID_RESUME };   /* un solo Pak */
    int at = -1;
    for (int i = 0; i < 5; ++i) if (row[i] == focus) at = i;
    const int action = menu_action();
    const bool first = focus == TPAK_ID_CONNECT || focus == TPAK_ID_REMOVE;
    switch (direction) {
    case -2: return at > 0 ? row[at - 1] : 0;
    case 2: return at >= 0 && at < 4 ? row[at + 1] : 0;
    case 1:
        if (at >= 0) return s_home ? 0 : TPAK_ID_CAROUSEL;
        if (focus == TPAK_ID_CAROUSEL) return 0;
        if (focus == TPAK_ID_SAVE) return action;
        return 0;
    case -1:
        if (focus == TPAK_ID_CAROUSEL) return TPAK_ID_PAK1;
        if (focus == TPAK_ID_SAVE) return TPAK_ID_CAROUSEL;
        if (first) return menu_focus_enabled(TPAK_ID_SAVE) ? TPAK_ID_SAVE : TPAK_ID_CAROUSEL;
        return 0;
    }
    return 0;
}
static void menu_go_tab(int id);
/* Las pestañas de arriba: moverse entre ellas con la cruceta ya cambia de
 * pestaña, sin pulsar A. */
static bool menu_is_tab(int id) {
    return id == TPAK_ID_CLOCK || id == TPAK_ID_PAK1 || id == TPAK_ID_PAK2 || id == TPAK_ID_NET || id == TPAK_ID_OPTIONS;
}
static void menu_move_focus(int direction) {
    if (s_nav_focus == TPAK_ID_CAROUSEL && (direction == -2 || direction == 2)) {
        menu_browse(s_selected_game + direction / 2);
        return;
    }
    if (s_nav_focus == TPAK_ID_SAVE && (direction == -2 || direction == 2)) {
        menu_pick(direction / 2);
        return;
    }
    int focus = s_nav_focus;
    for (int step = 0; step < 3; ++step) {
        focus = menu_neighbour(focus, direction);
        if (!focus) return;
        if (menu_focus_enabled(focus)) {
            s_nav_focus = focus; s_redraw = true; ui_sound(UI_MOVE);
            if (menu_is_tab(focus)) menu_go_tab(focus);
            return;
        }
    }
}
static void net_fetch_ip(void);
static void net_fetch_player(void);
static void net_go_screen(int screen);
/* Las pestañas del Pokégear: reloj, cada Pak, Multiplayer y opciones. */
static void menu_go_tab(int id) {
    s_home = id == TPAK_ID_CLOCK;
    s_options = id == TPAK_ID_OPTIONS;
    const bool was_net = s_net_tab;
    s_net_tab = id == TPAK_ID_NET;
    if (s_net_tab && !was_net) {
        net_fetch_player();
        net_go_screen(TPAK_NET_HOME);
    }
    if (s_options) s_option_focus = 0;
    s_status[0] = 0; s_status_until = 0;
    s_redraw = true;
}
/* ---- Multiplayer ----------------------------------------------------------- */

static void net_fetch_ip(void) {
    s_net_ip_tried = true;
    if (!ps2_menu_net.local_ip || !ps2_menu_net.local_ip(s_net_ip, sizeof s_net_ip)) s_net_ip[0] = 0;
    s_redraw = true;
}
/* El nombre de la consola (Configuración de la consola), en ASCII para el
 * servidor: las letras con tilde pierden la tilde. */
static void net_fetch_player(void) {
    if (s_net_player[0]) return;
    u16 name[16] = {0};
    if (R_SUCCEEDED(cfguInit())) {
        if (R_FAILED(CFGU_GetConfigInfoBlk2(0x1C, 0x000A0000, name))) name[0] = 0;
        cfguExit();
    }
    unsigned n = 0;
    for (unsigned i = 0; i < 10 && name[i] && n < PS2_LOBBY_PLAYER; ++i) {
        unsigned c = name[i];
        int mark;
        if (c >= 192 && c <= 255) c = pix_fold(c, &mark);
        if (c >= 32 && c <= 126) s_net_player[n++] = (char)c;
    }
    s_net_player[n] = 0;
    if (!n) snprintf(s_net_player, sizeof s_net_player, "Player");
    if (!s_net_room[0]) {
        /* Que quepa en las 16 casillas del teclado (KB_NAME_MAX): 9 letras del nombre y "'s room". */
        snprintf(s_net_room, sizeof s_net_room, "%.*s's room", (PS2_LOBBY_NAME < 16 ? PS2_LOBBY_NAME : 16) - 7, s_net_player);
    }
}
/* "servidor[:puerto]" -> el nombre y el puerto (7800 sin él). */
static unsigned net_server_split(char *host, size_t size) {
    snprintf(host, size, "%s", s_net_server);
    char *c = strrchr(host, ':');
    unsigned port = PS2_LOBBY_PORT;
    if (c) { *c = 0; const long v = strtol(c + 1, NULL, 10); if (v > 0 && v < 65536) port = (unsigned)v; }
    return port;
}

/* La lista de salas: se pide al entrar en ROOMS o en el inicio, con Y y cada
 * pocos segundos mientras se mira; net_list_step la recoge cada cuadro. */
static void net_list_refresh(void) {
    if (!s_net_online || !s_net_server[0]) { s_list_state = TPAK_LIST_IDLE; return; }
    char host[64];
    const unsigned port = net_server_split(host, sizeof host);
    s_list_state = ps2_net_lobby_list_begin(host, port) ? TPAK_LIST_LOADING : TPAK_LIST_FAILED;
    if (s_list_state == TPAK_LIST_FAILED) s_list_at = osGetTime();
    s_redraw = true;
}
/* Con la red activada, la consola se anuncia al servidor cada
 * PS2_LOBBY_HELLO_MS: el servidor cuenta así los jugadores en línea, estén o
 * no en una sala. bye: la red se desactiva. */
static void net_hello(uint64_t now, bool bye) {
    if (!s_net_server[0]) return;
    char host[64];
    const unsigned port = net_server_split(host, sizeof host);
    ps2_net_lobby_hello(host, port, bye);
    s_hello_at = bye ? 0 : now;
}
static void net_list_step(uint64_t now) {
    if (s_net_online && !net_busy() && s_net_server[0] && now - s_hello_at >= PS2_LOBBY_HELLO_MS) net_hello(now, false);
    if (s_list_state != TPAK_LIST_LOADING) {
        /* Se refresca solo, mirando la lista o el inicio, sin conexión en marcha. */
        const uint64_t every = s_net_screen == TPAK_NET_ROOMS ? 8000u : 20000u;
        if (s_net_tab && s_menu && s_prelaunch && s_net_online && !net_busy() && s_net_server[0] &&
            (s_net_screen == TPAK_NET_ROOMS || s_net_screen == TPAK_NET_HOME) && now - s_list_at >= every) net_list_refresh();
        return;
    }
    Ps2LobbyRoom got[TPAK_ROOMS_MAX];
    unsigned ping = 0, rooms = 0, players = 0;
    const int n = ps2_net_lobby_list_poll(got, TPAK_ROOMS_MAX, &ping, &rooms, &players);
    if (n == -1) return;
    s_list_at = now;
    s_redraw = true;
    if (n < 0) { s_list_state = TPAK_LIST_FAILED; s_room_count = 0; return; }
    /* La elegida sigue elegida si sigue en la lista. */
    char keep[25] = "";
    if (s_room_sel >= 0 && s_room_sel < s_room_count) snprintf(keep, sizeof keep, "%s", s_rooms[s_room_sel].name);
    const uint32_t game = ps2_menu_net.game ? ps2_menu_net.game() : 0;
    s_room_count = n; s_room_sel = 0;
    for (int i = 0; i < n; ++i) {
        TpakRoom *r = &s_rooms[i];
        snprintf(r->name, sizeof r->name, "%s", got[i].name);
        snprintf(r->host, sizeof r->host, "%s", got[i].host);
        r->players = got[i].players; r->locked = got[i].flags & 1; r->full = (got[i].flags & 2) != 0;
        r->other_game = game && got[i].game != game;
        r->language = got[i].language;
        r->chat = (got[i].flags >> 2) & 3;
        r->other_language = got[i].language != s_language;   /* otra ROM: tampoco se puede entrar */
        if (r->other_language) r->other_game = true;
        if (keep[0] && !strcmp(keep, r->name)) s_room_sel = i;
    }
    s_ping = ping; s_online_rooms = rooms; s_online_players = players;
    s_list_state = TPAK_LIST_OK;
}

/* El teclado del sistema: numérico para la IP (con punto), el puerto y la
 * contraseña (un PIN de 4 cifras, a la vista); de texto para el servidor; y para
 * el nombre de una sala, de texto. Todos menos el servidor, con una casilla
 * por letra o cifra, como el mensaje de la lista de amigos. Solo ASCII. */
enum { KB_IP, KB_PORT, KB_PASSWORD, KB_TEXT, KB_NAME, KB_SERVER };
enum { KB_NAME_MAX = 16, KB_IP_MAX = 15, KB_SERVER_MAX = 21 };   /* el servidor: una IP con su puerto, "255.255.255.255:65535" */
static bool net_keyboard(const char *hint, char *text, size_t size, int kind, bool allow_empty) {
    SwkbdState kb;
    const int max = (int)size - 1;
    swkbdInit(&kb, kind <= KB_PASSWORD ? SWKBD_TYPE_NUMPAD : SWKBD_TYPE_NORMAL, 2,
              kind == KB_PORT ? 5 : kind == KB_PASSWORD ? 4 : kind == KB_IP && max > KB_IP_MAX ? KB_IP_MAX :
              kind == KB_NAME && max > KB_NAME_MAX ? KB_NAME_MAX : kind == KB_SERVER && max > KB_SERVER_MAX ? KB_SERVER_MAX : max);
    /* Una casilla por letra o cifra: el nombre (16), la IP (15, "255.255.255.255"),
     * el puerto (5, hasta 65535), la contraseña (4) y el servidor (21, con letras
     * por si es un nombre). */
    if (kind != KB_TEXT) swkbdSetFeatures(&kb, SWKBD_FIXED_WIDTH);
    if (kind == KB_IP) swkbdSetNumpadKeys(&kb, '.', 0);
    swkbdSetHintText(&kb, hint);
    char initial[72];   /* lo que ya había, recortado a lo que admite el teclado */
    snprintf(initial, sizeof initial, "%.*s", kind == KB_NAME ? KB_NAME_MAX : kind == KB_IP ? KB_IP_MAX : kind == KB_PORT ? 5 : kind == KB_SERVER ? KB_SERVER_MAX : kind == KB_PASSWORD ? 4 : (int)sizeof initial - 1, text);
    swkbdSetInitialText(&kb, initial);
    swkbdSetValidation(&kb, allow_empty ? SWKBD_ANYTHING : SWKBD_NOTEMPTY_NOTBLANK, 0, 0);
    char out[72] = "";
    const SwkbdButton button = swkbdInputText(&kb, out, sizeof out);
    s_redraw = true;
    if (button != SWKBD_BUTTON_CONFIRM) return false;
    for (const unsigned char *p = (const unsigned char *)out; *p; ++p)
        if (*p < 32 || *p > 126) { deny("Use letters without accents."); return false; }
    /* Sin espacios a los lados. */
    char *b = out; while (*b == ' ') ++b;
    size_t len = strlen(b); while (len && b[len - 1] == ' ') b[--len] = 0;
    if (!allow_empty && !len) return false;
    if (kind == KB_PASSWORD && len) {
        bool digits = len == 4;
        for (size_t i = 0; i < len; ++i) if (b[i] < '0' || b[i] > '9') digits = false;
        if (!digits) { deny("The password must be 4 digits."); return false; }
    }
    snprintf(text, size, "%s", b);
    return true;
}
static bool net_valid_address(const char *a) {
    unsigned b[4]; char extra;
    if (sscanf(a, "%u.%u.%u.%u%c", &b[0], &b[1], &b[2], &b[3], &extra) != 4) return false;
    return b[0] <= 255 && b[1] <= 255 && b[2] <= 255 && b[3] <= 255;
}

static void net_go_screen(int screen) {
    s_net_screen = screen;
    s_room_info = false;
    if (s_net_state == PS2_MENU_NET_FAILED) s_net_state = PS2_MENU_NET_IDLE;
    s_status[0] = 0; s_status_until = 0;
    s_net_focus = screen == TPAK_NET_HOME ? (s_net_online ? s_net_card : TPAK_NET_FOCUS_BUTTON) : screen == TPAK_NET_ROOMS ? TPAK_NET_FOCUS_BUTTON : 0;
    if (screen == TPAK_NET_CREATE && s_net_online && s_net_room_type == TPAK_ROOM_LOCAL && !s_net_ip[0]) net_fetch_ip();
    if ((screen == TPAK_NET_ROOMS || screen == TPAK_NET_HOME) && s_list_state != TPAK_LIST_LOADING) net_list_refresh();
    s_redraw = true;
}
/* Empieza a conectar con lo que pida la pantalla. */
static void net_begin(const Ps2MenuNetRequest *rq) {
    if (net_busy()) return;
    if (!s_prelaunch) { deny("Netplay can only be set up before the game starts."); return; }
    if (!ps2_menu_net.begin || !ps2_menu_net.poll) { deny("Online play is not available."); return; }
    if (s_connecting) { deny("Wait for the cartridge to connect."); return; }
    /* Cada consola aporta un solo Pak (ps2_netstate: el del P1 propio; el
     * otro es el cartucho del otro jugador). Con dos, que quite uno antes. */
    if (s_info[0].connected && s_info[1].connected) { deny(TPAK_NET_TWO_PAKS); return; }
    if (!s_info[0].connected && s_info[1].connected) {
        /* Solo P2: pasa a P1, donde la red lo busca. */
        hold_saves(true);
        const bool moved = ps2_tpak_move(1, 0);
        hold_saves(false);
        refresh_info();
        if (!moved) { deny("Could not write the save."); return; }
        save_config();
        logf_("TPAK menu: red, el cartucho del P2 pasa al P1");
    }
    s_net_why[0] = 0; s_status[0] = 0; s_status_until = 0;
    s_start_pending = false;
    {   /* El chat de la sesión lo decide quien crea la sala: va en su HELLO y en la lista. */
        const bool host = rq->kind == PS2_MENU_NET_ROOM_CREATE || rq->kind == PS2_MENU_NET_DIRECT_HOST;
        ps2_net_set_chat_mode(host ? (unsigned)s_net_chat : PS2_NET_CHAT_TEXT);
        ps2_net_room_set_chat(host ? (unsigned)s_net_chat : PS2_NET_CHAT_TEXT);
    }
    s_room_info = false;
    ps2_net_lobby_list_end();
    if (s_list_state == TPAK_LIST_LOADING) s_list_state = TPAK_LIST_IDLE;
    s_net_kind = rq->kind == PS2_MENU_NET_ROOM_CREATE ? TPAK_KIND_ROOM_CREATE : rq->kind == PS2_MENU_NET_ROOM_JOIN ? TPAK_KIND_ROOM_JOIN :
                 rq->kind == PS2_MENU_NET_DIRECT_HOST ? TPAK_KIND_DIRECT_HOST : TPAK_KIND_DIRECT_JOIN;
    snprintf(s_net_active, sizeof s_net_active, "%s", rq->room ? rq->room : "");
    save_config();
    if (!ps2_menu_net.begin(rq, s_net_why, sizeof s_net_why)) {
        s_net_state = PS2_MENU_NET_FAILED; ui_sound(UI_DENIED); s_redraw = true;
        return;
    }
    logf_("TPAK menu: red, %s %s", s_net_kind == TPAK_KIND_ROOM_CREATE ? "creando la sala" : s_net_kind == TPAK_KIND_ROOM_JOIN ? "entrando en la sala" :
          s_net_kind == TPAK_KIND_DIRECT_HOST ? "alojando en" : "uniendose a",
          s_net_kind <= TPAK_KIND_ROOM_JOIN ? s_net_active : s_net_kind == TPAK_KIND_DIRECT_HOST ? s_net_ip : s_net_address);
    s_net_state = PS2_MENU_NET_PREPARING;
    ui_sound(UI_PRESS); s_redraw = true;
}
static void net_join_room(const char *name, const char *password) {
    char host[64];
    const unsigned port = net_server_split(host, sizeof host);
    const Ps2MenuNetRequest rq = {PS2_MENU_NET_ROOM_JOIN, host, port, s_net_delay, name, password, s_net_player, false};
    net_begin(&rq);
}
static void net_join_selected(void) {
    if (!s_net_server[0]) { deny("Set a server first."); return; }
    if (s_room_sel < 0 || s_room_sel >= s_room_count) { net_list_refresh(); ui_sound(UI_PRESS); return; }
    const TpakRoom *r = &s_rooms[s_room_sel];
    if (r->other_game) { deny("That room uses another ROM, save or Transfer Paks."); return; }
    if (r->full) { deny("That room is full."); return; }
    char name[25]; snprintf(name, sizeof name, "%s", r->name);
    char pass[PS2_LOBBY_PASS + 1] = "";
    if (r->locked && !net_keyboard("Room password (4 digits)", pass, sizeof pass, KB_PASSWORD, false)) return;
    net_join_room(name, pass);
}
static void net_join_private(void) {
    if (!s_net_server[0]) { deny("Set a server first."); return; }
    char name[PS2_LOBBY_NAME + 1] = "", pass[PS2_LOBBY_PASS + 1] = "";
    if (!net_keyboard("Private room name", name, sizeof name, KB_NAME, false)) return;
    if (!net_keyboard("Password, 4 digits (empty if none)", pass, sizeof pass, KB_PASSWORD, true)) return;
    net_join_room(name, pass);
}
static void net_create(void) {
    if (s_net_room_type == TPAK_ROOM_LOCAL) {
        if (!s_net_ip[0]) net_fetch_ip();
        if (!s_net_ip[0]) { deny("No Wi-Fi: turn it on to host."); return; }
        const Ps2MenuNetRequest rq = {PS2_MENU_NET_DIRECT_HOST, NULL, s_net_port, s_net_delay, NULL, NULL, s_net_player, false};
        net_begin(&rq);
        return;
    }
    if (!s_net_server[0]) { deny("Set a server first."); return; }
    if (!s_net_room[0]) { s_net_focus = TPAK_CREATE_NAME; deny("Name the room first."); return; }
    char host[64];
    const unsigned port = net_server_split(host, sizeof host);
    const Ps2MenuNetRequest rq = {PS2_MENU_NET_ROOM_CREATE, host, port, s_net_delay, s_net_room, s_net_pass, s_net_player,
                                  s_net_room_type == TPAK_ROOM_PRIVATE};
    net_begin(&rq);
}
static void net_direct_connect(void) {
    if (!s_net_address[0]) { s_net_focus = TPAK_DIRECT_ADDRESS; deny("Type the host's address first."); return; }
    const Ps2MenuNetRequest rq = {PS2_MENU_NET_DIRECT_JOIN, s_net_address, s_net_port, s_net_delay, NULL, NULL, s_net_player, false};
    net_begin(&rq);
}
static void net_set_server(void) {
    char t[64]; snprintf(t, sizeof t, "%s", s_net_server);
    if (!net_keyboard("Server address (name or IP, :port optional)", t, sizeof t, KB_SERVER, true)) return;
    snprintf(s_net_server, sizeof s_net_server, "%s", t);
    s_room_count = 0; s_list_state = TPAK_LIST_IDLE;
    save_config();
    if (s_net_online) net_hello(osGetTime(), false);   /* el servidor nuevo, ya */
    net_list_refresh();
}
/* B mientras conecta o en la sala previa: se cancela o se sale de ella. */
static void net_cancel(void) {
    if (!net_busy()) return;
    const bool lobby = s_net_state == PS2_MENU_NET_CONNECTED;
    if (ps2_menu_net.cancel) ps2_menu_net.cancel();
    s_net_state = PS2_MENU_NET_IDLE;
    set_status(lobby ? "You left the lobby." : "Cancelled.");
    s_status_until = osGetTime() + 2000u;
    ui_sound(UI_BACK);
}
static void net_back_home(void) { net_go_screen(TPAK_NET_HOME); s_black_until = osGetTime() + NET_BLACK_MS; s_redraw = true; }
static void net_back_now(void);
/* B en Rooms, Create o Direct: primero salen las franjas por donde entraron,
 * luego se vuelve al inicio. */
static void net_back(void) {
    if (!net_busy() && s_net_state != PS2_MENU_NET_FAILED && !s_flash_fn &&
        (s_net_screen == TPAK_NET_ROOMS || s_net_screen == TPAK_NET_CREATE || s_net_screen == TPAK_NET_DIRECT)) {
        const uint64_t now = osGetTime();
        ui_sound(UI_BACK);
        s_flash_fn = net_back_home; s_flash_at = now + NET_EXIT_MS;
        s_exit_at = now | 1u; s_exit_ms = NET_EXIT_MS; s_redraw = true;
        return;
    }
    net_back_now();
}
static void net_back_now(void) {
    if (net_busy()) { net_cancel(); return; }
    ui_sound(UI_BACK); s_redraw = true;
    if (s_net_state == PS2_MENU_NET_FAILED) { s_net_state = PS2_MENU_NET_IDLE; return; }
    if (s_net_screen != TPAK_NET_HOME) { net_go_screen(TPAK_NET_HOME); return; }
    s_nav_focus = TPAK_ID_PAK1; menu_go_tab(s_nav_focus);
}
/* Qué se ve encima de la pantalla: el invitado conectando o la sala previa
 * (el anfitrión ya desde que crea la sala). */
static int net_phase(void) {
    if (!net_busy()) return TPAK_PHASE_NONE;
    if (s_net_state == PS2_MENU_NET_CONNECTED) return TPAK_PHASE_LOBBY;
    return s_net_kind == TPAK_KIND_ROOM_CREATE || s_net_kind == TPAK_KIND_DIRECT_HOST ? TPAK_PHASE_LOBBY : TPAK_PHASE_JOINING;
}
static bool s_lobby_auto;              /* red.cfg: listo en cuanto conecta */
static bool s_lobby_peer_ready_shown;
static bool s_lobby_peer_shown;
/* Cada cuadro mientras conecta y en la sala previa; con los dos listos, el
 * juego arranca como con START. */
static void net_poll(void) {
    if (s_net_state == PS2_MENU_NET_CONNECTED) {
        if (!ps2_net_service()) {
            const bool left = ps2_net_stats()->peer_left;
            const bool host = s_net_kind == TPAK_KIND_ROOM_CREATE || s_net_kind == TPAK_KIND_DIRECT_HOST;
            /* El anfitrión no pierde su sala: vuelve a esperar a otro jugador. */
            if (host && ps2_menu_net.rewait && ps2_menu_net.rewait()) {
                s_net_state = PS2_MENU_NET_WAITING;
                s_lobby_peer_ready_shown = false;
                set_status(left ? "Player 2 left. Waiting for another player." : "Lost connection to player 2. Waiting for another player.");
                s_status_until = osGetTime() + 3000u;
                ui_sound(UI_DENIED); s_redraw = true;
                logf_("TPAK menu: sala previa: el jugador 2 se fue; se vuelve a esperar");
                return;
            }
            snprintf(s_net_why, sizeof s_net_why, "%s", left ? "The host left the room." : "The connection was lost.");
            if (ps2_menu_net.cancel) ps2_menu_net.cancel();
            s_net_state = PS2_MENU_NET_FAILED; ui_sound(UI_DENIED); s_redraw = true;
            logf_("TPAK menu: sala previa: %s", s_net_why);
            return;
        }
        /* El estado inicial (la partida del anfitrión y los cartuchos): READY
         * espera a que haya llegado todo. */
        static unsigned s_sync_shown = 101;
        const unsigned sync = ps2_netstate_progress();
        if (sync != s_sync_shown) {
            if (sync == 100 && s_sync_shown != 101) logf_("TPAK menu: estado inicial intercambiado");
            s_sync_shown = sync; s_redraw = true;
        }
        if (s_lobby_auto && sync == 100 && !ps2_net_my_ready()) ps2_net_ready(true);
        const bool peer = ps2_net_peer_ready();
        if (peer != s_lobby_peer_ready_shown) { s_lobby_peer_ready_shown = peer; ui_sound(UI_MOVE); s_redraw = true; }
        if (peer && ps2_net_my_ready()) {
            logf_("TPAK menu: los dos listos con %s; empieza la partida", ps2_net_peer_name());
            s_net_connected = true;
            if (s_scan_state == 1) s_scan_cancel = true;
            menu_leave(false);
        }
        return;
    }
    if (s_net_state != PS2_MENU_NET_PREPARING && s_net_state != PS2_MENU_NET_WAITING) return;
    const int was = s_net_state;
    s_net_state = ps2_menu_net.poll(s_net_why, sizeof s_net_why);
    /* Joining: el paso cambia al entrar en la sala, sin cambiar de estado. */
    const bool joined = ps2_net_room_joined();
    if (joined != s_lobby_peer_shown) { s_lobby_peer_shown = joined; s_redraw = true; }
    if (s_net_state == was) return;
    s_redraw = true;
    if (s_net_state == PS2_MENU_NET_FAILED) { ui_sound(UI_DENIED); logf_("TPAK menu: red sin conectar: %s", s_net_why); }
    else if (s_net_state == PS2_MENU_NET_CONNECTED) {
        ui_sound(UI_PRESS);
        s_lobby_peer_ready_shown = false;
        logf_("TPAK menu: conectado con %s; sala previa", ps2_net_peer_name());
        ps2_netstate_begin(s_net_kind == TPAK_KIND_ROOM_CREATE || s_net_kind == TPAK_KIND_DIRECT_HOST ? 0 : 1);
    }
}
/* READY en la sala previa (A, START o el botón). */
static void net_ready(void) {
    if (s_net_state != PS2_MENU_NET_CONNECTED || ps2_net_my_ready()) return;
    if (ps2_netstate_progress() < 100) { ui_sound(UI_DENIED); return; }   /* aún llegan las partidas */
    ps2_net_ready(true);
    ui_sound(UI_PRESS); s_redraw = true;
}
/* "Enable": soc:u, la IP y la lista del servidor; "Disable"
 * lo cierra todo. */
static void net_toggle_online(void) {
    if (net_busy()) { ui_sound(UI_DENIED); return; }
    if (!s_net_online) {
        s_net_online = true;
        net_fetch_ip();
        if (!s_net_ip[0]) {
            s_net_online = false; s_net_ip_tried = false;
            ps2_net_udp_close();
            deny("No Wi-Fi connection.");
            return;
        }
        logf_("TPAK menu: red abierta (IP %s)", s_net_ip);
        ui_sound(UI_PRESS);
        s_net_focus = s_net_card;
        set_status("Connected"); s_status_until = osGetTime() + 1500u;
        net_hello(osGetTime(), false);   /* antes de la lista: que ya cuente esta consola */
        net_list_refresh();
    } else {
        net_hello(osGetTime(), true);
        ps2_net_lobby_list_end();
        ps2_net_udp_close();
        s_net_online = false; s_net_ip[0] = 0; s_net_ip_tried = false;
        s_room_count = 0; s_list_state = TPAK_LIST_IDLE;
        logf_("TPAK menu: red cerrada");
        ui_sound(UI_PRESS);
        s_net_focus = TPAK_NET_FOCUS_BUTTON;
        set_status("Disconnected"); s_status_until = osGetTime() + 1500u;
    }
    s_redraw = true;
}
/* La acción principal de la pantalla (A en el botón, START, tocar el botón). */
static void net_primary(void) {
    if (s_net_state == PS2_MENU_NET_FAILED) s_net_state = PS2_MENU_NET_IDLE;
    switch (s_net_screen) {
    case TPAK_NET_HOME:
        if (s_net_focus == TPAK_NET_FOCUS_BUTTON || !s_net_online) { net_toggle_online(); break; }
        ui_sound(UI_PRESS); net_go_screen(s_net_card == 0 ? TPAK_NET_ROOMS : s_net_card == 1 ? TPAK_NET_CREATE : TPAK_NET_DIRECT);
        s_black_until = osGetTime() + NET_ENTER_PAUSE_MS; break;   /* la pausa de la entrada, como la de la vuelta */
    case TPAK_NET_ROOMS: net_join_selected(); break;
    case TPAK_NET_CREATE: net_create(); break;
    default: net_direct_connect(); break;
    }
}
static void net_change(int row, int dir) {
    if (row == TPAK_CREATE_CHAT) { s_net_chat = (s_net_chat + dir + 2) % 2; save_config(); ui_sound(UI_MOVE); s_redraw = true; return; }
    if (row != TPAK_CREATE_TYPE) return;
    s_net_room_type = (s_net_room_type + dir + 3) % 3;
    if (s_net_room_type == TPAK_ROOM_LOCAL && !s_net_ip[0]) net_fetch_ip();
    if (s_net_state == PS2_MENU_NET_FAILED) s_net_state = PS2_MENU_NET_IDLE;
    save_config();
    ui_sound(UI_MOVE); s_redraw = true;
}
/* A o tocar una fila. */
static void net_activate_row(int row) {
    if (net_busy()) { ui_sound(UI_DENIED); return; }
    if (s_net_state == PS2_MENU_NET_FAILED) s_net_state = PS2_MENU_NET_IDLE;
    s_status[0] = 0; s_status_until = 0;
    if (row == TPAK_NET_FOCUS_BUTTON) { net_primary(); return; }
    s_net_focus = row;
    if (s_net_screen == TPAK_NET_CREATE) {
        switch (row) {
        case TPAK_CREATE_TYPE: case TPAK_CREATE_CHAT: net_change(row, 1); return;
        case TPAK_CREATE_NAME:
            if (s_net_room_type == TPAK_ROOM_LOCAL) { ui_sound(UI_DENIED); return; }
            ui_sound(UI_PRESS);
            if (net_keyboard("Room name", s_net_room, sizeof s_net_room, KB_NAME, false)) save_config();
            return;
        case TPAK_CREATE_PASS:
            if (s_net_room_type == TPAK_ROOM_LOCAL) { ui_sound(UI_DENIED); return; }
            ui_sound(UI_PRESS);
            net_keyboard("Password, 4 digits (empty: none)", s_net_pass, sizeof s_net_pass, KB_PASSWORD, true);
            return;
        }
        return;
    }
    if (s_net_screen == TPAK_NET_DIRECT) {
        ui_sound(UI_PRESS);
        if (row == TPAK_DIRECT_ADDRESS) {
            char a[40]; snprintf(a, sizeof a, "%s", s_net_address);
            if (!net_keyboard("Host address, e.g. 192.168.1.20", a, sizeof a, KB_IP, false)) return;
            if (!net_valid_address(a)) { deny("Enter an address like 192.168.1.20."); return; }
            snprintf(s_net_address, sizeof s_net_address, "%s", a);
        } else {
            char t[8]; snprintf(t, sizeof t, "%u", s_net_port);
            if (!net_keyboard("UDP port (7700)", t, sizeof t, KB_PORT, false)) return;
            const long v = strtol(t, NULL, 10);
            if (v < 1024 || v > 65535) { deny("Use a port from 1024 to 65535."); return; }
            s_net_port = (unsigned)v;
        }
        save_config();
    }
}
static void net_room_step(int dir) {
    const int to = s_room_sel + dir;
    if (to < 0 || to >= s_room_count) return;
    s_room_sel = to;
    ui_sound(UI_MOVE); s_redraw = true;
}
static void net_direction(int direction) {
    if (net_busy()) return;
    switch (s_net_screen) {
    case TPAK_NET_HOME:
        /* Sin red, solo el botón; con red, las tarjetas y abajo el botón. */
        if (direction == -1 && (!s_net_online || s_net_focus != TPAK_NET_FOCUS_BUTTON)) { s_nav_focus = TPAK_ID_NET; ui_sound(UI_MOVE); s_redraw = true; return; }
        if (!s_net_online) return;
        if (direction == 1 && s_net_focus != TPAK_NET_FOCUS_BUTTON) { s_net_focus = TPAK_NET_FOCUS_BUTTON; ui_sound(UI_MOVE); s_redraw = true; return; }
        if (direction == -1 && s_net_focus == TPAK_NET_FOCUS_BUTTON) { s_net_focus = s_net_card; ui_sound(UI_MOVE); s_redraw = true; return; }
        if ((direction == -2 || direction == 2) && s_net_focus != TPAK_NET_FOCUS_BUTTON) {
            const int to = s_net_card + direction / 2;
            if (to < 0 || to > 2) return;
            s_net_card = s_net_focus = to;
            ui_sound(UI_MOVE); s_redraw = true;
        }
        return;
    case TPAK_NET_ROOMS:
        if (s_room_info) return;   /* con la ficha abierta, la lista no se mueve */
        if (direction == -1 || direction == -2) net_room_step(-1); else net_room_step(1);
        return;
    case TPAK_NET_CREATE: case TPAK_NET_DIRECT: {
        const int rows = s_net_screen == TPAK_NET_CREATE ? TPAK_CREATE_BUTTON : TPAK_DIRECT_BUTTON;
        if (direction == -1 || direction == 1) {
            /* Las filas y el botón, en vuelta. */
            int at = s_net_focus == TPAK_NET_FOCUS_BUTTON || s_net_focus == TPAK_NET_FOCUS_BACK ? rows : s_net_focus;
            at = (at + direction + rows + 1) % (rows + 1);
            s_net_focus = at == rows ? TPAK_NET_FOCUS_BUTTON : at;
            ui_sound(UI_MOVE); s_redraw = true;
        } else if (s_net_focus == TPAK_NET_FOCUS_BUTTON || s_net_focus == TPAK_NET_FOCUS_BACK) {
            /* En la franja de abajo: izquierda, Go back; derecha, Confirm. */
            const int to = direction < 0 ? TPAK_NET_FOCUS_BACK : TPAK_NET_FOCUS_BUTTON;
            if (to != s_net_focus) { s_net_focus = to; ui_sound(UI_MOVE); s_redraw = true; }
        } else if (s_net_screen == TPAK_NET_CREATE && (s_net_focus == TPAK_CREATE_TYPE || s_net_focus == TPAK_CREATE_CHAT)) {
            net_change(s_net_focus, direction / 2);
            s_nav_repeat_at = ~(uint64_t)0;   /* un cambio por pulsación */
        }
        return;
    }
    }
}
/* Las teclas en Multiplayer; false: las atiende lo de siempre (cruceta, toque, SELECT). */
/* A, como en la DSi: lo pulsado se ilumina un instante y luego actúa. */
enum { NET_FLASH_MS = 120 };
static void net_flash(int id, void (*fn)(void)) {
    const uint64_t now = osGetTime();
    s_pressed_button = id; s_press_until = now + NET_FLASH_MS + 60u;
    s_flash_fn = fn; s_flash_at = now + NET_FLASH_MS;
    /* Del inicio a un submenú, como en la DSi: tras el destello, las pestañas
     * y las tarjetas suben un poco oscureciéndose y la barra Connect sale por
     * abajo; la pantalla nueva no aparece hasta que han salido. */
    s_exit_at = 0;
    if (s_net_screen == TPAK_NET_HOME && id >= TPAK_ID_NET_ROW0 && id < TPAK_ID_NET_ROW0 + 3) {
        s_exit_at = (now + NET_FLASH_MS) | 1u; s_exit_ms = NET_HOME_OUT_MS;
        s_flash_at = now + NET_FLASH_MS + NET_HOME_OUT_MS;
    }
    s_redraw = true;
}
/* Lo que hace A en cada pantalla (tras el destello). */
static void net_a_now(void) {
    if (s_net_screen == TPAK_NET_ROOMS && !s_room_info && s_room_sel >= 0 && s_room_sel < s_room_count) {
        s_room_info = true; ui_sound(UI_PRESS); s_redraw = true;   /* el primer A abre la ficha; el segundo entra */
    }
    else if (s_net_screen == TPAK_NET_HOME || s_net_screen == TPAK_NET_ROOMS) net_primary();
    else net_activate_row(s_net_focus);
}
static bool net_key(char key) {
    if (net_busy()) {
        if (key == 'B') net_cancel();
        else if (key == 'A' || key == 'S') net_ready();
        return true;
    }
    /* En la pestaña, nada de la página está elegido: A (o START) entra en ella. */
    if ((key == 'A' || key == 'S') && s_nav_focus == TPAK_ID_NET) {
        s_nav_focus = TPAK_ID_NET_ROW0; ui_sound(UI_MOVE); s_redraw = true; return true;
    }
    switch (key) {
    case 'S': net_primary(); return true;
    case 'A': {
        /* Qué se ilumina: la tarjeta o el botón con el foco, la sala o Join. */
        int id = 0;
        if (s_net_screen == TPAK_NET_HOME) id = s_net_focus == TPAK_NET_FOCUS_BUTTON || !s_net_online ? TPAK_ID_NET_BUTTON : TPAK_ID_NET_ROW0 + s_net_card;
        else if (s_net_screen == TPAK_NET_ROOMS) id = s_room_info ? TPAK_ID_NET_BUTTON : s_room_sel >= 0 && s_room_sel < s_room_count ? TPAK_ID_NET_ROOM0 + s_room_sel : 0;
        else if (s_net_focus == TPAK_NET_FOCUS_BACK) { net_flash(TPAK_ID_NET_HINT + 1, net_back); return true; }
        else if (s_net_focus == TPAK_NET_FOCUS_BUTTON) id = TPAK_ID_NET_BUTTON;
        if (id) net_flash(id, net_a_now); else net_a_now();
        return true;
    }
    case 'B':
        if (s_net_screen == TPAK_NET_ROOMS && s_room_info) { s_room_info = false; ui_sound(UI_BACK); s_redraw = true; }
        else net_back();
        return true;
    case 'X':
        if (s_net_screen == TPAK_NET_HOME) net_set_server();
        else if (s_net_screen == TPAK_NET_ROOMS) net_join_private();
        return true;
    case 'Y':
        if (s_net_screen == TPAK_NET_HOME || s_net_screen == TPAK_NET_ROOMS) { net_list_refresh(); ui_sound(UI_PRESS); }
        return true;
    }
    return false;
}
static bool net_input(uint32_t down) {
    if (s_flash_fn) return true;   /* esperando al destello */
    if (down & KEY_START) return net_key('S');
    if (down & KEY_A) return net_key('A');
    if (down & KEY_B) return net_key('B');
    if (down & KEY_X) return net_key('X');
    if (down & KEY_Y) return net_key('Y');
    /* Conectando o en la sala previa, solo el táctil pasa a lo de siempre: el
     * toque entero, hasta que se suelta (si no, Leave y Ready se quedaban
     * pulsados sin hacer nada). */
    if (net_busy()) return (down & ~(uint32_t)KEY_TOUCH) != 0 || (!(down & KEY_TOUCH) && !s_touching);
    /* L/R: en la portada de Multiplayer cambian de pestaña (ps2_menu_input);
     * en las demás pantallas no hacen nada. */
    return (down & (KEY_L | KEY_R)) != 0 && s_net_screen != TPAK_NET_HOME;
}
/* Un toque en la pestaña (menu_tap): los controles del pie, las tarjetas, las
 * filas o el botón. */
static void net_tap(int id) {
    if (id >= TPAK_ID_NET_HINT && id < TPAK_ID_NET_HINT + 4) { net_key("ABXY"[id - TPAK_ID_NET_HINT]); return; }
    if (net_busy()) { if (id == TPAK_ID_NET_BUTTON) net_ready(); return; }
    if (id == TPAK_ID_NET_BUTTON) {
        if (s_net_screen == TPAK_NET_HOME) { s_net_focus = TPAK_NET_FOCUS_BUTTON; net_toggle_online(); return; }
        net_activate_row(TPAK_NET_FOCUS_BUTTON); return;
    }
    if (id >= TPAK_ID_NET_CHAT0 && id < TPAK_ID_NET_CHAT0 + 2) {
        if (s_net_screen != TPAK_NET_CREATE) return;
        s_net_focus = TPAK_CREATE_CHAT;
        const int to = id - TPAK_ID_NET_CHAT0;
        if (to != s_net_chat) net_change(TPAK_CREATE_CHAT, to - s_net_chat);
        else s_redraw = true;
        return;
    }
    if (id >= TPAK_ID_NET_TYPE0 && id < TPAK_ID_NET_TYPE0 + 3) {
        if (s_net_screen != TPAK_NET_CREATE) return;
        if (s_net_state == PS2_MENU_NET_FAILED) s_net_state = PS2_MENU_NET_IDLE;
        s_status[0] = 0; s_status_until = 0;
        s_net_focus = TPAK_CREATE_TYPE;
        const int to = id - TPAK_ID_NET_TYPE0;
        if (to != s_net_room_type) net_change(TPAK_CREATE_TYPE, to - s_net_room_type);
        else s_redraw = true;
        return;
    }
    const int i = id - TPAK_ID_NET_ROW0;
    /* Como con A: el destello y, con la red puesta, la salida animada al submenú. */
    if (s_net_screen == TPAK_NET_HOME) {
        s_net_card = s_net_focus = i;
        if (s_nav_focus == TPAK_ID_NET) s_nav_focus = TPAK_ID_NET_ROW0;   /* la tarjeta, elegida (como al entrar con A) */
        if (s_net_online) net_flash(id, net_a_now); else net_primary();
        return;
    }
    /* Rooms: tocar una sala la elige y entra. */
    if (s_net_screen == TPAK_NET_ROOMS) {
        /* Tocar una sala la elige y abre su ficha; Join (o A) entra. */
        if (id >= TPAK_ID_NET_ROOM0 && id < TPAK_ID_NET_ROOM0 + s_room_count) { s_room_sel = id - TPAK_ID_NET_ROOM0; s_room_info = true; ui_sound(UI_PRESS); s_redraw = true; }
        return;
    }
    net_activate_row(i);
}
void ps2_menu_net_auto(bool host, const char *address, unsigned port, unsigned delay) {
    if (address && address[0]) snprintf(s_net_address, sizeof s_net_address, "%s", address);
    if (port > 0 && port < 65536) s_net_port = port;
    if (delay >= NET_DELAY_MIN && delay <= NET_DELAY_MAX) s_net_delay = delay;
    s_start_pending = false;   /* quick start: espera a la conexión */
    s_lobby_auto = true;       /* y entra en la partida sin esperar a READY */
    s_net_online = true;       /* red.cfg es la elección del usuario: con red */
    menu_go_tab(TPAK_ID_NET);
    s_nav_focus = TPAK_ID_NET;
    if (host) { s_net_room_type = TPAK_ROOM_LOCAL; net_go_screen(TPAK_NET_CREATE); net_create(); }
    else { net_go_screen(TPAK_NET_DIRECT); net_direct_connect(); }
}
bool ps2_menu_net_connected(void) { return s_net_connected; }

/* ---- Partida en red en marcha: el panel (ps2_online_view.h) -------------- */

static bool s_online;
static int s_online_over;   /* 0 en sesión, 1 te fuiste, 2 el otro se fue, 3 se perdió */
/* Acabada la sesión, el juego vuelve solo al menú del port: tres segundos de
 * cuenta atrás (el último tramo, fundiéndose a negro) y main_3ds.c lo cierra
 * y lo relanza. */
enum { ONLINE_RESTART_MS = 3000, ONLINE_RESTART_FADE_MS = 450 };
static uint64_t s_online_over_at;
static bool s_restart_due;
static int s_restart_shown;
bool ps2_menu_restart_due(void) { return s_restart_due; }
static int online_restart_in(uint64_t now) {
    const uint64_t e = now - s_online_over_at;
    return e >= ONLINE_RESTART_MS ? 1 : (int)((ONLINE_RESTART_MS - e + 999u) / 1000u);
}
/* Al empezar la partida en red, el panel sale del negro en 2 s (en las dos
 * consolas, cada una desde que arranca su juego). 255: negro. */
enum { ONLINE_INTRO_MS = 2000 };
static uint64_t s_online_begin_at;
/* El panel espera en negro a que acabe el logo de Nintendo (main_3ds.c avisa
 * con ps2_menu_online_logo_done) y entonces sale del negro. */
static bool s_online_wait_logo;
void ps2_menu_online_logo_done(void) {
    if (!s_online_wait_logo) return;
    s_online_wait_logo = false; s_online_begin_at = osGetTime(); s_redraw = true;
}
static unsigned online_intro_fade(uint64_t now) {
    if (s_online_wait_logo) return 255;
    if (!s_online_begin_at || now - s_online_begin_at >= ONLINE_INTRO_MS) return 0;
    return (unsigned)(255u - (now - s_online_begin_at) * 255u / ONLINE_INTRO_MS);
}
static unsigned online_restart_fade(uint64_t now) {
    if (!s_online_over) return 0;
    const uint64_t e = now - s_online_over_at;
    if (e + ONLINE_RESTART_FADE_MS < ONLINE_RESTART_MS) return 0;
    const uint64_t f = (e + ONLINE_RESTART_FADE_MS - ONLINE_RESTART_MS) * 255u / ONLINE_RESTART_FADE_MS;
    return f > 255u ? 255u : (unsigned)f;
}
static char s_chat_who[TPAK_CHAT_LINES][PS2_LOBBY_PLAYER + 1], s_chat_text[TPAK_CHAT_LINES][PS2_NET_CHAT_MAX + 1];
static bool s_chat_mine[TPAK_CHAT_LINES], s_chat_sys[TPAK_CHAT_LINES];
static bool s_chat_on = true;   /* Chat OFF: ni se muestran ni se escriben mensajes */
/* Apagar o encender el chat se le dice al otro (s_mute_dirty: aún por enviar);
 * s_peer_muted: lo último que dijo él. */
static bool s_mute_dirty, s_peer_muted;
/* El teclado propio del panel: el juego sigue mientras se escribe. Entra y
 * sale deslizándose (s_kb_anim, TPAK_KB_ANIM_*, desde s_kb_anim_at). Lo
 * escrito se guarda al cerrar (borrador); al enviar, el teclado sigue
 * abierto y vacío. s_kb_dead: la tilde
 * pendiente. Del mantenido repite (s_kb_del_at: el próximo borrado). */
enum { KB_DEL_DELAY_MS = 420, KB_DEL_REPEAT_MS = 75, KB_DEL_FAST_MS = 40 };
static bool s_kb_open, s_kb_shift, s_kb_num;
static int s_kb_dead, s_kb_anim, s_kb_del_n;
/* Una letra mantenida: se escribe al soltar; pasado TPAK_KB_HOLD_MS se abre
 * la tira de sus variantes y se escribe la que quede bajo el lápiz. */
static int s_kb_hold_key = -1, s_kb_hold_sel = -1;
static bool s_kb_hold_open;
static uint64_t s_kb_hold_at;
static char s_kb_text[PS2_NET_CHAT_MAX + 1];
static uint64_t s_kb_blink_at, s_kb_anim_at, s_kb_del_at;
static int s_chat_n, s_online_pressed = -1;
static uint64_t s_online_press_until, s_leave_armed_until, s_online_ping_at, s_online_dots_at;
/* Tras soltar, la tecla tocada se apaga en ONLINE_GLOW_FADE_MS. */
enum { ONLINE_GLOW_FADE_MS = 90, ONLINE_PRESS_MS = 60 };   /* destello rápido */
static unsigned online_glow(uint64_t now) {
    if (s_online_pressed < 0 || !s_online_press_until) return 0;
    if (now < s_online_press_until) return 255u;
    const uint64_t e = now - s_online_press_until;
    return e >= ONLINE_GLOW_FADE_MS ? 0u : (unsigned)(255u - e * 255u / ONLINE_GLOW_FADE_MS);
}
static unsigned s_online_ping;
static bool s_online_typing, s_online_desync;
/* El chat de la sesión (lo decide el anfitrión; ps2_net_chat_mode) y, en
 * modo stickers: el último de cada jugador en su cuadro (0 = P1, el
 * anfitrión) y cuándo llegó; el carrusel (desplazado en tarjetas: lo que
 * marca el lápiz al arrastrar y, al soltar, un ajuste suave a la tarjeta más
 * cercana); y una pausa entre envíos. */
enum { STK_TAP_SLOP = 6, STK_SNAP_MS = 180, STK_COOLDOWN_MS = 1000 };
static int s_chat_mode;
static int s_slot_sticker[2] = {-1, -1};
static uint64_t s_slot_at[2], s_stk_sent_at;
static float s_stk_scroll, s_stk_from, s_stk_to, s_stk_grab;
static uint64_t s_stk_snap_at;
static bool s_stk_touch, s_stk_drag;
static int s_stk_x0, s_stk_hit = -1;
static float stk_max(void) { return (float)(PS2_STICKER_COUNT - 4); }
static float stk_scroll(uint64_t now) {
    if (!s_stk_snap_at) return s_stk_scroll;
    const float t = (float)(now - s_stk_snap_at) / (float)STK_SNAP_MS;
    if (t >= 1.0f) { s_stk_snap_at = 0; s_stk_scroll = s_stk_to; return s_stk_scroll; }
    const float e = 1.0f - (1.0f - t) * (1.0f - t) * (1.0f - t);
    return s_stk_from + (s_stk_to - s_stk_from) * e;
}
static int stk_my_slot(void) { return ps2_netstate_guest() ? 1 : 0; }
/* Bloqueado: STK_COOLDOWN_MS tras cada envío (los stickers van por su canal,
 * sin cola: no hay que esperar a nada más). */
static bool s_stk_locked_shown;
static bool stk_locked(uint64_t now) {
    return s_stk_sent_at && now - s_stk_sent_at < STK_COOLDOWN_MS;
}
/* La hora de llegada se compara con la `now` de cada vuelta, que puede ser
 * algo anterior: sin las guardas de arriba, now - llegada salía negativo
 * (sin signo, enorme) y el sticker recibido se borraba en el acto. */
static bool s_slot_fresh[2];   /* recién llegado: su reloj empieza en el primer cuadro que lo dibuja */
static void stk_show(int slot, int sticker) {
    if (sticker < 0 || sticker >= PS2_STICKER_COUNT) return;
    s_slot_sticker[slot] = sticker; s_slot_at[slot] = osGetTime() | 1u; s_slot_fresh[slot] = true; s_redraw = true;
}
/* Algo se mueve en la pantalla de stickers: el carrusel o un sticker entrando o saliendo. */
static bool stk_animating(uint64_t now) {
    if (s_chat_mode != PS2_NET_CHAT_STICKERS) return false;
    if (s_stk_drag || s_stk_snap_at) return true;
    for (int k = 0; k < 2; ++k)
        if (s_slot_at[k] && (now < s_slot_at[k] || now - s_slot_at[k] < TPAK_STICKER_MOVE_MS + 20u ||
                             now - s_slot_at[k] + TPAK_STICKER_MOVE_MS + 20u > TPAK_STICKER_SHOW_MS)) return true;   /* subiendo o bajando */
    return false;
}

/* who NULL: un aviso de la sala ("*** David joined the room ***"). */
static void chat_add(const char *who, const char *text, bool mine) {
    if (s_chat_n == TPAK_CHAT_LINES) {
        memmove(s_chat_who[0], s_chat_who[1], sizeof s_chat_who[0] * (TPAK_CHAT_LINES - 1));
        memmove(s_chat_text[0], s_chat_text[1], sizeof s_chat_text[0] * (TPAK_CHAT_LINES - 1));
        memmove(&s_chat_mine[0], &s_chat_mine[1], sizeof s_chat_mine[0] * (TPAK_CHAT_LINES - 1));
        memmove(&s_chat_sys[0], &s_chat_sys[1], sizeof s_chat_sys[0] * (TPAK_CHAT_LINES - 1));
        s_chat_n--;
    }
    snprintf(s_chat_who[s_chat_n], sizeof s_chat_who[0], "%s", who ? who : "");
    snprintf(s_chat_text[s_chat_n], sizeof s_chat_text[0], "%s", text);
    s_chat_mine[s_chat_n] = mine; s_chat_sys[s_chat_n] = !who;
    s_chat_n++;
    if (!who) { s_redraw = true; return; }
    logf_("Chat %s: %s", who, text);
    s_redraw = true;
}
void ps2_menu_online_begin(void) {
    s_online = true; s_online_over = 0; s_chat_n = 0; s_online_pressed = -1; s_kb_open = false; s_online_begin_at = 0; s_online_wait_logo = true;
    s_kb_anim = TPAK_KB_ANIM_NONE; s_kb_text[0] = 0; s_kb_dead = 0; s_kb_del_at = 0;
    s_leave_armed_until = 0; s_online_typing = false; s_online_desync = false;
    s_online_ping = ps2_net_stats()->rtt_ms; s_online_ping_at = osGetTime();
    if (!s_net_player[0]) net_fetch_player();
    s_chat_on = true; s_mute_dirty = false; s_peer_muted = false;
    s_chat_mode = (int)ps2_net_chat_mode();
    s_slot_sticker[0] = s_slot_sticker[1] = -1; s_slot_at[0] = s_slot_at[1] = 0; s_stk_sent_at = 0;
    s_stk_scroll = 0.0f; s_stk_snap_at = 0; s_stk_touch = s_stk_drag = false; s_stk_hit = -1;
    {   /* Como en las salas de chat: quién está. */
        char t[PS2_NET_CHAT_MAX + 1];
        snprintf(t, sizeof t, tpak_tr("%s joined the room"), ps2_net_peer_name()); chat_add(NULL, t, false);
    }
    logf_("TPAK menu: partida en red con %s (chat: %s); el menú del port no se abre", ps2_net_peer_name(),
          s_chat_mode == PS2_NET_CHAT_STICKERS ? "stickers" : s_chat_mode == PS2_NET_CHAT_NONE ? "sin chat" : "texto");
    s_redraw = true;
}
/* Guardando en la SD (ps2_menu_saving, desde el hilo de las partidas): el
 * aviso se ve mientras escribe y, como un guardado dura ~200 ms, al menos
 * SAVING_MIN_MS desde que empezó (si no, sería un parpadeo). */
enum { SAVING_MIN_MS = 1500 };
static volatile bool s_saving_on;
static volatile uint64_t s_saving_since;
static bool s_saving_drawn;
void ps2_menu_saving(bool on) {
    if (on) { if (!s_saving_on) s_saving_since = osGetTime(); s_saving_on = true; }
    else s_saving_on = false;
}
static bool saving_shown(uint64_t now) { return s_saving_on || (s_saving_since && now - s_saving_since < SAVING_MIN_MS); }
static unsigned kb_anim_ms(int anim) {
    return anim == TPAK_KB_ANIM_PANEL_OUT ? TPAK_KB_PANEL_OUT_MS : anim == TPAK_KB_ANIM_KB_IN ? TPAK_KB_IN_MS :
           anim == TPAK_KB_ANIM_KB_OUT ? TPAK_KB_OUT_MS : TPAK_KB_PANEL_IN_MS;
}
static float kb_anim_t(uint64_t now) {
    if (!s_kb_anim) return 1.0f;
    const float t = (float)(now - s_kb_anim_at) / (float)kb_anim_ms(s_kb_anim);
    return t > 1.0f ? 1.0f : t;
}
static void kb_anim_start(int anim) { s_kb_anim = anim; s_kb_anim_at = osGetTime(); s_redraw = true; }
/* Las barras de señal: el Wi-Fi propio (0..3, el de la 3DS) y, con el otro,
 * también la ida y vuelta de la partida en red; se queda la peor de las dos.
 * Antes salían del ping al servidor de salas y en casa siempre estaban llenas. */
static int wifi_level(void) { const u8 w = osGetWifiStrength(); return w > 3 ? 3 : (int)w; }
static int rtt_level(unsigned rtt) { return rtt < 80 ? 3 : rtt < 150 ? 2 : rtt < 250 ? 1 : 0; }
static int link_level(unsigned rtt) { const int a = wifi_level(), b = rtt_level(rtt); return a < b ? a : b; }
static void online_view(TpakOnline *o) {
    memset(o, 0, sizeof *o);
    o->peer = ps2_net_peer_name();
    o->ping_ms = s_online_ping;
    o->signal = link_level(s_online_ping);
    o->desync = s_online_desync; o->peer_typing = s_online_typing && !s_online_over;
    o->over = s_online_over; o->restart_in = s_online_over ? online_restart_in(osGetTime()) : 0;
    o->guest = ps2_netstate_guest();
    o->lines = s_chat_n;
    for (int i = 0; i < s_chat_n; ++i) {
        o->who[i] = s_chat_who[i]; o->text[i] = s_chat_text[i]; o->mine[i] = s_chat_mine[i]; o->sys[i] = s_chat_sys[i];
    }
    o->chat_on = s_chat_on; o->peer_chat_off = s_peer_muted;
    o->chat_mode = s_chat_mode;
    o->me_slot = stk_my_slot();
    {
        const uint64_t now = osGetTime();
        for (int k = 0; k < 2; ++k) {
            if (s_slot_fresh[k] && s_slot_at[k]) { s_slot_fresh[k] = false; s_slot_at[k] = now | 1u; }
            o->slot_sticker[k] = s_slot_sticker[k];
            o->slot_ms[k] = !s_slot_at[k] ? 100000u : now > s_slot_at[k] ? (unsigned)(now - s_slot_at[k]) : 0u;
        }
        o->sticker_scroll = stk_scroll(now);
        o->sticker_locked = stk_locked(now);
    }
    o->kb_open = s_kb_open; o->kb_shift = s_kb_shift; o->kb_num = s_kb_num; o->kb_text = s_kb_text; o->kb_dead = s_kb_dead;
    o->kb_hold_key = s_kb_hold_open ? s_kb_hold_key : -1; o->kb_hold_sel = s_kb_hold_sel;
    o->kb_anim = s_kb_anim; o->kb_t = kb_anim_t(osGetTime());
    o->pressed = s_online_pressed; o->press_glow = online_glow(osGetTime());
    o->saving = saving_shown(osGetTime());
    if (s_kb_anim == TPAK_KB_ANIM_PANEL_OUT) o->pressed = TPAK_ONLINE_TYPE;   /* el campo sigue pulsado mientras baja */
    o->leave_armed = s_leave_armed_until && osGetTime() < s_leave_armed_until;
    o->ms = (unsigned)osGetTime();
}
/* El teclado propio: se abre en el panel y el juego sigue; el otro solo ve
 * "is typing" como aviso. */
/* Al acabar de bajar el panel: el teclado, con el borrador si lo había
 * (mayúscula solo si empieza de cero). */
static void kb_open(void) {
    s_kb_open = true; s_kb_shift = !s_kb_text[0]; s_kb_num = false; s_kb_dead = 0; s_kb_del_at = 0;
    ps2_net_chat_typing(true);
    s_redraw = true;
}
static void kb_close(void) {
    if (!s_kb_open) return;
    s_kb_open = false; s_kb_del_at = 0; s_kb_dead = 0;
    kb_anim_start(TPAK_KB_ANIM_KB_OUT);
    ps2_net_chat_typing(false);
}
/* La última letra (UTF-8: el byte de cabeza y los de continuación). */
static bool kb_backspace(void) {
    size_t n = strlen(s_kb_text);
    if (!n) return false;
    while (n > 1 && ((unsigned char)s_kb_text[n - 1] & 0xC0u) == 0x80u) --n;
    s_kb_text[n - 1] = 0;
    s_kb_shift = n <= 1;
    return true;
}
static void kb_key(int code) {
    size_t n = strlen(s_kb_text);
    switch (code) {
    case TPAK_KB_SHIFT: s_kb_shift = !s_kb_shift; ui_sound(UI_KEY_DEL); s_redraw = true; return;
    case TPAK_KB_NUM: s_kb_num = !s_kb_num; s_kb_dead = 0; break;
    case TPAK_KB_ACCENT: s_kb_dead = (s_kb_dead + 1) % TPAK_KB_MARKS; break;   /* á, à, â, ä, nada */
    case TPAK_KB_BACK:
        if (s_kb_dead) s_kb_dead = 0; else if (!kb_backspace()) { ui_sound(UI_DENIED); return; }
        ui_sound(UI_KEY_DEL); s_redraw = true; return;
    case TPAK_KB_CANCEL: kb_close(); ui_sound(UI_KEY_DEL); return;
    case TPAK_KB_SEND:
        while (n && s_kb_text[n - 1] == ' ') s_kb_text[--n] = 0;
        if (!n) { ui_sound(UI_DENIED); return; }
        /* Enviado, el teclado sigue abierto y vacío para el siguiente; la flecha abajo vuelve al panel. */
        if (ps2_net_chat_send(s_kb_text)) { chat_add(s_net_player, s_kb_text, true); s_kb_text[0] = 0; s_kb_shift = true; s_kb_dead = 0; ui_sound(UI_KEY_DEL); s_redraw = true; }
        else ui_sound(UI_DENIED);
        return;
    default: {
        unsigned c = (unsigned)code;
        if (c < 32 || c == 127 || c > 255) { ui_sound(UI_DENIED); return; }
        if (s_kb_shift) c = tpak_upper(c);
        if (s_kb_dead) { const unsigned a = tpak_accented(c, s_kb_dead); if (a) c = a; s_kb_dead = 0; }
        char ch[4]; const int len = tpak_utf8(c, ch);
        if (n + (size_t)len > PS2_NET_CHAT_MAX) { ui_sound(UI_DENIED); return; }
        memcpy(s_kb_text + n, ch, (size_t)len + 1);
        /* Lo escrito no pasa del campo: la letra que no cabe a lo ancho no entra. */
        if (!tpak_kb_fits(s_kb_text)) { s_kb_text[n] = 0; ui_sound(UI_DENIED); return; }
        /* Mayúscula sola al empezar, tras ¿ o ¡ al empezar, y tras un punto, ? o ! con espacio. */
        s_kb_shift = (c == ' ' && n >= 1 && (s_kb_text[n - 1] == '.' || s_kb_text[n - 1] == '?' || s_kb_text[n - 1] == '!')) ||
                     ((c == 0xBFu || c == 0xA1u) && s_kb_shift);
        break;
    }
    }
    ui_sound(UI_KEY);
    s_redraw = true;
}
/* Un sticker: a su cuadro (el propio) y al otro, con una pausa entre envíos. */
static void stk_send(int sticker) {
    const uint64_t now = osGetTime();
    if (stk_locked(now)) return;   /* la tira está apagada: no hace nada */
    if (!ps2_net_sticker_send((unsigned)sticker)) { ui_sound(UI_DENIED); return; }
    s_stk_sent_at = now;
    stk_show(stk_my_slot(), sticker);
    logf_("Chat %s: sticker %d", s_net_player, sticker);
    ui_sound(UI_PRESS);
}
/* El carrusel con el lápiz: al tocar, se recuerda dónde; si se mueve más de
 * STK_TAP_SLOP px es un arrastre (no envía) y el carrusel lo sigue; al soltar
 * sin arrastrar, envía el tocado; tras arrastrar, se ajusta a una tarjeta. */
static bool stk_touch(uint32_t down, uint32_t held) {
    if (s_chat_mode != PS2_NET_CHAT_STICKERS || !s_chat_on || s_online_over) { s_stk_touch = false; return false; }
    const uint64_t now = osGetTime();
    if (down & KEY_TOUCH) {
        touchPosition p; hidTouchRead(&p);
        if (!tpak_in_sticker_carousel(p.px, p.py)) return false;
        s_stk_scroll = stk_scroll(now); s_stk_snap_at = 0;
        s_stk_touch = true; s_stk_drag = false; s_stk_x0 = p.px; s_stk_grab = s_stk_scroll;
        TpakOnline o; online_view(&o);
        s_stk_hit = tpak_online_hit(&o, p.px, p.py);
        if (stk_locked(now) && s_stk_hit >= 0) s_stk_hit = -2;   /* bloqueado: se puede arrastrar, no enviar (al soltar, aviso) */
        s_online_pressed = s_stk_hit; s_online_press_until = s_stk_hit >= 0 ? now + 100000u : 0; s_redraw = true;
        return true;
    }
    if (!s_stk_touch) return false;
    if (held & KEY_TOUCH) {
        touchPosition p; hidTouchRead(&p);
        const int dx = p.px - s_stk_x0;
        if (!s_stk_drag && (dx >= STK_TAP_SLOP || dx <= -STK_TAP_SLOP)) {
            s_stk_drag = true; s_online_pressed = -1; s_online_press_until = 0;
        }
        if (s_stk_drag) {
            float to = s_stk_grab - (float)dx / (float)(TPAK_STK_CELL_W + TPAK_STK_GAP);
            if (to < -0.3f) to = -0.3f;
            if (to > stk_max() + 0.3f) to = stk_max() + 0.3f;
            if (to != s_stk_scroll) { s_stk_scroll = to; s_redraw = true; }
        }
        return true;
    }
    /* Soltado. */
    s_stk_touch = false;
    if (s_stk_drag) {
        s_stk_drag = false;
        float to = (float)lroundf(s_stk_scroll);
        if (to < 0.0f) to = 0.0f;
        if (to > stk_max()) to = stk_max();
        s_stk_from = s_stk_scroll; s_stk_to = to; s_stk_snap_at = now | 1u;
        if ((int)to != (int)lroundf(s_stk_grab)) ui_sound(UI_MOVE);
    } else if (s_stk_hit == -2) {
        ui_sound(UI_DENIED);   /* aún no llegó el anterior: la tira está apagada */
        logf_("Chat: sticker bloqueado (pausa entre envíos)");
    } else if (s_stk_hit >= TPAK_ONLINE_STICKER0 && s_stk_hit < TPAK_ONLINE_STICKER0 + PS2_STICKER_COUNT) {
        s_online_press_until = now + ONLINE_PRESS_MS;
        stk_send(s_stk_hit - TPAK_ONLINE_STICKER0);
    }
    s_stk_hit = -1; s_redraw = true;
    return true;
}
static void online_tap(int id) {
    const uint64_t now = osGetTime();
    s_online_pressed = id; s_online_press_until = now + ONLINE_PRESS_MS; s_redraw = true;
    if (id == TPAK_ONLINE_LEAVE) {
        if (s_online_over) return;   /* la cuenta atrás: ya no hay botón */
        if (s_leave_armed_until && now < s_leave_armed_until) {
            ps2_net_close();
            s_online_over = 1; s_online_over_at = now; s_leave_armed_until = 0;
            logf_("TPAK menu: sesión en red terminada (LEAVE)");
            ui_sound(UI_BACK);
        } else { s_leave_armed_until = now + 3000u; ui_sound(UI_PRESS); }
        return;
    }
    if (s_online_over) return;
    if (s_kb_open && id >= TPAK_ONLINE_KEY0) {
        TpakKey k[TPAK_KB_MAX];
        const int n = tpak_kb_keys(s_kb_num, k), i = id - TPAK_ONLINE_KEY0;
        if (i < n) {
            /* Una letra con variantes: espera a soltar (o a que se abra su tira). */
            unsigned var[TPAK_KB_VAR_MAX];
            if (tpak_kb_variants(k[i].code, s_kb_shift && !s_kb_num, var)) {
                s_kb_hold_key = i; s_kb_hold_open = false; s_kb_hold_sel = -1; s_kb_hold_at = now;
                s_online_press_until = now + 100000u;   /* encendida mientras se mantiene */
                return;
            }
            kb_key(k[i].code);
            /* Del mantenido: tras una pausa, borra seguido. */
            if (k[i].code == TPAK_KB_BACK) { s_kb_del_at = now + KB_DEL_DELAY_MS; s_kb_del_n = 0; }
        }
        return;
    }
    if (id == TPAK_ONLINE_TOGGLE) { s_chat_on = !s_chat_on; s_mute_dirty = true; ui_sound(UI_PRESS); s_redraw = true; return; }
    /* El campo: el panel baja y sale, y sube el teclado. */
    if (id == TPAK_ONLINE_TYPE && s_chat_on && !s_kb_anim && !s_kb_open) { ui_sound(UI_MOVE); kb_anim_start(TPAK_KB_ANIM_PANEL_OUT); return; }
}
/* La letra mantenida: abre la tira, sigue al lápiz y, al soltar, escribe. */
static bool kb_hold_update(uint32_t held, uint64_t now) {
    if (s_kb_hold_key < 0) return false;
    TpakKey k[TPAK_KB_MAX];
    const int n = tpak_kb_keys(s_kb_num, k);
    if (s_kb_hold_key >= n || !s_kb_open) { s_kb_hold_key = -1; s_kb_hold_open = false; return false; }
    const TpakKey *key = &k[s_kb_hold_key];
    unsigned var[TPAK_KB_VAR_MAX];
    const int nv = tpak_kb_variants(key->code, s_kb_shift && !s_kb_num, var);
    if (held & KEY_TOUCH) {
        if (!s_kb_hold_open && now - s_kb_hold_at >= TPAK_KB_HOLD_MS) { s_kb_hold_open = true; s_kb_hold_sel = 0; ui_sound(UI_KEY); s_redraw = true; }
        if (s_kb_hold_open) {
            touchPosition p; hidTouchRead(&p);
            int sel = -1;
            for (int v = 0; v < nv; ++v) {
                const TpakRect r = tpak_kb_variant_rect(key->r, nv, v);
                /* A lo ancho manda la columna; a lo alto vale desde la tira hasta la tecla. */
                if (p.px >= r.x - 1 && p.px < r.x + r.w + 1 && p.py >= r.y - 10 && p.py < key->r.y + key->r.h + 6) sel = v;
            }
            if (sel != s_kb_hold_sel) { s_kb_hold_sel = sel; if (sel >= 0) ui_sound(UI_KEY); s_redraw = true; }
        }
        return true;
    }
    /* Soltado: sin tira, la letra; con tira, la elegida (fuera de ella, nada). */
    const int code = !s_kb_hold_open ? key->code : s_kb_hold_sel >= 0 ? (int)var[s_kb_hold_sel] : 0;
    s_kb_hold_key = -1; s_kb_hold_open = false; s_kb_hold_sel = -1;
    s_online_press_until = now + ONLINE_PRESS_MS; s_redraw = true;
    if (code) kb_key(code);
    return true;
}
/* Del mantenido con el lápiz encima: repite, más deprisa tras unas letras. */
static void online_held(uint32_t held, uint64_t now) {
    if (kb_hold_update(held, now)) return;
    if (!(held & KEY_TOUCH)) { s_kb_del_at = 0; return; }
    if (!s_kb_open || s_kb_anim) { s_kb_del_at = 0; return; }
    touchPosition p; hidTouchRead(&p);
    TpakOnline o; online_view(&o);
    const int id = tpak_online_hit(&o, p.px, p.py);
    /* La tecla sigue encendida mientras el lápiz está encima. */
    if (id >= TPAK_ONLINE_KEY0 && id == s_online_pressed && s_online_press_until && now + 60u > s_online_press_until) s_online_press_until = now + 60u;
    if (!s_kb_del_at) return;
    TpakKey k[TPAK_KB_MAX];
    const int n = tpak_kb_keys(s_kb_num, k), i = id - TPAK_ONLINE_KEY0;
    if (id < TPAK_ONLINE_KEY0 || i >= n || k[i].code != TPAK_KB_BACK) { s_kb_del_at = 0; return; }
    s_online_pressed = id; s_online_press_until = now + ONLINE_PRESS_MS;
    if (now < s_kb_del_at) return;
    if (!kb_backspace()) { s_kb_del_at = 0; return; }
    if ((s_kb_del_n++ & 1) == 0) ui_sound(UI_KEY_DEL);
    s_kb_del_at = now + (s_kb_del_n > 8 ? KB_DEL_FAST_MS : KB_DEL_REPEAT_MS);
    s_redraw = true;
}
/* Solo el lápiz: los botones siguen siendo del juego. */
static bool online_input(uint32_t down, uint32_t held) {
    if (s_online_wait_logo) return (down | held) & KEY_TOUCH;   /* aún en negro: nada que tocar */
    if (stk_touch(down, held)) return true;
    if (!(down & KEY_TOUCH)) { online_held(held, osGetTime()); return (held & KEY_TOUCH) != 0; }
    touchPosition p; hidTouchRead(&p);
    TpakOnline o; online_view(&o);
    const int id = tpak_online_hit(&o, p.px, p.py);
    if (id >= 0) online_tap(id);
    return true;
}
static void online_update(uint64_t now) {
    if (s_online_press_until && now >= s_online_press_until + ONLINE_GLOW_FADE_MS) { s_online_press_until = 0; s_online_pressed = -1; s_redraw = true; }
    if (s_leave_armed_until && now >= s_leave_armed_until) { s_leave_armed_until = 0; s_redraw = true; }
    if (s_kb_open && now - s_kb_blink_at >= 500u) { s_kb_blink_at = now; s_redraw = true; }   /* el cursor */
    if (s_online_over) {
        if (s_kb_open || s_kb_anim) { s_kb_open = false; s_kb_anim = TPAK_KB_ANIM_NONE; s_kb_del_at = 0; s_redraw = true; }
        /* La cuenta atrás: un cuadro nuevo por segundo y, al final, uno por cuadro para el fundido. */
        const int in = online_restart_in(now);
        if (in != s_restart_shown) { s_restart_shown = in; s_redraw = true; }
        if (online_restart_fade(now)) s_redraw = true;
        if (now - s_online_over_at >= ONLINE_RESTART_MS && !s_restart_due) { s_restart_due = true; logf_("TPAK menu: sesión acabada, el juego se reinicia"); }
        return;
    }
    char text[PS2_NET_CHAT_MAX + 1];
    /* Con Chat OFF, lo que llega se descarta sin sonar. */
    while (ps2_net_chat_receive(text, sizeof text)) {
        if (!s_chat_on || s_chat_mode != PS2_NET_CHAT_TEXT) continue;
        chat_add(ps2_net_peer_name(), text, false); ui_sound(UI_MOVE);
    }
    {   /* Los stickers del otro, por su canal. */
        const int st = ps2_net_sticker_receive();
        if (st >= 0 && st < PS2_STICKER_COUNT && s_chat_on && s_chat_mode == PS2_NET_CHAT_STICKERS) {
            stk_show(!stk_my_slot(), st); ui_sound(UI_MOVE); logf_("Chat %s: sticker %d", ps2_net_peer_name(), st);
        }
    }
    /* Se acaba el bloqueo de los stickers: la tira, otra vez encendida. */
    if (s_chat_mode == PS2_NET_CHAT_STICKERS && stk_locked(now) != s_stk_locked_shown) { s_stk_locked_shown = !s_stk_locked_shown; s_redraw = true; }
    /* Un sticker que ya cumplió su tiempo: fuera de su cuadro. */
    for (int k = 0; k < 2; ++k)
        if (s_slot_at[k] && now >= s_slot_at[k] && now - s_slot_at[k] >= TPAK_STICKER_SHOW_MS) { s_slot_at[k] = 0; s_slot_sticker[k] = -1; s_redraw = true; }
    const Ps2NetStats *ns = ps2_net_stats();
    if (ns->state == PS2_NET_LOST || ns->state == PS2_NET_OFF) {
        /* El otro se fue o se cortó (apagado, menú HOME, sin red): para quien
         * sigue, lo mismo que si hubiera pulsado LEAVE ("X left the room"). */
        s_online_over = ns->end_reason == PS2_NET_END_GBTOWER ? 4 : ns->state == PS2_NET_OFF && !ns->peer_left ? 1 : 2; s_online_over_at = now;
        logf_("TPAK menu: sesión en red terminada (%s)", s_online_over == 4 ? "GB Tower" : ns->peer_left ? "el otro se fue" : s_online_over == 2 ? "conexión perdida" : "LEAVE");
        s_redraw = true;
        return;
    }
    /* El chat apagado o encendido, al otro; y lo que él diga del suyo. */
    if (s_mute_dirty && ps2_net_chat_mute(!s_chat_on)) s_mute_dirty = false;
    if (ps2_net_peer_muted() != s_peer_muted) { s_peer_muted = !s_peer_muted; s_redraw = true; }
    /* La entrada y la salida del teclado, paso a paso. */
    if (s_kb_anim && kb_anim_t(now) >= 1.0f) {
        switch (s_kb_anim) {
        case TPAK_KB_ANIM_PANEL_OUT: kb_open(); kb_anim_start(TPAK_KB_ANIM_KB_IN); break;
        case TPAK_KB_ANIM_KB_OUT: kb_anim_start(TPAK_KB_ANIM_PANEL_IN); break;
        default: s_kb_anim = TPAK_KB_ANIM_NONE; s_redraw = true; break;
        }
    }
    const bool typing = ps2_net_peer_typing() && s_chat_on, desync = ns->state == PS2_NET_DESYNC;
    if (typing != s_online_typing || desync != s_online_desync) { s_online_typing = typing; s_online_desync = desync; s_redraw = true; }
    if (typing && now - s_online_dots_at >= 400u) { s_online_dots_at = now; s_redraw = true; }
    /* El ping, cada segundo y solo si cambió de verdad. */
    if (now - s_online_ping_at >= 1000u) {
        s_online_ping_at = now;
        const unsigned p = ns->rtt_ms, d = p > s_online_ping ? p - s_online_ping : s_online_ping - p;
        if (d >= 3) { s_online_ping = p; s_redraw = true; }
    }
}

static void menu_activate_focus(void) {
    if (s_nav_focus == TPAK_ID_CLOCK || s_nav_focus == TPAK_ID_PAK1 || s_nav_focus == TPAK_ID_PAK2 ||
        s_nav_focus == TPAK_ID_OPTIONS || s_nav_focus == TPAK_ID_NET) ui_sound(UI_PRESS);
    else if (s_nav_focus == TPAK_ID_REMOVE ||
             ((s_nav_focus == TPAK_ID_CAROUSEL || s_nav_focus == TPAK_ID_SAVE) && menu_action() == TPAK_ID_REMOVE)) ui_sound(UI_BACK);
    else if (s_nav_focus != TPAK_ID_RESUME) ui_sound(UI_PRESS);
    /* A en el carrusel o en la partida: lo mismo que el botón de acción. */
    if (s_nav_focus == TPAK_ID_CAROUSEL || s_nav_focus == TPAK_ID_SAVE) {
        const int action = menu_action();
        if (action == TPAK_ID_REMOVE) menu_remove();
        else if (menu_focus_enabled(TPAK_ID_CONNECT)) menu_connect();
    } else switch (s_nav_focus) {
    case TPAK_ID_CLOCK: case TPAK_ID_PAK1: case TPAK_ID_PAK2: menu_go_tab(s_nav_focus); break;
    case TPAK_ID_CONNECT: menu_connect(); s_nav_focus = menu_action(); break;
    case TPAK_ID_REMOVE: menu_remove(); s_nav_focus = menu_action(); break;
    case TPAK_ID_OPTIONS: case TPAK_ID_NET: menu_go_tab(s_nav_focus); break;
    case TPAK_ID_RESUME: if (s_net_tab) net_back(); else menu_leave(false); break;
    }
    s_redraw = true;
}
/* La instantánea que ps2_tpak_view.h dibuja y comprueba al tocar. */
/* La hora local de la consola (time() ya la da en local) y la batería. */
static void menu_clock(TpakView *v) {
    const time_t t = time(NULL);
    struct tm tm;
    if (t > 0 && gmtime_r(&t, &tm)) {
        v->has_clock = true;
        v->hour = tm.tm_hour; v->minute = tm.tm_min; v->second = tm.tm_sec; v->weekday = tm.tm_wday;
        v->day = tm.tm_mday; v->month = tm.tm_mon; v->year = tm.tm_year + 1900;
    }
    /* La batería cada 10 s, no en cada cuadro: con el menú animado (los puntos
     * de "Connecting") eran 60 llamadas por segundo, y Azahar, que no
     * implementa MCUHWC_GetBatteryLevel, llenaba su registro hasta caerse. */
    static uint64_t s_battery_at;
    static int s_battery = -1, s_battery_pct = -1;
    static bool s_charging;
    const uint64_t now = osGetTime();
    if (!s_battery_at || net_since(now, s_battery_at) >= 10000u) {
        s_battery_at = now | 1u;
        u8 level = 0, charging = 0;
        s_battery = -1;
        if (s_ptmu && R_SUCCEEDED(PTMU_GetBatteryLevel(&level))) s_battery = level > 5 ? 5 : level;
        /* El porcentaje exacto lo da el MCU; sin él, el nivel de ptm (0-5) en quintos. */
        u8 percent = 0;
        s_battery_pct = s_mcuhwc && R_SUCCEEDED(MCUHWC_GetBatteryLevel(&percent)) ? (percent > 100 ? 100 : percent)
                      : s_battery >= 0 ? s_battery * 20 : -1;
        if (s_ptmu && R_SUCCEEDED(PTMU_GetBatteryChargeState(&charging))) s_charging = charging != 0;
    }
    v->battery = s_battery; v->battery_pct = s_battery_pct; v->charging = s_charging;
}
static void menu_view(TpakView *v) {
    memset(v, 0, sizeof *v);
    const uint64_t now = osGetTime();
    slot_follow();
    menu_clock(v);
    v->ms = (unsigned)now;
    v->home = s_home; v->options = s_options; v->prelaunch = s_prelaunch; v->connected = s_info[s_slot].connected;
    v->net = s_net_tab; v->net_screen = s_net_screen; v->net_focus = s_net_focus; v->net_state = s_net_state;
    v->net_kind = s_net_kind; v->net_room_type = s_net_room_type; v->net_chat = s_net_chat; v->net_has_password = s_net_pass[0] != 0; v->net_pass = s_net_pass;
    v->net_port = s_net_port; v->net_delay = s_net_delay;
    v->net_address = s_net_address; v->net_ip = s_net_ip; v->net_message = s_net_why;
    v->net_server = s_net_server; v->net_player = s_net_player; v->net_room_name = s_net_room; v->net_room_active = s_net_active;
    v->rooms = s_rooms; v->room_count = s_room_count; v->room_sel = s_room_sel;
    v->list_state = s_list_state; v->ping_ms = s_ping; v->online_rooms = s_online_rooms; v->online_players = s_online_players;
    v->net_phase = s_net_tab ? net_phase() : TPAK_PHASE_NONE;
    v->net_online = s_net_online;
    v->room_info = s_room_info && s_net_screen == TPAK_NET_ROOMS;
    {   /* Animaciones: cada cambio arranca su reloj. */
        const int key = s_net_tab ? s_net_screen * 4 + net_phase() : -1;
        if (key != s_anim_screen_key) { s_anim_from_net = s_anim_screen_key >= 0 && key >= 0; s_anim_screen_key = key; s_anim_enter_at = now | 1u; }
        if (now < s_black_until) s_anim_enter_at = now | 1u;   /* la entrada empieza tras el negro */
        if (s_room_sel != s_anim_cursor_target) {
            const float t = net_anim_t(now, s_anim_cursor_at, NET_ANIM_CURSOR_MS);
            const float e = t >= 1.0f ? 1.0f : 1.0f - (1.0f - t) * (1.0f - t) * (1.0f - t);
            const float cur = s_anim_cursor_target < 0 ? (float)s_room_sel : s_anim_cursor_from + ((float)s_anim_cursor_target - s_anim_cursor_from) * e;
            s_anim_cursor_from = cur; s_anim_cursor_target = s_room_sel; s_anim_cursor_at = now | 1u;
        }
        const bool info = v->room_info;
        if (info != s_anim_info_shown) { s_anim_info_shown = info; s_anim_info_at = now | 1u; }
        const int card = s_net_tab && s_net_screen == TPAK_NET_HOME && s_net_online && s_nav_focus != TPAK_ID_NET && s_net_focus >= 0 && s_net_focus <= 2 ? s_net_focus : -1;
        if (card != s_anim_card_shown) { s_anim_card_prev = s_anim_card_shown; s_anim_card_shown = card; s_anim_card_at = now | 1u; }
        if (s_net_online != s_anim_online_shown) { s_anim_online_shown = s_net_online; s_anim_online_at = now | 1u; }
        v->net_enter_ms = s_anim_enter_at ? (unsigned)net_since(now, s_anim_enter_at) : 100000u;
        {   /* Las franjas de los bordes: entran al llegar desde otra pantalla
             * de Netplay y salen antes de irse. */
            float hide = 0.0f;
            if (s_anim_from_net) { const float u = 1.0f - net_anim_t(now, s_anim_enter_at, NET_BANDS_MS); hide = u * u * u; }
            const bool exiting = s_flash_fn && s_exit_at;
            if (exiting) { const float t = net_anim_t(now, s_exit_at, s_exit_ms); hide = 1.0f - (1.0f - t) * (1.0f - t); }
            v->net_band_hide = hide;
            /* El contenido: en el inicio sale y vuelve con las franjas; en los
             * submenús solo se va (al entrar, Rooms tiene su carga y cascada). */
            /* En Create y Direct, al entrar, los campos suben desde abajo
             * aclarándose. */
            const bool fields = s_net_screen == TPAK_NET_CREATE || s_net_screen == TPAK_NET_DIRECT;
            v->net_content_hide = s_net_screen == TPAK_NET_HOME || exiting || fields ? hide : 0.0f;
            v->net_content_rise = (fields || s_net_screen == TPAK_NET_HOME) && !exiting;
        }
        {
            const float t = net_anim_t(now, s_anim_cursor_at, NET_ANIM_CURSOR_MS);
            const float e = 1.0f - (1.0f - t) * (1.0f - t) * (1.0f - t);
            v->room_cursor = s_anim_cursor_from + ((float)s_room_sel - s_anim_cursor_from) * e;
        }
        v->room_info_t = info ? net_anim_t(now, s_anim_info_at, NET_ANIM_INFO_OPEN_MS)
                              : 1.0f - net_anim_t(now, s_anim_info_at, NET_ANIM_INFO_CLOSE_MS);
        v->card_t = net_anim_t(now, s_anim_card_at, NET_ANIM_CARD_MS);
        v->card_prev = s_anim_card_prev;
        v->online_t = net_anim_t(now, s_anim_online_at, NET_ANIM_ONLINE_MS);
    }
    v->join_step = s_net_state == PS2_MENU_NET_PREPARING ? 0 : s_net_kind == TPAK_KIND_ROOM_JOIN && ps2_net_room_joined() ? 2 : 1;
    v->me_host = s_net_kind == TPAK_KIND_ROOM_CREATE || s_net_kind == TPAK_KIND_DIRECT_HOST;
    v->peer_present = s_net_state == PS2_MENU_NET_CONNECTED;
    v->me_ready = v->peer_present && ps2_net_my_ready();
    v->me_signal = wifi_level();
    v->peer_signal = v->peer_present ? link_level(ps2_net_stats()->rtt_ms) : 0;
    v->net_sync = v->peer_present ? ps2_netstate_progress() : 0;
    {   /* Cuándo acabó de compartirse (para el "Done!" de arriba). */
        static uint64_t done_at;
        if (v->net_sync < 100u) done_at = 0;
        else if (!done_at) done_at = now | 1u;
        v->net_sync_done_ms = done_at ? (unsigned)(now - done_at) + 1u : 0u;
    }
    v->peer_ready = v->peer_present && ps2_net_peer_ready();
    v->peer_name = ps2_net_peer_name();
    v->searching = s_scan_state == 1;
    v->resume_slide = launch_slide(osGetTime());
    v->connecting = v->searching || s_connecting || s_connect_pending;
    v->selected = s_selected_game; v->slot = (int)s_slot;
    v->scroll = car_pos(now);
    menu_tint_follow(now);
    for (unsigned i = 0; i < SLOTS; ++i) {
        v->slot_game[i] = s_info[i].connected ? game_index(s_info[i].game) : -1;
        v->tint[i] = menu_tint(i, now); v->tint_game[i] = s_tint_game[i];
    }
    v->focus = s_nav_focus; v->option_focus = s_option_focus; v->pressed = s_pressed_button;
    LightLock_Lock(&s_scan_lock);
    for (int g = 0; g < TPAK_GAMES; ++g) v->rom_found[g] = rom_found(g);
    LightLock_Unlock(&s_scan_lock);
    v->status = v->searching || !strcmp(s_status, "Searching for ROMs and VC saves...") ? "" : s_status;
    v->toast = v->prelaunch ? NULL : v->status;
    const Ps2TpakInfo *p = &s_info[s_slot];
    v->save_source = p->vc ? (p->writeback ? "Virtual Console" : "Virtual Console (SD copy)") : "SD card";
    v->rom_name = base_name(p->rom_path);
    v->screen_mode = s_screen_full ? "FULL" : "4:3";
    static const char *const names[PS2_LANG_COUNT] = { "English", "Español", "Français", "Deutsch", "Italiano" };
    const int shown = s_lang_pick >= 0 && !s_lang_changing ? s_lang_pick : s_language;
    v->language = names[shown];
    v->lang_pending = shown != s_language;
    /* "Changing language" hasta que la ROM del idioma elegido está lista. */
    if (s_lang_changing && ps2_menu_game_ready && ps2_menu_game_ready()) {
        s_lang_changing = false; s_lang_pick = -1;
        set_status("Done!");
        s_status_until = now + 1500u;   /* luego, otra vez "Choose an option." */
    }
    v->lang_changing = s_lang_changing;
    for (unsigned row = 0; row < TPAK_OPTION_COUNT; ++row) {
        v->switch_pos[row] = option_switch_pos(row, now);
        v->option_unavailable[row] = option_unavailable(row);
    }
    v->here = any_pak_holds();
    v->net_two_paks = s_info[0].connected && s_info[1].connected && !net_locked();
    {   /* P1/P2: adónde conecta A y de dónde retira B el cartucho del centro. */
        const int add = connect_target();
        v->pak_add = add; v->pak_remove = remove_target();
        v->paks_full = add < 0 && !v->here && v->pak_remove < 0;
    }
    VcEntry e;
    {
        VcEntry any[1];
        LightLock_Lock(&s_scan_lock);
        v->vc_found = s_selected_game >= 0 && game_vcs(s_selected_game, any, 1) > 0;
        LightLock_Unlock(&s_scan_lock);
    }
    if (p->connected && !p->vc && game_index(p->game) == s_selected_game) {
        VcEntry list[MAX_VCS];
        LightLock_Lock(&s_scan_lock);
        const unsigned n = s_scan_state == 2 ? game_vcs(s_selected_game, list, MAX_VCS) : 0;
        v->sd_not_vc = n > 0;
        /* ¿Alguna ROM de la SD sirve para alguna de esas partidas VC? Si no, es
         * otra edición (otro idioma: la VC de Rojo 0004000000171900 es la
         * española) y reconectar volvería al .sav: se dice cuál hace falta. */
        bool fits = false;
        for (unsigned i = 0; i < s_nroms && !fits; ++i) {
            if (game_index(s_roms[i].info.game) != s_selected_game) continue;
            for (unsigned k = 0; k < n && !fits; ++k)
                fits = list[k].injected ? psr_gb_same_cartridge(&s_roms[i].info, &list[k].rom) : ps2_vc_matches_rom(list[k].title, &s_roms[i].info);
        }
        LightLock_Unlock(&s_scan_lock);
        static const char *const languages[] = {"English", "German", "French", "Spanish", "Italian"};
        const uint32_t low = n ? (uint32_t)list[0].title : 0;
        v->vc_language = !n || fits || list[0].injected ? NULL
                       : low >= 0x00172600u ? languages[((low - 0x00172600u) >> 8) / 3]
                       : low >= 0x00171000u && ((low - 0x00171000u) >> 8) / 3 < 5 ? languages[((low - 0x00171000u) >> 8) / 3] : NULL;
    }
    v->save_count = (int)pick_count();
    if (v->save_count >= 1) v->save_pick = s_pick[s_selected_game] < 0 || s_pick[s_selected_game] >= v->save_count ? 0 : s_pick[s_selected_game];
    if (v->save_count >= 2 && picked_entry(s_selected_game, &e)) {
        /* Con varias partidas, el entrenador de la elegida, conectada o no. */
        v->save_pick = s_pick[s_selected_game]; v->save_injected = e.injected;
        snprintf(v->trainer, sizeof v->trainer, "%s", e.trainer);
        v->trainer_id = e.trainer_id; v->has_trainer = e.trainer[0] != 0; v->female = e.female;
    } else if (p->connected && p->trainer[0] && game_index(p->game) == s_selected_game) {
        snprintf(v->trainer, sizeof v->trainer, "%s", p->trainer);
        v->trainer_id = p->trainer_id; v->has_trainer = true; v->female = p->female;
    }
}
static int menu_touch_target(int x, int y) {
    TpakView v; menu_view(&v);
    const int id = tpak_hit(&v, x, y);
    if (!id || v.options || v.net) return id;
    if ((id >= TPAK_ID_GAME0 && id < TPAK_ID_GAME0 + TPAK_GAMES) || id == TPAK_ID_PREV || id == TPAK_ID_NEXT ||
        id == TPAK_ID_SAVE_PREV || id == TPAK_ID_SAVE_NEXT) return id;
    return menu_focus_enabled(id) ? id : 0;
}
static void menu_tap(int x, int y) {
    /* Con la ficha de una sala abierta, la lista está bloqueada: tocar fuera
     * de la ficha (y de Go back / Join) la cierra, como B. */
    if (s_net_tab && s_net_screen == TPAK_NET_ROOMS && s_room_info && y < 200 && s_room_sel >= 0 && s_room_sel < s_room_count) {
        const TpakRect card = tpak_room_card_rect(&s_rooms[s_room_sel]);
        if (!tpak_in(card, x, y)) { s_room_info = false; ui_sound(UI_BACK); s_redraw = true; }
        return;
    }
    const int id = menu_touch_target(x, y);
    if (!id) return;
    if (id == TPAK_ID_CLOCK || id == TPAK_ID_PAK1 || id == TPAK_ID_PAK2 || id == TPAK_ID_OPTIONS || id == TPAK_ID_NET) {
        if (net_busy()) { deny("Cancel the connection first."); return; }
        s_nav_focus = id; menu_activate_focus(); return;
    }
    if (s_net_tab) { net_tap(id); return; }
    if (s_options) {
        s_option_focus = id - TPAK_ID_OPTION0; s_nav_focus = TPAK_ID_OPTION0;
        /* Language con el lápiz: un toque pasa al siguiente idioma y otro, con
         * uno ya elegido, lo confirma (como A). */
        if (s_option_focus == TPAK_OPT_LANGUAGE && (s_lang_pick < 0 || s_lang_pick == s_language)) lang_step(1);
        else option_toggle((unsigned)s_option_focus);
        return;
    }
    /* Las flechas y los cartuchos de los lados mueven el carrusel; tocar el
     * del centro hace lo del botón de acción. */
    if (id == TPAK_ID_PREV || id == TPAK_ID_NEXT) { s_nav_focus = TPAK_ID_CAROUSEL; menu_browse(s_selected_game + (id == TPAK_ID_NEXT ? 1 : -1)); return; }
    if (id == TPAK_ID_SAVE_PREV || id == TPAK_ID_SAVE_NEXT) { s_nav_focus = TPAK_ID_SAVE; menu_pick(id == TPAK_ID_SAVE_NEXT ? 1 : -1); return; }
    if (id == TPAK_ID_SAVE) { s_nav_focus = id; s_redraw = true; return; }   /* tocar el número solo lo enfoca */
    if (id >= TPAK_ID_GAME0 && id < TPAK_ID_GAME0 + TPAK_GAMES) {
        s_nav_focus = TPAK_ID_CAROUSEL;
        if (id - TPAK_ID_GAME0 != s_selected_game) menu_browse(id - TPAK_ID_GAME0);
        else menu_activate_focus();
        return;
    }
    s_nav_focus = id;
    menu_activate_focus();
}
/* X: empieza la búsqueda, o la detiene y se queda con lo encontrado. */
static void menu_search_toggle(void) {
    if (s_scan_state == 1) {
        if (s_scan_cancel) return;
        s_scan_cancel = true;
    } else {
        s_connect_pending = false;
        start_scan(true);   /* X: sin la caché, por si un título cambió */
        set_status("Searching for ROMs and VC saves...");
    }
    ui_sound(UI_PRESS);
}
/* Mientras algo se abre, se cierra o cambia de pantalla, las teclas y los
 * toques no cuentan: la ficha de la sala no se cierra con B hasta estar en su
 * sitio, ni una pantalla cambia a medio fundido (sin errores visuales por
 * pulsar seguido). */
static bool menu_input_locked(void) {
    const uint64_t now = osGetTime();
    /* Ningún botón mientras el menú sale del negro ni mientras se prepara la
     * ROM de otro idioma (hasta el "Done!"). */
    if (s_prelaunch && (!s_intro_start || now - s_intro_start < TPAK_INTRO_MS)) return true;
    if (s_lang_changing) return true;
    if (s_xf_lock && xf_active(now)) return true;
    if (!s_net_tab) return false;
    const bool info = s_room_info && s_net_screen == TPAK_NET_ROOMS;
    if (info != s_anim_info_shown) return true;   /* cambiada, aún sin dibujar */
    if (now < s_black_until) return true;
    /* La entrada de una pantalla de Netplay (las franjas y el contenido
     * llegando a su sitio). */
    if (s_anim_from_net && net_phase() == TPAK_PHASE_NONE && net_anim_t(now, s_anim_enter_at, NET_BANDS_MS) < 1.0f) return true;
    return net_anim_t(now, s_anim_info_at, info ? NET_ANIM_INFO_OPEN_MS : NET_ANIM_INFO_CLOSE_MS) < 1.0f;
}
bool ps2_menu_input(uint32_t down, uint32_t held) {
    if (s_bottom_off) {
        if (s_menu || !s_started || (down & (KEY_TOUCH | KEY_ZR))) { bottom_power(true); return true; }
        return false;
    }
    /* Con la imagen del GB Tower abajo, ZR no apaga la pantalla. */
    if (!s_menu && s_started && (down & KEY_ZR) && !psr_gpu_gbtower_bottom()) { bottom_power(false); return true; }
    /* Partida en red: el panel de la sesión en vez del menú del port. */
    if (s_online && !s_menu) return online_input(down, held);
    if (!s_menu) {
        /* Jugando en el emulador de Game Boy, la barra de abajo: Menu abre el
         * de la torre (C arriba) y los círculos cambian la velocidad. El
         * menú del port no se abre (se sale por el de la torre). */
        if ((down & KEY_TOUCH) && s_started && gb_native()) {
            touchPosition p; hidTouchRead(&p);
            const int h = tpak_gb_bar_hit(p.px, p.py, s_gb_speed_top);
            if (h == TPAK_GB_HIT_MENU && ps2_menu_gb_tap_menu) { ps2_menu_gb_tap_menu(); ui_sound(UI_PRESS); }
            else if (h == TPAK_GB_HIT_SPEED && ps2_menu_gb_set_speed) {
                /* La mitad de las velocidades: la siguiente, dando la vuelta. */
                const unsigned now = ps2_menu_gb_speed ? ps2_menu_gb_speed() : 0u;
                ps2_menu_gb_set_speed(now >= s_gb_speed_top ? 0u : now + 1u);
                ui_sound(UI_MOVE); s_redraw = true;
            }
            return h != TPAK_GB_HIT_NONE;
        }
        /* La imagen del GB Tower en la pantalla inferior: el toque no abre el menú. */
        if (!(down & KEY_TOUCH) || (s_started && (psr_gpu_gbtower_bottom() || gb_native()))) return false;
        if (s_started) {
            ui_pause_capture();
            s_pause_closing = false;
            memset(&s_pause_transition, 0, sizeof s_pause_transition);
            psr_menu_transition_set(&s_pause_transition, true, osGetTime());
        }
        s_menu = true; s_redraw = true;
        /* Ese toque no pulsa nada del menú. */
        s_touching = false;
        return true;
    }
    if (s_pause_closing) return true;
    if (s_connecting) return true;   /* se está conectando un cartucho (connect_main) */
    if (menu_input_locked()) { s_touching = false; return true; }
    if (s_net_tab && !s_fading && net_input(down)) return true;
    if ((down & KEY_SELECT) && !(held & (KEY_L | KEY_R))) { menu_leave(true); return true; }
    if (s_fading || s_launch_since) return true;
    if ((down & KEY_X) && !s_options) { menu_search_toggle(); return true; }
    if ((down & KEY_START) && !s_options) { menu_leave(false); return true; }
    /* Y: la siguiente partida del juego del centro (Pak 1), dando la vuelta. */
    if ((down & KEY_Y) && !s_options && !s_home) {
        const unsigned n = pick_count();
        if (n >= 2) menu_pick(s_pick[s_selected_game] + 1 < (int)n ? 1 : -s_pick[s_selected_game]);
        return true;
    }
    if (down & KEY_B) {
        if (s_options) { s_nav_focus = TPAK_ID_PAK1; menu_go_tab(s_nav_focus); ui_sound(UI_BACK); }
        else if (s_home) {}   /* en el reloj, B no retira nada */
        else {
            if (remove_target() >= 0) ui_sound(UI_BACK);
            menu_remove();
            if (s_nav_focus == TPAK_ID_CONNECT || s_nav_focus == TPAK_ID_REMOVE) s_nav_focus = menu_action();
            s_redraw = true;
        }
        return true;
    }
    /* L/R: la pestaña anterior o la siguiente (Reloj, Pak, Opciones,
     * Multiplayer), sin dar la vuelta. Las partidas se cambian con Y. */
    if (down & (KEY_L | KEY_R)) {
        static const int tabs[4] = { TPAK_ID_CLOCK, TPAK_ID_PAK1, TPAK_ID_OPTIONS, TPAK_ID_NET };
        const int at = s_home ? 0 : s_options ? 2 : s_net_tab ? 3 : 1;
        const int to = at + ((down & KEY_L) ? -1 : 1);
        if (to >= 0 && to < 4) {
            s_nav_focus = tabs[to]; menu_go_tab(tabs[to]);
            ui_sound(UI_MOVE); s_redraw = true;
        }
        return true;
    }
    /* La burbuja de mensajes durante el juego: A o tocarla la cierra primero. */
    if (!s_prelaunch && s_status[0] && (down & (KEY_A | KEY_TOUCH))) {
        bool close = (down & KEY_A) != 0;
        if (!close) {
            TpakView view; menu_view(&view);
            const TpakRect r = tpak_toast_rect(&view);
            touchPosition p; hidTouchRead(&p);
            close = p.px >= r.x && p.px < r.x + r.w && p.py >= r.y && p.py < r.y + r.h;
        }
        if (close) { s_status[0] = 0; s_status_until = 0; s_status_on_show_ms = 0; s_redraw = true; return true; }
    }
    if (down & KEY_A) {
        if (s_options) option_toggle((unsigned)s_option_focus);
        else if (menu_focus_enabled(s_nav_focus)) menu_activate_focus();
        return true;
    }
    int direction = 0;
    const uint32_t dpad = KEY_DUP | KEY_DDOWN | KEY_DLEFT | KEY_DRIGHT;
    const uint32_t keys = (down & dpad) ? down : held;
    if (keys & KEY_DUP) direction = -1;
    else if (keys & KEY_DDOWN) direction = 1;
    else if (keys & KEY_DLEFT) direction = -2;
    else if (keys & KEY_DRIGHT) direction = 2;
    else {
        circlePosition stick; hidCircleRead(&stick);
        if (stick.dy > 75) direction = -1;
        else if (stick.dy < -75) direction = 1;
        else if (stick.dx < -75) direction = -2;
        else if (stick.dx > 75) direction = 2;
    }
    const uint64_t now = osGetTime();
    if (direction != s_nav_direction) { s_nav_direction = direction; s_nav_repeat_at = 0; }
    if (direction && (!s_nav_repeat_at || now >= s_nav_repeat_at)) {
        s_nav_repeat_at = now + ((down & dpad) ? 280u : 125u);
        /* En Netplay y Opciones, con el foco en las pestañas, abajo entra en la
         * página; arriba desde lo más alto de la página vuelve a ellas. */
        const bool on_tabs = menu_is_tab(s_nav_focus);
        if ((s_net_tab || s_options) && on_tabs && direction == 1) {
            s_nav_focus = s_net_tab ? TPAK_ID_NET_ROW0 : TPAK_ID_OPTION0;
            ui_sound(UI_MOVE); s_redraw = true;
        }
        else if ((s_net_tab || s_options) && on_tabs) menu_move_focus(direction);
        else if (s_net_tab) net_direction(direction);
        else if (s_options) {
            if (direction == -1 && s_option_focus == 0) { s_nav_focus = TPAK_ID_OPTIONS; ui_sound(UI_MOVE); s_redraw = true; }
            else if (direction == -1 || direction == 1) {
                s_option_focus = (s_option_focus + direction + TPAK_OPTION_COUNT) % TPAK_OPTION_COUNT;
                ui_sound(UI_MOVE); s_redraw = true;
            } else if (s_option_focus == TPAK_OPT_LANGUAGE) {
                lang_step(direction / 2);
                s_nav_repeat_at = ~(uint64_t)0;
            } else {
                option_toggle((unsigned)s_option_focus);
                s_nav_repeat_at = ~(uint64_t)0;   /* un cambio por pulsación */
            }
        } else menu_move_focus(direction);
    }
    if (down & KEY_TOUCH) {
        touchPosition p; hidTouchRead(&p);
        s_touch_x = s_touch_last_x = p.px; s_touch_y = s_touch_last_y = p.py; s_touching = true;
        s_pressed_button = menu_touch_target(p.px, p.py);
        if (s_pressed_button) s_redraw = true;
        /* Un arrastre que empieza en el carrusel lo desplaza. */
        s_car_touch = !s_options && !s_home && !s_net_tab && p.py >= TPAK_CAR_TOP && p.py < TPAK_CAR_BOTTOM &&
                      p.px >= tpak_car_panel.x && p.px < tpak_car_panel.x + tpak_car_panel.w &&
                      s_pressed_button != TPAK_ID_SAVE_PREV && s_pressed_button != TPAK_ID_SAVE_NEXT;
        s_car_drag_start = car_pos(now);
    }
    if (s_touching && (held & KEY_TOUCH)) {
        touchPosition p; hidTouchRead(&p);
        s_touch_last_x = p.px; s_touch_last_y = p.py;
        const int dx = p.px - s_touch_x;
        if (s_car_touch && !s_car_dragging && abs(dx) >= 6) { s_car_dragging = true; s_pressed_button = 0; }
        if (s_car_dragging) {
            float pos = s_car_drag_start - (float)dx / (float)TPAK_CAR_STEP;
            const float lo = -0.3f, hi = (float)(TPAK_GAMES - 1) + 0.3f;
            s_car_drag_pos = pos < lo ? lo : pos > hi ? hi : pos;
            s_redraw = true;
        }
    }
    if (s_touching && !(held & KEY_TOUCH)) {
        if (s_car_dragging) {
            /* Al soltar, se ajusta al cartucho más cercano. */
            const float pos = s_car_drag_pos;
            int target = (int)lroundf(pos);
            if (target < 0) target = 0;
            if (target >= TPAK_GAMES) target = TPAK_GAMES - 1;
            s_car_dragging = false;
            s_nav_focus = TPAK_ID_CAROUSEL;
            if (target != s_selected_game) { s_selected_game = target; ui_sound(UI_CAROUSEL); s_status[0] = 0; s_status_until = 0; }
            s_car_from = pos; s_car_since = now; s_redraw = true;
        } else if (abs(s_touch_last_x - s_touch_x) < 15 && abs(s_touch_last_y - s_touch_y) < 15) menu_tap(s_touch_last_x, s_touch_last_y);
        s_touching = false; s_car_touch = false;
        if (s_pressed_button) { s_press_until = osGetTime() + 120u; s_redraw = true; }
    }
    return true;
}

/* ---- Retroiluminación de la pantalla inferior (Stadium 1) ----------------- */

/* ZR con el juego en marcha la apaga; a oscuras, un toque o ZR la encienden y
 * el siguiente toque abre el menú. Ahorra batería, no tiempo de cuadro. La
 * sesión gsp::Lcd se abre en cada llamada: una abierta todo el rato colgaba
 * el sistema al pulsar HOME (Stadium 1). */
static bool lcd_backlight(bool on) {
    if (R_FAILED(gspLcdInit())) return false;
    const Result r = on ? GSPLCD_PowerOnBacklight(GSPLCD_SCREEN_BOTTOM) : GSPLCD_PowerOffBacklight(GSPLCD_SCREEN_BOTTOM);
    gspLcdExit();
    if (R_FAILED(r)) logf_("TPAK menu: retroiluminacion inferior %s fallo: %08lX", on ? "on" : "off", (unsigned long)r);
    return R_SUCCEEDED(r);
}
static void bottom_power(bool on) {
    if (on == !s_bottom_off) return;
    if (!lcd_backlight(on)) return;
    s_bottom_off = !on;
    logf_("TPAK menu: pantalla inferior %s", on ? "encendida" : "apagada");
    if (on) s_redraw = true;
}
void ps2_menu_bottom_wake(void) { bottom_power(true); }
/* El menú HOME y el reposo encuentran la pantalla encendida; al volver al
 * juego se apaga otra vez. */
static aptHookCookie s_apt_cookie;
static bool s_apt_hooked;
static void apt_hook(APT_HookType hook, void *param) {
    (void)param;
    if (!s_bottom_off) return;
    if (hook == APTHOOK_ONSUSPEND || hook == APTHOOK_ONSLEEP) lcd_backlight(true);
    else if (hook == APTHOOK_ONRESTORE || hook == APTHOOK_ONWAKEUP) lcd_backlight(false);
}

/* ---- Bucle ---------------------------------------------------------------- */

static unsigned s_fps_shown_game = ~0u, s_fps_shown_present = ~0u, s_fps_shown_serial = ~0u;
static bool s_fps_shown;
/* Performance sale con la primera medida del juego ya empezado: antes, al
 * pulsar START se veía en ceros, la pantalla se iba a negro y volvía. */
static unsigned s_perf_start_serial;
static bool perf_ready(const PsrPerfStats *ps) { return s_started && ps->serial != s_perf_start_serial; }
/* La gráfica de Rendimiento: no en la Torre GB (la N64 está parada) ni en
 * una partida en red (abajo va el chat). */
static bool fps_wanted(const PsrPerfStats *ps) { return psr_gpu_fps_overlay() && perf_ready(ps) && !gb_native() && !s_online; }
static unsigned menu_fade_alpha(void) {
    const unsigned duration = s_fade_to_black ? 2000u : 450u;
    const uint64_t elapsed = osGetTime() - s_fade_started;
    const float t = elapsed >= duration ? 1.0f : (float)elapsed / (float)duration;
    return (unsigned)(255.0f * t * t * (3.0f - 2.0f * t) + 0.5f);
}
/* ---- Transiciones, como el menú de la DSi --------------------------------
 * Se guarda el último cuadro presentado; al cambiar algo, el cuadro nuevo se
 * mezcla con el de antes durante unos ms:
 *   XF_FADE   solo los píxeles que cambian pasan del viejo al nuevo (el fondo,
 *             el dibujo, las franjas y lo que no cambia se quedan quietos).
 *   XF_SLIDE  al cambiar de pestaña con la cruceta: el contenido sale hacia un
 *             lado y el nuevo entra por el otro, fundiéndose (la barra de
 *             pestañas no se mueve). */
enum { XF_NONE, XF_FADE, XF_SLIDE, XF_FADE_MS = 200, XF_SLIDE_MS = 220, XF_SLIDE_PX = 28, XF_TABS_H = 34 };
/* Solo el cuadro de antes, y en memoria lineal (la del heap la necesita la
 * caché de la ROM, que se prepara mientras el menú está abierto): se copia
 * del búfer de dibujo justo antes de dibujar el nuevo, que aún tiene el
 * último cuadro presentado. */
static uint8_t *s_xf_old_b, *s_xf_old_t;
static bool s_xf_have_last;
static int s_xf_kind, s_xf_dir;
static uint64_t s_xf_at;
static int s_xf_key_tab = -1, s_xf_key_screen = -1;
static bool s_xf_key_info;
static void xf_start(int kind, int dir) {
    if (!s_xf_have_last) return;
    if (!s_xf_old_b) s_xf_old_b = linearAlloc(320u * 240u * 3u);
    if (s_prelaunch && ui_top_back && !s_xf_old_t) s_xf_old_t = linearAlloc(400u * 240u * 3u);
    if (!s_xf_old_b) return;
    memcpy(s_xf_old_b, ui_bottom_back, 320u * 240u * 3u);
    if (s_prelaunch && ui_top_back && s_xf_old_t) memcpy(s_xf_old_t, ui_top_back, 400u * 240u * 3u);
    s_xf_kind = kind; s_xf_dir = dir; s_xf_at = osGetTime() | 1u;
}
static bool xf_active(uint64_t now) {
    return s_xf_kind && net_since(now, s_xf_at) < (uint64_t)(s_xf_kind == XF_SLIDE ? XF_SLIDE_MS : XF_FADE_MS);
}
static void xf_mix_col(uint8_t *dst, const uint8_t *o, const uint8_t *n, unsigned bytes, unsigned a, bool changed_only) {
    const unsigned k = 256u - a;
    for (unsigned i = 0; i < bytes; i += 3) {
        if (changed_only && o[i] == n[i] && o[i + 1] == n[i + 1] && o[i + 2] == n[i + 2]) continue;
        for (unsigned c = 0; c < 3; ++c) dst[i + c] = (uint8_t)((o[i + c] * k + n[i + c] * a) >> 8);
    }
}
/* Una pantalla: buf tiene el cuadro nuevo (se mezcla en el sitio) y old el
 * de antes. Los búferes guardan cada columna seguida (720 bytes). */
static void xf_screen(uint8_t *buf, const uint8_t *old, int w, bool top, float e) {
    const unsigned a = (unsigned)(e * 256.0f);
    if (s_xf_kind == XF_FADE) {
        /* Abajo, la caja de mensajes no se funde: su texto cambia de golpe. */
        if (top) { xf_mix_col(buf, old, buf, (unsigned)w * 720u, a, true); return; }
        const TpakRect r = tpak_textbox_rect;
        const unsigned b0 = (unsigned)(239 - (r.y + r.h - 1)) * 3u, b1 = (unsigned)(240 - r.y) * 3u;   /* filas de la caja en la columna */
        for (int x = 0; x < w; ++x) {
            uint8_t *col = buf + (size_t)x * 720u; const uint8_t *oc = old + (size_t)x * 720u;
            if (x < r.x || x >= r.x + r.w) { xf_mix_col(col, oc, col, 720u, a, true); continue; }
            xf_mix_col(col, oc, col, b0, a, true);
            xf_mix_col(col + b1, oc + b1, col + b1, 720u - b1, a, true);
        }
        return;
    }
    /* XF_SLIDE, debajo de las pestañas (filas y >= 34: los primeros 206 píxeles
     * de cada columna). El nuevo se lee desplazado dn columnas: se recorre en
     * el sentido que no pisa lo que aún falta por leer. */
    static uint8_t black[720], tmp[720];
    const unsigned bytes = (top ? 240u : 240u - XF_TABS_H) * 3u;
    const int dn = (int)lroundf((1.0f - e) * XF_SLIDE_PX) * s_xf_dir, dold = (int)lroundf(e * XF_SLIDE_PX) * s_xf_dir;
    for (int i = 0; i < w; ++i) {
        const int x = dn >= 0 ? i : w - 1 - i;
        const int nx = x + dn, ox = x + dold;
        memcpy(tmp, nx >= 0 && nx < w ? buf + (size_t)nx * 720u : black, bytes);
        const uint8_t *o = ox >= 0 && ox < w ? old + (size_t)ox * 720u : black;
        xf_mix_col(buf + (size_t)x * 720u, o, tmp, bytes, a, false);
    }
}
static void xf_apply(uint64_t now) {
    if (!s_xf_kind) return;
    const unsigned ms = s_xf_kind == XF_SLIDE ? XF_SLIDE_MS : XF_FADE_MS;
    if (net_since(now, s_xf_at) >= ms) { s_xf_kind = XF_NONE; return; }
    const float t = (float)net_since(now, s_xf_at) / (float)ms, u = 1.0f - t, e = 1.0f - u * u * u;
    xf_screen(ui_bottom_back, s_xf_old_b, 320, false, e);
    /* Arriba, solo el deslizamiento: en un fundido los textos aparecen ya en su sitio (las descripciones se escriben). */
    if (s_xf_kind != XF_FADE && s_prelaunch && ui_top_back && s_xf_old_t) xf_screen(ui_top_back, s_xf_old_t, 400, true, e);
}
/* Qué cambió desde el cuadro anterior: de pestaña, desliza; de pantalla de
 * Netplay o la ficha, se funde (la caja de mensajes, no). Antes de dibujar el cuadro nuevo. */
static void xf_detect(const TpakView *v) {
    const int tab = tpak_active_tab(v);
    const int screen = v->net ? v->net_screen * 4 + v->net_phase : v->options ? 100 : v->home ? 101 : 102 + v->slot;
    const bool info = v->room_info;
    if (s_xf_key_tab >= 0 && s_menu && !s_fading && !s_pause_closing) {
        if (tab != s_xf_key_tab) { /* de pestaña, sin transición (por ahora) */ }
        /* A la sala de espera (entrando o ya dentro) y dentro de ella, sin
         * fundido: su contenido cambia de golpe; las franjas y los botones
         * llevan sus propias animaciones. */
        else if ((screen != s_xf_key_screen || info != s_xf_key_info) && !(v->net && v->net_phase != TPAK_PHASE_NONE)) { xf_start(XF_FADE, 0); s_xf_lock = true; }
        /* Los avisos de la caja de mensajes cambian sin fundido. */
    }
    s_xf_key_tab = tab; s_xf_key_screen = screen; s_xf_key_info = info;
}
/* La barra de la Torre GB abajo: 0 sin Gambatte; si no, 1 + la velocidad + 3 x
 * la más alta desbloqueada en la partida (para redibujar al cambiar): sin la
 * Torre Doduo, solo "Menu". */
/* La barra entra 1 s después de que acabe la barra de carga de la torre, con
 * un fundido de 300 ms (si main_3ds.c no lo dice, enseguida). */
enum { GB_BAR_DELAY_MS = 1000, GB_BAR_FADE_MS = 300 };
static int gb_bar_ms(void) { return ps2_menu_gb_ready_ms ? ps2_menu_gb_ready_ms() : 100000; }
static unsigned gb_bar_fade(void) {   /* oscurecido para ui_present: 255 negro, 0 entera */
    const int ms = gb_bar_ms() - GB_BAR_DELAY_MS;
    return ms <= 0 ? 255u : ms >= GB_BAR_FADE_MS ? 0u : (unsigned)(255 - ms * 255 / GB_BAR_FADE_MS);
}
static unsigned gb_bar_key(void) {
    if (!s_started || !gb_native() || gb_bar_ms() < GB_BAR_DELAY_MS) return 0u;
    s_gb_speed_top = ps2_menu_gb_speed_top ? ps2_menu_gb_speed_top() : 0u;
    if (s_gb_speed_top > 2u) s_gb_speed_top = 2u;
    unsigned sp = ps2_menu_gb_speed ? ps2_menu_gb_speed() : 0u;
    if (sp > s_gb_speed_top) sp = s_gb_speed_top;
    return 1u + sp + 3u * s_gb_speed_top;
}
static unsigned s_gb_bar_drawn;
static void draw_menu(void) {
    if (!ui_bottom_back) return;
    /* Los textos del menú, en el idioma del juego si hay traducción (ps2_menu_i18n.h). */
    /* El idioma del menú cambia cuando la ROM del idioma nuevo ya está lista
     * (hasta entonces, "Changing language" en el de antes). */
    {
        static int ui_language = -1;
        if (!s_lang_changing || ui_language < 0) ui_language = s_language;
        static const int ui_of[PS2_LANG_COUNT] = { TPAK_UI_EN, TPAK_UI_ES, TPAK_UI_FR, TPAK_UI_DE, TPAK_UI_IT };
        tpak_ui_lang = ui_language >= 0 && ui_language < PS2_LANG_COUNT ? ui_of[ui_language] : TPAK_UI_EN;
        tpak_game_lang = ui_language;
    }
    if (s_fading && ui_fade_cached) { ui_present(menu_fade_alpha()); return; }
    /* Antes de borrar el búfer: si empieza una transición, el cuadro de antes. */
    TpakView view;
    if (s_menu) { menu_view(&view); xf_detect(&view); }
    ui_begin();
    if (!s_menu && s_online) {
        TpakOnline o; online_view(&o);
        tpak_draw_online(&o);
        s_saving_drawn = o.saving;
        {   /* al empezar, sale del negro; acabada la sesión, se funde a negro */
            const uint64_t t = osGetTime();
            const unsigned in = online_intro_fade(t), out = online_restart_fade(t);
            ui_present(in > out ? in : out);
        }
        return;
    }
    if (!s_menu) {
        PsrPerfStats ps; psr_gpu_perf(&ps); s_fps_shown_serial = ps.serial;
        s_fps_shown = fps_wanted(&ps);
        psr_gpu_fps(&s_fps_shown_game, &s_fps_shown_present);
        if (s_fps_shown) {
            unsigned short hist[PSR_FPS_HISTORY];
            const unsigned n = psr_gpu_fps_history(hist);
            tpak_draw_fps(hist, n);
        }
        s_saving_drawn = saving_shown(osGetTime());
        s_gb_bar_drawn = gb_bar_key();
        /* En la Torre GB, la barra se queda; la rueda de guardar va debajo. */
        if (s_gb_bar_drawn) tpak_draw_gb_bar((s_gb_bar_drawn - 1u) % 3u, (s_gb_bar_drawn - 1u) / 3u);
        if (s_saving_drawn) tpak_draw_saving((unsigned)osGetTime());
        ui_present(s_gb_bar_drawn ? gb_bar_fade() : 0u);   /* la barra de la Torre GB, entrando */
        return;
    }
    tpak_view_draw(&view);
    s_pulse_step = view.ms / TPAK_PULSE_MS;
    /* El botón de la red (Enable / Disable) no entra en el fundido: su
     * texto cambia de golpe. Se copia tal cual al cuadro de antes, así la
     * mezcla no encuentra diferencia en su zona. */
    if (s_xf_kind == XF_FADE && s_xf_old_b && s_net_tab && s_net_screen == TPAK_NET_HOME && net_phase() == TPAK_PHASE_NONE) {
        const TpakRect b = tpak_connect_net_rect;
        const int y0 = b.y - 2;   /* con su borde de foco; hasta el pie de la pantalla */
        for (int x = b.x - 2; x < b.x + b.w + 2; ++x)
            memcpy(s_xf_old_b + 3 * (x * 240), ui_bottom_back + 3 * (x * 240), (size_t)(3 * (240 - y0)));
    }
    xf_apply(osGetTime());   /* si hay una transición en curso, mezcla con el de antes */
    if (osGetTime() < s_black_until) tpak_draw_bg(false);   /* la pausa al volver con B: solo el fondo */
    s_xf_have_last = true;
    unsigned fade = 0;
    if (s_fading) { fade = menu_fade_alpha(); ui_fade_cached = true; }
    ui_present(fade);
}
bool ps2_menu_open(void) { return s_menu; }
bool ps2_menu_screen_full(void) { return s_screen_full; }
int ps2_menu_language(void) { return s_language; }
void ps2_menu_update(uint64_t now_ms) {
    if (s_scan_state == 2 && !s_scan_applied) {
        s_scan_applied = true;
        if (!strcmp(s_status, "Searching for ROMs and VC saves...")) {
            LightLock_Lock(&s_scan_lock);
            const unsigned nroms = s_nroms, nvcs = s_nvcs;
            LightLock_Unlock(&s_scan_lock);
            set_status(s_scan_cancelled ? "Search stopped." : nroms && nvcs ? "ROM and save found." :
                       nroms ? "ROM found." : "No compatible ROM found.");
        }
        s_redraw = true;
        pick_follow_paks();
        if (s_nav_focus == TPAK_ID_SAVE && pick_count() < 2) s_nav_focus = TPAK_ID_CAROUSEL;
        if (s_connect_pending) { s_connect_pending = false; if (!s_scan_cancelled) menu_connect(); }
    }
    /* Cada guardado de verdad, en la barra de mensajes: adónde fue. */
    {
        static unsigned s_save_seq; static bool s_save_seen;
        unsigned slot = 0; int kind = 0;
        const unsigned seq = ps2_tpak_save_event(&slot, &kind);
        if (!s_save_seen) { s_save_seq = seq; s_save_seen = true; }
        if (seq != s_save_seq) {
            s_save_seq = seq;
            char text[96];
            if (kind == PS2_TPAK_SAVED_SD_CLOCK)
                snprintf(text, sizeof text, tpak_tr("Pak %u: the game clock changed, so the save stays on the SD card, not your VC."), slot + 1);
            else if (kind == PS2_TPAK_SAVE_FAILED) snprintf(text, sizeof text, tpak_tr("Pak %u: could not save. The previous save is kept."), slot + 1);
            else snprintf(text, sizeof text, "%s", tpak_tr("Data saved"));
            if (kind == PS2_TPAK_SAVE_FAILED) deny(text); else set_status(text);
            if (s_prelaunch && kind != PS2_TPAK_SAVE_FAILED) s_status_until = now_ms + 3000u;
        }
    }
    if (s_status_on_show_ms && s_menu) { s_status_until = now_ms + s_status_on_show_ms; s_status_on_show_ms = 0; }
    if (s_status_until && now_ms >= s_status_until) { s_status[0] = 0; s_status_until = 0; s_redraw = true; }
    if (s_press_until && now_ms >= s_press_until) { s_press_until = 0; s_pressed_button = 0; s_redraw = true; }
    /* El reloj del menú: cada minuto, y la batería con él (cada 10 s). */
    if (s_menu) {
        static time_t s_clock_shown;
        const time_t t = time(NULL);
        /* En el reloj, cada segundo (los dos puntos parpadean). */
        if (s_home ? t != s_clock_shown : t / 60 != s_clock_shown / 60 || t - s_clock_shown >= 10) { s_clock_shown = t; s_redraw = true; }
    }
    /* El contador de imágenes con el menú cerrado: cuando cambia. */
    if (!s_menu && s_started) {
        unsigned game = 0, present = 0;
        psr_gpu_fps(&game, &present);
        PsrPerfStats ps; psr_gpu_perf(&ps);
        const bool want = fps_wanted(&ps);
        if (want != s_fps_shown || (want && (game != s_fps_shown_game || present != s_fps_shown_present ||
                                             ps.serial != s_fps_shown_serial))) s_redraw = true;
    }
    /* Tras un quick start, la búsqueda espera a que se abra el menú en el juego. */
    if (s_menu && !s_prelaunch && s_scan_state == 0) { start_scan(false); set_status("Searching for ROMs and VC saves..."); }
    if (s_online) online_update(now_ms);
    if (s_flash_fn && now_ms >= s_flash_at) { void (*fn)(void) = s_flash_fn; s_flash_fn = NULL; s_exit_at = 0; fn(); }
    if (s_prelaunch) net_poll();
    if (s_prelaunch) net_list_step(now_ms);
    if (s_start_pending && !s_fading && !s_connecting && !net_busy() && ps2_menu_game_ready && ps2_menu_game_ready()) {
        s_start_pending = false;
        s_status[0] = 0; s_status_until = 0;
        menu_leave(false);
    }
    if (s_menu && !s_prelaunch) {
        const bool was_moving = s_pause_transition.moving;
        psr_menu_transition_update(&s_pause_transition, now_ms);
        if (was_moving && !s_pause_transition.moving) s_redraw = true;
        if (s_pause_closing && !s_pause_transition.moving) {
            /* La imagen del juego sin oscurecer antes de seguir. */
            draw_menu(); ui_pause_release();
            s_pause_closing = false; s_menu = false; s_redraw = true;
        }
    }
    if (s_launch_since && !s_fading && now_ms - s_launch_since >= TPAK_LAUNCH_MS) {
        /* START ya salió: el fundido de siempre. */
        s_fading = true; s_fade_to_black = false;
        ui_fade_cached = false;
        s_fade_started = now_ms; s_redraw = true;
    }
    if (s_fading && now_ms - s_fade_started >= (s_fade_to_black ? 2000u : 450u)) {
        draw_menu();   /* las dos pantallas en negro antes de dárselas al juego */
        if (s_prelaunch && !s_fade_to_black && ui_bottom_back) {
            /* Y negras de verdad en los dos búferes de cada pantalla antes de
             * seguir: lo que viene (la ROM, el estado de la partida en red) tarda
             * y no debe quedarse a la vista un cuadro del menú en una de ellas. */
            for (int k = 0; k < 2; ++k) { ui_present(255u); gspWaitForVBlank(); }
        }
        s_launch_since = 0;
        s_fading = false; s_menu = false; s_options = false; s_net_tab = false; s_redraw = true;
        if (!s_fade_to_black) {
            PsrPerfStats ps; psr_gpu_perf(&ps); s_perf_start_serial = ps.serial;
            s_started = true; s_prelaunch = false;
        }
    }
    const bool online_wait = s_online && !s_menu && now_ms - s_last_draw < 17;   /* un cuadro por barrido */
    const bool saving_now = !s_menu && s_started && saving_shown(now_ms);
    if (saving_now != s_saving_drawn && !saving_now) s_redraw = true;   /* acabó: fuera el aviso */
    if (!s_menu && !s_online && gb_bar_key() != s_gb_bar_drawn) s_redraw = true;   /* la barra de la Torre GB: entra, sale o cambia de velocidad */
    if (!s_menu && !s_online && s_gb_bar_drawn && gb_bar_fade() && now_ms - s_last_draw >= 16) s_redraw = true;   /* su fundido de entrada */
    const bool want_draw = (s_redraw && !online_wait) || (saving_now && now_ms - s_last_draw >= 120 && !online_wait) || ((s_fading || s_pause_transition.moving || (s_menu && menu_animating(now_ms)) || (s_online && (s_kb_anim || stk_animating(now_ms) || (s_kb_hold_key >= 0 && !s_kb_hold_open) || (online_intro_fade(now_ms) && !s_online_wait_logo) || (s_online_press_until && now_ms >= s_online_press_until)))) && now_ms - s_last_draw >= 16 && !online_wait) ||
                           (s_scan_state == 1 && now_ms - s_last_draw >= 500);
    /* Con el menú cerrado no se pinta encima de la imagen del GB Tower. */
    if (want_draw && !s_bottom_off && (s_menu || !psr_gpu_gbtower_bottom())) {
        s_redraw = false;
        s_last_draw = now_ms;
        draw_menu();
    }
}
bool ps2_menu_prelaunch(void) {
    /* Auto start: el juego empieza en cuanto la ROM está lista, sin pasar por
     * el menú (salvo que una partida en red lo haya cancelado). */
    if (s_quick_boot && s_start_pending) {
        logf_("TPAK menu: quick start, sin menu");
        while (aptMainLoop()) {
            hidScanInput();
            if ((hidKeysHeld() & (KEY_L | KEY_R | KEY_SELECT)) == (KEY_L | KEY_R | KEY_SELECT)) return false;
            if (!ps2_menu_game_ready || ps2_menu_game_ready()) {
                s_start_pending = false; s_status[0] = 0; s_status_until = 0;
                PsrPerfStats ps; psr_gpu_perf(&ps); s_perf_start_serial = ps.serial;
                s_started = true; s_prelaunch = false; s_menu = false; s_redraw = true;
                break;
            }
            gspWaitForVBlank();
        }
    }
    s_quick_boot = false;
    while (aptMainLoop() && !s_started) {
        hidScanInput();
        if ((hidKeysHeld() & (KEY_L | KEY_R | KEY_SELECT)) == (KEY_L | KEY_R | KEY_SELECT)) return false;
        /* Cerrado con SELECT antes de empezar: un toque lo vuelve a abrir. */
        ps2_menu_input(hidKeysDown(), hidKeysHeld());
        ps2_menu_update(osGetTime());
        if (!s_presented) gspWaitForVBlank();   /* si se ha dibujado, ui_present ya esperó */
        s_presented = false;
    }
    if (s_scan_thread) {
        if (s_scan_state == 1) s_scan_cancel = true;
        threadJoin(s_scan_thread, U64_MAX); threadFree(s_scan_thread); s_scan_thread = NULL;
    }
    free(ui_top_back); ui_top_back = NULL;
    /* Los cuadros de las transiciones vuelven a la memoria lineal para el juego. */
    if (s_xf_old_t) { linearFree(s_xf_old_t); s_xf_old_t = NULL; }
    if (s_xf_old_b) { linearFree(s_xf_old_b); s_xf_old_b = NULL; }
    s_xf_kind = XF_NONE;
    return s_started;
}
bool ps2_menu_boot(const char *directory, Ps2TpakLog log) {
    s_log = log;
    snprintf(s_dir, sizeof s_dir, "%s", directory);
    LightLock_Init(&s_scan_lock);
    ui_bottom_back = malloc(320u * 240u * 3u);
    ui_top_back = malloc(400u * 240u * 3u);
    if (!ui_top_back) { free(ui_bottom_back); ui_bottom_back = NULL; }
    ui_sounds_init();
    s_ptmu = R_SUCCEEDED(ptmuInit());
    s_mcuhwc = R_SUCCEEDED(mcuHwcInit());
    aptHook(&s_apt_cookie, apt_hook, NULL); s_apt_hooked = true;
    char gb[300];
    snprintf(gb, sizeof gb, "%sgb", s_dir);
    mkdir(gb, 0777);
    load_config();
    config_force_writeback();
    const bool ok = ps2_tpak_init(directory, log);
    /* Después de conectar los cartuchos: leen sus ROM y escriben respaldos de
     * la VC, y a la vez que la precarga de la ROM la SD iba a un tercio
     * (precarga de 14 s en vez de 4-6; registro del 18-11-2026). */
    if (ps2_menu_config_ready) ps2_menu_config_ready();
    refresh_info();
    /* El carrusel empieza en el cartucho del P1 (o el del P2). */
    for (int i = SLOTS - 1; i >= 0; --i) if (s_info[i].connected) s_selected_game = game_index(s_info[i].game);
    if (s_selected_game < 0) s_selected_game = 0;
    s_slot = 0;
    s_nav_focus = TPAK_ID_CLOCK;   /* se arranca en el reloj */
    s_home = true;
    s_menu = true; s_prelaunch = true; s_redraw = true;
    /* Auto start: el juego arranca en cuanto la ROM está lista, sin esperar a
     * nadie; la búsqueda de ROM y partidas se hace al abrir el menú. Con un
     * cartucho que falla se queda en el menú para verlo. */
    if (s_quick && ok) {
        /* Sin dibujar el menú: el Pikachu de la carga sigue en la pantalla
         * superior hasta que el juego dibuja (ps2_menu_prelaunch). */
        s_start_pending = true; s_quick_boot = true;
        return ok;
    }
    if (!ok) deny("A saved cartridge could not be connected.");
    else set_status("Searching for ROMs and VC saves...");
    /* La búsqueda antes de dibujar: el primer dibujo espera con el Pikachu a
     * que la ROM esté lista (ps2_menu_top_claim) y la búsqueda va a la vez. */
    start_scan(false);
    draw_menu();
    return ok;
}
void ps2_menu_shutdown(void) {
    connect_join();
    ui_pause_release();
    bottom_power(true);
    if (s_apt_hooked) { aptUnhook(&s_apt_cookie); s_apt_hooked = false; }
    if (s_ptmu) { ptmuExit(); s_ptmu = false; }
    if (s_mcuhwc) { mcuHwcExit(); s_mcuhwc = false; }
    if (s_scan_thread) {
        s_scan_cancel = true;
        threadJoin(s_scan_thread, U64_MAX); threadFree(s_scan_thread); s_scan_thread = NULL;
    }
    if (ui_sound_ok) {
        for (int c = UI_CHANNEL; c < UI_CHANNEL + UI_VOICES; ++c) ndspChnWaveBufClear(c);
        for (unsigned i = 0; i < UI_SOUNDS; ++i) if (ui_samples[i]) { linearFree(ui_samples[i]); ui_samples[i] = NULL; }
        ndspExit();
        ui_sound_ok = false;
    }
}
