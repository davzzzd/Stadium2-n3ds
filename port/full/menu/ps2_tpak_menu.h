/* Menú del Transfer Pak en las dos pantallas, traído de Stadium 1: antes de
 * empezar elige el cartucho de cada Pak (ROM de la SD con su partida de la
 * SD o de la Consola Virtual instalada); durante el juego, tocar la pantalla
 * inferior lo abre y pausa la partida. Hilo principal. */
#ifndef PS2_TPAK_MENU_H
#define PS2_TPAK_MENU_H
#include <stdbool.h>
#include <stdint.h>
#include "ps2_transferpak.h"

/* Conecta los cartuchos de transferpak.cfg (ps2_tpak_init), lee las
 * preferencias del menú, empieza la búsqueda y dibuja la primera imagen. */
bool ps2_menu_boot(const char *directory, Ps2TpakLog log);
/* Bucle del menú antes del juego; false si se pidió salir (HOME, L+R+SELECT). */
bool ps2_menu_prelaunch(void);
/* true: las teclas son del menú (el juego no las ve). */
bool ps2_menu_input(uint32_t down, uint32_t held);
/* Abierto durante el juego: la partida está en pausa. */
bool ps2_menu_open(void);
/* Animaciones, mensajes y dibujo; una vez por vuelta del bucle principal. */
void ps2_menu_update(uint64_t now_ms);
/* Opción Screen: FULL (por defecto, con 3D) o 4:3. Se elige antes de empezar. */
bool ps2_menu_screen_full(void);
/* Opción Game language: cada idioma es una ROM junto a baserom.z64 (inglés);
 * el español, el francés, el alemán y el italiano son las híbridas de port/tools/make_hybrid.py.
 * Se elige antes de empezar. */
enum { PS2_LANG_EN, PS2_LANG_ES, PS2_LANG_FR, PS2_LANG_DE, PS2_LANG_IT, PS2_LANG_COUNT };
#define PS2_LANG_ROMS { "baserom.z64", "baserom-es.z64", "baserom-fr.z64", "baserom-de.z64", "baserom-it.z64" }
#define PS2_LANG_CODES { "en", "es", "fr", "de", "it" }
int ps2_menu_language(void);
/* La pantalla inferior se enciende si ZR la había apagado (la imagen del
 * GB Tower baja a ella). */
void ps2_menu_bottom_wake(void);
/* Espera a la búsqueda y libera los sonidos. */
void ps2_menu_shutdown(void);
/* main_3ds.c: detiene (true) y reanuda el guardado en segundo plano mientras
 * el menú conecta o retira un cartucho. */
extern void (*ps2_menu_saves_hold)(bool hold);
/* El hilo de las partidas empieza (true) o acaba (false) de escribir en la SD:
 * la pantalla inferior lo muestra (ps2_saves_writing). */
void ps2_menu_saving(bool on);
/* main_3ds.c: true cuando la ROM está preparada (se carga mientras el menú
 * está abierto); Start game espera a que lo esté. NULL: siempre lista. */
extern bool (*ps2_menu_game_ready)(void);
/* main_3ds.c: termina lo que el hilo gráfico tenga por presentar antes de que
 * el menú copie y oscurezca la imagen del juego en la pantalla superior. */
extern void (*ps2_menu_pause_hook)(void);
/* main_3ds.c: el menú va a escribir la pantalla superior (para el Pikachu de
 * la carga, ps2_loading.c). */
extern void (*ps2_menu_top_claim)(void);
/* ps2_menu_boot ha leído transferpak.cfg (el idioma ya se sabe) y conectado
 * los cartuchos: main_3ds.c empieza ahí a preparar la ROM, mientras el menú
 * busca ROM y partidas, con el Pikachu de la carga aún en pantalla. */
extern void (*ps2_menu_config_ready)(void);
/* main_3ds.c: DEBUG LOG cambiado en los ajustes (registros detallados). */
extern void (*ps2_menu_debug_log_hook)(bool on);
/* main_3ds.c: el GB Tower se juega con Gambatte (ps2_gbnative.h); mientras
 * tanto, tocar la pantalla inferior no abre el menú (se sale por el menú de
 * la torre). */
extern bool (*ps2_menu_gb_native)(void);
/* main_3ds.c: la velocidad del emulador de Game Boy (0 normal, 1 Doduo, 2 Dodrio), para su barra abajo. */
extern unsigned (*ps2_menu_gb_speed)(void);
/* main_3ds.c: la más alta desbloqueada en la partida (0 solo normal, 1 Doduo, 2 Dodrio). */
extern unsigned (*ps2_menu_gb_speed_top)(void);
/* main_3ds.c: los botones táctiles de esa barra: abrir el menú de la torre (C
 * arriba) y elegir velocidad (0 normal, 1 Doduo, 2 Dodrio). */
extern void (*ps2_menu_gb_tap_menu)(void);
/* main_3ds.c: ms desde que acabó la barra de carga de la torre (-1 si aún no):
 * la barra de abajo aparece 1 s después, con un fundido. */
extern int (*ps2_menu_gb_ready_ms)(void);
extern void (*ps2_menu_gb_set_speed)(unsigned speed);
/* Pestaña Multiplayer (antes de empezar): salas en el servidor (crear una
 * pública o privada, o entrar en una), partida en la red local o conexión
 * directa por IP; al conectar, el juego arranca. La red la lleva main_3ds.c
 * (ps2_net.h) con estas funciones; el menú llama a poll en cada cuadro
 * mientras conecta, así que nada se bloquea. La lista de salas la pide el
 * menú directamente (ps2_net_lobby_list_*). */
typedef enum {
    PS2_MENU_NET_IDLE, PS2_MENU_NET_PREPARING, PS2_MENU_NET_WAITING, PS2_MENU_NET_CONNECTED, PS2_MENU_NET_FAILED,
} Ps2MenuNetState;
typedef enum {
    PS2_MENU_NET_DIRECT_HOST, PS2_MENU_NET_DIRECT_JOIN, PS2_MENU_NET_ROOM_CREATE, PS2_MENU_NET_ROOM_JOIN,
} Ps2MenuNetKind;
typedef struct {
    Ps2MenuNetKind kind;
    const char *address;     /* directa: el anfitrión (join); salas: el servidor */
    unsigned port, delay;    /* directa: UDP del anfitrión; salas: el del servidor */
    const char *room, *password, *player;
    bool private_room;
} Ps2MenuNetRequest;
typedef struct {
    /* Empieza a conectar; false si no se puede (el motivo, en inglés, en `why`). */
    bool (*begin)(const Ps2MenuNetRequest *rq, char *why, unsigned size);
    /* Un paso; con PS2_MENU_NET_FAILED, el motivo en `why`. */
    Ps2MenuNetState (*poll)(char *why, unsigned size);
    void (*cancel)(void);
    /* La IP de esta consola en la red local; false sin Wi-Fi. */
    bool (*local_ip)(char *out, unsigned size);
    /* ps2_net_ident_hash de esta consola (0 si la ROM aún no está lista): la
     * lista marca las salas de otro juego. */
    uint32_t (*game)(void);
    /* El anfitrión, desde la sala previa: vuelve a esperar a otro jugador en
     * la misma sala (el invitado se fue). false si no se puede. */
    bool (*rewait)(void);
} Ps2MenuNet;
extern Ps2MenuNet ps2_menu_net;
/* red.cfg: al arrancar, el menú abre Multiplayer con estos valores y conecta
 * en el acto (B cancela). Tras ps2_menu_boot. */
void ps2_menu_net_auto(bool host, const char *address, unsigned port, unsigned delay);
/* El menú se cerró con una partida en red conectada. */
bool ps2_menu_net_connected(void);
/* main_3ds.c, al empezar la partida en red: la pantalla inferior pasa a ser
 * el panel de la sesión (chat y LEAVE) y el menú del port no se abre. Cuando
 * la sesión acaba (uno de los dos se va, o se pierde la conexión), el panel
 * cuenta 3 segundos, se funde a negro y ps2_menu_restart_due pasa a true:
 * main_3ds.c cierra el juego y lo vuelve a lanzar, de vuelta en el menú. */
void ps2_menu_online_begin(void);
/* main_3ds.c, cada vuelta pasado el logo de Nintendo: el panel de la partida en
 * red sale entonces del negro (antes, nada). */
void ps2_menu_online_logo_done(void);
bool ps2_menu_restart_due(void);
#endif
