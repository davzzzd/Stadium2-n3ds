/* Servidor de salas y relé del juego en red (ps2_lobby.h, port/NETPLAY.md).
 *
 *   cc -O2 -o ps2_lobby ps2_lobby.c          (Linux, o el gcc de msys2)
 *   ./ps2_lobby [puerto]                     servidor (7800 por defecto)
 *   ./ps2_lobby list servidor[:puerto]       lista las salas (prueba)
 *
 * Un solo hilo y un solo socket UDP. Cada sala tiene dos sitios: el
 * anfitrión (jugador 1, quien la crea) y el invitado (jugador 2). */
#include "ps2_lobby.h"
#include <arpa/inet.h>
#include <netdb.h>
#include <netinet/in.h>
#include <poll.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

enum { MAX_ROOMS = 256 };
typedef struct {
    bool used;
    struct sockaddr_in addr;
    uint32_t token;
    uint64_t seen;
    uint32_t console;   /* la identidad de C_HELLO, si el cliente la manda (0 si no) */
} Seat;
typedef struct {
    bool used;
    uint32_t id, ident;
    bool private_room;
    uint8_t language, chat;   /* chat: el modo del anfitrión (flags de C_CREATE, bits 2-3), para la lista */
    char name[PS2_LOBBY_NAME + 1], pass[PS2_LOBBY_PASS + 1], host[PS2_LOBBY_PLAYER + 1];
    Seat seat[2];
    uint64_t created;
    uint32_t relayed;
} Room;

static Room rooms[MAX_ROOMS];
static uint32_t next_id = 1, rng;
static int sock = -1;

static uint64_t now_ms(void) {
    struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000u + (uint64_t)t.tv_nsec / 1000000u;
}
static uint32_t rand32(void) { rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5; return rng; }
static const char *who(const struct sockaddr_in *a) {
    static char s[2][32]; static int k;
    k ^= 1; snprintf(s[k], sizeof s[k], "%s:%u", inet_ntoa(a->sin_addr), ntohs(a->sin_port));
    return s[k];
}
static bool same(const struct sockaddr_in *a, const struct sockaddr_in *b) {
    return a->sin_addr.s_addr == b->sin_addr.s_addr && a->sin_port == b->sin_port;
}
static void stamp(void) {
    time_t t = time(NULL); struct tm tm; char b[32];
    localtime_r(&t, &tm); strftime(b, sizeof b, "%Y-%m-%d %H:%M:%S", &tm);
    printf("[%s] ", b);
}
#define LOG(...) do { stamp(); printf(__VA_ARGS__); printf("\n"); fflush(stdout); } while (0)

/* ---- mensajes ---- */
typedef struct { uint8_t b[PS2_LOBBY_MAX_PAYLOAD + 64]; int n; } Out;
static void put8(Out *o, uint32_t v) { if (o->n < (int)sizeof o->b) o->b[o->n++] = (uint8_t)v; }
static void put32(Out *o, uint32_t v) { for (int i = 0; i < 4; i++) put8(o, v >> (8 * i)); }
static void putstr(Out *o, const char *s, int size) { for (int i = 0; i < size; i++) put8(o, i < (int)strlen(s) ? (uint8_t)s[i] : 0); }
static void head(Out *o, int type) { o->n = 0; put32(o, PS2_LOBBY_MAGIC); put8(o, (uint32_t)type); }
typedef struct { const uint8_t *b; int n, at; bool bad; } In;
static uint32_t get8(In *in) { if (in->at >= in->n) { in->bad = true; return 0; } return in->b[in->at++]; }
static uint32_t get32(In *in) { uint32_t v = 0; for (int i = 0; i < 4; i++) v |= get8(in) << (8 * i); return v; }
static void getstr(In *in, char *out, int size) {
    for (int i = 0; i < size; i++) out[i] = (char)get8(in);
    out[size] = 0;
}
static void send_to(const struct sockaddr_in *to, const Out *o) {
    sendto(sock, o->b, (size_t)o->n, 0, (const struct sockaddr *)to, sizeof *to);
}
static void reply_room(const struct sockaddr_in *to, int code, uint32_t room, uint32_t token) {
    Out o; head(&o, PS2_LOBBY_S_ROOM); put8(&o, (uint32_t)code); put32(&o, room); put32(&o, token);
    send_to(to, &o);
}

/* ---- salas ---- */
static Room *find_name(const char *name) {
    for (int i = 0; i < MAX_ROOMS; i++) if (rooms[i].used && !strcasecmp(rooms[i].name, name)) return &rooms[i];
    return NULL;
}
static Room *find_token(uint32_t token, int *slot) {
    if (!token) return NULL;
    for (int i = 0; i < MAX_ROOMS; i++) {
        if (!rooms[i].used) continue;
        for (int s = 0; s < 2; s++)
            if (rooms[i].seat[s].used && rooms[i].seat[s].token == token) { *slot = s; return &rooms[i]; }
    }
    return NULL;
}
static void close_room(Room *r, const char *why) {
    LOG("sala \"%s\" (%u) cerrada: %s, %u paquetes reenviados", r->name, r->id, why, r->relayed);
    memset(r, 0, sizeof *r);
}
static bool valid_name(const char *s) {
    if (!s[0]) return false;
    for (const char *p = s; *p; p++) if ((unsigned char)*p < 32 || (unsigned char)*p > 126) return false;
    return true;
}
static void clean_player(char *p) {
    for (char *c = p; *c; c++) if ((unsigned char)*c < 32 || (unsigned char)*c > 126) *c = '?';
    if (!p[0]) strcpy(p, "Player");
}
static void on_create(const struct sockaddr_in *from, In *in) {
    const uint32_t version = get8(in), ident = get32(in), flags = get8(in), language = get8(in);
    char name[PS2_LOBBY_NAME + 1], pass[PS2_LOBBY_PASS + 1], player[PS2_LOBBY_PLAYER + 1];
    getstr(in, name, PS2_LOBBY_NAME); getstr(in, pass, PS2_LOBBY_PASS); getstr(in, player, PS2_LOBBY_PLAYER);
    if (in->bad && version == PS2_LOBBY_VERSION) return;
    const uint32_t console = in->n - in->at >= 4 ? get32(in) : 0;   /* opcional: clientes nuevos */
    clean_player(player);
    if (version != PS2_LOBBY_VERSION) { reply_room(from, PS2_LOBBY_E_VERSION, 0, 0); return; }
    if (!valid_name(name)) { reply_room(from, PS2_LOBBY_E_NAME, 0, 0); return; }
    Room *r = find_name(name);
    if (r) {
        /* La misma petición repetida: la misma ficha. */
        if (r->seat[0].used && same(&r->seat[0].addr, from)) { r->seat[0].seen = now_ms(); reply_room(from, PS2_LOBBY_OK, r->id, r->seat[0].token); }
        else reply_room(from, PS2_LOBBY_E_TAKEN, 0, 0);
        return;
    }
    for (int i = 0; i < MAX_ROOMS && !r; i++) if (!rooms[i].used) r = &rooms[i];
    if (!r) { reply_room(from, PS2_LOBBY_E_SERVER_FULL, 0, 0); return; }
    memset(r, 0, sizeof *r);
    r->used = true; r->id = next_id++; r->ident = ident; r->created = now_ms();
    r->private_room = (flags & PS2_LOBBY_F_PRIVATE) != 0;
    r->chat = (uint8_t)((flags >> 2) & 3u);
    r->language = (uint8_t)language;
    snprintf(r->name, sizeof r->name, "%s", name); snprintf(r->pass, sizeof r->pass, "%s", pass);
    snprintf(r->host, sizeof r->host, "%s", player);
    r->seat[0] = (Seat){true, *from, rand32() | 1u, now_ms(), console};
    LOG("sala %s \"%s\" (%u) creada por %s (%s)%s, juego %08X", r->private_room ? "privada" : "pública", r->name, r->id,
        r->host, who(from), pass[0] ? ", con contraseña" : "", ident);
    reply_room(from, PS2_LOBBY_OK, r->id, r->seat[0].token);
}
static void on_join(const struct sockaddr_in *from, In *in) {
    const uint32_t version = get8(in), ident = get32(in);
    char name[PS2_LOBBY_NAME + 1], pass[PS2_LOBBY_PASS + 1], player[PS2_LOBBY_PLAYER + 1];
    getstr(in, name, PS2_LOBBY_NAME); getstr(in, pass, PS2_LOBBY_PASS); getstr(in, player, PS2_LOBBY_PLAYER);
    if (in->bad && version == PS2_LOBBY_VERSION) return;
    const uint32_t console = in->n - in->at >= 4 ? get32(in) : 0;
    clean_player(player);
    if (version != PS2_LOBBY_VERSION) { reply_room(from, PS2_LOBBY_E_VERSION, 0, 0); return; }
    Room *r = find_name(name);
    if (!r) { reply_room(from, PS2_LOBBY_E_NOT_FOUND, 0, 0); return; }
    if (r->seat[1].used && same(&r->seat[1].addr, from)) { r->seat[1].seen = now_ms(); reply_room(from, PS2_LOBBY_OK, r->id, r->seat[1].token); return; }
    if (strcmp(r->pass, pass)) { reply_room(from, PS2_LOBBY_E_PASSWORD, 0, 0); return; }
    if (r->ident != ident) { reply_room(from, PS2_LOBBY_E_GAME, 0, 0); return; }
    if (r->seat[1].used) { reply_room(from, PS2_LOBBY_E_FULL, 0, 0); return; }
    r->seat[1] = (Seat){true, *from, rand32() | 1u, now_ms(), console};
    LOG("%s (%s) entra en la sala \"%s\" (%u)", player, who(from), r->name, r->id);
    reply_room(from, PS2_LOBBY_OK, r->id, r->seat[1].token);
}
/* Contra la amplificación: C_LIST pesa 6 bytes y S_LIST hasta ~600, así que
 * con un origen falsificado el servidor reflejaría tráfico hacia otro. Por IP,
 * un cubo de 2 listas/s con ráfaga de 4 (el cliente repite cada 400 ms hasta
 * tener respuesta y refresca cada 8 s); además, un tope global de bytes de
 * S_LIST por segundo para los ataques repartidos entre muchas IP. Lo que
 * sobra se descarta en silencio: el cliente vuelve a preguntar. */
enum { LIST_RATE = 2, LIST_BURST = 4, BUCKET_SLOTS = 4096, LIST_GLOBAL_BYTES = 64 * 1024 };
typedef struct { uint32_t ip; uint32_t milli; uint64_t at; } Bucket;   /* milli: fichas x1000 */
static Bucket list_buckets[BUCKET_SLOTS], hello_buckets[BUCKET_SLOTS];
static uint64_t list_second; static uint32_t list_bytes, list_dropped;
static bool bucket_take(Bucket *table, const struct sockaddr_in *from, uint32_t rate, uint32_t burst) {
    const uint64_t now = now_ms();
    const uint32_t ip = from->sin_addr.s_addr;
    Bucket *b = &table[(ip * 2654435761u) >> 20 & (BUCKET_SLOTS - 1)];
    if (b->ip != ip || !b->at) { b->ip = ip; b->milli = burst * 1000u; b->at = now; }
    const uint64_t refill = (now - b->at) * rate;   /* ms x fichas/s = milli-fichas */
    b->milli = refill >= burst * 1000u - b->milli ? burst * 1000u : b->milli + (uint32_t)refill;
    b->at = now;
    if (b->milli < 1000u) return false;
    b->milli -= 1000u;
    return true;
}
static bool list_allowed(const struct sockaddr_in *from) {
    const uint64_t now = now_ms();
    if (now - list_second >= 1000) {
        if (list_dropped) LOG("listas descartadas por exceso: %u", list_dropped);
        list_second = now; list_bytes = 0; list_dropped = 0;
    }
    if (list_bytes >= LIST_GLOBAL_BYTES || !bucket_take(list_buckets, from, LIST_RATE, LIST_BURST)) { list_dropped++; return false; }
    return true;
}

/* ---- consolas en línea ----
 * Las que mandan C_HELLO (red activada en el menú) y siguen vivas, más los
 * sitios de las salas que no se cuentan ya así (clientes antiguos, sin
 * identidad). Sin respuesta, así que no amplifica; aun así, un cubo por IP y
 * como mucho PRESENCE_PER_IP consolas por IP, para que nadie infle la cuenta. */
enum { MAX_PRESENCE = 2048, PRESENCE_PER_IP = 8 };
typedef struct { uint32_t console, ip; uint64_t seen; } Presence;
static Presence presence[MAX_PRESENCE];
static unsigned online_players;
static void count_online(void);
static void on_hello(const struct sockaddr_in *from, In *in) {
    const uint32_t version = get8(in), console = get32(in);
    if (in->bad || version != PS2_LOBBY_VERSION || !console || !bucket_take(hello_buckets, from, 1, 4)) return;
    const uint64_t now = now_ms();
    Presence *free_slot = NULL; unsigned same_ip = 0;
    for (int i = 0; i < MAX_PRESENCE; i++) {
        Presence *p = &presence[i];
        const bool alive = p->console && now - p->seen <= PS2_LOBBY_PRESENCE_MS;
        if (alive && p->console == console) { p->ip = from->sin_addr.s_addr; p->seen = now; return; }
        if (alive && p->ip == from->sin_addr.s_addr) same_ip++;
        if (!alive && !free_slot) free_slot = p;
    }
    if (!free_slot || same_ip >= PRESENCE_PER_IP) return;
    *free_slot = (Presence){console, from->sin_addr.s_addr, now};
    count_online();   /* la lista que pida justo después ya la cuenta */
}
static void on_bye(const struct sockaddr_in *from, In *in) {
    const uint32_t console = get32(in);
    if (in->bad || !console) return;
    for (int i = 0; i < MAX_PRESENCE; i++)
        if (presence[i].console == console && presence[i].ip == from->sin_addr.s_addr) { presence[i].console = 0; count_online(); }
}
static bool present(uint32_t console, uint64_t now) {
    if (!console) return false;
    for (int i = 0; i < MAX_PRESENCE; i++)
        if (presence[i].console == console && now - presence[i].seen <= PS2_LOBBY_PRESENCE_MS) return true;
    return false;
}
static void count_online(void) {   /* una vez por segundo, desde expire */
    const uint64_t now = now_ms();
    unsigned n = 0;
    for (int i = 0; i < MAX_PRESENCE; i++)
        if (presence[i].console) { if (now - presence[i].seen <= PS2_LOBBY_PRESENCE_MS) n++; else presence[i].console = 0; }
    for (int i = 0; i < MAX_ROOMS; i++)
        for (int s = 0; s < 2; s++)
            if (rooms[i].used && rooms[i].seat[s].used && !present(rooms[i].seat[s].console, now)) n++;
    online_players = n;
}
static void on_list(const struct sockaddr_in *from, In *in) {
    const uint32_t version = get8(in);
    if (in->bad || !list_allowed(from)) return;
    Out o; head(&o, PS2_LOBBY_S_LIST);
    unsigned total = 0;
    for (int i = 0; i < MAX_ROOMS; i++) if (rooms[i].used) total++;
    const unsigned players = online_players;   /* consolas con la red activada y las de las salas */
    put8(&o, total & 255); put8(&o, total >> 8); put8(&o, players & 255); put8(&o, players >> 8);
    if (version != PS2_LOBBY_VERSION) { put8(&o, 0); list_bytes += (uint32_t)o.n; send_to(from, &o); return; }
    const int at = o.n; put8(&o, 0);
    int n = 0;
    for (int i = 0; i < MAX_ROOMS && n < PS2_LOBBY_LIST_MAX; i++) {
        const Room *r = &rooms[i];
        if (!r->used || r->private_room) continue;
        putstr(&o, r->name, PS2_LOBBY_NAME);
        putstr(&o, r->host, PS2_LOBBY_PLAYER);
        put8(&o, (r->pass[0] ? 1u : 0u) | (r->seat[1].used ? 2u : 0u) | (uint32_t)r->chat << 2);
        put32(&o, r->ident);
        put8(&o, (uint32_t)(r->seat[0].used + r->seat[1].used));
        put8(&o, r->language);
        n++;
    }
    o.b[at] = (uint8_t)n;
    list_bytes += (uint32_t)o.n;
    send_to(from, &o);
}
static void on_relay(const struct sockaddr_in *from, In *in) {
    const uint32_t token = get32(in);
    if (in->bad) return;
    int slot = 0;
    Room *r = find_token(token, &slot);
    if (!r) return;
    Seat *me = &r->seat[slot], *other = &r->seat[!slot];
    if (!same(&me->addr, from)) { LOG("sala \"%s\": el jugador %d sigue en %s", r->name, slot + 1, who(from)); me->addr = *from; }
    me->seen = now_ms();
    if (!other->used) return;
    const int len = in->n - in->at;
    if (len <= 0 || len > PS2_LOBBY_MAX_PAYLOAD) return;
    Out o; head(&o, PS2_LOBBY_S_RELAY);
    memcpy(o.b + o.n, in->b + in->at, (size_t)len); o.n += len;
    send_to(&other->addr, &o);
    r->relayed++;
}
static void on_leave(const struct sockaddr_in *from, In *in) {
    (void)from;
    const uint32_t token = get32(in);
    if (in->bad) return;
    int slot = 0;
    Room *r = find_token(token, &slot);
    if (!r) return;
    if (slot == 0) close_room(r, "el anfitrión se fue");
    else { LOG("el jugador 2 sale de la sala \"%s\"", r->name); r->seat[1].used = false; }
}
static void expire(void) {
    const uint64_t now = now_ms();
    for (int i = 0; i < MAX_ROOMS; i++) {
        Room *r = &rooms[i];
        if (!r->used) continue;
        if (now - r->seat[0].seen > PS2_LOBBY_EXPIRE_MS) { close_room(r, "sin noticias del anfitrión"); continue; }
        if (r->seat[1].used && now - r->seat[1].seen > PS2_LOBBY_EXPIRE_MS) {
            LOG("sala \"%s\": sin noticias del jugador 2, sitio libre", r->name);
            r->seat[1].used = false;
        }
    }
}

static int open_socket(unsigned port) {
    const int s = socket(AF_INET, SOCK_DGRAM, 0);
    if (s < 0) { perror("socket"); return -1; }
    struct sockaddr_in me = {0};
    me.sin_family = AF_INET; me.sin_addr.s_addr = htonl(INADDR_ANY); me.sin_port = htons((uint16_t)port);
    if (bind(s, (struct sockaddr *)&me, sizeof me) < 0) { perror("bind"); close(s); return -1; }
    return s;
}
static int serve(unsigned port) {
    sock = open_socket(port);
    if (sock < 0) return 1;
    rng = (uint32_t)time(NULL) ^ (uint32_t)getpid() ^ 0x9E3779B9u;
    if (!rng) rng = 1;
    signal(SIGPIPE, SIG_IGN);
    LOG("servidor de salas en el puerto UDP %u", port);
    uint64_t last_expire = now_ms();
    for (;;) {
        struct pollfd p = {.fd = sock, .events = POLLIN};
        poll(&p, 1, 1000);
        if (p.revents & POLLIN) {
            uint8_t buf[PS2_LOBBY_MAX_PAYLOAD + 128];
            struct sockaddr_in from; socklen_t fl = sizeof from;
            const int n = (int)recvfrom(sock, buf, sizeof buf, 0, (struct sockaddr *)&from, &fl);
            if (n > 0) {
                In in = {buf, n, 0, false};
                if (get32(&in) == PS2_LOBBY_MAGIC) {
                    switch (get8(&in)) {
                    case PS2_LOBBY_C_CREATE: on_create(&from, &in); break;
                    case PS2_LOBBY_C_JOIN: on_join(&from, &in); break;
                    case PS2_LOBBY_C_LIST: on_list(&from, &in); break;
                    case PS2_LOBBY_C_RELAY: on_relay(&from, &in); break;
                    case PS2_LOBBY_C_LEAVE: on_leave(&from, &in); break;
                    case PS2_LOBBY_C_HELLO: on_hello(&from, &in); break;
                    case PS2_LOBBY_C_BYE: on_bye(&from, &in); break;
                    }
                }
            }
        }
        if (now_ms() - last_expire >= 1000) { expire(); count_online(); last_expire = now_ms(); }
    }
}

/* ./ps2_lobby list servidor[:puerto] */
static int list(const char *spec) {
    char host[128]; unsigned port = PS2_LOBBY_PORT;
    snprintf(host, sizeof host, "%s", spec);
    char *c = strchr(host, ':'); if (c) { *c = 0; port = (unsigned)atoi(c + 1); }
    struct addrinfo hints = {0}, *res;
    hints.ai_family = AF_INET; hints.ai_socktype = SOCK_DGRAM;
    if (getaddrinfo(host, NULL, &hints, &res)) { fprintf(stderr, "no encuentro %s\n", host); return 1; }
    struct sockaddr_in to = *(struct sockaddr_in *)res->ai_addr; freeaddrinfo(res);
    to.sin_port = htons((uint16_t)port);
    sock = open_socket(0);
    if (sock < 0) return 1;
    Out o; head(&o, PS2_LOBBY_C_LIST); put8(&o, PS2_LOBBY_VERSION);
    for (int attempt = 0; attempt < 5; attempt++) {
        send_to(&to, &o);
        struct pollfd p = {.fd = sock, .events = POLLIN};
        if (poll(&p, 1, 500) <= 0) continue;
        uint8_t buf[1500];
        const int n = (int)recv(sock, buf, sizeof buf, 0);
        In in = {buf, n, 0, false};
        if (n <= 0 || get32(&in) != PS2_LOBBY_MAGIC || get8(&in) != PS2_LOBBY_S_LIST) continue;
        const uint32_t total = get8(&in) | get8(&in) << 8, players_total = get8(&in) | get8(&in) << 8, count = get8(&in);
        printf("%u salas (%u jugadores) en %s:%u; públicas:\n", total, players_total, host, port);
        for (uint32_t i = 0; i < count; i++) {
            char name[PS2_LOBBY_NAME + 1], who_[PS2_LOBBY_PLAYER + 1];
            getstr(&in, name, PS2_LOBBY_NAME); getstr(&in, who_, PS2_LOBBY_PLAYER);
            const uint32_t flags = get8(&in), ident = get32(&in), players = get8(&in), language = get8(&in);
            if (in.bad) break;
            static const char *const lang[] = {"en", "es", "fr", "de", "it"};
            printf("  %-24s de %-16s %u/2 juego %08X %s%s%s\n", name, who_, players, ident, language < 5 ? lang[language] : "??",
                   flags & 1 ? " [contraseña]" : "", flags & 2 ? " [llena]" : "");
        }
        return 0;
    }
    fprintf(stderr, "sin respuesta de %s:%u\n", host, port);
    return 1;
}

int main(int argc, char **argv) {
    if (argc >= 3 && !strcmp(argv[1], "list")) return list(argv[2]);
    const unsigned port = argc >= 2 ? (unsigned)atoi(argv[1]) : PS2_LOBBY_PORT;
    if (!port || port > 65535) { fprintf(stderr, "uso: %s [puerto] | %s list servidor[:puerto]\n", argv[0], argv[0]); return 2; }
    return serve(port);
}
