/* Diseño y dibujo del menú del Transfer Pak: un Pokégear minimalista. Fondo
 * negro, tarjetas gris muy oscuro muy redondeadas, texto blanco y gris, las
 * pestañas en un control segmentado y un solo acento, el naranja de la antena,
 * en START, Connect y el foco. La hora en DS-Digital; el resto, Arial.
 *
 * Pantalla inferior (táctil): pestañas Reloj, Pak, Opciones y Multiplayer (un solo Pak: el 2 es del otro jugador en red). El
 * reloj es la pantalla principal: el día y la hora en un panel, como el del
 * Pokégear; en las de los Paks, el carrusel de cartuchos, Connect/Remove y la
 * caja de mensajes. Pantalla superior (antes de empezar): con el reloj, solo
 * la fecha en grande; en las demás, el juego del centro o la opción.
 * Se dibuja desde una instantánea TpakView; ps2_tpak_menu_3ds.c la llena y
 * atiende los controles. */
#include <math.h>
#include <string.h>
#include "psr_tpak_ui.h"
#include "ps2_tpak_images.h"
#include "ps2_tpak_trainers.h"
#include "ps2_tpak_badges.h"
#include "ps2_net_icons.h"
#include "ps2_tick_icon.h"
#include "ps2_stickers.h"
#include "ps2_tab_icons.h"
#include "ps2_top_logo.h"
#include "ps2_menu_i18n.h"
#include "ps2_cbutton_icon.h"
/* El fondo en mosaico; las pruebas pueden poner otro (y otro brillo, MENU_BG_DIM). */
#ifndef MENU_BG_HEADER
#define MENU_BG_HEADER "ps2_menu_bg.h"
#endif
#include MENU_BG_HEADER
#include "ps2_menu_window.h"
#ifndef MENU_BG_DIM
#define MENU_BG_DIM 80    /* de 256: oscurecido para que el texto se lea encima */
#endif
/* La letra: Pokemon Classic (ps2_menu_font.h, de port/tools/prepare_menu_font.ps1:
 * cuatro tamaños, el cuarto para la hora). PIX_FONT_HEADER elige otra; con
 * "ps2_pixel_font.h", Press Start 2P, la hora es su tamaño grande al triple. */
#ifdef PIX_FONT_HEADER
#include PIX_FONT_HEADER
#else
#include "ps2_menu_font.h"
#include "ps2_menu_font_ja.h"   /* versión japonesa: kana y kanji del menú */
#endif
#ifndef PIX_CLOCK_FONT
#define PIX_CLOCK_FONT 2
#define PIX_CLOCK_SCALE 3
#endif
#ifndef PIX_TITLE_SCALE
#define PIX_TITLE_SCALE 2    /* el nombre del juego: el tamaño grande, al doble en Press Start */
#endif

/* La paleta: negro, tarjetas gris muy oscuro, texto blanco y gris, y un solo
 * acento, el naranja de la antena del Pokégear, para la acción principal y
 * lo que tiene el foco. Los nombres vienen del diseño de LCD (PG_LCD es ahora
 * la tarjeta y PG_INK el texto sobre ella). */
enum {
    TPAK_BG=0x000000,
    PG_BODY=0x161616, PG_BODY_HI=0x2a2a2a,              /* superficies y bordes */
    PG_TEXT=0xffffff, PG_TEXT_DIM=0x8a8a8a,
    PG_LCD=0x121212, PG_LCD_DIM=0x2a2a2a, PG_LCD_HL=0x1e1e1e,
    PG_INK=0xffffff, PG_INK_DIM=0x8a8a8a,
    PG_TOP_DIM=0xc4d0dc,                                /* el texto secundario sobre el fondo de arriba */
    PG_ACCENT=0xff7a2f, PG_CURSOR=PG_ACCENT,
    PG_OK=0x2fbf71, PG_WARN=0xff5a4a,
};
/* Ids de foco y de toque: los cartuchos del carrusel son TPAK_ID_GAME0..+5
 * (solo al tocar); el foco de la cruceta está en TPAK_ID_CAROUSEL. */
enum {
    TPAK_ID_GAME0=1, TPAK_ID_CONNECT=TPAK_ID_GAME0+TPAK_GAMES, TPAK_ID_REMOVE,
    TPAK_ID_OPTIONS, TPAK_ID_RESUME, TPAK_ID_BACK, TPAK_ID_PAK1, TPAK_ID_PAK2,
    TPAK_ID_CAROUSEL, TPAK_ID_PREV, TPAK_ID_NEXT, TPAK_ID_CLOCK,
    TPAK_ID_SAVE, TPAK_ID_SAVE_PREV, TPAK_ID_SAVE_NEXT, TPAK_ID_NET, TPAK_ID_OPTION0=30,
    TPAK_ID_NET_ROW0=40, TPAK_ID_NET_BUTTON=50, TPAK_ID_NET_HINT=60,   /* +0 A, +1 B, +2 X, +3 Y */
    TPAK_ID_NET_TYPE0=54,   /* +k: Public, Private o Local en Create room (solo al tocar) */
    TPAK_ID_NET_CHAT0=57,   /* +k: Text o Stickers en Create room (solo al tocar) */
    TPAK_ID_NET_ROOM0=70,   /* +i: la sala i de la lista */
};
/* Filas de las opciones, de arriba abajo. Screen y Language muestran un
 * valor; las demás son interruptores. */
/* Versión japonesa: sin opción de idioma (una sola ROM). TPAK_OPT_LANGUAGE queda
 * fuera de la lista (no se dibuja ni recibe el foco). */
enum { TPAK_OPT_QUICK, TPAK_OPT_FPS, TPAK_OPT_DEBUG, TPAK_OPT_LANGUAGE };
#define TPAK_OPTION_COUNT 3
/* Multiplayer (ps2_net_view.h): las pantallas, las filas de cada una (el
 * botón ancho es TPAK_NET_FOCUS_BUTTON), lo que se intenta y la lista. */
enum { TPAK_NET_HOME, TPAK_NET_ROOMS, TPAK_NET_CREATE, TPAK_NET_DIRECT };
enum { TPAK_CREATE_NAME, TPAK_CREATE_CHAT, TPAK_CREATE_TYPE, TPAK_CREATE_PASS, TPAK_CREATE_BUTTON };
enum { TPAK_DIRECT_ADDRESS, TPAK_DIRECT_PORT, TPAK_DIRECT_BUTTON };
enum { TPAK_NET_FOCUS_BACK=8, TPAK_NET_FOCUS_BUTTON=9 };   /* Go back y el botón de A, en la franja de abajo */
enum { TPAK_ROOM_PUBLIC, TPAK_ROOM_PRIVATE, TPAK_ROOM_LOCAL };
enum { TPAK_KIND_NONE, TPAK_KIND_ROOM_CREATE, TPAK_KIND_ROOM_JOIN, TPAK_KIND_DIRECT_HOST, TPAK_KIND_DIRECT_JOIN };
enum { TPAK_LIST_IDLE, TPAK_LIST_LOADING, TPAK_LIST_OK, TPAK_LIST_FAILED };
/* Lo que se ve encima de la pantalla elegida mientras hay conexión: el
 * invitado conectando o la sala previa (el anfitrión ya desde que crea). */
enum { TPAK_PHASE_NONE, TPAK_PHASE_JOINING, TPAK_PHASE_LOBBY };
/* El estado de la conexión (los mismos valores que Ps2MenuNetState, ps2_tpak_menu.h). */
enum { TPAK_NET_IDLE, TPAK_NET_PREPARING, TPAK_NET_WAITING, TPAK_NET_CONNECTED, TPAK_NET_FAILED };
typedef struct { char name[25],host[17]; int players,language; bool locked,full,other_game,other_language; int chat; } TpakRoom;   /* chat: TPAK_CHAT_* */
enum { TPAK_ROOMS_MAX=12 };
typedef struct {
    bool home;             /* la pestaña del reloj, la primera al arrancar */
    bool options;          /* la página de opciones en vez de los cartuchos */
    bool net;              /* la pestaña Multiplayer */
    int net_screen;        /* TPAK_NET_HOME.. */
    int net_focus;         /* tarjeta o fila con el cursor; TPAK_NET_FOCUS_BUTTON */
    int net_state;         /* TPAK_NET_IDLE.. */
    int net_kind;          /* lo que se intenta o se intentó: TPAK_KIND_* */
    int net_room_type;     /* TPAK_ROOM_* al crear */
    int net_chat;          /* el chat de la sala al crear: 0 texto, 1 stickers */
    bool net_has_password;
    const char* net_pass;      /* la contraseña de la sala que se crea, para mostrarla (NULL: no se sabe) */
    unsigned net_port,net_delay;
    const char* net_address;   /* conexión directa: la del anfitrión */
    const char* net_ip;        /* la de esta consola ("" sin Wi-Fi) */
    const char* net_message;   /* el motivo del fallo */
    const char* net_server;    /* el servidor de salas ("" sin él) */
    const char* net_player;    /* el nombre de la consola */
    const char* net_room_name; /* la sala que se crea */
    const char* net_room_active;   /* la sala de la conexión en curso */
    const TpakRoom* rooms; int room_count,room_sel;
    int list_state; unsigned ping_ms,online_rooms,online_players;
    int net_phase;             /* TPAK_PHASE_* */
    bool net_online;           /* "Enable" pulsado: hay red */
    bool room_info;            /* Rooms: la ficha de la sala elegida, abierta (A) */
    /* Animaciones de Netplay (ps2_net_view.h): ms desde que se entró en la
     * pantalla, el cursor de la lista (índice con decimales mientras se
     * desliza), la ficha (0 cerrada, 1 abierta), la tarjeta que pierde el foco
     * y el avance del cambio de foco, y el de Connect/Disconnect (0..1). */
    unsigned net_enter_ms;
    float room_cursor,room_info_t,card_t,online_t;
    /* Las franjas de los bordes (la de arriba y la de abajo de Rooms, la de
     * abajo de Create y Direct, la barra Connect del inicio): 0 en su sitio,
     * 1 fuera de la pantalla, por el borde por el que entran y salen. */
    float net_band_hide;
    unsigned net_sync;         /* sala previa: 0..100 del estado inicial (partida y cartuchos) */
    unsigned net_sync_done_ms; /* ms desde que acabó de compartirse (arriba, "Done!" un rato); 0 si no */
    /* El contenido entre las franjas (en el inicio, las pestañas y las
     * tarjetas): 0 en su sitio, 1 oscurecido y subido unos píxeles, como en
     * el menú de la DSi al elegir una opción. */
    float net_content_hide;
    bool net_content_rise;     /* entra desde abajo (Create, Direct): se ve más abajo, no más arriba */
    int card_prev;
    int join_step;             /* Joining: 0 cargando, 1 entrando, 2 esperando al anfitrión */
    bool me_host,me_ready,peer_ready,peer_present;
    int me_signal,peer_signal;   /* sala de espera: barras de cada fila, 0..3 (el Wi-Fi propio; la ida y vuelta con el otro) */
    const char* peer_name;
    bool prelaunch;        /* antes de empezar: START GAME, no RESUME */
    bool connected;        /* el Pak que se configura tiene cartucho (de cualquier juego) */
    bool searching;
    float resume_slide;    /* START al empezar: el ▶ sale por la derecha (0 en su sitio, 1 fuera) */
    int slot;              /* Pak que se configura: 0 mando 1, 1 mando 2 */
    int slot_game[2];      /* juego de cada Transfer Pak (P1, P2), -1 vacío: sus insignias en el carrusel */
    int pak_add;           /* Pak (0 P1, 1 P2) al que A conecta el del centro; -1 si A lo retira o no hay sitio */
    int pak_remove;        /* Pak del que B lo retira; -1 si no está */
    bool paks_full;        /* P1 y P2 con otros juegos: hay que retirar uno */
    bool net_two_paks;     /* P1 y P2 conectados fuera de una sesión: el netplay pide quitar uno */
    int selected;          /* 0..5: Red, Blue, Yellow, Gold, Silver, Crystal, en el centro */
    float scroll;          /* posición del carrusel, 0..5 (fraccionaria al moverse) */
    int focus;             /* TPAK_ID_* con el cursor */
    int option_focus;
    int pressed;           /* TPAK_ID_* bajo el lápiz */
    bool rom_found[TPAK_GAMES];
    const char* status;    /* mensaje pasajero, puede estar vacío */
    const char* toast;     /* durante el juego, el mismo mensaje (NULL antes) */
    const char* save_source;
    const char* rom_name;
    const char* screen_mode;
    const char* language;
    float switch_pos[TPAK_OPTION_COUNT];
    bool option_unavailable[TPAK_OPTION_COUNT];
    bool has_trainer;
    char trainer[12];
    unsigned trainer_id;
    /* Pak 1: entre cuántas partidas VC del juego del centro se elige (0 o 1:
     * sin selector), cuál y si es inyectada; here, si el Pak tiene la elegida. */
    int save_count,save_pick;
    bool connecting;                 /* buscando partidas o conectando */
    bool save_injected,here;
    /* El Pak tiene el juego del centro con un .sav de la SD aunque hay una
     * partida VC suya instalada: lo que se guarde no llega a la VC. */
    bool sd_not_vc;
    /* Con sd_not_vc: ninguna ROM de la SD es de la edición (idioma) de la
     * partida VC, que se nombra aquí ("Spanish"...); NULL si alguna sirve. */
    const char *vc_language;
    bool vc_found;        /* hay alguna partida VC del juego del centro */
    bool lang_changing;    /* se prepara la ROM del idioma elegido */
    bool lang_pending;     /* el idioma de Opciones aún no se ha confirmado con A */
    bool female;           /* Cristal: el protagonista es Kris */
    /* Del diseño anterior; el Pokégear no tiñe la pantalla. */
    float tint[2];
    int tint_game[2];
    /* El reloj de la consola (hora local) y su batería. */
    bool has_clock;
    int hour,minute,second,weekday,day,month,year;
    int battery;           /* 0..5, -1 desconocida */
    int battery_pct;       /* 0..100, -1 desconocida */
    unsigned ms;           /* reloj del menú en ms, para el texto que se desplaza */
    bool charging;
} TpakView;

static const uint32_t tpak_game_colors[TPAK_GAMES]={0xe3493b,0x3e7fd9,0xf2c230,0xc9a23a,0xa9b3bf,0x5fc3e4};
static const char* const tpak_game_names[TPAK_GAMES]={"Red","Blue","Yellow","Gold","Silver","Crystal"};
static const char* const tpak_game_caps[TPAK_GAMES]={"RED","BLUE","YELLOW","GOLD","SILVER","CRYSTAL"};
static const char* const tpak_option_labels[TPAK_OPTION_COUNT]={"AUTO START","FPS","LOG"};
static const char* const tpak_option_help[TPAK_OPTION_COUNT]={
    "The game opens directly next time, skipping this menu.",
    "Lets you see the game's performance on the bottom screen.",
    "Saves detailed logs to the SD card to help find problems. Leave it off for normal play.",
};

/* ---- Letra de píxel ---------------------------------------------------------- */

/* Los glifos están recortados por arriba y llegan al pie de la celda (la fila
 * de los descendentes): cada uno baja lo que le falta para medir lo que la
 * "A" (8, 11 y 12 filas). */
static int pix_yoff(unsigned font,const PixGlyph* g) { return (int)pix_glyphs[font]['A'-32].height-(int)g->height; }
/* Una letra Latin-1 sin tilde y la marca que lleva encima: 1 aguda, 2 grave,
 * 3 diéresis, 4 tilde de la ñ, 6 circunflejo (francés: â ê î ô û), 7 cedilla
 * (ç, debajo); 5, el signo al revés (¿ y ¡, de ? y !); 8, la letra doble
 * (ß, como "ss"). */
static unsigned pix_fold(unsigned c,int* mark) {
    static const char base[]="AAAAAAACEEEEIIIIDNOOOOOxOUUUUYPsaaaaaaaceeeeiiiidnooooo/ouuuuypy";
    static const unsigned char marks[]={2,1,6,4,3,0,0,7,2,1,6,3,2,1,6,3,0,4,2,1,6,4,3,0,0,2,1,6,3,1,0,0,
                                         2,1,6,4,3,0,0,7,2,1,6,3,2,1,6,3,0,4,2,1,6,4,3,0,0,2,1,6,3,1,0,3};
    *mark=0;
    if(c==0xDFu){*mark=8;return 's';}   /* ß: "ss" (la fuente no la tiene) */
    if(c>=192u&&c<=255u){*mark=marks[c-192u];return (unsigned char)base[c-192u];}
    if(c>=32u&&c<=126u)return c;
    if(c==0xBFu||c==0xA1u){*mark=5;return c==0xBFu?'?':'!';}
    if(c>0xFFu)return c;   /* japonés: pix_glyph lo busca en ps2_menu_font_ja.h */
    return '?';
}
static const PixGlyph* pix_glyph(unsigned font,unsigned c) {
    if(c>0xFFu) {
        int lo=0,hi=PIX_JA_COUNT-1;
        while(lo<=hi) {
            const int mid=(lo+hi)/2;
            if(pix_ja_codes[mid]==c)return pix_ja_glyphs[font][mid].width?&pix_ja_glyphs[font][mid]:&pix_glyphs[font]['?'-32];
            if(pix_ja_codes[mid]<c)lo=mid+1;else hi=mid-1;
        }
        return &pix_glyphs[font]['?'-32];
    }
    return &pix_glyphs[font][c-32u];
}
/* La cobertura de un glifo: la de Arial o la japonesa. */
static const unsigned char* pix_bits(const PixGlyph* g) {
    const PixGlyph* ja=&pix_ja_glyphs[0][0];
    return g>=ja&&g<ja+PIX_FONT_SIZES*PIX_JA_COUNT?pix_ja_bitmap:pix_font_bitmap;
}
/* Lo alto de las mayúsculas (la "H" sin el hueco de los descendentes), para
 * centrar en vertical una palabra en mayúsculas. */
static int pix_caps(unsigned font) {
    const PixGlyph* g=&pix_glyphs[font]['H'-32];
    for(int row=(int)g->height-1;row>=0;--row)
        for(int col=0;col<(int)g->width;++col)if(pix_bits(g)[g->offset+row*g->width+col]>127)return row+1;
    return (int)g->height;
}
static int pix_width(const char* s,unsigned font,int scale) {
    s=tpak_tr(s);
    int w=0;
    for(const unsigned char* p=(const unsigned char*)s;*p;) {
        int mark; w+=pix_glyph(font,pix_fold(ui_next_char(&p),&mark))->advance*scale;
        if(mark==8)w+=pix_glyph(font,'s')->advance*scale;
    }
    return w;
}
/* Texto en (x,y) = esquina superior de la celda; align 0 izquierda, 1 centro,
 * 2 derecha. `scale` repite cada píxel (la hora grande). */
/* Columnas en las que puede escribir pix_text (la caja de mensajes recorta el
 * texto que se desplaza); todas si no se fija. */
static int pix_clip_x0=0,pix_clip_x1=400;
static void pix_text(bool top,int x,int y,const char* s,uint32_t color,unsigned font,int scale,int align) {
    s=tpak_tr(s);
    if(align==1)x-=pix_width(s,font,scale)/2;
    else if(align==2)x-=pix_width(s,font,scale);
    for(const unsigned char* p=(const unsigned char*)s;*p;) {
        int mark;
        const PixGlyph* g=pix_glyph(font,pix_fold(ui_next_char(&p),&mark));
        const int gy=y+pix_yoff(font,g)*scale;
        const bool flip=mark==5;   /* ¿ y ¡: el glifo girado media vuelta en su caja (baja hasta los descendentes) */
        if(flip)mark=0;
        const int twice=mark==8?2:1;   /* ß: la s dos veces */
        if(mark==8)mark=0;
        for(int rep=0;rep<twice;++rep,x+=rep<twice?g->advance*scale:0) {
        for(unsigned row=0;row<g->height;++row)for(unsigned col=0;col<g->width;++col) {
            const unsigned a=flip?pix_bits(g)[g->offset+(g->height-1-row)*g->width+(g->width-1-col)]:pix_bits(g)[g->offset+row*g->width+col];
            if(!a||x+(int)col*scale<pix_clip_x0||x+(int)col*scale>=pix_clip_x1)continue;
            if(a==255u)ui_box(top,x+(int)col*scale,gy+(int)row*scale,scale,scale,color);
            else ui_blend_box(top,x+(int)col*scale,gy+(int)row*scale,scale,scale,color,a);  /* letras suavizadas */
        }
        }
        if(mark) {
            /* La marca en las dos filas de encima de la tinta de la letra:
             * fuera de la celda en mayúsculas, dentro en minúsculas. */
            const int ink=pix_yoff(font,g);
            const int cx=x+(g->advance*scale)/2,u=scale>1?scale:1;
            const int my=y+ink*scale-(ink>=3?u:0);
            if(mark==1){ui_box(top,cx,my-2*u,u,u,color);ui_box(top,cx-u,my-u,u,u,color);}
            else if(mark==2){ui_box(top,cx-u,my-2*u,u,u,color);ui_box(top,cx,my-u,u,u,color);}
            else if(mark==3){ui_box(top,cx-2*u,my-u,u,u,color);ui_box(top,cx+u,my-u,u,u,color);}
            else if(mark==6){ui_box(top,cx-u,my-u,u,u,color);ui_box(top,cx,my-2*u,u,u,color);ui_box(top,cx+u,my-u,u,u,color);}
            else if(mark==7) {   /* la cedilla, bajo la letra */
                const int base=y+(int)pix_glyphs[font]['A'-32].height*scale;
                ui_box(top,cx,base,u,u,color);ui_box(top,cx-u,base+u,u,u,color);
            }
            else {ui_box(top,cx-2*u,my-u,u,u,color);ui_box(top,cx-u,my-2*u,u,u,color);ui_box(top,cx,my-u,u,u,color);ui_box(top,cx+u,my-2*u,u,u,color);}
        }
        x+=g->advance*scale;
    }
}
/* Un párrafo partido en los espacios a `width` píxeles; devuelve las líneas.
 * Solo se dibujan las primeras `limit` letras (las líneas se parten como con
 * el texto entero, así nada salta de sitio mientras se escribe). */
static int pix_paragraph_n(bool top,int x,int y,int width,int pitch,int max_lines,const char* s,uint32_t color,unsigned font,int limit) {
    s=tpak_tr(s);
    char line[256];int lines=0,done=0;   /* japonés: 3 bytes por letra */
    while(*s&&lines<max_lines) {
        int n=0,last=-1,w=0;
        while(s[n]&&s[n]!='\n') {
            const unsigned char* q=(const unsigned char*)s+n;int mark;
            const int adv=pix_glyph(font,pix_fold(ui_next_char(&q),&mark))->advance*(mark==8?2:1);
            if(w+adv>width||(int)((const char*)q-s)>=(int)sizeof(line))break;
            if(s[n]==' ')last=n;
            w+=adv;n=(int)((const char*)q-s);
        }
        if(s[n]&&s[n]!='\n'&&last>0)n=last;
        else if(s[n]&&s[n]!='\n'&&n>0) {
            /* Japonés (sin espacios): ninguna línea empieza por 、。！？）ー… ni
             * por kana pequeña; la letra de antes baja con ella (kinsoku). */
            const unsigned char* q=(const unsigned char*)s+n;
            const unsigned next=ui_next_char(&q);
            static const unsigned short no_start[]={0x3001,0x3002,0xFF01,0xFF1F,0xFF09,0xFF1A,0x30FC,0x2026,
                                                    0x3063,0x30C3,0x3083,0x3085,0x3087,0x30E3,0x30E5,0x30E7,0x30FB};
            bool bad=false;
            for(unsigned k=0;k<sizeof(no_start)/sizeof(no_start[0]);++k)if(next==no_start[k])bad=true;
            if(bad) { int b=n-1; while(b>0&&((unsigned char)s[b]&0xC0u)==0x80u)--b; if(b>0)n=b; }
        }
        int cut=limit-done<n?limit-done:n;
        if(cut<0)cut=0;
        while(cut>0&&cut<n&&((unsigned char)s[cut]&0xC0u)==0x80u)--cut;   /* no parte una letra con tilde */
        memcpy(line,s,(size_t)cut);line[cut]=0;
        if(cut)pix_text(top,x,y+lines*pitch,line,color,font,1,0);
        done+=n;
        ++lines;s+=n;if(*s=='\n')++s;while(*s==' ')++s;
    }
    return lines;
}
static int pix_paragraph(bool top,int x,int y,int width,int pitch,int max_lines,const char* s,uint32_t color,unsigned font) {
    return pix_paragraph_n(top,x,y,width,pitch,max_lines,s,color,font,1<<30);
}
/* Las descripciones de la pantalla superior se escriben letra a letra al
 * cambiar: tpak_typed dice cuántas letras tocan ya (`ms` es el reloj del
 * menú) y tpak_typing, si aún falta (hay que seguir redibujando). Una sola
 * descripción a la vez. */
enum { TPAK_TYPE_MS=18 };   /* por letra */
static char tpak_type_text[384];
static unsigned tpak_type_start;
static bool tpak_type_busy,tpak_type_used;
static int tpak_typed(const char* text,unsigned ms) {
    text=tpak_tr(text);
    if(strncmp(tpak_type_text,text,sizeof(tpak_type_text)-1)) { snprintf(tpak_type_text,sizeof(tpak_type_text),"%s",text); tpak_type_start=ms; }
    const unsigned n=(ms-tpak_type_start)/TPAK_TYPE_MS;
    tpak_type_used=true;
    tpak_type_busy=n<strlen(text);
    return (int)(n>4096u?4096u:n);
}
static bool tpak_typing(void) { return tpak_type_busy; }

/* ---- Piezas del Pokégear ----------------------------------------------------- */

typedef struct { int x,y,w,h; } TpakRect;
static bool tpak_in(TpakRect r,int x,int y) { return x>=r.x&&x<r.x+r.w&&y>=r.y&&y<r.y+r.h; }
static void pg_ring(bool top,int x,int y,int w,int h,uint32_t c) {
    ui_box(top,x,y,w,1,c);ui_box(top,x,y+h-1,w,1,c);ui_box(top,x,y,1,h,c);ui_box(top,x+w-1,y,1,h,c);
}
/* Rectángulos de esquinas redondeadas: lo recto con ui_box y solo las
 * cuatro esquinas píxel a píxel (ui_round recorre todo el rectángulo). */
static void pg_rbox(bool top,int x,int y,int w,int h,int r,uint32_t c) {
    if(w<=0||h<=0)return;
    if(r*2>w)r=w/2;
    if(r*2>h)r=h/2;
    ui_box(top,x+r,y,w-2*r,h,c);
    ui_box(top,x,y+r,r,h-2*r,c);ui_box(top,x+w-r,y+r,r,h-2*r,c);
    for(int j=0;j<r;++j)for(int i=0;i<r;++i)for(int k=0;k<4;++k) {
        const int px=k&1?x+w-1-i:x+i,py=k&2?y+h-1-j:y+j;
        const unsigned a=ui_round_cover(px,py,x,y,w,h,(float)r);
        if(a)ui_blend_pixel(top,px,py,c,a);
    }
}
/* Un borde de `width` píxeles por dentro del rectángulo redondeado. */
static void pg_rring(bool top,int x,int y,int w,int h,int r,int width,uint32_t c) {
    ui_box(top,x+r,y,w-2*r,width,c);ui_box(top,x+r,y+h-width,w-2*r,width,c);
    ui_box(top,x,y+r,width,h-2*r,c);ui_box(top,x+w-width,y+r,width,h-2*r,c);
    const float ri=(float)(r>width?r-width:0);
    for(int j=0;j<r;++j)for(int i=0;i<r;++i)for(int k=0;k<4;++k) {
        const int px=k&1?x+w-1-i:x+i,py=k&2?y+h-1-j:y+j;
        const unsigned o=ui_round_cover(px,py,x,y,w,h,(float)r);
        const unsigned n=ui_round_cover(px,py,x+width,y+width,w-2*width,h-2*width,ri);
        if(o>n)ui_blend_pixel(top,px,py,c,o-n);
    }
}
/* Una tarjeta: gris muy oscuro con un filo de 1 px, muy redondeada.
 * Devuelve el hueco para el contenido (8 px por dentro del borde). */
static TpakRect pg_panel(bool top,int x,int y,int w,int h,uint32_t lcd) {
    /* Esquinas rectas (las opciones). */
    ui_box(top,x,y,w,h,PG_BODY_HI);
    ui_box(top,x+1,y+1,w-2,h-2,lcd);
    TpakRect in={x+8,y+8,w-16,h-16};return in;
}
/* La barra de mensajes: una superficie del cuerpo con el texto claro. */
static TpakRect pg_textbox(bool top,int x,int y,int w,int h) {
    pg_rbox(top,x,y,w,h,10,PG_BODY);
    TpakRect in={x+14,y+4,w-28,h-8};return in;
}
/* Un triángulo macizo que apunta a `dir` (1 derecha, -1 izquierda, 2 abajo, -2 arriba). */
static void pg_triangle(bool top,int cx,int cy,int size,int dir,uint32_t c) {
    for(int k=0;k<size;++k) {
        const int len=2*(size-k)-1;
        if(dir==1)ui_box(top,cx-size/2+k,cy-(size-k)+1,1,len,c);
        else if(dir==-1)ui_box(top,cx+size/2-k,cy-(size-k)+1,1,len,c);
        else if(dir==2)ui_box(top,cx-(size-k)+1,cy-size/2+k,len,1,c);
        else ui_box(top,cx-(size-k)+1,cy+size/2-k,len,1,c);
    }
}
/* La píldora de la acción principal (el "SWITCH▶" del Pokégear): START / RESUME. */
#if PIX_FONT_SIZES>5
enum { TPAK_PILL_FONT=5 };   /* START / RESUME */
#else
enum { TPAK_PILL_FONT=1 };
#endif
static void pix_text_scaled(bool top,float x,int y,const char* s,uint32_t color,unsigned font,float sc);
/* Texto centrado en cx y en alto en una caja (by, bh): en la letra `font` o,
 * si no cabe en maxw (las traducciones más largas), en la pequeña. */
static void pix_text_fit(bool top,int cx,int by,int bh,const char* s,uint32_t color,unsigned font,int maxw) {
    const unsigned f=pix_width(s,font,1)>maxw?0u:font;
    pix_text(top,cx,by+(bh-pix_caps(f)+1)/2,s,color,f,1,1);
}
static const float TPAK_PILL_K=1.15f;
static int tpak_pill_text_w(const char* label) { return (int)((float)pix_width(label,TPAK_PILL_FONT,1)*TPAK_PILL_K+0.5f); }
static void pg_pill(bool top,TpakRect r,const char* label,bool pressed,bool disabled,bool focused,float slide) {
    /* START / RESUME, sencillo como el SWITCH del Pokégear: una pieza plana
     * pegada al borde derecho de la pantalla (redonda solo por la izquierda),
     * naranja con la palabra oscura y un triángulo ▶. Apagado, gris; pulsado,
     * baja un píxel. */
    const int dy=pressed?1:0,rad=r.h/2;
    const int ext=r.w+rad;   /* sigue más allá del borde: allí no se ven sus esquinas */
    (void)focused;   /* sin contorno de foco: al pulsarlo ya se va por la derecha */
    pg_rbox(top,r.x,r.y+dy,ext,r.h,rad,disabled?PG_BODY_HI:PG_ACCENT);
    enum { PILL_FONT=TPAK_PILL_FONT };
    const uint32_t ink=disabled?PG_TEXT_DIM:0x2a1408;
    const int tri=8,tw=tpak_pill_text_w(label);
    const int tx=r.x+r.w-8-tri-6-tw,ty=r.y+dy+(r.h-(int)((float)pix_caps(PILL_FONT)*TPAK_PILL_K+0.5f)+1)/2;   /* «START ▶» hacia la derecha: el ▶ a 8 px del borde */
    pix_text_scaled(top,(float)tx,ty,label,ink,PILL_FONT,TPAK_PILL_K);   /* la letra de 18 px, un 15 % mayor */
    /* El ▶, tras la palabra; al empezar el juego (slide 0..1) sale solo él por la derecha. */
    const int ax=tx+tw+6+tri/2;
    pg_triangle(top,ax+(int)(slide*(float)(320-ax+tri)+0.5f),r.y+dy+r.h/2,tri,1,ink);
}
/* ---- Pantalla inferior ------------------------------------------------------- */

/* Las pestañas: Reloj, Pak, Opciones y Multiplayer, en un control segmentado.
 * Solo hay un Transfer Pak en el menú: el 2 queda para el cartucho del otro
 * jugador en una partida en red (así se intercambia en el Laboratorio). */
enum { TPAK_TABS=4 };
static const int tpak_tab_ids[TPAK_TABS]={TPAK_ID_CLOCK,TPAK_ID_PAK1,TPAK_ID_OPTIONS,TPAK_ID_NET};   /* Netplay, la última */
/* Al estilo del Pokégear: cada pestaña, un cuadro con relieve y su icono; la
 * activa, naranja. */
static TpakRect tpak_tab_rect(int i) { TpakRect r={4+i*39,4,34,34}; return r; }   /* cuadradas */
static int tpak_active_tab(const TpakView* v) { return v->home?0:v->options?2:v->net?3:1; }
/* START / RESUME, pegado al borde derecho y a la altura de las pestañas: tan
 * ancho como su palabra y el ▶ más 12 px junto a la curva. */
static TpakRect tpak_resume_box(const TpakView* v) {
    const int w=12+tpak_pill_text_w(v->prelaunch?"START":"RESUME")+6+8+8;
    TpakRect r={320-w,16,w,34}; return r;   /* algo más abajo que las pestañas, sobre su línea */
}
/* El carrusel: el cartucho del centro a tamaño completo dentro de un marco
 * fijo y, a cada lado, solo el vecino, reducido y atenuado. */
/* La zona del carrusel (donde empieza un arrastre). */
static const TpakRect tpak_car_panel={6,52,308,138};
enum { TPAK_CAR_TOP=52, TPAK_CAR_BOTTOM=190, TPAK_CAR_CY=128, TPAK_CAR_STEP=98,
       TPAK_CAR_CLIP0=32, TPAK_CAR_CLIP1=288 };
typedef struct { float x,y,w,h; unsigned alpha; } TpakCarCard;
static TpakCarCard tpak_car_card(int i,float scroll) {
    TpakCarCard c;
    const float d=(float)i-scroll,ad=fabsf(d),side=d<0.0f?-1.0f:1.0f;
    const float scale=ad<=1.0f?1.0f-0.4f*ad:0.6f-0.08f*fminf(ad-1.0f,1.0f);
    const float off=ad<=1.0f?d*TPAK_CAR_STEP:side*(TPAK_CAR_STEP+(ad-1.0f)*50.0f);
    c.w=TPAK_CART_W*scale; c.h=TPAK_CART_H*scale;
    c.x=160.0f+off-c.w*0.5f; c.y=TPAK_CAR_CY-6.0f-c.h*0.5f;
    /* 255 en el centro, 110 en los vecinos, nada más allá. */
    c.alpha=ad<=1.0f?(unsigned)(255.0f-145.0f*ad):ad>=1.8f?0u:(unsigned)(110.0f*(1.8f-ad)/0.8f);
    return c;
}
/* Las esquinas del cursor: el cartucho del centro (100x118) con 5 px de aire. */
static const TpakRect tpak_car_frame={105,58,110,128};
/* El latido de las esquinas: 0, 1, 2, 1 px cada 200 ms. */
enum { TPAK_PULSE_MS=200 };
static int tpak_cursor_pulse(unsigned ms) { static const int k[4]={0,1,2,1}; return k[(ms/TPAK_PULSE_MS)%4u]; }
static const TpakRect tpak_prev_rect={6,102,26,40},tpak_next_rect={288,102,26,40};
/* La caja de mensajes: una línea; si no cabe, el texto se desplaza. */
static const TpakRect tpak_textbox_rect={8,198,304,36};
/* En las opciones: las filas en el panel, y la ayuda en una caja más alta. */
/* Las opciones, en un panel más estrecho y centrado bajo las pestañas: caben TPAK_OPTION_VISIBLE filas; si hay más, la lista se desplaza
 * con el foco (tpak_option_first) y unas flechas dicen que hay más arriba o
 * abajo. `i` es la fila en pantalla, no la opción. */
enum { TPAK_OPTION_VISIBLE=4, TPAK_OPTION_PANEL_X=28, TPAK_OPTION_PANEL_W=264 };
static TpakRect tpak_option_rect(int i) { TpakRect r={TPAK_OPTION_PANEL_X+8,58+i*32,TPAK_OPTION_PANEL_W-16,28}; return r; }   /* 4 px de aire entre filas */
static int tpak_option_first(const TpakView* v) {
    if(TPAK_OPTION_COUNT<=TPAK_OPTION_VISIBLE)return 0;
    int first=v->option_focus-(TPAK_OPTION_VISIBLE-2);   /* el foco, en la penúltima fila si puede */
    if(first<0)first=0;
    if(first>TPAK_OPTION_COUNT-TPAK_OPTION_VISIBLE)first=TPAK_OPTION_COUNT-TPAK_OPTION_VISIBLE;
    return first;
}
/* Multiplayer: ps2_net_view.h (más abajo). */
static int tpak_net_hit(const TpakView* v,int x,int y);
static const char* tpak_net_prompt(const TpakView* v,char* out,size_t size);

/* Una imagen RGBA reducida a w x h (bilineal), recortada a las columnas [cx0,cx1). */
static void tpak_image_scaled(bool top,float x,float y,float w,float h,int sw,int sh,
                              const unsigned char* rgba,unsigned alpha,int cx0,int cx1) {
    if(w<1.0f||h<1.0f||!alpha)return;
    int x0=(int)floorf(x),x1=(int)ceilf(x+w);
    const int y0=(int)floorf(y),y1=(int)ceilf(y+h);
    if(x0<cx0)x0=cx0;
    if(x1>cx1)x1=cx1;
    const float kx=(float)sw/w,ky=(float)sh/h;
    for(int py=y0;py<y1;++py)for(int px=x0;px<x1;++px) {
        const float u=((float)px+0.5f-x)*kx-0.5f,v=((float)py+0.5f-y)*ky-0.5f;
        if(u<-0.5f||v<-0.5f||u>(float)sw-0.5f||v>(float)sh-0.5f)continue;
        const int iu=(int)floorf(u),iv=(int)floorf(v);
        const float fu=u-(float)iu,fv=v-(float)iv;
        float acc[4]={0,0,0,0};
        for(int k=0;k<4;++k) {
            int cu=iu+(k&1),cv=iv+(k>>1);
            cu=cu<0?0:cu>=sw?sw-1:cu; cv=cv<0?0:cv>=sh?sh-1:cv;
            const float wgt=((k&1)?fu:1.0f-fu)*((k>>1)?fv:1.0f-fv);
            const unsigned char* p=rgba+4*(cv*sw+cu);
            const float a=p[3]*wgt;
            acc[0]+=p[0]*a;acc[1]+=p[1]*a;acc[2]+=p[2]*a;acc[3]+=a;
        }
        if(acc[3]<0.5f)continue;
        const uint32_t rgb=((uint32_t)(acc[0]/acc[3])<<16)|((uint32_t)(acc[1]/acc[3])<<8)|(uint32_t)(acc[2]/acc[3]);
        ui_blend_pixel(top,px,py,rgb,(unsigned)(acc[3]*alpha/255.0f+0.5f));
    }
}
/* Una imagen RGB (carátula) reducida, bilineal. */
static void tpak_rgb_scaled(bool top,int x,int y,int w,int h,int sw,int sh,const unsigned char* rgb,unsigned alpha) {
    const float kx=(float)sw/(float)w,ky=(float)sh/(float)h;
    for(int py=0;py<h;++py)for(int px=0;px<w;++px) {
        float u=((float)px+0.5f)*kx-0.5f,v=((float)py+0.5f)*ky-0.5f;
        if(u<0.0f)u=0.0f;
        if(v<0.0f)v=0.0f;
        int iu=(int)u,iv=(int)v;
        if(iu>sw-2)iu=sw-2;
        if(iv>sh-2)iv=sh-2;
        const float fu=u-(float)iu,fv=v-(float)iv;
        uint32_t out=0;
        for(int c=0;c<3;++c) {
            const unsigned char* p=rgb+3*(iv*sw+iu)+c;
            const float a=p[0]+(p[3]-p[0])*fu,b=p[3*sw]+(p[3*sw+3]-p[3*sw])*fu;
            out|=(uint32_t)(a+(b-a)*fv+0.5f)<<(16-8*c);
        }
        ui_blend_pixel(top,x+px,y+py,out,alpha);
    }
}

static int tpak_hit(const TpakView* v,int x,int y) {
    /* En los submenús de Netplay no hay pestañas (B vuelve atrás). */
    const bool tabs=!(v->net&&(v->net_screen!=TPAK_NET_HOME||v->net_phase!=TPAK_PHASE_NONE));
    if(tabs)for(int i=0;i<TPAK_TABS;++i)if(tpak_in(tpak_tab_rect(i),x,y))return tpak_tab_ids[i];
    if(v->home)return tpak_in(tpak_resume_box(v),x,y)?TPAK_ID_RESUME:0;
    if(v->net)return tpak_net_hit(v,x,y);
    if(v->options) {
        const int first=tpak_option_first(v);
        for(int i=0;i<TPAK_OPTION_VISIBLE&&first+i<TPAK_OPTION_COUNT;++i)
            if(tpak_in(tpak_option_rect(i),x,y))return TPAK_ID_OPTION0+first+i;
        return 0;
    }
    if(tpak_in(tpak_resume_box(v),x,y))return TPAK_ID_RESUME;
    if(tpak_in(tpak_prev_rect,x,y))return v->selected>0?TPAK_ID_PREV:0;
    if(tpak_in(tpak_next_rect,x,y))return v->selected<TPAK_GAMES-1?TPAK_ID_NEXT:0;
    if(y>=TPAK_CAR_TOP&&y<TPAK_CAR_BOTTOM&&x>=TPAK_CAR_CLIP0&&x<TPAK_CAR_CLIP1) {
        /* El más cercano al centro primero: es el que se ve encima. */
        int best=-1;float best_d=99.0f;
        for(int i=0;i<TPAK_GAMES;++i) {
            const TpakCarCard c=tpak_car_card(i,v->scroll);
            if(!c.alpha||x<c.x-4||x>=c.x+c.w+4)continue;
            const float d=fabsf((float)i-v->scroll);
            if(d<best_d){best_d=d;best=i;}
        }
        if(best>=0)return TPAK_ID_GAME0+best;
    }
    return 0;
}

static void tpak_mask(bool top,int x,int y,int size,const unsigned char* mask,uint32_t c);   /* ps2_net_view.h */
/* El icono de cada pestaña (port/tools/tab_icons, ps2_tab_icons.h): una
 * máscara con relieve, teñida. */
static const unsigned char* tpak_tab_icon(int id) {
    return id==TPAK_ID_CLOCK?ps2_tab_icon_clock:id==TPAK_ID_OPTIONS?ps2_tab_icon_options:id==TPAK_ID_NET?ps2_tab_icon_players:ps2_tab_icon_pak;
}
static void tpak_draw_tabs(const TpakView* v) {
    /* Cuadros cuadrados con un relieve sencillo, como los del Pokégear: un
     * borde oscuro, luz de 2 px arriba y a la izquierda y sombra de 2 px abajo
     * y a la derecha. Naranjas con el icono oscuro; la activa, gris con el
     * icono claro; pulsada, el relieve se invierte (hundida) y el icono baja
     * un píxel; el foco en otra, un marco claro alrededor. */
    /* Debajo, una franja naranja como la barra del Pokégear, con una línea
     * más oscura abajo y a la derecha. */
    {
        const TpakRect a=tpak_tab_rect(0),z=tpak_tab_rect(TPAK_TABS-1);
        const int x0=0,y0=0,x1=z.x+z.w+3,y1=a.y+a.h+3;
        ui_box(false,x0,y0,x1-x0,y1-y0,0x9a4210);
        ui_box(false,x0,y0,x1-x0-2,y1-y0-2,PG_ACCENT);
        /* Y su pie sigue hasta el borde derecho: un marco sutil (START, si lo
         * hay, va encima). */
        ui_box(false,x1-2,y1-6,320-x1+2,4,PG_ACCENT);
        ui_box(false,x1-2,y1-2,320-x1+2,2,0x9a4210);
    }
    /* Todas naranjas con el icono oscuro, sin marca de la elegida (cada
     * pestaña ya cambia la pantalla). Con la cruceta, la del foco se aclara. */
    for(int i=0;i<TPAK_TABS;++i) {
        const TpakRect r=tpak_tab_rect(i);
        const int id=tpak_tab_ids[i];
        const bool pressed=v->pressed==id,focused=v->focus==id;
        const int dy=pressed?1:0;
        const uint32_t face=pressed?0xe86a24:focused?0xffa060:PG_ACCENT;
        const uint32_t hi=0xffb27a,lo=0x9a4210;
        const uint32_t light=pressed?lo:hi,shade=pressed?hi:lo;
        ui_box(false,r.x,r.y,r.w,r.h,0x000000);                      /* el borde */
        ui_box(false,r.x+1,r.y+1,r.w-2,r.h-2,shade);                 /* la sombra (abajo y a la derecha) */
        ui_box(false,r.x+1,r.y+1,r.w-4,r.h-4,light);                 /* la luz (arriba y a la izquierda) */
        ui_box(false,r.x+3,r.y+3,r.w-6,r.h-6,face);                  /* la cara */
        const int n=PS2_TAB_ICON_SIZE;
        tpak_mask(false,r.x+(r.w-n)/2,r.y+(r.h-n)/2+dy,n,tpak_tab_icon(id),0x2a1408);   /* centrado en la cara */
    }
}
/* Las insignias P1 y P2 del Pak al que está conectado cada cartucho, sobre su
 * etiqueta: una sola, centrada; las dos, una al lado de la otra (P1 a la
 * izquierda). Crecen y se desvanecen con el cartucho. */
static void tpak_draw_badges(const TpakView* v,int game,float x,float y,float w,float h,unsigned alpha) {
    const bool on[2]={v->slot_game[0]==game,v->slot_game[1]==game};
    if(!on[0]&&!on[1])return;
    const float d=w*0.38f,cy=y+h*0.50f;
    for(int k=0;k<2;++k) {
        if(!on[k])continue;
        const float cx=x+w*(on[0]&&on[1]?(k?0.705f:0.295f):0.5f);
        tpak_image_scaled(false,cx-d*0.5f,cy-d*0.5f,d,d,TPAK_BADGE,TPAK_BADGE,tpak_badge_rgba[k],alpha,TPAK_CAR_CLIP0,TPAK_CAR_CLIP1);
    }
}
static void tpak_draw_carousel(const TpakView* v) {
    /* Sin tarjeta: los cartuchos sobre el negro. */
    const int sel=v->selected;
    /* Las cuatro esquinas del cursor alrededor del cartucho del centro; con
     * el foco laten hacia fuera y hacia dentro (tpak_cursor_pulse). */
    {
        const int p=v->focus==TPAK_ID_CAROUSEL?tpak_cursor_pulse(v->ms):0;
        const uint32_t c=v->focus==TPAK_ID_CAROUSEL?PG_CURSOR:PG_INK_DIM;
        const TpakRect fr=tpak_car_frame;
        const int x0=fr.x-p,y0=fr.y-p,x1=fr.x+fr.w-1+p,y1=fr.y+fr.h-1+p;
        for(int s=0;s<4;++s) {
            ui_box(false,s&1?x1-7:x0,s&2?y1-1:y0,8,2,c);
            ui_box(false,s&1?x1-1:x0,s&2?y1-7:y0,2,8,c);
        }
    }
    int order[TPAK_GAMES];
    for(int i=0;i<TPAK_GAMES;++i)order[i]=i;
    for(int i=0;i<TPAK_GAMES;++i)for(int j=i+1;j<TPAK_GAMES;++j)
        if(fabsf((float)order[j]-v->scroll)>fabsf((float)order[i]-v->scroll)){int t=order[i];order[i]=order[j];order[j]=t;}
    for(int k=0;k<TPAK_GAMES;++k) {
        const int i=order[k];
        const TpakCarCard c=tpak_car_card(i,v->scroll);
        if(!c.alpha||c.x+c.w<(float)TPAK_CAR_CLIP0||c.x>=(float)TPAK_CAR_CLIP1)continue;
        const bool dim=!v->rom_found[i];
        const float lift=v->pressed==TPAK_ID_GAME0+i?1.0f:0.0f;
        const unsigned alpha=dim?c.alpha*100u/255u:c.alpha;
        tpak_image_scaled(false,c.x,c.y+lift,c.w,c.h,TPAK_CART_W,TPAK_CART_H,tpak_cart_rgba[i],
                          alpha,TPAK_CAR_CLIP0,TPAK_CAR_CLIP1);
        tpak_draw_badges(v,i,c.x,c.y+lift,c.w,c.h,alpha);
    }
    /* Flechas como el "▶" de SWITCH. */
    if(sel>0)pg_triangle(false,tpak_prev_rect.x+tpak_prev_rect.w/2+(v->pressed==TPAK_ID_PREV?-1:0),tpak_prev_rect.y+tpak_prev_rect.h/2-6,8,-1,PG_INK);
    if(sel<TPAK_GAMES-1)pg_triangle(false,tpak_next_rect.x+tpak_next_rect.w/2+(v->pressed==TPAK_ID_NEXT?1:0),tpak_next_rect.y+tpak_next_rect.h/2-6,8,1,PG_INK);
}
/* Sin ROM del juego en la SD: si hay una partida VC suya, se pide la ROM. */
static const char* tpak_no_rom(const TpakView* v) {
    return v->vc_found?"VC save found. Please add a ROM of the same version to the SD card.":"ROM not found on the SD card.";
}
enum { TPAK_DOTS_MS=400 };
/* El mensaje de la caja de texto: el aviso del momento o qué hace A ahora. */
static const char* tpak_prompt(const TpakView* v,char* out,size_t size) {
    const int g=v->selected;
    /* Los puntos van de cero a tres y vuelven a empezar (TPAK_DOTS_MS cada uno). */
    if(v->connecting||v->lang_changing) {
        snprintf(out,size,"%s%.*s",tpak_tr(v->lang_changing?"Changing language":"Connecting"),(int)((v->ms/TPAK_DOTS_MS)%4u),"...");
        return out;
    }
    if(v->status&&v->status[0])return v->status;
    if(v->sd_not_vc&&v->vc_language) {
        snprintf(out,size,tpak_tr("%s uses an SD save: your VC save is the %s edition. Add a %s ROM to the SD card to use it."),
                 tpak_tr(tpak_game_names[g]),tpak_tr_lang(v->vc_language),tpak_tr_lang(v->vc_language));
        return out;
    }
    if(v->sd_not_vc) {
        snprintf(out,size,tpak_tr("%s uses an SD save, not your VC. Remove and connect to use the VC."),tpak_tr(tpak_game_names[g]));
        return out;
    }
    /* Varias partidas: cuál es la elegida y cómo cambiarla (arriba ya no se dice). */
    if(v->save_count>=2) {
        if(v->here)snprintf(out,size,tpak_tr("P%d. Save %d of %d. B removes it."),v->pak_remove+1,v->save_pick+1,v->save_count);
        else if(!v->rom_found[g])return tpak_no_rom(v);
        else if(v->pak_add>=0)snprintf(out,size,tpak_tr("Save %d of %d. Switch with Y. A connects it as P%d."),v->save_pick+1,v->save_count,v->pak_add+1);
        else snprintf(out,size,tpak_tr("Save %d of %d. Switch with Y."),v->save_pick+1,v->save_count);
        return out;
    }
    /* Conectado: en uno de los dos Paks, en los dos, o con otra partida suya
     * (otra VC o el .sav) para el que queda libre. */
    if(v->here&&v->slot_game[0]==g&&v->slot_game[1]==g)return "Connected as P1 and P2. B removes P2.";
    if(v->here&&v->pak_add>=0) {
        snprintf(out,size,tpak_tr("Connected as P%d. A connects another save as P%d."),v->pak_remove+1,v->pak_add+1);
        return out;
    }
    if(v->here){snprintf(out,size,tpak_tr("Connected as P%d. Press B to remove it."),v->pak_remove+1);return out;}
    if(!v->rom_found[g])return tpak_no_rom(v);
    if(v->paks_full)return "P1 and P2 are in use. Remove one: B on its cartridge.";
    snprintf(out,size,tpak_tr("Press A or tap the cartridge to connect it as P%d."),(v->pak_add<0?0:v->pak_add)+1);
    return out;
}
/* El texto de la caja de mensajes. Si no cabe, se queda 1,2 s quieto, se va
 * hacia la izquierda y vuelve a entrar por la derecha hasta su sitio. */
/* En la letra mediana (12 px). */
enum { TPAK_MARQUEE_PAUSE_MS=1200, TPAK_MARQUEE_PX_PER_S=40, TPAK_MSG_FONT=1 };
static bool tpak_text_scrolls(const char* text,int width) { return pix_width(text,TPAK_MSG_FONT,1)>width; }
static void tpak_marquee(int x,int y,int width,const char* text,uint32_t color,unsigned ms) {
    /* Cada texto nuevo empieza quieto en su sitio. */
    static char shown[256];static unsigned since;
    if(strncmp(shown,text,sizeof(shown)-1)){snprintf(shown,sizeof(shown),"%s",text);since=ms;}
    const int w=pix_width(text,TPAK_MSG_FONT,1);
    int off=0;
    if(w>width) {
        const unsigned t=ms-since,travel=(unsigned)(w+width);
        const unsigned period=TPAK_MARQUEE_PAUSE_MS+travel*1000u/TPAK_MARQUEE_PX_PER_S;
        const unsigned u=t%period;
        if(u>TPAK_MARQUEE_PAUSE_MS) {
            const int d=(int)((u-TPAK_MARQUEE_PAUSE_MS)*TPAK_MARQUEE_PX_PER_S/1000u);
            off=d<=w?-d:width+w-d;   /* sale por la izquierda, entra por la derecha */
        }
    }
    pix_clip_x0=x;pix_clip_x1=x+width;
    pix_text(false,x+off,y,text,color,TPAK_MSG_FONT,1,0);
    pix_clip_x0=0;pix_clip_x1=400;
}
static void tpak_draw_message(const char* text,unsigned ms) {
    const TpakRect r=tpak_textbox_rect;
    const TpakRect in=pg_textbox(false,r.x,r.y,r.w,r.h);
    tpak_marquee(in.x,in.y+(in.h-(int)pix_glyphs[TPAK_MSG_FONT]['A'-32].height)/2,in.w,text,PG_TEXT,ms);
}
/* El mensaje que se ve ahora (vacío en las opciones si no hay aviso). */
static const char* tpak_message(const TpakView* v,char* out,size_t size) {
    if(v->net)return tpak_net_prompt(v,out,size);
    if(v->options) {
        if(v->lang_changing)return tpak_prompt(v,out,size);
        if(v->status&&v->status[0])return v->status;
        if(v->lang_pending&&v->option_focus==TPAK_OPT_LANGUAGE)return "Press A to change the language.";
        return "Choose an option.";
    }
    return tpak_prompt(v,out,size);
}
/* ps2_tpak_menu_3ds.c redibuja cada cuadro mientras el mensaje se desplaza. */
static bool tpak_message_scrolls(const TpakView* v) {
    char buf[256];
    return tpak_text_scrolls(tpak_message(v,buf,sizeof(buf)),tpak_textbox_rect.w-28);
}
static void tpak_draw_bottom_main(const TpakView* v) {
    tpak_draw_tabs(v);
    pg_pill(false,tpak_resume_box(v),v->prelaunch?"START":"RESUME",v->pressed==TPAK_ID_RESUME,v->searching,
            v->focus==TPAK_ID_RESUME,v->resume_slide);
    tpak_draw_carousel(v);
    /* Sin botón: A o tocar el cartucho conecta y B retira (lo dice la barra). */
    char prompt[256];
    tpak_draw_message(tpak_message(v,prompt,sizeof(prompt)),v->ms);
}
static void tpak_draw_bottom_options(const TpakView* v) {
    tpak_draw_tabs(v);
    const TpakRect in=pg_panel(false,TPAK_OPTION_PANEL_X,50,TPAK_OPTION_PANEL_W,140,PG_LCD);   /* hasta y=190, 8 px sobre la caja de mensajes */
    (void)in;
    const int first=tpak_option_first(v);
    /* Con el foco en las pestañas, ninguna fila resaltada hasta que baja a ellas. */
    const int focus=v->focus==TPAK_ID_OPTION0?v->option_focus:-1;
    /* Más opciones arriba o abajo: un triángulo pequeño en el borde del panel. */
    if(first>0)pg_triangle(false,160,54,4,-2,PG_INK_DIM);
    if(first+TPAK_OPTION_VISIBLE<TPAK_OPTION_COUNT)pg_triangle(false,160,186,4,2,PG_INK_DIM);
    for(int i=0;i<TPAK_OPTION_VISIBLE&&first+i<TPAK_OPTION_COUNT;++i) {
        const int row=first+i;
        const TpakRect r=tpak_option_rect(i);
        const bool unavailable=v->option_unavailable[row];
        const uint32_t ink=unavailable?PG_INK_DIM:PG_INK;
        /* La fila con el foco, resaltada en gris; un hilo entre las demás. */
        const bool pressed=v->pressed==TPAK_ID_OPTION0+row;
        if(focus==row||pressed)pg_rbox(false,r.x,r.y,r.w,r.h,6,pressed?PG_LCD_DIM:PG_LCD_HL);
        else if(i>0&&focus!=row-1)ui_box(false,r.x+10,r.y-2,r.w-20,1,PG_LCD_DIM);   /* en medio del hueco */
        const int ty=r.y+(r.h-(int)pix_glyphs[TPAK_MSG_FONT]['A'-32].height)/2;
        pix_text(false,r.x+14,ty,tpak_option_labels[row],ink,TPAK_MSG_FONT,1,0);
        if(row==TPAK_OPT_LANGUAGE) {
            /* ◀ idioma ▶: las flechas lo cambian y A lo confirma (naranja hasta entonces). */
            const int vw=pix_width(v->language,TPAK_MSG_FONT,1),vx=r.x+r.w-22;
            pix_text(false,vx,ty,v->language,v->lang_pending?PG_ACCENT:ink,TPAK_MSG_FONT,1,2);
            if(focus==row&&!unavailable) {
                pg_triangle(false,vx-vw-10,r.y+r.h/2,5,-1,PG_INK_DIM);
                pg_triangle(false,vx+10,r.y+r.h/2,5,1,PG_INK_DIM);
            }
        } else {
            /* Un interruptor: la pista se tiñe de naranja y el botón corre a la derecha. */
            const float t=v->switch_pos[row];
            const int sw=30,sh=16,sx=r.x+r.w-10-sw,sy=r.y+(r.h-sh)/2;
            pg_rbox(false,sx,sy,sw,sh,sh/2,t>=0.5f?PG_ACCENT:PG_INK_DIM);
            pg_rbox(false,sx+2+(int)(t*(float)(sw-sh)+0.5f),sy+2,sh-4,sh-4,(sh-4)/2,0xffffff);
        }
    }
    /* La ayuda de la opción va en la pantalla superior; aquí, solo avisos. */
    char msg[256];
    tpak_draw_message(tpak_message(v,msg,sizeof(msg)),v->ms);
}
static const char* const pg_weekdays[7]={"SUNDAY","MONDAY","TUESDAY","WEDNESDAY","THURSDAY","FRIDAY","SATURDAY"};
/* Texto escalado por un factor no entero (la hora del reloj, algo más grande
 * que su letra): cada píxel muestrea la cobertura del glifo, bilineal. */
static void pix_text_scaled(bool top,float x,int y,const char* s,uint32_t color,unsigned font,float sc) {
    s=tpak_tr(s);
    for(const unsigned char* p=(const unsigned char*)s;*p;) {
        int mark;
        const PixGlyph* g=pix_glyph(font,pix_fold(ui_next_char(&p),&mark));
        const int gy=y+(int)lroundf(pix_yoff(font,g)*sc);
        const int ox=(int)floorf(x); const float sub=x-(float)ox;
        const int w=(int)ceilf(g->width*sc)+1,h=(int)ceilf(g->height*sc);
        for(int j=0;j<h;++j)for(int i=0;i<w;++i) {
            const float u=((float)i+0.5f-sub)/sc-0.5f,vv=((float)j+0.5f)/sc-0.5f;
            const int iu=(int)floorf(u),iv=(int)floorf(vv);
            const float fu=u-(float)iu,fv=vv-(float)iv;
            float a=0.0f;
            for(int k=0;k<4;++k) {
                const int cu=iu+(k&1),cv=iv+(k>>1);
                if(cu<0||cv<0||cu>=(int)g->width||cv>=(int)g->height)continue;
                a+=pix_bits(g)[g->offset+cv*g->width+cu]*((k&1)?fu:1.0f-fu)*((k>>1)?fv:1.0f-fv);
            }
            if(a>=1.0f)ui_blend_pixel(top,ox+i,gy+j,color,a>=254.5f?255u:(unsigned)(a+0.5f));
        }
        x+=g->advance*sc;
    }
}
/* La hora grande: los números centrados en cx (AM/PM a su derecha, al pie),
 * con su lo alto en y, a `sc` veces su letra. */
static void pg_big_time(bool top,int cx,int y,const TpakView* v,float sc) {
    /* De 24 horas: 00:00 a 23:59, sin AM ni PM. */
    char hh[4],mm[4];
    snprintf(hh,sizeof(hh),"%02d",v->hour%24);snprintf(mm,sizeof(mm),"%02d",v->minute);
    const float hw=pix_width(hh,PIX_CLOCK_FONT,1)*sc,cw=pix_width(":",PIX_CLOCK_FONT,1)*sc;
    const float tw=hw+cw+pix_width(mm,PIX_CLOCK_FONT,1)*sc;
    const float x0=(float)cx-tw/2.0f;
    pix_text_scaled(top,x0,y,hh,PG_INK,PIX_CLOCK_FONT,sc);
    /* Los dos puntos marcan los segundos: se ven en los pares. */
    if(!(v->second&1))pix_text_scaled(top,x0+hw,y,":",PG_TOP_DIM,PIX_CLOCK_FONT,sc);
    pix_text_scaled(top,x0+hw+cw,y,mm,PG_INK,PIX_CLOCK_FONT,sc);
}
/* La pestaña del reloj: el día y la hora en un panel centrado, como la primera
 * pantalla del Pokégear, y la batería debajo. */
static void tpak_draw_bottom_clock(const TpakView* v) {
    tpak_draw_tabs(v);
    pg_pill(false,tpak_resume_box(v),v->prelaunch?"START":"RESUME",v->pressed==TPAK_ID_RESUME,v->searching,
            v->focus==TPAK_ID_RESUME,v->resume_slide);
    /* Solo el día y la hora, sobre el negro y centrados en la pantalla.
     * Sin batería: la 3DS ya la muestra con su luz y en su menú. */
    if(!v->has_clock) return;
#if PIX_FONT_SIZES>4
    enum { DAY_FONT=4 };
#else
    enum { DAY_FONT=1 };
#endif
    /* La hora grande (×1,2) arriba y el día debajo; el bloque, centrado en
     * lo que queda bajo las pestañas. */
    const float sc=1.2f;
    const int hd=pix_caps(DAY_FONT),hc=(int)lroundf(pix_caps(PIX_CLOCK_FONT)*sc),gap=18;
    const int y=(36+240)/2-(hd+gap+hc)/2;
    pg_big_time(false,160,y,v,sc);
    pix_text(false,160,y+hc+gap,pg_weekdays[v->weekday%7],PG_TOP_DIM,DAY_FONT,1,1);
}

/* ---- Pantalla superior --------------------------------------------------------- */

static void pg_battery(int x,int y,int level,bool charging) {
    ui_box(true,x,y,26,12,PG_INK);ui_box(true,x+26,y+3,3,6,PG_INK);
    ui_box(true,x+1,y+1,24,10,PG_LCD);
    for(int i=0;i<5;++i)if(i<level)ui_box(true,x+2+i*5,y+2,4,8,level<=1&&!charging?PG_WARN:PG_INK);
    if(charging)pg_triangle(true,x+13,y+6,3,1,PG_ACCENT);
}
/* `a` hacia `b`, t de 0 a 1. */
static uint32_t tpak_mix(uint32_t a,uint32_t b,float t) {
    uint32_t c=0;
    for(int k=0;k<3;++k) {
        const int x=(int)(a>>(16-8*k)&255u),y=(int)(b>>(16-8*k)&255u);
        c|=(uint32_t)(x+(y-x)*t+0.5f)<<(16-8*k);
    }
    return c;
}
/* Una ventana al estilo de Windows 9x (ps2_menu_window.h, de
 * port/tools/prepare_menu_window.ps1): el marco plateado con su sombra, la
 * franja azul del título y el cliente blanco. La imagen se estira por tramos:
 * las esquinas y los bordes, tal cual; la franja y el cliente, lo que haga
 * falta. `bar` es el alto de la franja; devuelve el cliente y, en `title`, la
 * franja. */
enum { WIN_L=8, WIN_R=8, WIN_T=8, WIN_BAR0=8, WIN_BAR1=63, WIN_SEP=6, WIN_CLIENT0=69, WIN_CLIENT1=184, WIN_B=12 };
enum { WIN_INK=0x000000, WIN_DIM=0x505050, WIN_OK=0x008040, WIN_ACCENT=0xc04800, WIN_WARN=0xc02010 };   /* el texto sobre el cliente blanco */
/* La sombra, como si la luz viniera de arriba a la izquierda: el contorno
 * oscuro de arriba y de la izquierda se queda en un hilo (se salta su primera
 * fila y su primera columna) y la sombra de la derecha y de abajo empieza
 * unos píxeles después de la esquina, desplazada, en vez de rodear el marco. */
enum { WIN_SHADOW_R=3, WIN_SHADOW_B=5, WIN_SHADOW_OFF=4 };
static bool tpak_window_skip(int i,int j,int w,int h) {
    return i==0||j==0||(i>=w-WIN_SHADOW_R&&j<WIN_SHADOW_OFF)||(j>=h-WIN_SHADOW_B&&i<WIN_SHADOW_OFF);
}
static int tpak_window_map(int d,int n,int s0,int s1) { return s0+(int)(((float)d+0.5f)*(float)(s1-s0)/(float)n); }
static TpakRect tpak_window(bool top,int x,int y,int w,int h,int bar,TpakRect* title) {
    const int ch=h-WIN_T-bar-WIN_SEP-WIN_B,cw=w-WIN_L-WIN_R;
    for(int j=0;j<h;++j) {
        int sy;
        if(j<WIN_T)sy=j;
        else if(j<WIN_T+bar)sy=tpak_window_map(j-WIN_T,bar,WIN_BAR0,WIN_BAR1);
        else if(j<WIN_T+bar+WIN_SEP)sy=WIN_BAR1+(j-WIN_T-bar);
        else if(j<h-WIN_B)sy=tpak_window_map(j-WIN_T-bar-WIN_SEP,ch,WIN_CLIENT0,WIN_CLIENT1);
        else sy=MENU_WIN_H-(h-j);
        for(int i=0;i<w;++i) {
            if(tpak_window_skip(i,j,w,h))continue;
            const int sx=i<WIN_L?i:i>=w-WIN_R?MENU_WIN_W-(w-i):tpak_window_map(i-WIN_L,cw,WIN_L,MENU_WIN_W-WIN_R);
            const unsigned char* p=menu_win_rgba+4*(sy*MENU_WIN_W+sx);
            ui_blend_pixel(top,x+i,y+j,(uint32_t)p[0]<<16|(uint32_t)p[1]<<8|p[2],p[3]);
        }
    }
    if(title){title->x=x+WIN_L;title->y=y+WIN_T;title->w=cw;title->h=bar;}
    TpakRect c={x+WIN_L,y+WIN_T+bar+WIN_SEP,cw,ch};
    return c;
}
/* La misma ventana sin la franja azul: el marco con su sombra y todo el
 * interior blanco (la conversación del chat). Devuelve el cliente. */
static TpakRect tpak_panel(bool top,int x,int y,int w,int h) {
    enum { PANEL_T=9 };   /* contorno y bisel de fuera (6) y el bisel hundido hacia el interior (3) */
    for(int j=0;j<h;++j) {
        const int sy=j<6?j:j<PANEL_T?WIN_BAR1+3+(j-6):j>=h-WIN_B?MENU_WIN_H-(h-j):(WIN_CLIENT0+WIN_CLIENT1)/2;
        for(int i=0;i<w;++i) {
            if(tpak_window_skip(i,j,w,h))continue;
            const int sx=i<WIN_L?i:i>=w-WIN_R?MENU_WIN_W-(w-i):tpak_window_map(i-WIN_L,w-WIN_L-WIN_R,WIN_L,MENU_WIN_W-WIN_R);
            const unsigned char* p=menu_win_rgba+4*(sy*MENU_WIN_W+sx);
            ui_blend_pixel(top,x+i,y+j,(uint32_t)p[0]<<16|(uint32_t)p[1]<<8|p[2],p[3]);
        }
    }
    TpakRect c={x+WIN_L,y+PANEL_T,w-WIN_L-WIN_R,h-PANEL_T-WIN_B};
    return c;
}
/* El título de una ventana, en su franja: blanco, con margen. */
static void tpak_window_title(bool top,TpakRect t,const char* text) {
    pix_clip_x0=t.x+4;pix_clip_x1=t.x+t.w-4;
    pix_text(top,t.x+12,t.y+(t.h-(int)pix_glyphs[1]['A'-32].height)/2+1,text,0xffffff,1,1,0);
    pix_clip_x0=0;pix_clip_x1=400;
}
/* La ventana de los textos de la pantalla superior: siempre en el mismo sitio
 * y del mismo tamaño, con el nombre de la página en la franja azul. Devuelve
 * el cliente; el texto empieza en (x+12, y+10). */
enum { TOPWIN_X=48, TOPWIN_Y=38, TOPWIN_W=304, TOPWIN_H=140, TOPWIN_BAR=30 };
static TpakRect tpak_top_window(const char* title) {
    TpakRect t; const TpakRect c=tpak_window(true,TOPWIN_X,TOPWIN_Y,TOPWIN_W,TOPWIN_H,TOPWIN_BAR,&t);
    tpak_window_title(true,t,title);
    return c;
}
/* El color del fondo en (x,y), en el orden de la pantalla (B,G,R): para que
 * las animaciones devuelvan el fondo a su sitio. */
static void tpak_bg_bgr(int x,int y,uint8_t* o) {
    const unsigned char* t=menu_bg_rgb+3*((y%MENU_BG_H)*MENU_BG_W+x%MENU_BG_W);
    o[0]=(uint8_t)(t[2]*MENU_BG_DIM>>8);o[1]=(uint8_t)(t[1]*MENU_BG_DIM>>8);o[2]=(uint8_t)(t[0]*MENU_BG_DIM>>8);
}
#include "ps2_net_view.h"
/* El fondo de las dos pantallas: la textura en mosaico, detrás de todo lo
 * demás (lo primero que se dibuja), oscurecida. */
static void tpak_draw_bg(bool top) {
    for(int x=0,w=top?400:320;x<w;++x) {
        const unsigned char* col=menu_bg_rgb+3*(x%MENU_BG_W);
        uint8_t* p=ui_at(top,x,239);   /* la columna, de abajo arriba en memoria */
        for(int y=239,ty=239%MENU_BG_H;y>=0;--y,p+=3,ty=ty?ty-1:MENU_BG_H-1) {
            const unsigned char* t=col+3*MENU_BG_W*ty;
            p[0]=(uint8_t)(t[2]*MENU_BG_DIM>>8);p[1]=(uint8_t)(t[1]*MENU_BG_DIM>>8);p[2]=(uint8_t)(t[0]*MENU_BG_DIM>>8);
        }
    }
}
enum { TPAK_TOP_LOGO_Y=24, TPAK_TOP_HERO_X=124, TPAK_TOP_HERO_Y=46, TPAK_TOP_BAR_Y=196 };   /* TRANSFER PAK de fondo, el protagonista (centro y cabeza) y la franja de abajo */
/* Detrás de todo, TRANSFER PAK en grande, blanco y translúcido
 * (ps2_top_logo.h), centrado a lo ancho y en la parte de arriba. */
static void tpak_draw_top_logo(void) {
    const int lx=(400-PS2_TOP_LOGO_W)/2,ly=TPAK_TOP_LOGO_Y;
    for(int j=0;j<PS2_TOP_LOGO_H;++j)for(int i=0;i<PS2_TOP_LOGO_W;++i) {
        const unsigned la=ps2_top_logo[j*PS2_TOP_LOGO_W+i];
        if(la)ui_blend_pixel(true,lx+i,ly+j,0xffffff,la*9u/16u);   /* atenuado dos veces un 25 % (al 56 %) */
    }
}
/* El saludo de la pestaña del reloj, según la hora: de medianoche a las
 * 5:59, dormido; luego, con las horas de cada idioma (en inglés, mañana de 6
 * a 9, día de 10 a 17 y tarde-noche de 18 a 23; en español, días hasta las
 * 11, tardes hasta las 19 y noches; en italiano, buongiorno hasta las 12,
 * pomeriggio hasta las 17 y buonasera). */
static const char* tpak_greeting(int hour) {
    hour%=24;
    if(hour<6)return "Zzz...";
    if(tpak_ui_lang==TPAK_UI_JA)return hour<11?"おはよう！":hour<18?"こんにちは！":"こんばんは！";
    if(tpak_ui_lang==TPAK_UI_ES)return hour<12?"¡Buenos días!":hour<20?"¡Buenas tardes!":"¡Buenas noches!";
    if(tpak_ui_lang==TPAK_UI_IT)return hour<13?"Buongiorno!":hour<18?"Buon pomeriggio!":"Buonasera!";
    if(tpak_ui_lang==TPAK_UI_FR)return hour<18?"Bonjour !":"Bonsoir !";
    if(tpak_ui_lang==TPAK_UI_DE)return hour<11?"Guten Morgen!":hour<18?"Guten Tag!":"Guten Abend!";
    return hour<10?"Good morning!":hour<18?"Good day!":"Good evening!";
}
static void tpak_draw_top_page(const TpakView* v) {
    tpak_draw_bg(true);
    /* Con el reloj: TRANSFER PAK de fondo y, en la franja de abajo, el saludo
     * según la hora. */
    if(v->home) {
        tpak_draw_top_logo();
        ui_box(true,0,TPAK_TOP_BAR_Y,400,240-TPAK_TOP_BAR_Y,0x000000);
        const int h1=pix_glyphs[1]['A'-32].height;
        pix_text(true,200,TPAK_TOP_BAR_Y+(240-TPAK_TOP_BAR_Y-h1)/2,tpak_greeting(v->hour),PG_TEXT,1,1,1);
        return;
    }
    /* 2. El juego del centro del carrusel, o la opción con el foco. */
    if(v->net) { tpak_net_draw_top(v); return; }
    /* Las opciones a lo ancho; los Paks, recortado a la carátula y al texto
     * más largo (un entrenador de 7 letras con su ID) y centrado. */
    if(v->options) {
        /* En la ventana: la opción en la franja azul y debajo su ayuda; el valor ya se ve abajo. */
        const int row=v->option_focus;
        const int h1=pix_glyphs[1]['A'-32].height;
        const TpakRect c=tpak_top_window(tpak_option_labels[row]);
        pix_paragraph_n(true,c.x+12,c.y+10,c.w-24,h1+3,(c.h-14)/(h1+3),tpak_option_help[row],WIN_INK,1,tpak_typed(tpak_option_help[row],v->ms));
        return;
    }
    /* Los Paks: sobre el fondo (sin la franja de color de cada versión, que
     * con algunos colores no quedaba bien), el protagonista del juego y el
     * texto a su derecha. */
    const int g=v->selected;
    tpak_draw_top_logo();
    /* El protagonista, opaco siempre y sin sombra (sin atenuarlo si falta la ROM ni
     * fundirlo al mover el carrusel): cambia a mitad de camino entre dos juegos. */
    float sc=v->scroll; if(sc<0.0f)sc=0.0f; if(sc>(float)(TPAK_GAMES-1))sc=(float)(TPAK_GAMES-1);
    const int gs=(int)(sc+0.5f);
    const int who=gs<3?TPAK_TRAINER_RED:v->female&&gs==5&&gs==g?TPAK_TRAINER_KRIS:TPAK_TRAINER_GOLD;
    /* Grande (ps2_tpak_trainers.h: de la cabeza a la cintura), cortado por la
     * franja negra de abajo; sin el nombre de la edición. */
    {
        const int aw=tpak_trainers[who].w,ah=tpak_trainers[who].h;
        tpak_image_scaled(true,(float)(TPAK_TOP_HERO_X-aw/2),(float)TPAK_TOP_HERO_Y,(float)aw,(float)ah,aw,ah,tpak_trainers[who].rgba,255u,0,400);
    }
    /* La franja de abajo: el entrenador de la partida (la elegida, o la
     * conectada) y su ID, centrados y en gris; con un .sav de la SD habiendo
     * VC, el aviso en rojo debajo. */
    ui_box(true,0,TPAK_TOP_BAR_Y,400,240-TPAK_TOP_BAR_Y,0x000000);
    {
        const bool trainer=v->has_trainer&&(v->save_count>=2||v->here);
        const int h0=pix_glyphs[0]['A'-32].height,h1=pix_glyphs[1]['A'-32].height;
        const int lines=(trainer?h1:0)+(v->sd_not_vc?h0:0)+(trainer&&v->sd_not_vc?5:0);
        int y=TPAK_TOP_BAR_Y+(240-TPAK_TOP_BAR_Y-lines)/2;
        if(trainer) {
            /* En sitio fijo, sea cual sea el largo del nombre: el nombre
             * acaba a 8 px del centro y el ID empieza a 8 px del otro lado. */
            char id[16];snprintf(id,sizeof(id),"ID/%05u",v->trainer_id);
            pix_text(true,200-8,y,v->trainer,PG_TOP_DIM,1,1,2);
            pix_text(true,200+8,y,id,PG_TOP_DIM,1,1,0); y+=h1+5;
        }
        if(v->sd_not_vc)pix_text(true,200,y,"SD SAVE, NOT YOUR VC",PG_WARN,0,1,1);
    }
    /* Cuál de las partidas VC se ha elegido (Y) lo dice la barra de abajo. */
}
static void tpak_draw_top(const TpakView* v) {
    tpak_type_used=false; tpak_type_busy=false;
    tpak_draw_top_page(v);
    if(!tpak_type_used)tpak_type_text[0]=0;   /* sin descripción: la próxima se escribe desde el principio */
}
/* El aviso durante el juego va en la caja de texto; también es su zona de toque. */
static TpakRect tpak_toast_rect(const TpakView* v) { (void)v; return tpak_textbox_rect; }
static void tpak_view_draw(const TpakView* v) {
    tpak_draw_bg(false);   /* el mismo fondo que arriba */
    if(v->home)tpak_draw_bottom_clock(v);
    else if(v->net)tpak_draw_bottom_net(v);
    else if(v->options)tpak_draw_bottom_options(v);
    else tpak_draw_bottom_main(v);
    if(v->prelaunch)tpak_draw_top(v);
}
/* Performance (pantalla inferior durante el juego): una tarjeta centrada con
 * CPU 0, CPU 2, RAM y las imágenes por segundo del juego, en la misma letra;
 * bajo la tarjeta, en qué núcleo va el audio. En verde sobre el negro. Se
 * redibuja una vez por ventana (~0,5 s). */
/* Una rueda de 8 puntos que gira (el encendido, naranja; el anterior, más
 * tenue), de radio `r` (16 grande, 7 pequeña). */
static void tpak_spinner(bool top,int cx,int cy,int r,unsigned ms) {
    const int lit=(int)((ms/120u)%8u),d=r>=12?6:3;
    const int k=r*7/10;
    const int px[8]={0,k,r,k,0,-k,-r,-k},py[8]={-r,-k,0,k,r,k,0,-k};
    for(int i=0;i<8;++i)pg_rbox(top,cx+px[i]-d/2,cy+py[i]-d/2,d,d,d/2,i==lit?PG_ACCENT:i==(lit+7)%8?PG_TEXT_DIM:PG_BODY_HI);
}
/* Guardando la partida en la SD (con la pantalla inferior libre, en partida):
 * la rueda y el aviso en el centro, como en los juegos de la 3DS. */
/* Jugando en el emulador de Game Boy (la Torre GB con Gambatte), en el negro
 * de la pantalla inferior: lo que la barra de la torre enseña bajo su marco y
 * no se ve con el borde del Super Game Boy. "Menu" con el botón C arriba
 * (abre el menú de la torre) y, si ya hay más velocidades (Torre Doduo
 * o Dodrio desbloqueadas: `top` 1 o 2), a la izquierda un círculo por
 * velocidad, encendidos hasta la actual (`speed`). */
enum { TPAK_GB_X=42, TPAK_GB_Y=96, TPAK_GB_W=236, TPAK_GB_H=48 };
/* Dónde va cada cosa: con velocidades, la barra se parte en dos botones (las
 * velocidades a la izquierda y el menú a la derecha); sin ellas, todo es el
 * botón del menú. */
typedef struct { int div,lx,count,gx,tw; } TpakGbBar;
static TpakGbBar tpak_gb_bar_layout(unsigned top) {
    TpakGbBar l; if(top>2)top=2;
    l.tw=pix_width("Menu",1,1);
    const int gw=l.tw+8+PS2_CBUTTON_SIZE;
    l.count=top?(int)top+1:0;
    l.div=top?TPAK_GB_X+TPAK_GB_W/2+4:TPAK_GB_X;
    l.lx=(TPAK_GB_X+l.div)/2;
    l.gx=top?l.div+(TPAK_GB_X+TPAK_GB_W-l.div-gw)/2:TPAK_GB_X+(TPAK_GB_W-gw)/2;
    return l;
}
/* Qué se toca en la barra: cada mitad es un botón entero. 1 las velocidades
 * (pasa a la siguiente), 2 el menú, 0 nada. */
enum { TPAK_GB_HIT_NONE, TPAK_GB_HIT_SPEED, TPAK_GB_HIT_MENU };
static int tpak_gb_bar_hit(int x,int y,unsigned top) {
    if(x<TPAK_GB_X||x>=TPAK_GB_X+TPAK_GB_W||y<TPAK_GB_Y||y>=TPAK_GB_Y+TPAK_GB_H)return TPAK_GB_HIT_NONE;
    const TpakGbBar l=tpak_gb_bar_layout(top);
    return !l.count||x>=l.div?TPAK_GB_HIT_MENU:TPAK_GB_HIT_SPEED;
}
static void tpak_draw_gb_bar(unsigned speed,unsigned top) {
    enum { X=TPAK_GB_X, Y=TPAK_GB_Y, W=TPAK_GB_W, H=TPAK_GB_H };
    const TpakGbBar l=tpak_gb_bar_layout(top);
    const int n=PS2_CBUTTON_SIZE,ty=Y+(H-pix_caps(1)+1)/2;
    pg_rbox(false,X,Y,W,H,10,PG_BODY_HI);
    pg_rbox(false,X+1,Y+1,W-2,H-2,9,PG_BODY);
    if(l.count) {
        ui_box(false,l.div,Y+1,1,H-2,0x5a5a5a);   /* dos botones */
        for(int i=0;i<l.count;++i) {
            const int cx=l.lx-(l.count-1)*11+i*22,cy=Y+15;
            pg_rbox(false,cx-5,cy-5,11,11,5,(unsigned)i<=speed?PG_ACCENT:0x3a3a3a);
            char num[2]={(char)('1'+i),0};
            pix_text(false,cx+1,cy+11,num,(unsigned)i<=speed?PG_TEXT:PG_TEXT_DIM,0,1,1);   /* el número, algo separado del círculo */
        }
    }
    pix_text(false,l.gx+l.tw,ty,"Menu",PG_TEXT,1,1,2);
    tpak_image_scaled(false,(float)(l.gx+l.tw+8),(float)(Y+(H-n)/2),(float)n,(float)n,n,n,ps2_cbutton_up,255u,0,400);
}
/* Guardando en la SD (en partida o en la Torre GB): solo la rueda, sin
 * texto, centrada en el negro bajo la barra de la torre; así, con la barra
 * puesta, la pantalla no salta entre la barra y el aviso. */
static void tpak_draw_saving(unsigned ms) {
    tpak_spinner(false,160,(TPAK_GB_Y+TPAK_GB_H+240)/2,12,ms);
}
/* Rendimiento (Opciones), con el juego en marcha: una gráfica sencilla de
 * los FPS de los últimos 30 s (`hist`, en décimas, de la más vieja a la
 * actual, una medida cada medio segundo) arriba de la pantalla inferior,
 * encima de donde va la barra de la Torre GB. Líneas guía en 15 y 30 y, a la
 * derecha, la media de esos 30 s. Cuadrada. */
static void tpak_draw_fps(const unsigned short* hist,unsigned n) {
    enum { GREEN=0x3cf03c, DIM=0x1f9a2a, GUIDE=0x333333, CARD=0x1a1a1a };
    enum { X=16, Y=8, W=288, H=80, PAD=8, TOP_FPS=30 };
    ui_box(false,X,Y,W,H,CARD);
    if(n>PSR_FPS_HISTORY)n=PSR_FPS_HISTORY;
    unsigned sum=0; for(unsigned i=0;i<n;++i)sum+=hist[i];
    const unsigned avg=n?(sum+n/2u)/n:0u;
    /* "29.6 FPS" y, delante, en letra más pequeña, "AVERAGE" (al pie). */
    char text[24];
    snprintf(text,sizeof(text),"%u.%u FPS",avg/10u,avg%10u);
    pix_text(false,X+W-PAD,Y+6,text,GREEN,1,1,2);
    pix_text(false,X+W-PAD-pix_width(text,1,1)-5,Y+6+pix_caps(1)-pix_caps(0),"AVERAGE",DIM,0,1,2);
    /* La gráfica: de 0 a 30 FPS (el port no pasa de 30), la medida más nueva a la derecha. */
    const int px=X+PAD+14,pw=W-2*PAD-14,py=Y+6+pix_caps(1)+8,ph=Y+H-PAD-py;
    for(int k=1;k<=2;++k) {
        const int gy=py+ph-ph*k/2;
        ui_box(false,px,gy,pw,1,GUIDE);
        pix_text(false,px-4,gy-pix_caps(0)/2,k==1?"15":"30",DIM,0,1,2);
    }
    ui_box(false,px,py+ph,pw,1,GUIDE);
    int prev_x=0,prev_y=0;
    for(unsigned i=0;i<n;++i) {
        unsigned v=hist[i]; if(v>TOP_FPS*10u)v=TOP_FPS*10u;
        const int x=px+pw-1-(int)((n-1u-i)*(unsigned)(pw-1)/(PSR_FPS_HISTORY-1u));
        const int y=py+ph-1-(int)(v*(unsigned)(ph-1)/(TOP_FPS*10u));
        if(i&&x>prev_x) {   /* el tramo desde la anterior, columna a columna (2 px de grueso) */
            const int dx=x-prev_x;
            for(int cx=prev_x;cx<x;++cx) {
                const int ya=prev_y+(y-prev_y)*(cx-prev_x)/dx,yb=prev_y+(y-prev_y)*(cx+1-prev_x)/dx;
                const int y0=ya<yb?ya:yb,y1=ya<yb?yb:ya;
                ui_box(false,cx,y0,1,y1-y0+2,GREEN);
            }
        } else ui_box(false,x,y,1,2,GREEN);
        prev_x=x;prev_y=y;
    }
}
