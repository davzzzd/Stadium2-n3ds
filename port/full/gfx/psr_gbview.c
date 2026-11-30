/* The GB Tower's picture scaled, from Stadium 1's psr_gbview.c, writing an
 * RGB565 console framebuffer (the bottom screen, or the top one switched to
 * RGB565 for the Game Boy screen alone).
 *
 * The scaling shares the graphics core with the audio thread and the PICA
 * work, so it must be cheap: only what changed since the last picture is
 * scaled again (the frame around the Game Boy screen is still), and each
 * output pixel is one sum of four packed source pixels (the three channels in
 * 10/11/11-bit lanes) times weights in 32nds. Scaling the whole 256x224 frame
 * every picture took ~12.5 ms (log of 31/10), more than a refresh. */
#include "psr_gbview.h"
#include <stdlib.h>
#include <string.h>
#include <3ds.h>

enum { OUT_W = 320, OUT_H = 240, FB_W = 320, MAX_W = 256, MAX_H = 224, WEIGHT = 32, AXIS = 64 };

typedef struct { uint16_t i0; uint8_t q; } Tap; /* q/64 of i0, the rest of i0+1 */
typedef struct { int x, y, w, h, out_w; Tap tx[OUT_W], ty[OUT_H]; } Region;
typedef struct { int x0, y0, x1, y1; } Rect; /* inclusive; x0 > x1 when empty */

/* Upscaling by area: output pixel o covers source [o*src/out, (o+1)*src/out),
 * so at most two source pixels. */
static void taps(Tap* t, unsigned out, unsigned src) {
    for (unsigned o = 0; o < out; ++o) {
        const unsigned i0 = o * src / out;
        const unsigned portion = ((i0 + 1u) * out - o * src) * 256u / src; /* of 256 */
        t[o].i0 = (uint16_t)i0;
        t[o].q = (uint8_t)(portion >= 256u || i0 + 1u >= src ? AXIS : (portion * AXIS + 128u) / 256u);
    }
}

static const Region* region(int view) {
    static Region regions[3];
    static int ready[3];
    const int k = view == PSR_GBVIEW_SCREEN ? 1 : view == PSR_GBVIEW_SCREEN_TOP ? 2 : 0;
    Region* r = &regions[k];
    if (!ready[k]) {
        if (k) { r->x = 62; r->y = 48; r->w = 160; r->h = 144; }
        else { r->x = 14; r->y = 8; r->w = 256; r->h = 224; }
        r->out_w = k == 2 ? PSR_GBVIEW_SCREEN_TOP_W : OUT_W;
        taps(r->tx, (unsigned)r->out_w, (unsigned)r->w);
        taps(r->ty, OUT_H, (unsigned)r->h);
        ready[k] = 1;
    }
    return r;
}

/* Four corner weights (32nds) for each pair of axis weights (64ths), packed
 * in bytes: rounded together so they sum to 32 (largest remainders). */
static uint32_t s_corners[AXIS + 1][AXIS + 1];
static uint16_t s_r[WEIGHT * 31 + 1], s_g[WEIGHT * 31 + 1], s_b[WEIGHT * 31 + 1]; /* lane value -> RGB565 field */
static void tables(void) {
    enum { SCALE = AXIS * AXIS / WEIGHT }; /* p[i] / SCALE = 32nds */
    for (unsigned qx = 0; qx <= AXIS; ++qx)
        for (unsigned qy = 0; qy <= AXIS; ++qy) {
            const unsigned p[4] = {qx * qy, (AXIS - qx) * qy, qx * (AXIS - qy), (AXIS - qx) * (AXIS - qy)};
            unsigned w[4], left = WEIGHT;
            bool given[4] = {false, false, false, false};
            for (int i = 0; i < 4; ++i) { w[i] = p[i] / SCALE; left -= w[i]; }
            for (; left; --left) { /* the largest remainders get the rest */
                int best = -1;
                for (int i = 0; i < 4; ++i)
                    if (!given[i] && (best < 0 || p[i] % SCALE > p[best] % SCALE)) best = i;
                ++w[best]; given[best] = true;
            }
            s_corners[qx][qy] = w[0] | w[1] << 8 | w[2] << 16 | w[3] << 24;
        }
    for (unsigned v = 0; v <= WEIGHT * 31u; ++v) {
        const unsigned c8 = (v * 255u + WEIGHT * 31u / 2u) / (WEIGHT * 31u);
        s_r[v] = (uint16_t)((c8 >> 3) << 11); s_g[v] = (uint16_t)((c8 >> 2) << 5); s_b[v] = (uint16_t)(c8 >> 3);
    }
}

/* RGBA5551 -> R in bits 0-9, G in 10-20, B in 21-31 (5 bits each, room for x32). */
static inline uint32_t pack(uint32_t v) {
    return ((v >> 11) & 31u) | ((v >> 6) & 31u) << 10 | ((v >> 1) & 31u) << 21;
}

/* Allocated on first use (~470 KiB). */
static uint16_t (*s_seen)[MAX_W];            /* the source region last scaled */
static uint32_t (*s_packed)[MAX_H + 1];      /* packed by column, one copied edge past each side */
static uint16_t* s_image;                    /* the scaled picture, layout of dest */
static int s_view = -1;
static uint16_t* s_dest[2];
static Rect s_stale[2];                      /* what each screen buffer still lacks */

static void rect_add(Rect* r, Rect a) {
    if (a.x0 > a.x1) return;
    if (r->x0 > r->x1) { *r = a; return; }
    if (a.x0 < r->x0) r->x0 = a.x0;
    if (a.y0 < r->y0) r->y0 = a.y0;
    if (a.x1 > r->x1) r->x1 = a.x1;
    if (a.y1 > r->y1) r->y1 = a.y1;
}

/* The output pixels whose taps reach source [lo, hi]. */
static void span(const Tap* t, int out, int lo, int hi, int* o0, int* o1) {
    int a = 0, b = out - 1;
    while (a < out && (int)t[a].i0 + (t[a].q < AXIS) < lo) ++a;
    while (b >= 0 && (int)t[b].i0 > hi) --b;
    *o0 = a; *o1 = b;
}

void psr_gbview_invalidate(void) { s_view = -1; }

/* The game's hook (main_3ds.c, low_memory): the ROM cache gives heap back,
 * as it does for Gambatte's `new`. NULL outside the 3DS game. */
extern bool (*ps2full_low_memory)(size_t need);
void* psr_big_alloc(size_t bytes, bool* linear) {
    *linear = false;
    for (unsigned i = 0;; ++i) {
        void* p = malloc(bytes);
        if (p) return p;
        if (i == 4u || !ps2full_low_memory || !ps2full_low_memory(bytes)) break;
    }
    void* p = linearAlloc(bytes);
    if (p) *linear = true;
    return p;
}
void psr_big_free(void* p, bool linear) {
    if (!p) return;
    if (linear) linearFree(p); else free(p);
}

/* With Gambatte running (the native GB Tower) the heap has ~1.7 MiB left in
 * pieces, and these ~500 KiB often did not fit: every picture of the screen
 * view returned at once (4 us) and the top screen kept the fade's last, dimmed
 * frame. Now one block, asked for on the first picture of the screen view
 * (psr_big_alloc: the ROM cache gives heap back, else the linear heap) and
 * given back when the tower ends (psr_gbview_release). */
static uint8_t* s_block;
static bool s_block_linear;
bool psr_gbview_ready(void) {
    if (s_block) return true;
    const size_t seen = sizeof(*s_seen) * MAX_H, packed = sizeof(*s_packed) * (MAX_W + 1);
    const size_t image = (size_t)OUT_W * OUT_H * sizeof(uint16_t);
    s_block = psr_big_alloc(packed + seen + image, &s_block_linear);
    if (!s_block) return false;
    s_packed = (uint32_t (*)[MAX_H + 1])s_block;
    s_seen = (uint16_t (*)[MAX_W])(s_block + packed);
    s_image = (uint16_t*)(s_block + packed + seen);
    static bool tables_done;
    if (!tables_done) { tables(); tables_done = true; }
    s_view = -1;
    return true;
}
void psr_gbview_release(void) {
    psr_big_free(s_block, s_block_linear);
    s_block = NULL; s_seen = NULL; s_packed = NULL; s_image = NULL;
    s_view = -1; s_dest[0] = s_dest[1] = NULL;
}

bool psr_gbview_scale(const uint8_t* ram, uint32_t framebuffer, int view, uint16_t* dest) {
    if (!psr_gbview_ready()) return false;
    const Region* r = region(view);
    const bool fresh = view != s_view;
    if (fresh) {
        s_view = view;
        s_dest[0] = s_dest[1] = NULL;
    }
    /* Changed source pixels go into s_seen and s_packed, which is kept by
     * column like the output, so the scaling below reads it in order. */
    Rect dirty = {1, 0, 0, 0};
    for (int y = 0; y < r->h; ++y) {
        const uint8_t* src = ram + framebuffer + (uint32_t)((r->y + y) * FB_W + r->x) * 2u;
        uint16_t* seen = s_seen[y];
        int x0 = -1, x1 = -1;
        for (int x = 0; x < r->w; x += 2) { /* x is even in both regions */
            uint32_t w; memcpy(&w, src + x * 2, 4);
            const uint16_t hi = (uint16_t)(w >> 16), lo = (uint16_t)w;
            if (!fresh && seen[x] == hi && seen[x + 1] == lo) continue;
            seen[x] = hi; seen[x + 1] = lo;
            s_packed[x][y] = pack(hi); s_packed[x + 1][y] = pack(lo);
            if (x0 < 0) x0 = x;
            x1 = x + 1;
        }
        if (x0 < 0) continue;
        if (x1 == r->w - 1) s_packed[r->w][y] = s_packed[r->w - 1][y];
        rect_add(&dirty, (Rect){x0, y, x1, y});
    }
    if (dirty.x0 > dirty.x1 && s_dest[0] && s_dest[1] && (dest == s_dest[0] || dest == s_dest[1])) {
        const int k = dest == s_dest[1];
        if (s_stale[k].x0 > s_stale[k].x1) return false;
    }
    if (dirty.x0 <= dirty.x1) {
        if (dirty.y1 == r->h - 1)
            for (int x = dirty.x0; x <= dirty.x1 + 1; ++x) s_packed[x][r->h] = s_packed[x][r->h - 1];
        Rect out;
        span(r->tx, r->out_w, dirty.x0, dirty.x1, &out.x0, &out.x1);
        span(r->ty, OUT_H, dirty.y0, dirty.y1, &out.y0, &out.y1);
        for (int ox = out.x0; ox <= out.x1; ++ox) {
            const Tap tx = r->tx[ox];
            const uint32_t* col0 = s_packed[tx.i0];
            const uint32_t* col1 = s_packed[tx.i0 + 1];
            const uint32_t* corners = s_corners[tx.q];
            uint16_t* o = s_image + (size_t)ox * OUT_H + (OUT_H - 1 - out.y1); /* row 239 first */
            for (int oy = out.y1; oy >= out.y0; --oy, ++o) {
                const Tap ty = r->ty[oy];
                const uint32_t c = corners[ty.q];
                const uint32_t v = col0[ty.i0] * (c & 255u) + col1[ty.i0] * ((c >> 8) & 255u) +
                                   col0[ty.i0 + 1] * ((c >> 16) & 255u) + col1[ty.i0 + 1] * (c >> 24);
                *o = (uint16_t)(s_r[v & 1023u] | s_g[(v >> 10) & 2047u] | s_b[(v >> 21) & 2047u]);
            }
        }
        for (int k = 0; k < 2; ++k) rect_add(&s_stale[k], out);
    }
    /* The screen swaps two buffers: each gets what changed since it was shown. */
    int k;
    if (dest == s_dest[0]) k = 0;
    else if (dest == s_dest[1]) k = 1;
    else {
        k = !s_dest[0] ? 0 : 1;
        s_dest[k] = dest;
        s_stale[k] = (Rect){0, 0, r->out_w - 1, OUT_H - 1};
    }
    const Rect st = s_stale[k];
    if (st.x0 > st.x1) return false;
    const size_t first = (size_t)(OUT_H - 1 - st.y1), count = (size_t)(st.y1 - st.y0 + 1);
    for (int x = st.x0; x <= st.x1; ++x)
        memcpy(dest + (size_t)x * OUT_H + first, s_image + (size_t)x * OUT_H + first, count * sizeof(uint16_t));
    s_stale[k] = (Rect){1, 0, 0, 0};
    return true;
}
