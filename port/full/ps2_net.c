/* Juego en red por lockstep de entradas: protocolo (ps2_net.h). */
#include "ps2_net.h"
#include "ps2_flash.h"
#include "ps2_transferpak.h"
#include "../include/ps2_game.generated.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum {
    MAGIC = 0x544E3250u,          /* "P2NT" */
    T_HELLO = 1, T_INPUT = 2, T_BYE = 3, T_CHAT = 4, T_CHAT_ACK = 5, T_BLOB = 6, T_BLOB_ACK = 7,
    /* Un sticker: su número de envío y cuál; sin acuse, se manda STICKER_COPIES
     * veces separadas STICKER_GAP_MS y el otro se queda con el primero de cada
     * número (si se pierden todas, ese sticker no llega: es efímero). */
    T_STICKER = 8, STICKER_COPIES = 3, STICKER_GAP_MS = 50,
    /* El bloque del estado inicial: partes de 512 bytes; hasta BLOB_WINDOW sin
     * confirmar y BLOB_BURST por llamada; sin avances en BLOB_REWIND_MS se
     * vuelve a enviar desde lo confirmado. */
    BLOB_CHUNK = 512, BLOB_WINDOW = 96, BLOB_BURST = 24, BLOB_REWIND_MS = 200,
    RING = 256,                   /* entradas y hashes por retrace */
    MAX_SEND = 64,                /* entradas por paquete */
    RESEND_MS = 16, LOST_MS = 15000, REPORT_FRAMES = 1800,
    /* Jugando, el otro manda entradas cada retrace: 5 s sin nada es que se
     * apagó, salió al menú HOME o perdió la red. Se sale como con LEAVE. */
    PLAY_LOST_MS = 5000,
    NAME = 16,
    /* Chat: cada mensaje se repite cada 150 ms hasta que el otro lo confirma. */
    CHAT_RESEND_MS = 150, CHAT_TRIES = 40, CHAT_QUEUE = 4, CHAT_INBOX = 8,
    CHAT_MESSAGE = 0, CHAT_TYPING_ON = 1, CHAT_TYPING_OFF = 2, CHAT_READY_ON = 3, CHAT_READY_OFF = 4, CHAT_MUTE_ON = 5, CHAT_MUTE_OFF = 6,   /* el chat de este lado, apagado o encendido */
    LOBBY_ANNOUNCE_MS = 1000,
};

static Ps2NetIo io;
static Ps2NetStats st;
static Ps2Pad local_in[RING], remote_in[RING];
static uint32_t local_last;      /* última entrada local guardada (retrace en que se aplica) */
static uint32_t remote_have;     /* entradas del otro contiguas hasta aquí */
static uint32_t peer_ack;        /* el otro tiene las nuestras contiguas hasta aquí */
static uint64_t local_hash[RING];
static uint32_t hashed_to;       /* último retrace con hash local */
static uint32_t pend_frame; static uint64_t pend_hash;   /* hash del otro aún sin el nuestro */
static uint32_t peer_ts, peer_ts_at;                      /* para medir la ida y vuelta */
static uint64_t last_send;
static char my_name[NAME + 1] = "Player", peer_name[NAME + 1];
/* El chat de la sesión (PS2_NET_CHAT_TEXT, _STICKERS, _NONE): lo decide el
 * anfitrión y viaja en su HELLO, tras el nombre (un byte; sin él, texto). */
static uint8_t my_chat_mode, session_chat_mode;
/* Stickers: lo que queda por repetir del último enviado y el último llegado. */
static uint8_t sticker_out_seq, sticker_out_id, sticker_out_left, sticker_in_seq;
static bool sticker_in_seen;
static int sticker_in_pending = -1;
static uint64_t sticker_out_at;
static struct { uint8_t flags; char text[PS2_NET_CHAT_MAX + 1]; } chat_out[CHAT_QUEUE];
static unsigned chat_out_n, chat_tries;
static uint8_t chat_out_seq, chat_in_seq;
static bool chat_in_seen;
static uint64_t chat_out_at;
static char chat_inbox[CHAT_INBOX][PS2_NET_CHAT_MAX + 1];
static unsigned chat_inbox_head, chat_inbox_tail;
static bool peer_typing, peer_muted;
/* La sala previa (ps2_net_service): listo o no de cada uno y la última vez
 * que se supo algo del otro. */
static bool my_ready, peer_ready;
static uint64_t heard_at, announced_at;
/* El bloque del estado inicial: lo nuestro (por segmentos, sin copiar) y lo
 * del otro (un búfer y qué partes han llegado). */
static Ps2NetSeg blob_seg[PS2_NET_BLOB_SEGS];
static unsigned blob_segs;
static uint32_t blob_total, blob_acked, blob_next;
static bool blob_sending, blob_confirmed;            /* confirmed: el otro tiene todo */
static uint64_t blob_progress_at;
static uint8_t *rx_buf, *rx_have;                     /* rx_have: una marca por parte */
static uint32_t rx_total, rx_prefix;
static bool rx_known;

static void logf_(const char *fmt, ...) {
    if (!io.log) return;
    char line[256];
    va_list ap; va_start(ap, fmt); vsnprintf(line, sizeof line, fmt, ap); va_end(ap);
    io.log(io.user, line);
}
uint32_t ps2_net_hash(uint32_t h, const void *data, uint32_t size) {
    const uint8_t *p = data;
    for (uint32_t i = 0; i < size; i++) { h ^= p[i]; h *= 16777619u; }
    return h;
}
const Ps2NetStats *ps2_net_stats(void) { return &st; }
uint32_t ps2_net_ident_hash(const Ps2NetIdent *id) {
    const uint32_t v[5] = {id->version, id->build, id->rom, id->flash, id->tpak};
    return ps2_net_hash(PS2_NET_HASH_START, v, sizeof v);
}

void ps2_net_ident(Ps2NetIdent *id, Ps2Rom *rom, const char *adapters) {
    static const char build[] = "ps2net"
#ifdef PS2_GPR32
        " gpr32"
#endif
#ifdef PS2_NATIVE_BATTLE
        " native-battle"
#endif
        ;
    id->version = PS2_NET_VERSION;
    id->build = ps2_net_hash(PS2_NET_HASH_START, build, sizeof build - 1);
    if (adapters) id->build = ps2_net_hash(id->build, adapters, (uint32_t)strlen(adapters));
    id->rom = PS2_NET_HASH_START;
    static uint8_t block[4096];
    for (uint32_t at = 0; at < PS2_ROM_SIZE; at += 0x100000u) {
        if (!ps2_rom_dma(rom, at, block, sizeof block, 0, sizeof block)) break;
        id->rom = ps2_net_hash(id->rom, block, sizeof block);
    }
    /* La partida y los Paks se envían al conectar (ps2_netstate.c). */
    id->flash = 0;
    id->tpak = 0;
}

/* ---------- paquetes (little endian) ---------- */
typedef struct { uint8_t b[600]; int n; } Out;
static void put8(Out *o, uint32_t v) { o->b[o->n++] = (uint8_t)v; }
static void put32(Out *o, uint32_t v) { for (int i = 0; i < 4; i++) put8(o, v >> (8 * i)); }
typedef struct { const uint8_t *b; int n, at; bool bad; } In;
static uint32_t get8(In *in) { if (in->at >= in->n) { in->bad = true; return 0; } return in->b[in->at++]; }
static uint32_t get32(In *in) { uint32_t v = 0; for (int i = 0; i < 4; i++) v |= get8(in) << (8 * i); return v; }

static void send_hello(const Ps2NetIdent *id, bool seen) {
    Out o = {.n = 0};
    put32(&o, MAGIC); put8(&o, T_HELLO); put8(&o, st.player); put8(&o, st.delay); put8(&o, seen);
    put32(&o, id->version); put32(&o, id->build); put32(&o, id->rom); put32(&o, id->flash); put32(&o, id->tpak);
    for (int i = 0; i < NAME; i++) put8(&o, i < (int)strlen(my_name) ? (uint8_t)my_name[i] : 0);
    put8(&o, my_chat_mode);
    io.send(io.user, o.b, o.n);
}
static void send_input(bool resend) {
    Out o = {.n = 0};
    uint32_t first = peer_ack + 1, count = local_last >= first ? local_last - first + 1 : 0;
    if (count > MAX_SEND) count = MAX_SEND;
    put32(&o, MAGIC); put8(&o, T_INPUT);
    put32(&o, remote_have); put32(&o, first); put8(&o, count);
    for (uint32_t f = first; f < first + count; f++) {
        const Ps2Pad *p = &local_in[f % RING];
        put8(&o, p->buttons); put8(&o, p->buttons >> 8); put8(&o, (uint8_t)p->x); put8(&o, (uint8_t)p->y);
    }
    put32(&o, hashed_to); put32(&o, (uint32_t)local_hash[hashed_to % RING]); put32(&o, (uint32_t)(local_hash[hashed_to % RING] >> 32));
    const uint64_t now = io.now_ms(io.user);
    put32(&o, (uint32_t)now);
    put32(&o, peer_ts_at ? peer_ts + ((uint32_t)now - peer_ts_at) : 0);   /* su marca más lo que la tuvimos */
    if (io.send(io.user, o.b, o.n) >= 0) { st.sent++; if (resend) st.resent++; }
    last_send = now;
}
static void check_hash(uint32_t frame, uint64_t hash) {
    if (!frame || st.desync_frame) return;
    if (frame > hashed_to) { if (frame > pend_frame) { pend_frame = frame; pend_hash = hash; } return; }
    if (hashed_to - frame >= RING) return;
    if (local_hash[frame % RING] != hash) {
        st.desync_frame = frame; st.state = PS2_NET_DESYNC;
        logf_("Red: DESINCRONIA en el retrace %u (local %016llx, remoto %016llx)", frame,
              (unsigned long long)local_hash[frame % RING], (unsigned long long)hash);
    }
}
static void on_input(In *in) {
    const uint32_t ack = get32(in), first = get32(in), count = get8(in);
    Ps2Pad pads[MAX_SEND];
    for (uint32_t i = 0; i < count && i < MAX_SEND; i++) {
        const uint32_t lo = get8(in), hi = get8(in);
        pads[i].buttons = (uint16_t)(lo | hi << 8); pads[i].x = (int8_t)get8(in); pads[i].y = (int8_t)get8(in);
    }
    const uint32_t hframe = get32(in), hlo = get32(in), hhi = get32(in), ts = get32(in), echo = get32(in);
    if (in->bad || count > MAX_SEND) return;
    st.received++;
    if (ack > peer_ack && ack <= local_last) peer_ack = ack;
    /* Solo lo que sigue sin huecos a lo que ya hay (y sin pasar el anillo). */
    for (uint32_t i = 0; i < count; i++) {
        const uint32_t f = first + i;
        if (f == remote_have + 1 && f - hashed_to < RING) { remote_in[f % RING] = pads[i]; remote_have = f; }
    }
    check_hash(hframe, (uint64_t)hhi << 32 | hlo);
    const uint64_t now = io.now_ms(io.user);
    peer_ts = ts; peer_ts_at = (uint32_t)now | 1u;
    if (echo) {
        const uint32_t rtt = (uint32_t)now - echo;
        if (rtt < 5000) st.rtt_ms = st.rtt_ms ? (st.rtt_ms * 7 + rtt) / 8 : rtt;
    }
}
/* ---------- chat ---------- */
static void chat_send_head(void) {
    if (!chat_out_n) return;
    Out o = {.n = 0};
    put32(&o, MAGIC); put8(&o, T_CHAT); put8(&o, chat_out_seq); put8(&o, chat_out[0].flags);
    const int len = (int)strlen(chat_out[0].text);
    put8(&o, (uint32_t)len);
    for (int i = 0; i < len; i++) put8(&o, (uint8_t)chat_out[0].text[i]);
    io.send(io.user, o.b, o.n);
    chat_out_at = io.now_ms(io.user); chat_tries++;
}
static void chat_pop(void) {
    if (!chat_out_n) return;
    memmove(&chat_out[0], &chat_out[1], sizeof chat_out[0] * (CHAT_QUEUE - 1));
    chat_out_n--; chat_out_seq++; chat_tries = 0;
    if (chat_out_n) chat_send_head();
}
static void sticker_send_copy(void) {
    Out o = {.n = 0};
    put32(&o, MAGIC); put8(&o, T_STICKER); put8(&o, sticker_out_seq); put8(&o, sticker_out_id);
    io.send(io.user, o.b, o.n);
    sticker_out_at = io.now_ms(io.user); sticker_out_left--;
}
static void on_sticker(In *in) {
    const uint32_t seq = get8(in), id = get8(in);
    if (in->bad || (sticker_in_seen && seq == sticker_in_seq)) return;
    sticker_in_seen = true; sticker_in_seq = (uint8_t)seq; sticker_in_pending = (int)id;
}
static void chat_service(void) {
    if (sticker_out_left && io.now_ms(io.user) - sticker_out_at >= STICKER_GAP_MS) sticker_send_copy();
    if (!chat_out_n || io.now_ms(io.user) - chat_out_at < CHAT_RESEND_MS) return;
    if (chat_tries >= CHAT_TRIES) { logf_("Red: chat sin confirmar, se descarta"); chat_pop(); return; }
    chat_send_head();
}
static bool chat_queue(uint8_t flags, const char *text) {
    if (st.state != PS2_NET_PLAYING && st.state != PS2_NET_DESYNC) return false;
    if (chat_out_n >= CHAT_QUEUE) return false;
    chat_out[chat_out_n].flags = flags;
    snprintf(chat_out[chat_out_n].text, sizeof chat_out[0].text, "%s", text ? text : "");
    if (++chat_out_n == 1) { chat_tries = 0; chat_send_head(); }
    return true;
}
static void on_chat(In *in) {
    const uint32_t seq = get8(in), flags = get8(in), len = get8(in);
    char text[PS2_NET_CHAT_MAX + 1];
    uint32_t i = 0;
    /* UTF-8 (tildes, ñ, ¿, ¡): pasan los bytes altos; los de control, como '?'. */
    for (; i < len && i < PS2_NET_CHAT_MAX; i++) { const uint32_t c = get8(in); text[i] = c >= 32 && c != 127 ? (char)c : '?'; }
    text[i] = 0;
    /* Una letra cortada a medias al final, fuera. */
    { uint32_t n = (uint32_t)strlen(text), k = n; while (k && ((unsigned char)text[k - 1] & 0xC0u) == 0x80u) k--;
      if (k && (unsigned char)text[k - 1] >= 0xC0u) { const uint32_t need = (unsigned char)text[k - 1] >= 0xE0u ? 3 : 2; if (n - (k - 1) < need) text[k - 1] = 0; } }
    if (in->bad) return;
    Out o = {.n = 0};
    put32(&o, MAGIC); put8(&o, T_CHAT_ACK); put8(&o, seq);
    io.send(io.user, o.b, o.n);
    if (chat_in_seen && seq == chat_in_seq) return;   /* repetido */
    chat_in_seen = true; chat_in_seq = (uint8_t)seq;
    if (flags == CHAT_TYPING_ON) peer_typing = true;
    else if (flags == CHAT_TYPING_OFF) peer_typing = false;
    else if (flags == CHAT_READY_ON) peer_ready = true;
    else if (flags == CHAT_READY_OFF) peer_ready = false;
    else if (flags == CHAT_MUTE_ON) peer_muted = true;
    else if (flags == CHAT_MUTE_OFF) peer_muted = false;
    else if (chat_inbox_head - chat_inbox_tail < CHAT_INBOX) {
        snprintf(chat_inbox[chat_inbox_head % CHAT_INBOX], PS2_NET_CHAT_MAX + 1, "%s", text);
        chat_inbox_head++;
    }
}
bool ps2_net_chat_send(const char *text) { return text && text[0] && chat_queue(CHAT_MESSAGE, text); }
unsigned ps2_net_chat_pending(void) { return chat_out_n; }
bool ps2_net_sticker_send(unsigned id) {
    if (st.state != PS2_NET_PLAYING && st.state != PS2_NET_DESYNC) return false;
    sticker_out_seq++; sticker_out_id = (uint8_t)id; sticker_out_left = STICKER_COPIES;
    sticker_send_copy();
    return true;
}
int ps2_net_sticker_receive(void) { const int s = sticker_in_pending; sticker_in_pending = -1; return s; }
bool ps2_net_chat_typing(bool on) { return chat_queue(on ? CHAT_TYPING_ON : CHAT_TYPING_OFF, ""); }
bool ps2_net_chat_receive(char *out, unsigned size) {
    if (chat_inbox_head == chat_inbox_tail) return false;
    snprintf(out, size, "%s", chat_inbox[chat_inbox_tail % CHAT_INBOX]);
    chat_inbox_tail++;
    return true;
}
void ps2_net_chat_flush(unsigned ms) {
    const uint64_t t0 = io.now_ms(io.user);
    while (chat_out_n && io.now_ms(io.user) - t0 < ms) {
        io.wait(io.user, 10);
        uint8_t buf[700];
        for (;;) {   /* solo las confirmaciones y el chat; las entradas siguen en el anillo */
            const int n = io.recv(io.user, buf, sizeof buf);
            if (n <= 0) break;
            In in = {buf, n, 0, false};
            if (get32(&in) != MAGIC) continue;
            const uint32_t type = get8(&in);
            if (type == T_CHAT_ACK) { if (get8(&in) == chat_out_seq) chat_pop(); }
            else if (type == T_CHAT) on_chat(&in);
            else if (type == T_STICKER) on_sticker(&in);
            else if (type == T_INPUT) on_input(&in);
            else if (type == T_BYE) { const uint32_t r = get8(&in); if (!in.bad) st.end_reason = r; st.state = PS2_NET_LOST; st.peer_left = true; return; }
        }
        chat_service();
    }
}
bool ps2_net_peer_typing(void) { return peer_typing; }
bool ps2_net_chat_mute(bool off) { return chat_queue(off ? CHAT_MUTE_ON : CHAT_MUTE_OFF, ""); }
bool ps2_net_peer_muted(void) { return peer_muted; }
/* ---------- el bloque del estado inicial ---------- */
static void blob_reset(void) {
    blob_segs = 0; blob_total = blob_acked = blob_next = 0; blob_sending = blob_confirmed = false;
    free(rx_buf); free(rx_have); rx_buf = rx_have = NULL; rx_total = rx_prefix = 0; rx_known = false;
}
void ps2_net_blob_send(const Ps2NetSeg *segs, unsigned count) {
    if (count > PS2_NET_BLOB_SEGS) count = PS2_NET_BLOB_SEGS;
    blob_segs = 0; blob_total = 0;
    for (unsigned i = 0; i < count; i++) if (segs[i].bytes) { blob_seg[blob_segs++] = segs[i]; blob_total += segs[i].bytes; }
    blob_acked = blob_next = 0; blob_sending = true; blob_confirmed = false;
    blob_progress_at = io.now_ms(io.user);
    logf_("Red: estado inicial, %u bytes para el otro", blob_total);
}
static void blob_copy(uint32_t at, uint8_t *out, uint32_t len) {
    uint32_t done = 0, base = 0;
    for (unsigned i = 0; i < blob_segs && done < len; i++) {
        const uint32_t end = base + blob_seg[i].bytes;
        if (at + done < end) {
            const uint32_t off = at + done - base;
            const uint32_t n = blob_seg[i].bytes - off < len - done ? blob_seg[i].bytes - off : len - done;
            memcpy(out + done, (const uint8_t *)blob_seg[i].data + off, n);
            done += n;
        }
        base = end;
    }
}
static void blob_send_chunk(uint32_t at) {
    Out o = {.n = 0};
    put32(&o, MAGIC); put8(&o, T_BLOB); put32(&o, blob_total); put32(&o, at);
    const uint32_t len = blob_total - at < BLOB_CHUNK ? blob_total - at : BLOB_CHUNK;
    put8(&o, len & 0xff); put8(&o, len >> 8);
    blob_copy(at, o.b + o.n, len); o.n += (int)len;
    io.send(io.user, o.b, o.n);
}
static void blob_service(void) {
    if (!blob_sending || blob_confirmed) return;
    const uint64_t now = io.now_ms(io.user);
    if (now - blob_progress_at >= BLOB_REWIND_MS) { blob_next = blob_acked; blob_progress_at = now; if (!blob_total) blob_send_chunk(0); }
    for (unsigned k = 0; k < BLOB_BURST && blob_next < blob_total && blob_next < blob_acked + BLOB_WINDOW * BLOB_CHUNK; k++) {
        blob_send_chunk(blob_next);
        blob_next += BLOB_CHUNK;
    }
}
static void on_blob(In *in) {
    const uint32_t total = get32(in), at = get32(in), lo = get8(in), hi = get8(in), len = lo | hi << 8;
    if (in->bad || len > BLOB_CHUNK || in->n - in->at < (int)len || total > PS2_NET_BLOB_MAX) return;
    if (!rx_known) {
        if (total) {
            rx_buf = malloc(total); rx_have = calloc((total + BLOB_CHUNK - 1) / BLOB_CHUNK, 1);
            if (!rx_buf || !rx_have) {
                logf_("Red: sin memoria para el estado del otro (%u bytes)", total);
                free(rx_buf); free(rx_have); rx_buf = rx_have = NULL; return;
            }
        }
        rx_known = true; rx_total = total; rx_prefix = 0;
        logf_("Red: el otro envía su estado inicial, %u bytes", total);
    }
    if (total == rx_total && total && at % BLOB_CHUNK == 0 && at < total &&
        len == (total - at < BLOB_CHUNK ? total - at : BLOB_CHUNK)) {
        const uint32_t k = at / BLOB_CHUNK;
        if (!rx_have[k]) { memcpy(rx_buf + at, in->b + in->at, len); rx_have[k] = 1; }
        while (rx_prefix < rx_total && rx_have[rx_prefix / BLOB_CHUNK])
            rx_prefix += rx_total - rx_prefix < BLOB_CHUNK ? rx_total - rx_prefix : BLOB_CHUNK;
    }
    Out o = {.n = 0};
    put32(&o, MAGIC); put8(&o, T_BLOB_ACK); put32(&o, rx_total); put32(&o, rx_prefix);
    io.send(io.user, o.b, o.n);
}
static void on_blob_ack(In *in) {
    const uint32_t total = get32(in), prefix = get32(in);
    if (in->bad || !blob_sending || total != blob_total) return;
    if (prefix > blob_acked) {
        blob_acked = prefix > blob_total ? blob_total : prefix;
        if (blob_next < blob_acked) blob_next = blob_acked;
        blob_progress_at = io.now_ms(io.user);
    }
    if (blob_acked >= blob_total && !blob_confirmed) { blob_confirmed = true; logf_("Red: el otro tiene nuestro estado inicial"); }
}
bool ps2_net_blob_done(unsigned *sent_pct, unsigned *got_pct) {
    const bool got = rx_known && rx_prefix >= rx_total;
    if (sent_pct) *sent_pct = blob_confirmed ? 100 : blob_total ? (unsigned)((uint64_t)blob_acked * 100 / blob_total) : 0;
    if (got_pct) *got_pct = !rx_known ? 0 : rx_total ? (unsigned)((uint64_t)rx_prefix * 100 / rx_total) : 100;
    return blob_confirmed && got;
}
uint8_t *ps2_net_blob_take(uint32_t *bytes) {
    if (!rx_known || rx_prefix < rx_total) return NULL;
    uint8_t *b = rx_buf; rx_buf = NULL;
    if (bytes) *bytes = rx_total;
    return b;
}
static bool pump(void);
bool ps2_net_service(void) {
    if (st.state != PS2_NET_PLAYING && st.state != PS2_NET_DESYNC) return false;
    if (!pump()) return false;
    const uint64_t now = io.now_ms(io.user);
    /* Cada segundo se repite si este está listo: sirve de latido y el
     * servidor de salas no da el sitio por abandonado. */
    if (now - announced_at >= LOBBY_ANNOUNCE_MS && !chat_out_n) {
        chat_queue(my_ready ? CHAT_READY_ON : CHAT_READY_OFF, ""); announced_at = now;
    }
    chat_service();
    blob_service();
    if (now - heard_at >= LOST_MS) {
        logf_("Red: sin noticias del otro jugador en la sala previa; conexión perdida");
        st.state = PS2_NET_LOST;
        return false;
    }
    return true;
}
void ps2_net_ready(bool ready) {
    if (my_ready == ready) return;
    my_ready = ready;
    chat_queue(ready ? CHAT_READY_ON : CHAT_READY_OFF, "");
    announced_at = io.now_ms(io.user);
}
bool ps2_net_peer_ready(void) { return peer_ready; }
bool ps2_net_my_ready(void) { return my_ready; }
const char *ps2_net_peer_name(void) { return peer_name[0] ? peer_name : "Player"; }
void ps2_net_set_chat_mode(unsigned mode) { my_chat_mode = mode <= PS2_NET_CHAT_NONE ? (uint8_t)mode : PS2_NET_CHAT_TEXT; }
unsigned ps2_net_chat_mode(void) { return st.player == 1 ? session_chat_mode : my_chat_mode; }
void ps2_net_set_name(const char *name) {
    unsigned n = 0;
    for (const char *p = name ? name : ""; *p && n < NAME; p++) if (*p >= 32 && *p <= 126) my_name[n++] = *p;
    my_name[n] = 0;
    if (!n) snprintf(my_name, sizeof my_name, "Player");
}

/* Procesa lo recibido; false si el otro se despidió. */
static bool pump(void) {
    uint8_t buf[700];
    for (;;) {
        const int n = io.recv(io.user, buf, sizeof buf);
        if (n <= 0) return true;
        In in = {buf, n, 0, false};
        if (get32(&in) != MAGIC) continue;
        heard_at = io.now_ms(io.user);
        const uint32_t type = get8(&in);
        if (type == T_INPUT) on_input(&in);
        else if (type == T_CHAT) on_chat(&in);
        else if (type == T_STICKER) on_sticker(&in);
        else if (type == T_CHAT_ACK) { if (get8(&in) == chat_out_seq) chat_pop(); }
        else if (type == T_BLOB) on_blob(&in);
        else if (type == T_BLOB_ACK) on_blob_ack(&in);
        else if (type == T_BYE) {
            const uint32_t r = get8(&in); if (!in.bad) st.end_reason = r;
            logf_("Red: el otro jugador cerró la partida%s", st.end_reason == PS2_NET_END_GBTOWER ? " (entró en el GB Tower)" : "");
            st.state = PS2_NET_LOST; st.peer_left = true; return false;
        }
    }
}

/* La conexión, paso a paso (ps2_net_connect_poll). */
static Ps2NetIdent cn_id;
static uint64_t cn_start, cn_hello_at;
static bool cn_got;
static void connect_fail(Ps2NetFail why) { st.fail = why; st.state = PS2_NET_OFF; }

void ps2_net_connect_begin(const Ps2NetIo *nio, unsigned player, unsigned delay, const Ps2NetIdent *id) {
    io = *nio;
    memset(&st, 0, sizeof st);
    memset(local_in, 0, sizeof local_in); memset(remote_in, 0, sizeof remote_in); memset(local_hash, 0, sizeof local_hash);
    pend_frame = 0; peer_ts = peer_ts_at = 0; hashed_to = 0;
    st.player = player ? 1 : 0;
    st.delay = delay > PS2_NET_MAX_DELAY ? PS2_NET_MAX_DELAY : delay;
    st.state = PS2_NET_CONNECTING;
    cn_id = *id;
    cn_start = io.now_ms(io.user); cn_hello_at = 0; cn_got = false;
    peer_name[0] = 0; session_chat_mode = PS2_NET_CHAT_TEXT; peer_typing = false;
    sticker_out_left = 0; sticker_in_seen = false; sticker_in_pending = -1; peer_muted = false; my_ready = peer_ready = false; announced_at = 0;
    chat_out_n = 0; chat_tries = 0; chat_out_seq = 0; chat_in_seen = false; chat_inbox_head = chat_inbox_tail = 0;
    blob_reset();
    logf_("Red: conectando como jugador %u (retardo propuesto %u)", st.player + 1, st.delay);
}

Ps2NetState ps2_net_connect_poll(unsigned timeout_ms) {
    if (st.state != PS2_NET_CONNECTING) return st.state;
    const uint64_t now = io.now_ms(io.user);
    if (timeout_ms && now - cn_start >= timeout_ms) {
        logf_("Red: sin respuesta");
        connect_fail(PS2_NET_FAIL_NO_REPLY);
        return st.state;
    }
    if (now - cn_hello_at >= 100) { send_hello(&cn_id, cn_got); cn_hello_at = now; }
    bool seen = false;
    uint8_t buf[700];
    for (;;) {
        const int n = io.recv(io.user, buf, sizeof buf);
        if (n < 0) { logf_("Red: error de recepción"); connect_fail(PS2_NET_FAIL_SOCKET); return st.state; }
        if (!n) break;
        In in = {buf, n, 0, false};
        if (get32(&in) != MAGIC) continue;
        const uint32_t type = get8(&in);
        if (type == T_INPUT && cn_got) { seen = true; break; }   /* ya juega: nos vio */
        if (type != T_HELLO) continue;
        const uint32_t p = get8(&in), d = get8(&in), s = get8(&in);
        Ps2NetIdent peer;
        peer.version = get32(&in); peer.build = get32(&in); peer.rom = get32(&in); peer.flash = get32(&in); peer.tpak = get32(&in);
        if (in.bad) continue;
        if (in.n - in.at >= NAME) {
            char name[NAME + 1]; unsigned k = 0;
            for (int i = 0; i < NAME; i++) { const uint32_t c = get8(&in); if (c >= 32 && c <= 126 && k < NAME) name[k++] = (char)c; }
            name[k] = 0;
            if (k) snprintf(peer_name, sizeof peer_name, "%s", name);
        }
        /* El chat lo decide el anfitrión (el jugador 0). */
        if (st.player == 1) { const uint32_t c = get8(&in); session_chat_mode = in.bad || c > PS2_NET_CHAT_NONE ? PS2_NET_CHAT_TEXT : (uint8_t)c; }
        if (p == st.player) {
            logf_("Red: los dos son el jugador %u (uno debe alojar y el otro unirse)", st.player + 1);
            connect_fail(PS2_NET_FAIL_SAME_PLAYER);
            return st.state;
        }
        st.peer_build = peer.build;
        const Ps2NetIdent *id = &cn_id;
        const Ps2NetFail why = peer.version != id->version ? PS2_NET_FAIL_VERSION : peer.build != id->build ? PS2_NET_FAIL_BUILD :
                               peer.rom != id->rom ? PS2_NET_FAIL_ROM : peer.flash != id->flash ? PS2_NET_FAIL_FLASH :
                               peer.tpak != id->tpak ? PS2_NET_FAIL_TPAK : PS2_NET_FAIL_NONE;
        if (why) {
            static const char *const what[] = {"", "", "", "", "versión del protocolo", "build o adaptadores (native-off.txt)",
                                               "ROM", "partida (stadium2.fla)", "Transfer Paks"};
            logf_("Red: no coincide %s: %08X/%08X/%08X/%08X aquí, %08X/%08X/%08X/%08X allí", what[why],
                  id->build, id->rom, id->flash, id->tpak, peer.build, peer.rom, peer.flash, peer.tpak);
            /* Que el otro también lo vea: le llega nuestro HELLO con lo distinto. */
            send_hello(id, false);
            connect_fail(why);
            return st.state;
        }
        if (st.player == 1) st.delay = d > PS2_NET_MAX_DELAY ? PS2_NET_MAX_DELAY : d;
        cn_got = true;
        if (s) { seen = true; send_hello(id, true); break; }
    }
    if (!seen) return st.state;
    /* Los primeros `delay` retraces no tienen entrada de nadie (a cero). */
    local_last = remote_have = peer_ack = st.delay;
    st.state = PS2_NET_PLAYING;
    heard_at = io.now_ms(io.user);
    if (io.peer_lock) io.peer_lock(io.user);
    logf_("Red: conectado, jugador %u, retardo %u retraces", st.player + 1, st.delay);
    return st.state;
}

void ps2_net_connect_cancel(void) {
    if (st.state != PS2_NET_CONNECTING) return;
    logf_("Red: conexión cancelada");
    connect_fail(PS2_NET_FAIL_CANCELLED);
}

bool ps2_net_connect(const Ps2NetIo *nio, unsigned player, unsigned delay, const Ps2NetIdent *id, unsigned timeout_ms) {
    ps2_net_connect_begin(nio, player, delay, id);
    while (ps2_net_connect_poll(timeout_ms) == PS2_NET_CONNECTING) io.wait(io.user, 10);
    return st.state == PS2_NET_PLAYING;
}

bool ps2_net_frame(uint32_t retrace, Ps2Pad local, uint64_t hash, Ps2Pad pads[2]) {
    pads[0] = pads[1] = (Ps2Pad){0, 0, 0};
    if (st.state != PS2_NET_PLAYING && st.state != PS2_NET_DESYNC) return false;
    st.frame = retrace;
    local_hash[retrace % RING] = hash; hashed_to = retrace;
    if (pend_frame && pend_frame <= hashed_to) { const uint32_t f = pend_frame; pend_frame = 0; check_hash(f, pend_hash); }
    if (retrace + st.delay > local_last) { local_last = retrace + st.delay; local_in[local_last % RING] = local; }
    if (!pump()) return false;
    chat_service();
    send_input(false);
    if (remote_have < retrace) {
        const uint64_t t0 = io.now_ms(io.user);
        st.waits++;
        while (remote_have < retrace) {
            io.wait(io.user, 2);
            if (!pump()) return false;
            const uint64_t now = io.now_ms(io.user);
            if (now - last_send >= RESEND_MS) send_input(true);
            chat_service();
            /* Con el teclado propio su juego sigue mientras escribe: no hay que esperarle más. */
            if (now - t0 >= PLAY_LOST_MS) {
                logf_("Red: sin noticias del otro jugador en %u s (retrace %u); conexión perdida", PLAY_LOST_MS / 1000, retrace);
                st.state = PS2_NET_LOST;
                return false;
            }
        }
        st.wait_ms += (uint32_t)(io.now_ms(io.user) - t0);
    }
    const Ps2Pad mine = local_in[retrace % RING], theirs = remote_in[retrace % RING];
    pads[st.player] = mine; pads[!st.player] = theirs;
    if (retrace % REPORT_FRAMES == 0)
        logf_("Red: retrace %u, ida y vuelta %u ms, esperas %u (%u ms), paquetes %u/%u (reenvíos %u)%s", retrace, st.rtt_ms,
              st.waits, st.wait_ms, st.sent, st.received, st.resent, st.desync_frame ? ", DESINCRONIZADO" : "");
    return true;
}

void ps2_net_close_reason(unsigned reason) {
    if (st.state == PS2_NET_OFF || !io.send) return;
    Out o = {.n = 0};
    put32(&o, MAGIC); put8(&o, T_BYE); put8(&o, reason);
    for (int i = 0; i < 3; i++) io.send(io.user, o.b, o.n);
    st.state = PS2_NET_OFF; st.end_reason = reason;
}
void ps2_net_close(void) { ps2_net_close_reason(PS2_NET_END_NONE); }
