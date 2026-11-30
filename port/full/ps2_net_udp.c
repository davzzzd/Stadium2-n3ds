/* Transporte UDP del juego en red (ps2_net.h), igual en el PC (POSIX) y en la
 * 3DS (soc:u de libctru, que ofrece la misma interfaz de sockets). Directo
 * (ps2_net_udp_open) o por el servidor de salas (ps2_net_room_open). */
#include "ps2_net.h"
#include "../tools/lobby/ps2_lobby.h"
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <netdb.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#ifdef __3DS__
#include <3ds.h>
#include <malloc.h>
#else
#include <time.h>
#endif

static int sock = -1;
static bool is_host, have_peer, peer_locked;
static struct sockaddr_in peer;
static void (*log_fn)(void *, const char *);
#ifdef __3DS__
static u32 *soc_buf;
#endif

static uint64_t now_ms(void *user) {
    (void)user;
#ifdef __3DS__
    return osGetTime();
#else
    struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000u + (uint64_t)t.tv_nsec / 1000000u;
#endif
}

/* PC: red simulada (PS2FULL_NET_LOSS en %, PS2FULL_NET_LAG en ms de ida). */
#ifndef __3DS__
enum { LAG_SLOTS = 512 };
static struct { uint64_t due; int len; uint8_t b[700]; } lagq[LAG_SLOTS];
static unsigned lag_head, lag_tail, loss_pct, lag_ms;
static uint32_t rng = 12345;
static void lag_flush(void) {
    const uint64_t now = now_ms(NULL);
    while (lag_tail != lag_head && lagq[lag_tail % LAG_SLOTS].due <= now) {
        sendto(sock, lagq[lag_tail % LAG_SLOTS].b, lagq[lag_tail % LAG_SLOTS].len, 0, (struct sockaddr *)&peer, sizeof peer);
        lag_tail++;
    }
}
#endif

/* Por sala: el servidor (peer) reenvía al otro jugador. room_token 0: aún
 * sin sala; mientras, cada envío repite la petición (cada 100 ms). */
static int room_mode;              /* 0 directo, 1 crear, 2 unirse */
static char room_name[PS2_LOBBY_NAME + 1], room_pass[PS2_LOBBY_PASS + 1], room_player[PS2_LOBBY_PLAYER + 1];
static bool room_private;
static uint8_t room_language;
static uint8_t room_chat;   /* el chat de la sala (PS2_NET_CHAT_*), en los flags de C_CREATE (bits 2-3) */
void ps2_net_room_set_chat(unsigned mode) { room_chat = (uint8_t)(mode & 3u); }
static uint32_t room_game, room_token, room_id;
static int room_error;
static uint64_t room_asked;

static int raw_send(const void *buf, int len) {
#ifndef __3DS__
    if (loss_pct) { rng = rng * 1103515245u + 12345u; if ((rng >> 16) % 100 < loss_pct) return len; }
    if (lag_ms) {
        if (lag_head - lag_tail >= LAG_SLOTS) return -1;
        lagq[lag_head % LAG_SLOTS].due = now_ms(NULL) + lag_ms; lagq[lag_head % LAG_SLOTS].len = len;
        memcpy(lagq[lag_head % LAG_SLOTS].b, buf, (size_t)len); lag_head++;
        lag_flush();
        return len;
    }
#endif
    return (int)sendto(sock, buf, (size_t)len, 0, (struct sockaddr *)&peer, sizeof peer);
}
static void put32le(uint8_t *p, uint32_t v) { for (int i = 0; i < 4; i++) p[i] = (uint8_t)(v >> (8 * i)); }
static uint32_t get32le(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
/* La identidad de esta consola para el servidor de salas (C_HELLO): al azar,
 * la misma mientras el port está abierto. */
static uint32_t console_id;
static uint32_t lobby_console(void) {
    if (!console_id) {
        uint32_t x = (uint32_t)now_ms(NULL) ^ (uint32_t)(uintptr_t)&x * 2654435761u;
#ifdef __3DS__
        x ^= (uint32_t)svcGetSystemTick() * 0x9E3779B9u ^ (uint32_t)(svcGetSystemTick() >> 32);
#else
        x ^= (uint32_t)time(NULL) * 0x9E3779B9u ^ (uint32_t)getpid() << 16;
#endif
        x ^= x >> 16; x *= 0x7FEB352Du; x ^= x >> 15; x *= 0x846CA68Bu; x ^= x >> 16;
        console_id = x ? x : 1u;
    }
    return console_id;
}
static void room_send(int type, const void *payload, int len) {
    uint8_t b[PS2_LOBBY_MAX_PAYLOAD + 64]; int n = 0;
    put32le(b, PS2_LOBBY_MAGIC); n = 4; b[n++] = (uint8_t)type;
    if (type == PS2_LOBBY_C_CREATE || type == PS2_LOBBY_C_JOIN) {
        b[n++] = PS2_LOBBY_VERSION; put32le(b + n, room_game); n += 4;
        if (type == PS2_LOBBY_C_CREATE) { b[n++] = (uint8_t)((room_private ? PS2_LOBBY_F_PRIVATE : 0) | room_chat << 2); b[n++] = room_language; }
        memset(b + n, 0, PS2_LOBBY_NAME + PS2_LOBBY_PASS + PS2_LOBBY_PLAYER);
        memcpy(b + n, room_name, strlen(room_name)); n += PS2_LOBBY_NAME;
        memcpy(b + n, room_pass, strlen(room_pass)); n += PS2_LOBBY_PASS;
        memcpy(b + n, room_player, strlen(room_player)); n += PS2_LOBBY_PLAYER;
        put32le(b + n, lobby_console()); n += 4;   /* opcional: no contarla dos veces en línea */
    } else {
        put32le(b + n, room_token); n += 4;
        if (len > 0 && len <= PS2_LOBBY_MAX_PAYLOAD) { memcpy(b + n, payload, (size_t)len); n += len; }
    }
    raw_send(b, n);
}
static int udp_send(void *user, const void *buf, int len) {
    (void)user;
    if (sock < 0 || !have_peer || len > 700) return -1;
    if (!room_mode) return raw_send(buf, len);
    if (room_error) return -1;
    if (!room_token) {
        const uint64_t now = now_ms(NULL);
        if (now - room_asked >= 100) { room_send(room_mode == 1 ? PS2_LOBBY_C_CREATE : PS2_LOBBY_C_JOIN, NULL, 0); room_asked = now; }
        return len;   /* el otro aún no puede estar: como si se perdiera */
    }
    if (len > PS2_LOBBY_MAX_PAYLOAD) return -1;
    room_send(PS2_LOBBY_C_RELAY, buf, len);
    return len;
}
static const char *const room_errors[] = {
    [PS2_LOBBY_OK] = "", [PS2_LOBBY_E_TAKEN] = "ya existe una sala con ese nombre",
    [PS2_LOBBY_E_NOT_FOUND] = "no existe esa sala", [PS2_LOBBY_E_PASSWORD] = "contraseña incorrecta",
    [PS2_LOBBY_E_FULL] = "la sala está llena", [PS2_LOBBY_E_GAME] = "la sala es de otra ROM o version del port",
    [PS2_LOBBY_E_VERSION] = "el servidor es de otra versión", [PS2_LOBBY_E_SERVER_FULL] = "el servidor está lleno",
    [PS2_LOBBY_E_NAME] = "nombre de sala no válido",
};
/* Un datagrama del servidor: la respuesta a la petición de sala o lo que
 * reenvía del otro (se copia a buf). Devuelve los bytes para el juego, 0 si
 * no había nada para él, -1 si la sala falló. */
static int room_recv(const uint8_t *in, int n, void *buf, int max) {
    if (n < 5 || get32le(in) != PS2_LOBBY_MAGIC) return 0;
    if (in[4] == PS2_LOBBY_S_ROOM && n >= 14) {
        if (room_token) return 0;
        const int code = in[5];
        if (code != PS2_LOBBY_OK) {
            room_error = code;
            char l[160];
            snprintf(l, sizeof l, "Red: sala \"%s\": %s", room_name, code < (int)(sizeof room_errors / sizeof *room_errors) ? room_errors[code] : "error");
            if (log_fn) log_fn(NULL, l);
            return -1;
        }
        room_id = get32le(in + 6); room_token = get32le(in + 10);
        char l[160];
        snprintf(l, sizeof l, "Red: %s la sala \"%s\" (%u)", room_mode == 1 ? "creada" : "dentro de", room_name, (unsigned)room_id);
        if (log_fn) log_fn(NULL, l);
        return 0;
    }
    if (in[4] == PS2_LOBBY_S_RELAY && room_token) {
        const int len = n - 5;
        if (len <= 0 || len > max) return 0;
        memcpy(buf, in + 5, (size_t)len);
        return len;
    }
    return 0;
}
static int udp_recv(void *user, void *buf, int max) {
    (void)user;
    if (sock < 0) return -1;
    if (room_error) return -1;
#ifndef __3DS__
    if (lag_ms) lag_flush();
#endif
    for (;;) {
        struct sockaddr_in from; socklen_t fl = sizeof from;
        uint8_t wrapped[PS2_LOBBY_MAX_PAYLOAD + 64];
        const int n = room_mode ? (int)recvfrom(sock, wrapped, sizeof wrapped, 0, (struct sockaddr *)&from, &fl)
                                : (int)recvfrom(sock, buf, (size_t)max, 0, (struct sockaddr *)&from, &fl);
        if (n < 0) return (errno == EAGAIN || errno == EWOULDBLOCK) ? 0 : -1;
        if (room_mode) {
            if (from.sin_addr.s_addr != peer.sin_addr.s_addr || from.sin_port != peer.sin_port) continue;
            const int got = room_recv(wrapped, n, buf, max);
            if (got) return got;
            continue;
        }
        /* El anfitrión adopta a quien le escribe mientras conecta (si el otro
         * cancela y vuelve a probar, llega desde otro puerto); conectados
         * (peer_lock), ignora a los demás. */
        if (is_host && !peer_locked && (!have_peer || from.sin_addr.s_addr != peer.sin_addr.s_addr || from.sin_port != peer.sin_port)) {
            peer = from; have_peer = true;
            if (log_fn) { char l[96]; snprintf(l, sizeof l, "Red: el otro jugador es %s:%u", inet_ntoa(from.sin_addr), ntohs(from.sin_port)); log_fn(NULL, l); }
        }
        if (from.sin_addr.s_addr != peer.sin_addr.s_addr || from.sin_port != peer.sin_port) continue;
        return n;
    }
}
static void udp_wait(void *user, unsigned ms) {
    (void)user;
    if (sock < 0) return;
#ifndef __3DS__
    if (lag_ms && lag_tail != lag_head) { const uint64_t d = lagq[lag_tail % LAG_SLOTS].due, n = now_ms(NULL); if (d > n && d - n < ms) ms = (unsigned)(d - n); }
#endif
    struct pollfd p = {.fd = sock, .events = POLLIN};
    poll(&p, 1, (int)ms);
}
static void udp_log(void *user, const char *line) { (void)user; if (log_fn) log_fn(NULL, line); }
static void udp_lock(void *user) { (void)user; peer_locked = true; }
#ifdef __3DS__
static bool soc_start(void) {
    if (soc_buf) return true;
    soc_buf = memalign(0x1000, 0x100000);
    if (soc_buf && R_SUCCEEDED(socInit(soc_buf, 0x100000))) return true;
    free(soc_buf); soc_buf = NULL;
    return false;
}
#endif
bool ps2_net_udp_local_ip(char *out, unsigned size) {
    if (!size) return false;
    out[0] = 0;
#ifdef __3DS__
    if (!soc_start()) return false;
    const long id = gethostid();   /* orden de red */
    if (!id) return false;
    struct in_addr a; a.s_addr = (in_addr_t)id;
    snprintf(out, size, "%s", inet_ntoa(a));
    return true;
#else
    /* El PC: la dirección de salida hacia una IP cualquiera (no envía nada). */
    const int s = socket(AF_INET, SOCK_DGRAM, 0);
    if (s < 0) return false;
    struct sockaddr_in to = {0}, me = {0};
    to.sin_family = AF_INET; to.sin_port = htons(9); to.sin_addr.s_addr = inet_addr("192.168.0.1");
    socklen_t ml = sizeof me;
    const bool ok = connect(s, (struct sockaddr *)&to, sizeof to) == 0 && getsockname(s, (struct sockaddr *)&me, &ml) == 0;
    close(s);
    if (ok) snprintf(out, size, "%s", inet_ntoa(me.sin_addr));
    return ok;
#endif
}

bool ps2_net_udp_open(Ps2NetIo *io, bool host, const char *address, unsigned port, void (*log)(void *, const char *)) {
    log_fn = log;
#ifdef __3DS__
    if (!soc_start()) { if (log) log(NULL, "Red: no se pudo iniciar soc:u"); return false; }
#else
    if (getenv("PS2FULL_NET_LOSS")) loss_pct = (unsigned)atoi(getenv("PS2FULL_NET_LOSS"));
    if (getenv("PS2FULL_NET_LAG")) lag_ms = (unsigned)atoi(getenv("PS2FULL_NET_LAG"));
#endif
    room_mode = 0; room_token = 0; room_error = 0;
    sock = socket(AF_INET, SOCK_DGRAM, 0);
    if (sock < 0) { if (log) log(NULL, "Red: no se pudo crear el socket"); return false; }
    struct sockaddr_in me = {0};
    me.sin_family = AF_INET; me.sin_addr.s_addr = htonl(INADDR_ANY);
    me.sin_port = htons(host ? (uint16_t)port : 0);
    /* Solo el anfitrión fija puerto. Quien se une o habla con el servidor no
     * llama a bind: el primer sendto le da uno (como la lista de salas; en la
     * 3DS real, bind al puerto 0 puede fallar). */
    if (host && bind(sock, (struct sockaddr *)&me, sizeof me) < 0) {
        char l[96]; snprintf(l, sizeof l, "Red: no se pudo usar el puerto %u", host ? port : 0); if (log) log(NULL, l);
        close(sock); sock = -1; return false;
    }
    fcntl(sock, F_SETFL, fcntl(sock, F_GETFL, 0) | O_NONBLOCK);
    is_host = host; have_peer = false; peer_locked = false;
    if (!host) {
        memset(&peer, 0, sizeof peer);
        peer.sin_family = AF_INET; peer.sin_port = htons((uint16_t)port);
        const char *a = address && strcmp(address, "localhost") ? address : "127.0.0.1";
        peer.sin_addr.s_addr = inet_addr(a);
        if (peer.sin_addr.s_addr == INADDR_NONE) {
            char l[128]; snprintf(l, sizeof l, "Red: dirección no válida: %s", a); if (log) log(NULL, l);
            close(sock); sock = -1; return false;
        }
        have_peer = true;
    }
    {
        char l[128];
        if (host) snprintf(l, sizeof l, "Red: esperando en el puerto UDP %u", port);
        else snprintf(l, sizeof l, "Red: uniéndose a %s:%u", address ? address : "127.0.0.1", port);
        if (log) log(NULL, l);
    }
    *io = (Ps2NetIo){.send = udp_send, .recv = udp_recv, .wait = udp_wait, .now_ms = now_ms, .log = udp_log, .peer_lock = udp_lock, .user = NULL};
    return true;
}
/* El servidor: una IP o un nombre (DNS; bloquea lo que tarde en resolver). */
static bool resolve(const char *server, unsigned port, struct sockaddr_in *to) {
    memset(to, 0, sizeof *to);
    to->sin_family = AF_INET; to->sin_port = htons((uint16_t)(port ? port : PS2_LOBBY_PORT));
    if (!server || !server[0]) return false;
    to->sin_addr.s_addr = inet_addr(server);
    if (to->sin_addr.s_addr != INADDR_NONE) return true;
    struct hostent *h = gethostbyname(server);
    if (!h || h->h_addrtype != AF_INET || !h->h_addr_list[0]) return false;
    memcpy(&to->sin_addr, h->h_addr_list[0], sizeof to->sin_addr);
    return true;
}
bool ps2_net_room_open(Ps2NetIo *io, const char *server, unsigned port, bool create, const char *room,
                       const char *password, bool private_room, const char *player, int language, uint32_t game,
                       void (*log)(void *, const char *)) {
    log_fn = log;
    room_language = (uint8_t)(language < 0 ? 0 : language);
    if (!room || !room[0] || strlen(room) > PS2_LOBBY_NAME || (password && strlen(password) > PS2_LOBBY_PASS)) {
        if (log) log(NULL, "Red: nombre de sala o contraseña demasiado largos");
        return false;
    }
#ifdef __3DS__
    if (!soc_start()) { if (log) log(NULL, "Red: no se pudo iniciar soc:u"); return false; }
#endif
    struct sockaddr_in to;
    if (!resolve(server, port, &to)) {
        char l[160]; snprintf(l, sizeof l, "Red: no se encuentra el servidor %s", server ? server : "");
        if (log) log(NULL, l);
        return false;
    }
    /* Sin puerto fijo: solo se habla con el servidor. */
    if (!ps2_net_udp_open(io, false, inet_ntoa(to.sin_addr), ntohs(to.sin_port), log)) return false;
    room_mode = create ? 1 : 2;
    snprintf(room_name, sizeof room_name, "%s", room);
    snprintf(room_pass, sizeof room_pass, "%s", password ? password : "");
    snprintf(room_player, sizeof room_player, "%s", player && player[0] ? player : "Player");
    room_private = private_room;
    room_game = game; room_token = 0; room_error = 0; room_asked = 0;
    char l[160];
    snprintf(l, sizeof l, "Red: %s la sala \"%s\" en %s:%u", create ? "creando" : "buscando", room_name, inet_ntoa(to.sin_addr), ntohs(to.sin_port));
    if (log) log(NULL, l);
    return true;
}
int ps2_net_room_error(void) { return room_error; }
bool ps2_net_room_joined(void) { return room_mode && room_token; }
void ps2_net_udp_forget_peer(void) {
    /* Anfitrión directo (sin sala): el próximo que escriba es el nuevo otro. */
    if (is_host && !room_mode) { have_peer = false; peer_locked = false; }
}

/* La lista de salas, sin bloquear: un socket aparte que pregunta cada 400 ms
 * hasta 3 s. */
static int list_sock = -1;
static struct sockaddr_in list_to;
static uint64_t list_started, list_asked;
bool ps2_net_lobby_list_begin(const char *server, unsigned port) {
    ps2_net_lobby_list_end();
#ifdef __3DS__
    if (!soc_start()) return false;
#endif
    if (!resolve(server, port, &list_to)) return false;
    list_sock = socket(AF_INET, SOCK_DGRAM, 0);
    if (list_sock < 0) return false;
    fcntl(list_sock, F_SETFL, fcntl(list_sock, F_GETFL, 0) | O_NONBLOCK);
    list_started = now_ms(NULL); list_asked = 0;
    return true;
}
int ps2_net_lobby_list_poll(Ps2LobbyRoom *rooms, int max, unsigned *ping_ms, unsigned *total_rooms, unsigned *total_players) {
    if (list_sock < 0) return -2;
    const uint64_t now = now_ms(NULL);
    if (now - list_started >= 3000) { ps2_net_lobby_list_end(); return -2; }
    if (!list_asked || now - list_asked >= 400) {
        uint8_t q[6]; put32le(q, PS2_LOBBY_MAGIC); q[4] = PS2_LOBBY_C_LIST; q[5] = PS2_LOBBY_VERSION;
        sendto(list_sock, q, sizeof q, 0, (struct sockaddr *)&list_to, sizeof list_to);
        list_asked = now;
    }
    uint8_t b[1500];
    for (;;) {
        struct sockaddr_in from; socklen_t fl = sizeof from;
        const int n = (int)recvfrom(list_sock, b, sizeof b, 0, (struct sockaddr *)&from, &fl);
        if (n < 0) return -1;
        if (from.sin_addr.s_addr != list_to.sin_addr.s_addr || n < 10 || get32le(b) != PS2_LOBBY_MAGIC || b[4] != PS2_LOBBY_S_LIST) continue;
        if (ping_ms) *ping_ms = (unsigned)(now - list_asked);
        if (total_rooms) *total_rooms = b[5] | b[6] << 8;
        if (total_players) *total_players = b[7] | b[8] << 8;
        int count = b[9], at = 10, out = 0;
        enum { ENTRY = PS2_LOBBY_NAME + PS2_LOBBY_PLAYER + 7 };
        for (int i = 0; i < count && at + ENTRY <= n; i++, at += ENTRY) {
            if (out >= max) break;
            Ps2LobbyRoom *r = &rooms[out++];
            memcpy(r->name, b + at, PS2_LOBBY_NAME); r->name[PS2_LOBBY_NAME] = 0;
            memcpy(r->host, b + at + PS2_LOBBY_NAME, PS2_LOBBY_PLAYER); r->host[PS2_LOBBY_PLAYER] = 0;
            r->flags = b[at + PS2_LOBBY_NAME + PS2_LOBBY_PLAYER];
            r->game = get32le(b + at + PS2_LOBBY_NAME + PS2_LOBBY_PLAYER + 1);
            r->players = b[at + PS2_LOBBY_NAME + PS2_LOBBY_PLAYER + 5];
            r->language = b[at + PS2_LOBBY_NAME + PS2_LOBBY_PLAYER + 6];
        }
        ps2_net_lobby_list_end();
        return out;
    }
}
void ps2_net_lobby_list_end(void) { if (list_sock >= 0) { close(list_sock); list_sock = -1; } }
/* C_HELLO / C_BYE: un datagrama suelto, sin respuesta. La dirección del
 * servidor se resuelve solo cuando cambia (el DNS bloquea). */
static char hello_server[64]; static unsigned hello_port; static struct sockaddr_in hello_to;
void ps2_net_lobby_hello(const char *server, unsigned port, bool bye) {
    if (!server || !server[0]) return;
#ifdef __3DS__
    if (!soc_start()) return;
#endif
    if (strcmp(hello_server, server) || hello_port != port) {
        if (!resolve(server, port, &hello_to)) { hello_server[0] = 0; return; }
        snprintf(hello_server, sizeof hello_server, "%s", server); hello_port = port;
    }
    const int s = socket(AF_INET, SOCK_DGRAM, 0);
    if (s < 0) return;
    uint8_t q[10]; int n = 0;
    put32le(q, PS2_LOBBY_MAGIC); n = 4; q[n++] = (uint8_t)(bye ? PS2_LOBBY_C_BYE : PS2_LOBBY_C_HELLO);
    if (!bye) q[n++] = PS2_LOBBY_VERSION;
    put32le(q + n, lobby_console()); n += 4;
    sendto(s, q, (size_t)n, 0, (struct sockaddr *)&hello_to, sizeof hello_to);
    close(s);
}
void ps2_net_udp_close(void) {
    /* La despedida antes de vaciar la cola de la red simulada, que la retiene. */
    if (sock >= 0 && room_mode && room_token) for (int i = 0; i < 2; i++) room_send(PS2_LOBBY_C_LEAVE, NULL, 0);
#ifndef __3DS__
    while (lag_ms && lag_tail != lag_head) { udp_wait(NULL, 5); lag_flush(); }
#endif
    room_mode = 0; room_token = 0;
    if (sock >= 0) { close(sock); sock = -1; }
    ps2_net_lobby_list_end();
#ifdef __3DS__
    if (soc_buf) { socExit(); free(soc_buf); soc_buf = NULL; }
#endif
}
