#include <3ds.h>
#include <string.h>
#include "ps2_loading.h"

/* bin2s de port/assets/3ds/loading_anim.bin (build_full.py). */
extern const uint8_t loading_anim_bin[];
extern const uint32_t loading_anim_bin_size;

/* Separación de los bordes derecho e inferior. */
enum { MARGIN_X = 14, MARGIN_Y = 18 };

static Thread s_thread;
static volatile bool s_run;
static volatile uint64_t s_fade_start;   /* 0: sin fundido */
static volatile unsigned s_fade_ms;
static LightLock s_lock;
static bool s_lock_ready;

static unsigned u16le(const uint8_t *p) { return p[0] | p[1] << 8; }

/* Un cuadro en el búfer que no se ve, todo negro salvo el Pikachu (así no
 * queda nada del menú en el otro búfer), con el brillo `level` 0..256. */
static void draw(const uint8_t *pixels, const uint8_t *palette, unsigned w, unsigned h, unsigned level) {
    const GSPGPU_FramebufferFormat format = gfxGetScreenFormat(GFX_TOP);
    const unsigned bpp = format == GSP_BGR8_OES ? 3u : format == GSP_RGB565_OES ? 2u : 0u;
    if (!bpp) return;
    uint8_t *fb = gfxGetFramebuffer(GFX_TOP, GFX_LEFT, NULL, NULL);
    memset(fb, 0, 400u * 240u * bpp);
    /* Columnas de 240 píxeles, la fila de abajo primero; el archivo ya va así. */
    const unsigned x0 = 400u - MARGIN_X - w, row0 = MARGIN_Y;
    for (unsigned x = 0; level && x < w; ++x) {
        const uint8_t *src = pixels + x * h;
        if (bpp == 3u) {
            uint8_t *d = fb + ((x0 + x) * 240u + row0) * 3u;
            for (unsigned y = 0; y < h; ++y, d += 3) {
                const uint8_t *c = palette + src[y] * 3u;
                d[0] = (uint8_t)(c[2] * level >> 8); d[1] = (uint8_t)(c[1] * level >> 8); d[2] = (uint8_t)(c[0] * level >> 8);
            }
        } else {
            uint16_t *d = (uint16_t *)fb + (x0 + x) * 240u + row0;
            for (unsigned y = 0; y < h; ++y) {
                const uint8_t *c = palette + src[y] * 3u;
                const unsigned r = c[0] * level >> 8, g = c[1] * level >> 8, b = c[2] * level >> 8;
                d[y] = (uint16_t)((r >> 3) << 11 | (g >> 2) << 5 | (b >> 3));
            }
        }
    }
    GSPGPU_FlushDataCache(fb, 400u * 240u * bpp);
    gfxScreenSwapBuffers(GFX_TOP, false);
}

static unsigned fade_level(uint64_t now) {
    const uint64_t start = s_fade_start;
    if (!start) return 256u;
    if (now >= start + s_fade_ms) return 0;
    return (unsigned)(256u - (now - start) * 256u / s_fade_ms);
}

static void worker(void *arg) {
    (void)arg;
    const uint8_t *a = loading_anim_bin;
    const unsigned w = u16le(a + 4), h = u16le(a + 6), n = u16le(a + 8), colors = u16le(a + 10);
    const uint8_t *delays = a + 12, *palette = delays + n * 2u, *frames = palette + colors * 3u;
    unsigned frame = 0, shown_frame = ~0u, shown_level = ~0u, drawn = 0;
    uint64_t due = osGetTime() + u16le(delays);
    while (s_run) {
        const uint64_t now = osGetTime();
        if (now >= due) {
            frame = (frame + 1u) % n;
            due += u16le(delays + frame * 2u);
            if (due + 500u < now) due = now;   /* tras una pausa larga, sin ráfagas */
        }
        const unsigned level = fade_level(now);
        /* Dos veces el mismo cuadro: uno por búfer. En negro del todo, nada más. */
        if (frame != shown_frame || level != shown_level) drawn = 0;
        if (drawn < 2u && aptIsActive()) {   /* en el menú HOME la pantalla no es nuestra */
            LightLock_Lock(&s_lock);
            if (s_run) draw(frames + frame * w * h, palette, w, h, level);
            LightLock_Unlock(&s_lock);
            shown_frame = frame; shown_level = level; ++drawn;
        }
        /* ~60 Hz durante el fundido; si no, hasta el siguiente cuadro (como mucho 20 ms, para responder a stop). */
        uint64_t wait = s_fade_start && level ? 16u : due > now ? due - now : 0u;
        if (wait > 20u) wait = 20u;
        svcSleepThread((s64)(wait ? wait : 1u) * 1000000ll);
    }
}

static bool valid(void) {
    const uint8_t *a = loading_anim_bin;
    if (loading_anim_bin_size < 12u || memcmp(a, "PKLA", 4)) return false;
    const unsigned w = u16le(a + 4), h = u16le(a + 6), n = u16le(a + 8), colors = u16le(a + 10);
    return w && h && n && w + MARGIN_X <= 400u && h + MARGIN_Y <= 240u && colors && colors <= 256u &&
           12u + n * 2u + colors * 3u + n * w * h <= loading_anim_bin_size;
}

void ps2_loading_start(void) {
    if (s_thread || !valid()) return;
    if (!s_lock_ready) { LightLock_Init(&s_lock); s_lock_ready = true; }
    s_fade_start = 0;
    s_run = true;
    /* Prioridad mínima y, si se puede, fuera del núcleo 0 de la carga: la
     * animación no quita tiempo a nada. */
    static const int cores[] = { 2, 1, -2 };
    for (unsigned i = 0; i < sizeof cores / sizeof cores[0] && !s_thread; ++i)
        s_thread = threadCreate(worker, NULL, 8 * 1024, 0x3F, cores[i], false);
    if (!s_thread) s_run = false;
}

void ps2_loading_fade(unsigned ms) {
    if (!s_thread || s_fade_start) return;
    s_fade_ms = ms ? ms : 1u;
    __sync_synchronize();
    s_fade_start = osGetTime();
}

void ps2_loading_stop(void) {
    if (!s_thread) return;
    /* Un fundido empezado se termina antes de soltar la pantalla. */
    const uint64_t start = s_fade_start;
    if (start) {
        const uint64_t end = start + s_fade_ms + 40u, now = osGetTime();   /* +40: el cuadro negro, en pantalla */
        if (now < end) svcSleepThread((s64)(end - now) * 1000000ll);
    }
    s_run = false;
    threadJoin(s_thread, U64_MAX);
    threadFree(s_thread);
    s_thread = NULL;
    s_fade_start = 0;
    /* Los dos búferes en negro: el Pikachu no vuelve a verse con el siguiente cambio. */
    for (unsigned i = 0; i < 2u; ++i) {
        const GSPGPU_FramebufferFormat format = gfxGetScreenFormat(GFX_TOP);
        const unsigned bytes = 400u * 240u * (format == GSP_BGR8_OES ? 3u : 2u);
        uint8_t *fb = gfxGetFramebuffer(GFX_TOP, GFX_LEFT, NULL, NULL);
        memset(fb, 0, bytes);
        GSPGPU_FlushDataCache(fb, bytes);
        gfxScreenSwapBuffers(GFX_TOP, false);
    }
}

bool ps2_loading_active(void) { return s_thread != NULL; }

void ps2_loading_hold(bool hold) {
    if (!s_lock_ready) return;
    if (hold) LightLock_Lock(&s_lock); else LightLock_Unlock(&s_lock);
}
