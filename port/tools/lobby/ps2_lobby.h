/* Servidor de salas del juego en red (port/NETPLAY.md, "Salas por internet").
 * Lo comparten el servidor (ps2_lobby.c) y el cliente (ps2_net_udp.c).
 *
 * Todo por UDP, little endian, cada mensaje empieza por PS2_LOBBY_MAGIC y un
 * byte de tipo. El servidor aprende la dirección de cada consola de los
 * paquetes que le llegan (la que ve tras el router), así que nadie tiene que
 * abrir puertos: las consolas solo envían hacia el servidor y él reenvía.
 *
 *   C_CREATE: versión, identidad (hash de ROM, partida, Paks, build), flags
 *       (1 privada: no sale en la lista; bits 2-3, el chat: 0 texto, 1
 *       stickers, 2 sin chat), idioma de la ROM (0 inglés, 1
 *       español, 2 francés), nombre de la sala (24), contraseña (16) y
 *       nombre del jugador (16), con ceros al final.
 *   C_JOIN: versión, identidad, nombre de la sala, contraseña y jugador.
 *       Respuesta S_ROOM: código (PS2_LOBBY_OK o un error), sala y ficha.
 *       Repetir la misma petición desde la misma dirección da la misma ficha
 *       (el cliente la reenvía hasta tener respuesta).
 *   C_LIST: versión. Respuesta S_LIST: salas y jugadores en el servidor
 *       (u16 cada uno, privadas incluidas), n y, por sala pública, nombre
 *       (24), anfitrión (16), flags (1 contraseña, 2 llena; bits 2-3, el
 *       chat), identidad,
 *       jugadores e idioma.
 *   C_RELAY: ficha y carga; el servidor la pasa al otro de la sala como
 *       S_RELAY con la misma carga. Sin el otro aún, se descarta.
 *   C_LEAVE: ficha.
 *   C_HELLO: versión y la identidad de la consola (u32 al azar, fija mientras
 *       el port está abierto). La consola la manda cada PS2_LOBBY_HELLO_MS
 *       mientras tiene la red activada (Enable) en el menú; sin respuesta.
 *       Las consolas así vistas en PS2_LOBBY_PRESENCE_MS son los jugadores en
 *       línea de S_LIST, junto con los sitios de las salas.
 *   C_BYE: la identidad; la consola desactiva la red (Disable).
 *   C_CREATE y C_JOIN llevan al final, opcional, esa misma identidad, para no
 *       contar dos veces a quien está en una sala y además se anuncia.
 * Una sala sin paquetes de nadie en PS2_LOBBY_EXPIRE_MS desaparece; un
 * jugador callado ese tiempo deja su sitio libre. */
#ifndef PS2_LOBBY_H
#define PS2_LOBBY_H
enum {
    PS2_LOBBY_MAGIC = 0x424C3250u,   /* "P2LB" */
    PS2_LOBBY_VERSION = 3,
    PS2_LOBBY_PORT = 7800,
    PS2_LOBBY_NAME = 24, PS2_LOBBY_PASS = 16, PS2_LOBBY_PLAYER = 16,
    PS2_LOBBY_LIST_MAX = 12,
    PS2_LOBBY_F_PRIVATE = 1,
    PS2_LOBBY_EXPIRE_MS = 20000,
    PS2_LOBBY_MAX_PAYLOAD = 640,
    PS2_LOBBY_HELLO_MS = 15000, PS2_LOBBY_PRESENCE_MS = 45000,
};
enum { PS2_LOBBY_C_CREATE = 1, PS2_LOBBY_C_JOIN, PS2_LOBBY_C_LIST, PS2_LOBBY_C_RELAY, PS2_LOBBY_C_LEAVE,
       PS2_LOBBY_C_HELLO, PS2_LOBBY_C_BYE };
enum { PS2_LOBBY_S_ROOM = 10, PS2_LOBBY_S_LIST, PS2_LOBBY_S_RELAY };
enum {
    PS2_LOBBY_OK, PS2_LOBBY_E_TAKEN, PS2_LOBBY_E_NOT_FOUND, PS2_LOBBY_E_PASSWORD, PS2_LOBBY_E_FULL,
    PS2_LOBBY_E_GAME, PS2_LOBBY_E_VERSION, PS2_LOBBY_E_SERVER_FULL, PS2_LOBBY_E_NAME,
};
#endif
