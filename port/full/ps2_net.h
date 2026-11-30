#ifndef PS2_NET_H
#define PS2_NET_H
/* Juego en red por lockstep de entradas (port/NETPLAY.md).
 *
 * Las dos máquinas ejecutan el juego entero en modo lockstep
 * (ps2full_set_lockstep) desde el arranque y solo se envían los mandos. La
 * entrada local que se lee en el retrace R se aplica en el R + retardo en las
 * dos; para jugar el retrace R hace falta la del otro, y si no ha llegado se
 * espera. El anfitrión es el jugador 1 (mando 1) y quien se une el 2.
 *
 * Cada paquete lleva todas las entradas que el otro aún no ha confirmado (UDP
 * puede perder o desordenar) y el hash de sincronía de un retrace ya jugado:
 * si los dos difieren, la partida se ha separado y se avisa.
 *
 * Independiente de la plataforma: el transporte (ps2_net_udp.c o el que sea)
 * entra por Ps2NetIo. */
#include <stdbool.h>
#include <stdint.h>
#include "ps2full.h"

typedef struct {
    /* Envía un datagrama al otro; <0 si falla. */
    int (*send)(void *user, const void *buf, int len);
    /* Recibe un datagrama sin bloquear: bytes, 0 si no hay nada, <0 si falla. */
    int (*recv)(void *user, void *buf, int max);
    /* Espera hasta `ms` a que llegue algo (o simplemente duerme). */
    void (*wait)(void *user, unsigned ms);
    uint64_t (*now_ms)(void *user);
    void (*log)(void *user, const char *line);
    /* Opcional: ya conectados, el transporte deja de aceptar a otros. */
    void (*peer_lock)(void *user);
    void *user;
} Ps2NetIo;

/* Lo que debe coincidir en los dos lados para que el lockstep funcione. La
 * partida y los Transfer Paks ya no (versión 3): se envían al conectar
 * (ps2_netstate.c); flash y tpak quedan a 0. */
typedef struct {
    uint32_t version;   /* PS2_NET_VERSION */
    uint32_t build;     /* hash de la configuración que cambia el reloj virtual (adaptadores, etc.) */
    uint32_t rom;       /* hash de la ROM */
    uint32_t flash;     /* hash de stadium2.fla al conectar */
    uint32_t tpak;      /* hash de los Transfer Paks conectados */
} Ps2NetIdent;
enum { PS2_NET_VERSION = 3, PS2_NET_MAX_DELAY = 30, PS2_NET_CHAT_MAX = 60 };

typedef enum { PS2_NET_OFF, PS2_NET_CONNECTING, PS2_NET_PLAYING, PS2_NET_DESYNC, PS2_NET_LOST } Ps2NetState;
/* Por qué no se conectó (Ps2NetStats.fail). De VERSION a TPAK, lo que no
 * coincide entre las dos máquinas. */
typedef enum {
    PS2_NET_FAIL_NONE, PS2_NET_FAIL_NO_REPLY, PS2_NET_FAIL_SOCKET, PS2_NET_FAIL_SAME_PLAYER,
    PS2_NET_FAIL_VERSION, PS2_NET_FAIL_BUILD, PS2_NET_FAIL_ROM, PS2_NET_FAIL_FLASH, PS2_NET_FAIL_TPAK,
    PS2_NET_FAIL_CANCELLED,
} Ps2NetFail;

typedef struct {
    Ps2NetState state;
    unsigned player;           /* 0: anfitrión (mando 1), 1: invitado (mando 2) */
    unsigned delay;            /* retraces de retardo de entrada */
    uint32_t frame;            /* último retrace jugado */
    uint32_t desync_frame;     /* primer retrace con hashes distintos (0: ninguno) */
    uint32_t rtt_ms;           /* ida y vuelta, suavizado */
    uint32_t waits, wait_ms;   /* retraces en que hubo que esperar al otro y tiempo total */
    uint32_t sent, received, resent;
    uint32_t peer_build;       /* para avisar de una identidad distinta */
    Ps2NetFail fail;           /* tras una conexión fallida */
    bool peer_left;            /* PS2_NET_LOST porque el otro se despidió */
    unsigned end_reason;       /* por qué acabó (PS2_NET_END_*): de aquí o en la despedida del otro */
} Ps2NetStats;
/* El motivo que viaja en la despedida (un byte tras T_BYE; una versión
 * anterior lo ignora). GBTOWER: el juego entró en el GB Tower, que no va en red. */
enum { PS2_NET_END_NONE = 0, PS2_NET_END_GBTOWER = 1 };

/* Conexión sin bloquear (el menú de la 3DS): begin una vez y poll en cada
 * cuadro hasta que deje de devolver PS2_NET_CONNECTING. PS2_NET_PLAYING:
 * conectado; PS2_NET_OFF: falló (Ps2NetStats.fail y el log dicen por qué).
 * player 0 propone el retardo; el invitado usa el del anfitrión.
 * timeout_ms 0: espera hasta que se cancele. */
void ps2_net_connect_begin(const Ps2NetIo *io, unsigned player, unsigned delay, const Ps2NetIdent *id);
Ps2NetState ps2_net_connect_poll(unsigned timeout_ms);
void ps2_net_connect_cancel(void);
/* Lo mismo, bloqueando hasta `timeout_ms` (arnés de PC). */
bool ps2_net_connect(const Ps2NetIo *io, unsigned player, unsigned delay, const Ps2NetIdent *id, unsigned timeout_ms);
/* En cada retrace (gancho on_frame, en lockstep), antes de que el juego lea los
 * mandos: `local` es el mando de este jugador ahora; `hash` el
 * ps2full_sync_hash() de este retrace. Escribe en pads[0..1] las entradas de
 * los jugadores 1 y 2 para el retrace. Bloquea hasta tener la del otro; false
 * si se perdió la conexión (pads quedan a cero). */
bool ps2_net_frame(uint32_t retrace, Ps2Pad local, uint64_t hash, Ps2Pad pads[2]);
/* Avisa al otro de que se cierra (con un motivo, PS2_NET_END_*). */
void ps2_net_close(void);
void ps2_net_close_reason(unsigned reason);
/* El nombre que el otro verá (antes de conectar; ASCII, hasta 16). */
void ps2_net_set_name(const char *name);
const char *ps2_net_peer_name(void);
/* Chat durante la partida (mismo hilo que ps2_net_frame). send: false si no
 * hay sitio en la cola (4) o no se está jugando. Llegan en orden y sin
 * repetir; receive saca el siguiente. typing(true) avisa de que este juego se
 * parará en el teclado: el otro espera hasta 2 minutos sin darlo por perdido;
 * flush espera (hasta ms) a que el otro lo confirme antes de bloquear. */
bool ps2_net_chat_send(const char *text);
/* Lo que queda en la cola del chat sin confirmar (0: todo llegó al otro). */
unsigned ps2_net_chat_pending(void);
bool ps2_net_chat_typing(bool on);
bool ps2_net_chat_receive(char *out, unsigned size);
void ps2_net_chat_flush(unsigned ms);
bool ps2_net_peer_typing(void);
/* mute(true) avisa al otro de que aquí el chat está apagado (no se verán sus
 * mensajes); false si no hay sitio en la cola: se reintenta. */
bool ps2_net_chat_mute(bool off);
/* El chat de la sesión: el anfitrión lo fija antes de conectar (set) y el
 * invitado lo recibe en el HELLO; chat_mode da el de la sesión. Los
 * stickers van aparte (sticker_send): sin cola ni acuse, cada uno repetido
 * tres veces; sticker_receive da el último llegado o -1. */
enum { PS2_NET_CHAT_TEXT, PS2_NET_CHAT_STICKERS, PS2_NET_CHAT_NONE };
bool ps2_net_sticker_send(unsigned id);
int ps2_net_sticker_receive(void);
void ps2_net_set_chat_mode(unsigned mode);
unsigned ps2_net_chat_mode(void);
bool ps2_net_peer_muted(void);
/* La sala previa, ya conectados y antes de empezar: cada uno marca que está
 * listo y la partida empieza cuando lo están los dos. service se llama cada
 * cuadro (procesa lo recibido, el chat y un latido); false si el otro se fue
 * o lleva 15 s callado. */
bool ps2_net_service(void);
void ps2_net_ready(bool ready);
bool ps2_net_peer_ready(void);
bool ps2_net_my_ready(void);
const Ps2NetStats *ps2_net_stats(void);
/* El estado inicial (ps2_netstate.c): en la sala previa cada uno envía un
 * bloque al otro (la partida y su cartucho), por partes y con confirmación,
 * desde ps2_net_service. Los datos de segs deben seguir ahí hasta el final.
 * blob_done: true cuando el otro tiene todo el nuestro y nosotros el suyo;
 * los porcentajes, de lo enviado y lo recibido. blob_take: el bloque
 * recibido (malloc; pasa a ser de quien llama). */
typedef struct { const void *data; uint32_t bytes; } Ps2NetSeg;
enum { PS2_NET_BLOB_SEGS = 6 };
#define PS2_NET_BLOB_MAX (8u << 20)
void ps2_net_blob_send(const Ps2NetSeg *segs, unsigned count);
bool ps2_net_blob_done(unsigned *sent_pct, unsigned *got_pct);
uint8_t *ps2_net_blob_take(uint32_t *bytes);
/* Identidad de esta máquina: build (opciones de compilación y `adapters`, el
 * texto que devuelve ps2_native_switches), ROM (cabecera y un bloque de cada
 * MiB), partida (FlashRAM ya abierta) y Transfer Paks conectados. */
void ps2_net_ident(Ps2NetIdent *id, Ps2Rom *rom, const char *adapters);
/* FNV-1a de 32 bits, para Ps2NetIdent. */
uint32_t ps2_net_hash(uint32_t h, const void *data, uint32_t size);
enum { PS2_NET_HASH_START = 2166136261u };

/* Transporte UDP (ps2_net_udp.c, PC y 3DS). host: escucha en `port` y el
 * primer datagrama fija al otro; join: envía a host:port. En el PC,
 * PS2FULL_NET_LOSS (porcentaje) y PS2FULL_NET_LAG (ms) simulan una red mala. */
bool ps2_net_udp_open(Ps2NetIo *io, bool host, const char *address, unsigned port, void (*log)(void *, const char *));
void ps2_net_udp_close(void);
/* Por el servidor de salas (port/tools/lobby, ps2_lobby.h): `create` abre la
 * sala `room` (jugador 1) o se une a ella (jugador 2). `server` es una IP o un
 * nombre; port 0 es el de serie (7800). `game` es ps2_net_ident_hash: el
 * servidor no deja entrar con otra ROM, partida o Paks. Luego se conecta como
 * siempre (ps2_net_connect*): los paquetes van y vienen por el servidor, así
 * que nadie abre puertos. Si la sala falla, recv devuelve -1 y
 * ps2_net_room_error() da el motivo (PS2_LOBBY_E_*). */
bool ps2_net_room_open(Ps2NetIo *io, const char *server, unsigned port, bool create, const char *room,
                       const char *password, bool private_room, const char *player, int language, uint32_t game,
                       void (*log)(void *, const char *));
int ps2_net_room_error(void);
/* Ya dentro de la sala (el servidor respondió). */
bool ps2_net_room_joined(void);
/* El anfitrión vuelve a esperar a otro jugador con el mismo transporte (el
 * invitado se fue de la sala previa): en directo, olvida al anterior. */
void ps2_net_udp_forget_peer(void);
/* La lista de salas públicas del servidor, sin bloquear: begin y poll en
 * cada cuadro. poll: -1 aún nada, -2 sin respuesta en 3 s, o cuántas salas
 * escribió (hasta 12), con el ping al servidor y los totales (privadas
 * incluidas). */
typedef struct {
    char name[25], host[17];
    uint8_t flags;      /* 1 contraseña, 2 llena; bits 2-3, el chat (PS2_NET_CHAT_*) */
    uint8_t players;
    uint8_t language;   /* idioma de la ROM del anfitrión: 0 inglés, 1 español, 2 francés */
    uint32_t game;      /* ps2_net_ident_hash del anfitrión */
} Ps2LobbyRoom;
/* El chat de la sala que se va a crear (PS2_NET_CHAT_*), para la lista. */
void ps2_net_room_set_chat(unsigned mode);
bool ps2_net_lobby_list_begin(const char *server, unsigned port);
int ps2_net_lobby_list_poll(Ps2LobbyRoom *rooms, int max, unsigned *ping_ms, unsigned *total_rooms, unsigned *total_players);
void ps2_net_lobby_list_end(void);
/* Avisa al servidor de salas de que esta consola tiene la red activada
 * (C_HELLO, cada PS2_LOBBY_HELLO_MS) o de que la desactiva (bye: C_BYE). */
void ps2_net_lobby_hello(const char *server, unsigned port, bool bye);
/* La identidad en un número, para las salas. */
uint32_t ps2_net_ident_hash(const Ps2NetIdent *id);
/* La IPv4 de esta máquina en la red local ("192.168.1.20"); false sin red. En
 * la 3DS inicia soc:u si hace falta (gethostid). */
bool ps2_net_udp_local_ip(char *out, unsigned size);
#endif
