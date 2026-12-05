/* El panel de la pantalla inferior durante una partida en red (en lugar del
 * menú del port, que no se abre), al estilo de las salas de chat de los 2000:
 * arriba con quién se juega, su ping y el botón del chat; en medio la conversación
 * ("Nombre: mensaje"); abajo el campo para escribir y LEAVE. Solo se toca con el
 * lápiz; los botones son del juego. */

#include "ps2_chat_icons.h"

enum { TPAK_CHAT_LINES=7 };
typedef struct {
    const char* peer;           /* el nombre del otro */
    unsigned ping_ms;
    int signal;                 /* barras de la conexión con el otro, 0..3 (el Wi-Fi propio y la ida y vuelta) */
    bool desync, peer_typing;
    int over;                   /* 0 en sesión, 1 te fuiste, 2 el otro se fue, 3 se perdió, 4 se entró en el GB Tower */
    int restart_in;             /* acabada la sesión: segundos que faltan para volver al menú (3, 2, 1) */
    bool guest;                 /* invitado: jugaba con la partida del anfitrión (no se guarda) */
    bool peer_chat_off;         /* el otro ha apagado su chat: no verá lo que se le escriba */
    bool chat_on;               /* Chat OFF: no se muestran ni se escriben mensajes */
    int chat_mode;              /* el de la sala: TPAK_CHAT_TEXT, TPAK_CHAT_STICKERS o TPAK_CHAT_NONE */
    /* Stickers: el último de cada jugador en su cuadro (0 = P1, el
     * anfitrión; 1 = P2), -1 vacío; ms desde que llegó (se va a los
     * TPAK_STICKER_SHOW_MS); y el carrusel, desplazado `sticker_scroll`
     * tarjetas (0..PS2_STICKER_COUNT-4, con decimales mientras se arrastra). */
    int me_slot;                /* el cuadro propio: 0 si eres P1 (anfitrión), 1 si P2 */
    int slot_sticker[2];
    unsigned slot_ms[2];
    float sticker_scroll;
    bool sticker_locked;        /* el último aún no ha llegado (o la pausa): la tira, apagada */
    int lines;                  /* mensajes del chat, el último abajo */
    const char* who[TPAK_CHAT_LINES];
    const char* text[TPAK_CHAT_LINES];
    bool mine[TPAK_CHAT_LINES];
    bool sys[TPAK_CHAT_LINES];  /* aviso de la sala ("*** GOLD joined ***") */
    int pressed;                /* con el lápiz encima: TYPE, LEAVE, TOGGLE; -1 */
    unsigned press_glow;        /* la tecla tocada se ilumina (255) y se apaga poco a poco */
    bool saving;                /* guardando en la SD: una rueda pequeña en la tira de arriba */
    bool leave_armed;           /* el primer toque en LEAVE: el segundo confirma */
    unsigned ms;
    /* El teclado propio (el juego sigue): lo escrito, mayúscula, 123. */
    bool kb_open, kb_shift, kb_num;   /* kb_num: la página de números y signos */
    int kb_dead;                      /* la tecla del acento: 0 nada, 1 aguda, 2 grave, 3 circunflejo, 4 diéresis (la próxima letra) */
    int kb_hold_key, kb_hold_sel;     /* letra mantenida con su tira de variantes abierta (índice en tpak_kb_keys; -1 ninguna) y la elegida */
    const char* kb_text;
    /* La entrada del teclado, como en los chats de 3DS: el panel baja y sale
     * por abajo, luego el teclado sube con una frenada suave y los botones
     * Cancel / Send asoman al final; al cerrar, al revés. kb_t: 0..1. */
    int kb_anim;
    float kb_t;
} TpakOnline;
enum { TPAK_KB_ANIM_NONE=0, TPAK_KB_ANIM_PANEL_OUT=1, TPAK_KB_ANIM_KB_IN=2, TPAK_KB_ANIM_KB_OUT=3, TPAK_KB_ANIM_PANEL_IN=4 };
enum { TPAK_KB_PANEL_OUT_MS=110, TPAK_KB_IN_MS=260, TPAK_KB_OUT_MS=140, TPAK_KB_PANEL_IN_MS=200 };
enum { TPAK_ONLINE_TYPE=4, TPAK_ONLINE_LEAVE=5, TPAK_ONLINE_TOGGLE=6, TPAK_ONLINE_STICKER0=20, TPAK_ONLINE_KEY0=100 };
enum { TPAK_CHAT_TEXT=0, TPAK_CHAT_STICKERS=1, TPAK_CHAT_NONE=2 };
enum { TPAK_STK_P1=0xe85a4a, TPAK_STK_P2=0x4a9ae8 };   /* el filo de cada cuadro: P1 rojo, P2 azul */
enum { TPAK_STICKER_SHOW_MS=2500, TPAK_STICKER_MOVE_MS=220 };   /* en pantalla; lo que tarda en subir y en bajar */

/* ---- El teclado: QWERTY táctil en la pantalla inferior -------------------
 * Arriba lo último de la conversación y lo escrito (con los caracteres que
 * quedan). Las letras son la página principal, a la española (con la ñ);
 * 123 cambia a números y signos, ¿ y ¡ incluidos (y ABC vuelve). Shift, Del,
 * la tilde (á: la siguiente vocal la lleva; dos toques, ü), espacio y
 * Cancel / Send. Cada tecla: su rectángulo y un código (el carácter en
 * Latin-1, que se escribe en UTF-8, o una especial). */
enum { TPAK_KB_SHIFT=1, TPAK_KB_BACK=2, TPAK_KB_NUM=3, TPAK_KB_CANCEL=4, TPAK_KB_SEND=5, TPAK_KB_ACCENT=6, TPAK_KB_MAX=48 };
/* Un carácter Latin-1 en UTF-8 (lo que guardan los mensajes y dibuja pix_text). */
static int tpak_utf8(unsigned code,char* out) {
    if(code<0x80u){out[0]=(char)code;out[1]=0;return 1;}
    out[0]=(char)(0xC0u|(code>>6));out[1]=(char)(0x80u|(code&0x3Fu));out[2]=0;return 2;
}
/* La mayúscula de una minúscula Latin-1 (a-z, à-þ salvo ÷); el resto, igual. */
static unsigned tpak_upper(unsigned c) {
    if(c>='a'&&c<='z')return c-32u;
    if(c>=0xE0u&&c<=0xFEu&&c!=0xF7u)return c-32u;
    return c;
}
/* La vocal con la tilde pendiente (1 aguda, 2 diéresis); 0 si no la admite. */
/* La letra con la marca pendiente de la tecla del acento (`dead`: 1 aguda,
 * 2 grave, 3 circunflejo, 4 diéresis): á à â ä... para español, italiano,
 * francés y alemán; con la c, ç (cedilla) y con la s, ß, sea cual sea la
 * marca. 0 si esa letra no la lleva. */
enum { TPAK_KB_MARKS=5 };   /* nada, aguda, grave, circunflejo, diéresis */
static unsigned tpak_accented(unsigned c,int dead) {
    static const char vowels[]="aeiouAEIOU";
    static const unsigned char marked[4][10]={
        {0xE1,0xE9,0xED,0xF3,0xFA,0xC1,0xC9,0xCD,0xD3,0xDA},   /* á */
        {0xE0,0xE8,0xEC,0xF2,0xF9,0xC0,0xC8,0xCC,0xD2,0xD9},   /* à */
        {0xE2,0xEA,0xEE,0xF4,0xFB,0xC2,0xCA,0xCE,0xD4,0xDB},   /* â */
        {0xE4,0xEB,0xEF,0xF6,0xFC,0xC4,0xCB,0xCF,0xD6,0xDC},   /* ä */
    };
    if(dead<1||dead>4)return 0;
    if(c=='c')return 0xE7u;
    if(c=='C')return 0xC7u;
    if(c=='s'||c=='S')return 0xDFu;
    for(int i=0;vowels[i];++i)if((unsigned)vowels[i]==c)return marked[dead-1][i];
    return 0;
}
typedef struct { TpakRect r; int code; } TpakKey;
/* Mantener pulsada una letra: sus variantes en una tira encima, como en el
 * móvil (la letra sola, la primera). Latin-1; en mayúsculas si toca. */
enum { TPAK_KB_VAR_MAX=5, TPAK_KB_VAR_W=26, TPAK_KB_VAR_H=28, TPAK_KB_HOLD_MS=380 };
static int tpak_kb_variants(int code,bool caps,unsigned* out) {
    static const struct { char base; unsigned char v[TPAK_KB_VAR_MAX]; } t[]={
        {'a',{0xE1,0xE0,0xE2,0xE4,0}}, {'e',{0xE9,0xE8,0xEA,0xEB,0}}, {'i',{0xED,0xEC,0xEE,0xEF,0}},
        {'o',{0xF3,0xF2,0xF4,0xF6,0}}, {'u',{0xFA,0xF9,0xFB,0xFC,0}}, {'c',{0xE7,0,0,0,0}},
        {'s',{0xDF,0,0,0,0}}, {'n',{0xF1,0,0,0,0}},
    };
    for(unsigned i=0;i<sizeof(t)/sizeof(t[0]);++i) if(t[i].base==code) {
        int n=0; out[n++]=caps?(unsigned)code-32u:(unsigned)code;
        for(int k=0;k<TPAK_KB_VAR_MAX-1&&t[i].v[k];++k)out[n++]=caps&&t[i].v[k]!=0xDF?t[i].v[k]-32u:t[i].v[k];
        return n;
    }
    return 0;
}
/* La casilla k de la tira de n variantes sobre la tecla `key` (sin salirse de la pantalla). */
static TpakRect tpak_kb_variant_rect(TpakRect key,int n,int k) {
    const int w=n*TPAK_KB_VAR_W+(n-1)*2;
    int x=key.x+key.w/2-w/2; if(x<4)x=4; if(x+w>316)x=316-w;
    const TpakRect r={x+k*(TPAK_KB_VAR_W+2),key.y-TPAK_KB_VAR_H-4,TPAK_KB_VAR_W,TPAK_KB_VAR_H};
    return r;
}
/* Encima de las teclas, el campo de escribir a la izquierda y, a su
 * derecha, dos botones cuadrados: la flecha arriba (naranja) envía y la
 * flecha abajo (gris) cierra el teclado. Son teclas más (TPAK_KB_SEND y
 * TPAK_KB_CANCEL), las últimas de la lista. */
/* Todo con aire alrededor: 10 px a los lados y 7 abajo. */
enum { TPAK_KB_X0=10, TPAK_KB_KEYW=29, TPAK_KB_GAP=1, TPAK_KB_ROW=10*TPAK_KB_KEYW+9*TPAK_KB_GAP,
       TPAK_KB_KEYH=34, TPAK_KB_STEP=35, TPAK_KB_Y0=240-7-(4*TPAK_KB_STEP-1), TPAK_KB_TOP=TPAK_KB_Y0-34, TPAK_KB_BTN=30 };
static const TpakRect tpak_kb_field={TPAK_KB_X0,TPAK_KB_TOP,TPAK_KB_ROW-2*(TPAK_KB_BTN+3),TPAK_KB_BTN};
static const TpakRect tpak_kb_send_rect={TPAK_KB_X0+TPAK_KB_ROW-2*TPAK_KB_BTN-3,TPAK_KB_TOP,TPAK_KB_BTN,TPAK_KB_BTN},
                      tpak_kb_close_rect={TPAK_KB_X0+TPAK_KB_ROW-TPAK_KB_BTN,TPAK_KB_TOP,TPAK_KB_BTN,TPAK_KB_BTN};
static int tpak_kb_keys(bool num,TpakKey* k) {
    /* Compacto, como el de PictoChat: las teclas juntas (1 px entre ellas) y
     * pegado abajo del todo, para dejar arriba sitio a la conversación. */
    enum { X0=TPAK_KB_X0, W=TPAK_KB_KEYW, G=TPAK_KB_GAP, H=TPAK_KB_KEYH, Y0=TPAK_KB_Y0, STEP=TPAK_KB_STEP, ROW=TPAK_KB_ROW, WIDE=(ROW-7*(W+G)-G)/2 };
    int n=0;
    /* Latin-1: \xF1 ñ, \xBF ¿, \xA1 ¡. */
    const char* r0=num?"1234567890":"qwertyuiop";
    const char* r1=num?"-/:;()&@\xBF\xA1":"asdfghjkl\xF1";
    const char* r2=num?"\"'#+=*%":"zxcvbnm";
    for(int i=0;r0[i];++i)k[n++]=(TpakKey){{X0+i*(W+G),Y0,W,H},(unsigned char)r0[i]};
    for(int i=0;r1[i];++i)k[n++]=(TpakKey){{X0+i*(W+G),Y0+STEP,W,H},(unsigned char)r1[i]};
    k[n++]=(TpakKey){{X0,Y0+2*STEP,WIDE,H},num?'$':TPAK_KB_SHIFT};
    for(int i=0;r2[i];++i)k[n++]=(TpakKey){{X0+WIDE+G+i*(W+G),Y0+2*STEP,W,H},(unsigned char)r2[i]};
    k[n++]=(TpakKey){{X0+ROW-WIDE,Y0+2*STEP,WIDE,H},TPAK_KB_BACK};
    /* 123 o ABC, la tilde (en la página de signos, _), coma, espacio, punto, ? y ! */
    const int y3=Y0+3*STEP, space=ROW-(WIDE+G)-5*(W+G);
    int x=X0;
    k[n++]=(TpakKey){{x,y3,WIDE,H},TPAK_KB_NUM}; x+=WIDE+G;
    k[n++]=(TpakKey){{x,y3,W,H},num?'_':TPAK_KB_ACCENT}; x+=W+G;
    k[n++]=(TpakKey){{x,y3,W,H},','}; x+=W+G;
    k[n++]=(TpakKey){{x,y3,space-G,H},' '}; x+=space;
    k[n++]=(TpakKey){{x,y3,W,H},'.'}; x+=W+G;
    k[n++]=(TpakKey){{x,y3,W,H},'?'}; x+=W+G;
    k[n++]=(TpakKey){{x,y3,W,H},'!'};
    k[n++]=(TpakKey){tpak_kb_send_rect,TPAK_KB_SEND};
    k[n++]=(TpakKey){tpak_kb_close_rect,TPAK_KB_CANCEL};
    return n;
}
/* Arriba, sobre el fondo, con quién se juega y, a la derecha, el ping y Chat
 * ON/OFF; debajo la conversación, en un cuadro oscuro y sencillo, más
 * estrecho que la pantalla y centrado (tpak_online_box): tocarlo abre el
 * teclado. Abajo, pegado al borde, Leave, con la forma del botón
 * Enable / Disable de la pestaña Netplay. */
enum { TPAK_ONLINE_STRIP=50 };   /* el alto de la tira de arriba */
static const TpakRect tpak_online_box={34,TPAK_ONLINE_STRIP+8,252,128};
static const TpakRect tpak_toggle_rect={320-16-CHAT_ICON_SIZE,8,CHAT_ICON_SIZE,CHAT_ICON_SIZE};   /* el botón redondo del chat, apartado de los bordes */
static const TpakRect tpak_leave_rect={36,206,248,34};
enum { TPAK_CHAT_ME=0x6fa8ff };   /* el nombre propio en el chat, azul claro sobre el cuadro oscuro; el del otro, PG_ACCENT */
enum { TPAK_ONLINE_FILL=0x121212, TPAK_ONLINE_EDGE=0x4a4a4a, TPAK_KB_LIMIT=60 /* PS2_NET_CHAT_MAX, en bytes */, TPAK_KB_CHARS=16 };

/* Un mensaje tiene como mucho TPAK_KB_CHARS letras (una ñ o una á cuentan
 * una, aunque en UTF-8 ocupen dos bytes) y no pasa del campo a lo ancho,
 * hasta donde empieza el contador (casi nunca con 16 letras corrientes; con
 * muchas W, sí). tpak_kb_fits dice si un texto cabe; tpak_kb_left, cuántas
 * letras quedan. */
static unsigned tpak_kb_chars(const char* text) {
    unsigned n=0;
    for(const unsigned char* p=(const unsigned char*)text;*p;++p)if((*p&0xC0u)!=0x80u)++n;
    return n;
}
static int tpak_kb_room(void) { return tpak_kb_field.w-34-pix_width("00",1,1); }
static bool tpak_kb_fits(const char* text) { return strlen(text)<=TPAK_KB_LIMIT&&tpak_kb_chars(text)<=TPAK_KB_CHARS&&pix_width(text,1,1)<=tpak_kb_room(); }
static unsigned tpak_kb_left(const char* text) {
    const unsigned n=tpak_kb_chars(text);
    return n>=TPAK_KB_CHARS?0u:TPAK_KB_CHARS-n;
}
/* El chat de stickers: arriba, un cuadro por jugador (P1 a la izquierda, P2
 * a la derecha) donde aparece lo que envía; abajo, los 8 Psyduck en un
 * carrusel de 4 a la vista que se arrastra con el lápiz; tocar uno lo envía. */
enum { TPAK_STK_SLOT_Y=49, TPAK_STK_SLOT_W=94, TPAK_STK_SLOT_H=84,
       TPAK_STK_CELL_W=60, TPAK_STK_CELL_H=58, TPAK_STK_GAP=4,
       TPAK_STK_CAR_W=4*TPAK_STK_CELL_W+3*TPAK_STK_GAP, TPAK_STK_CAR_X=(320-TPAK_STK_CAR_W)/2, TPAK_STK_CAR_Y=138 };
static TpakRect tpak_sticker_slot(int k) {
    const TpakRect r={k?214-TPAK_STK_SLOT_W/2:106-TPAK_STK_SLOT_W/2,TPAK_STK_SLOT_Y,TPAK_STK_SLOT_W,TPAK_STK_SLOT_H};
    return r;
}
/* La tarjeta i del carrusel, ya desplazado (puede quedar fuera, a medias). */
static TpakRect tpak_sticker_cell(int i,float scroll) {
    const float pitch=(float)(TPAK_STK_CELL_W+TPAK_STK_GAP);
    const TpakRect r={TPAK_STK_CAR_X+(int)lroundf(((float)i-scroll)*pitch),TPAK_STK_CAR_Y,TPAK_STK_CELL_W,TPAK_STK_CELL_H};
    return r;
}
static bool tpak_in_sticker_carousel(int x,int y) { return x>=TPAK_STK_CAR_X&&x<TPAK_STK_CAR_X+TPAK_STK_CAR_W&&y>=TPAK_STK_CAR_Y&&y<TPAK_STK_CAR_Y+TPAK_STK_CELL_H; }
static int tpak_online_hit(const TpakOnline* o,int x,int y) {
    if(o->over||o->kb_anim)return -1;   /* la cuenta atrás o algo moviéndose: nada que tocar */
    if(o->kb_open) {
        TpakKey k[TPAK_KB_MAX]; const int n=tpak_kb_keys(o->kb_num,k);
        for(int i=0;i<n;++i)if(k[i].code&&tpak_in(k[i].r,x,y))return TPAK_ONLINE_KEY0+i;
        return -1;
    }
    if(o->chat_mode!=TPAK_CHAT_NONE&&tpak_in(tpak_toggle_rect,x,y))return TPAK_ONLINE_TOGGLE;
    if(o->chat_on&&o->chat_mode==TPAK_CHAT_STICKERS) {
        if(tpak_in_sticker_carousel(x,y))
            for(int i=0;i<PS2_STICKER_COUNT;++i)if(tpak_in(tpak_sticker_cell(i,o->sticker_scroll),x,y))return TPAK_ONLINE_STICKER0+i;
    } else if(o->chat_on&&o->chat_mode==TPAK_CHAT_TEXT&&tpak_in(tpak_online_box,x,y))return TPAK_ONLINE_TYPE;
    return tpak_in(tpak_leave_rect,x,y)?TPAK_ONLINE_LEAVE:-1;
}
/* Un marco oscuro con borde gris, como las cajas del boceto. */
static void tpak_online_frame(TpakRect r,int radius,uint32_t fill,uint32_t edge,int width) {
    pg_rbox(false,r.x,r.y,r.w,r.h,radius,edge);
    pg_rbox(false,r.x+width,r.y+width,r.w-2*width,r.h-2*width,radius-width,fill);
}
/* Cuatro barras verdes según el ping (las que no llegan, apagadas). */
static void tpak_ping_bars(int x,int y,unsigned ping) {
    const int level=ping<60?4:ping<120?3:ping<250?2:1;
    for(int k=0;k<4;++k){
        const int h=5+k*3;
        ui_box(false,x+k*5,y+14-h,3,h,k<level?PG_OK:0x2e2e2e);
    }
}
static int tpak_chat_wrap(int x,int y,int w,int lh,const char* who,uint32_t wc,const char* text,uint32_t tc,int ytop,bool draw);
/* Los botones de al lado del campo: un cuadrado redondeado con filo oscuro,
 * naranja con la flecha de subir (sobre una raya) para enviar, gris con la
 * flecha de bajar para cerrar; la flecha, blanca. Tocado, se aclara. */
static void tpak_kb_arrow_button(TpakRect r,bool send,unsigned glow) {
    const uint32_t face=tpak_mix(send?0xff8a0a:0x76767a,send?0xffc070:0xb0b0b4,glow/255.0f);
    if(glow)ui_round(false,r.x-2,r.y-2,r.w+4,r.h+4,9,send?PG_ACCENT:0x9a9a9a,glow*90u/255u);
    pg_rbox(false,r.x,r.y,r.w,r.h,8,0x1a1a1a);
    pg_rbox(false,r.x+2,r.y+2,r.w-4,r.h-4,6,face);
    const int cx=r.x+r.w/2;
    const uint32_t ink=0xffffff;
    if(send) {
        /* La punta (7 filas que se abren), el tallo y la raya de abajo. */
        const int top=r.y+6;
        for(int j=0;j<7;++j)ui_box(false,cx-1-j,top+j,2*j+2,1,ink);
        ui_box(false,cx-3,top+7,6,6,ink);
        ui_box(false,cx-6,top+15,12,3,ink);
    } else {
        /* El tallo arriba y la punta que se cierra hacia abajo. */
        const int top=r.y+7;
        ui_box(false,cx-3,top,6,7,ink);
        for(int j=0;j<8;++j)ui_box(false,cx-8+j,top+7+j,2*(8-j),1,ink);
    }
}
/* El teclado abierto: arriba lo último de la conversación y lo escrito; debajo
 * las teclas (la pulsada, iluminada). */
static void tpak_draw_keyboard(const TpakOnline* o,int dy,int dy_buttons) {
    ui_shift_y=dy;
    /* Lo último de la conversación (hasta tres líneas, lo más reciente abajo),
     * para no perder el hilo mientras se escribe. */
    {
        enum { KB_LH=17, KB_LINES=3, KB_Y0=TPAK_KB_TOP-3-3*17 };   /* tres líneas: así las teclas son más altas */
        char who[TPAK_CHAT_LINES][24];
        int first=o->lines,total=0;
        for(int i=o->lines-1;i>=0&&total<KB_LINES;--i) {
            if(o->sys[i])continue;
            snprintf(who[i],sizeof(who[0]),"%s: ",o->who[i]);
            total+=tpak_chat_wrap(12,0,296,KB_LH,who[i],0,o->text[i],0,0,false);
            first=i;
        }
        int y=KB_Y0+KB_LH*(KB_LINES-total);
        pix_clip_x0=10;pix_clip_x1=310;
        for(int i=first;i<o->lines;++i) {
            if(o->sys[i])continue;
            y+=KB_LH*tpak_chat_wrap(12,y,296,KB_LH,who[i],o->mine[i]?PG_TOP_DIM:PG_ACCENT,o->text[i],PG_TEXT,KB_Y0,true);
        }
        pix_clip_x0=0;pix_clip_x1=400;
    }
    /* Lo escrito, con el cursor y las letras que quedan (aproximadas): nunca pasa del contador. */
    {
        const TpakRect f=tpak_kb_field;
        tpak_online_frame(f,8,TPAK_ONLINE_FILL,PG_ACCENT,2);
        const char* t=o->kb_text?o->kb_text:"";
        const unsigned rest=tpak_kb_left(t);
        char left[12]; snprintf(left,sizeof(left),"%u",rest);
        const int ty=f.y+(f.h-pix_caps(1)+1)/2-1;
        pix_text(false,f.x+f.w-12,ty,left,rest<=3u?PG_WARN:0x6a6a6a,1,1,2);
        tpak_tr_raw=true; const int tw=pix_width(t,1,1),tx=f.x+12; tpak_tr_raw=false;
        pix_clip_x0=f.x+6;pix_clip_x1=f.x+14+tpak_kb_room();
        if(t[0]){tpak_tr_raw=true;pix_text(false,tx,ty,t,PG_TEXT,1,1,0);tpak_tr_raw=false;}   /* lo escrito, sin traducir */
        else pix_text(false,f.x+12,ty,"Type message...",0x5a5a5a,1,1,0);
        pix_clip_x0=0;pix_clip_x1=400;
        if((o->ms/500u)%2u==0)ui_box(false,(t[0]?tx+tw:f.x+12)+1,f.y+6,2,f.h-12,PG_ACCENT);
    }
    TpakKey k[TPAK_KB_MAX]; const int n=tpak_kb_keys(o->kb_num,k);
    for(int i=0;i<n;++i) {
        const TpakRect r=k[i].r; const int code=k[i].code;
        if(!code)continue;
        const bool p=o->pressed==TPAK_ONLINE_KEY0+i;
        ui_shift_y=code==TPAK_KB_SEND||code==TPAK_KB_CANCEL?dy_buttons:dy;
        if(code==TPAK_KB_SEND||code==TPAK_KB_CANCEL){tpak_kb_arrow_button(r,code==TPAK_KB_SEND,p?o->press_glow:0u);continue;}
        const bool send=false,on=(code==TPAK_KB_SHIFT&&o->kb_shift)||(code==TPAK_KB_ACCENT&&o->kb_dead);
        /* La tecla tocada se enciende en naranja claro, con un halo, y se
         * apaga suave; Shift y la tilde activos, con el filo y la letra naranjas. */
        const unsigned glow=p?o->press_glow:0u;
        const uint32_t base=send?PG_ACCENT:on?0x3a2a1e:0x1c1c1c;
        const uint32_t fill=tpak_mix(base,send?0xffd0a0:0xffa060,glow/255.0f);
        const uint32_t edge=tpak_mix(send||on?PG_ACCENT:TPAK_ONLINE_EDGE,0xffe0c0,glow/255.0f);
        if(glow)ui_round(false,r.x-2,r.y-2,r.w+4,r.h+4,6,PG_ACCENT,glow*90u/255u);
        tpak_online_frame(r,4,fill,edge,1);
        char label[8];
        const char* l=label;
        const bool caps=o->kb_shift&&!o->kb_num;
        switch(code) {
        case TPAK_KB_SHIFT: case TPAK_KB_BACK: l=""; break;   /* iconos: así caben en todos los idiomas */
        case TPAK_KB_NUM: l=o->kb_num?"ABC":"123"; break;
        case ' ': l="space"; break;
        case TPAK_KB_ACCENT: {   /* la a con la marca pendiente (sin ninguna, la aguda de muestra) */
            static const unsigned lower[5]={0xE1,0xE1,0xE0,0xE2,0xE4},upper[5]={0xC1,0xC1,0xC0,0xC2,0xC4};
            const int d=o->kb_dead>=0&&o->kb_dead<5?o->kb_dead:0;
            tpak_utf8(caps?upper[d]:lower[d],label); break;
        }
        default: tpak_utf8(caps?tpak_upper((unsigned)code):(unsigned)code,label); break;
        }
        const bool word=(code<32&&code!=TPAK_KB_ACCENT)||code==' ';
        const uint32_t ink=send?TPAK_BG:on?PG_ACCENT:word?PG_TEXT_DIM:PG_TEXT;
        const uint32_t c=glow>110u?tpak_mix(ink,TPAK_BG,glow/255.0f):ink;
        const int cx=r.x+r.w/2,cy=r.y+r.h/2;
        if(code==TPAK_KB_SHIFT) {   /* la flecha hacia arriba de las mayúsculas */
            pg_triangle(false,cx,cy-2,6,-2,c);
            ui_box(false,cx-2,cy+1,5,5,c);
        } else if(code==TPAK_KB_BACK) {   /* borrar: la flecha hacia la izquierda */
            pg_triangle(false,cx-4,cy,6,-1,c);
            ui_box(false,cx-2,cy-2,9,5,c);
        } else pix_text_fit(false,cx,r.y-1,r.h,l,c,1,r.w-4);
    }
    /* La tira de variantes de la letra mantenida: encima de todo, la elegida en naranja. */
    if(o->kb_hold_key>=0&&o->kb_hold_key<n) {
        unsigned var[TPAK_KB_VAR_MAX];
        const int nv=tpak_kb_variants(k[o->kb_hold_key].code,o->kb_shift&&!o->kb_num,var);
        if(nv) {
            const TpakRect f=tpak_kb_variant_rect(k[o->kb_hold_key].r,nv,0),l2=tpak_kb_variant_rect(k[o->kb_hold_key].r,nv,nv-1);
            ui_shift_y=dy;
            pg_rbox(false,f.x-4,f.y-4,l2.x+l2.w-f.x+8,f.h+8,8,PG_ACCENT);
            pg_rbox(false,f.x-3,f.y-3,l2.x+l2.w-f.x+6,f.h+6,7,0x161616);
            for(int v=0;v<nv;++v) {
                const TpakRect r=tpak_kb_variant_rect(k[o->kb_hold_key].r,nv,v);
                const bool sel=v==o->kb_hold_sel;
                if(sel)pg_rbox(false,r.x,r.y,r.w,r.h,5,PG_ACCENT);
                char t[4]; tpak_utf8(var[v],t);
                const int old_raw=tpak_tr_raw; tpak_tr_raw=1;
                pix_text_fit(false,r.x+r.w/2,r.y-1,r.h,t,sel?TPAK_BG:PG_TEXT,1,r.w-2);
                tpak_tr_raw=old_raw;
            }
        }
    }
    ui_shift_y=0;
}
/* Un mensaje con salto de línea por palabras dentro de w: el nombre (si lo
 * hay) en su color y el texto detrás. Devuelve cuántas líneas ocupa; con
 * draw, lo dibuja desde y (lo que queda por encima de ytop no se dibuja). */
static int tpak_chat_wrap_raw(int x,int y,int w,int lh,const char* who,uint32_t wc,const char* text,uint32_t tc,int ytop,bool draw) {
    int lines=1,cx=0;
    const int space=pix_width(" ",1,1);
    if(who&&who[0]){ if(draw&&y>=ytop)pix_text(false,x,y,who,wc,1,1,0); cx=pix_width(who,1,1); }
    for(const char* p=text;*p;) {
        const char* e=p; while(*e&&*e!=' ')++e;
        char word[96]; int len=(int)(e-p); if(len>(int)sizeof(word)-1)len=(int)sizeof(word)-1;
        memcpy(word,p,(size_t)len); word[len]=0;
        const int ww=pix_width(word,1,1);
        if(cx>0&&cx+ww>w){ ++lines; y+=lh; cx=0; }
        if(draw&&y>=ytop&&len)pix_text(false,x+cx,y,word,tc,1,1,0);
        cx+=ww;
        while(*e==' '){ cx+=space; ++e; }
        p=e;
    }
    return lines;
}
/* Los mensajes del chat se dibujan tal cual (tpak_tr_raw): los escribe la gente. */
static int tpak_chat_wrap(int x,int y,int w,int lh,const char* who,uint32_t wc,const char* text,uint32_t tc,int ytop,bool draw) {
    tpak_tr_raw=true;
    const int n=tpak_chat_wrap_raw(x,y,w,lh,who,wc,text,tc,ytop,draw);
    tpak_tr_raw=false;
    return n;
}
static void tpak_draw_panel(const TpakOnline* o);
/* La tira de arriba (nombre, ping y botón del chat) no baja con el panel:
 * al abrir el teclado sube y sale por arriba, y al cerrarlo vuelve a bajar.
 * Lo que se mueve (negativo, hacia arriba). */
static int tpak_strip_dy=0;
enum { TPAK_STRIP_OUT=TPAK_ONLINE_STRIP+6 };
static float tpak_ease_in(float t) { if(t<=0.0f)return 0.0f; if(t>=1.0f)return 1.0f; return t*t; }
/* Los stickers: los dos cuadros (el filo de cada jugador: P1 rojo, P2 azul;
 * más grueso mientras tienen sticker) y el carrusel recortado a su ancho,
 * con una flecha a cada lado si quedan más. Lo enviado entra en su cuadro
 * subiendo un poco y se va a los 2,5 s (efímero). Chat apagado: todo apagado. */
/* Un sticker recortado a lo ancho entre x0 y x1 (el carrusel y los cuadros)
 * y, a lo alto, por encima de y1 (al subir, no asoma bajo el cuadro). */
static int tpak_sticker_y1=240;
static void tpak_sticker_blit(int x,int y,int n,const unsigned char* rgba,unsigned alpha,int x0,int x1) {
    for(int j=0;j<n;++j)for(int i=0;i<n;++i) {
        if(x+i<x0||x+i>=x1||y+j>=tpak_sticker_y1)continue;
        const unsigned char* p=rgba+4*(j*n+i);
        if(p[3])ui_blend_pixel(false,x+i,y+j,((uint32_t)p[0]<<16)|((uint32_t)p[1]<<8)|p[2],p[3]*alpha/255u);
    }
}
/* El saludo de Hola y de Adiós (los dos primeros), en el idioma del juego:
 * arriba a la derecha de la tarjeta, en blanco con un filo oscuro para que
 * se lea sobre el dibujo. `font` 0 en el carrusel y 1 en los cuadros. */
static void tpak_sticker_caption(TpakRect r,int sticker,unsigned font,unsigned alpha) {
    /* en, es, fr, de, it (PS2_LANG_*). */
    static const char* const words[5][2]={{"Hi!","Bye!"},{"¡Hola!","¡Adiós!"},{"Salut !","À plus !"},{"Hallo!","Tschüss!"},{"Ciao!","Addio!"}};
    if(sticker<0||sticker>1||alpha<128u)return;
    const char* const w=words[tpak_game_lang>=0&&tpak_game_lang<5?tpak_game_lang:0][sticker];
    const int old_raw=tpak_tr_raw; tpak_tr_raw=1;   /* ya traducido: que pix_text no lo busque */
    const int x=r.x+r.w-(font?7:5),y=r.y+(font?8:5);
    for(int dy=-1;dy<=1;++dy)for(int dx=-1;dx<=1;++dx)if(dx||dy)pix_text(false,x+dx,y+dy,w,0x3a2414,font,1,2);
    pix_text(false,x,y,w,0xffffff,font,1,2);
    tpak_tr_raw=old_raw;
}
static void tpak_draw_stickers(const TpakOnline* o) {
    const bool on=o->chat_on;
    {   /* El nombre del otro (arriba, en la tira), subrayado con el color de
         * su cuadro y unido a él: se ve sin palabras cuál es el de cada uno. */
        const int k=o->me_slot?0:1;
        const TpakRect r=tpak_sticker_slot(k);
        const uint32_t c=on?(k?TPAK_STK_P2:TPAK_STK_P1):TPAK_ONLINE_EDGE;
        pix_clip_x0=8;pix_clip_x1=tpak_toggle_rect.x-70;
        const int nw=pix_width(o->peer?o->peer:"",5,1);
        pix_clip_x0=0;pix_clip_x1=400;
        const int x0=13,x1=r.x+r.w/2,uy=(TPAK_ONLINE_STRIP-(int)pix_glyphs[5]['A'-32].height)/2+2+(int)pix_glyphs[5]['A'-32].height+3;
        const int xe=x0+nw>x1?x0+nw:x1;
        ui_box(false,x0,uy,xe-x0,2,c);
        ui_box(false,x1-1,uy,2,r.y-uy,c);
    }
    for(int k=0;k<2;++k) {
        const TpakRect r=tpak_sticker_slot(k);
        const int st=o->slot_sticker[k];
        const bool has=on&&st>=0&&st<PS2_STICKER_COUNT&&o->slot_ms[k]<TPAK_STICKER_SHOW_MS;
        const uint32_t edge=k?TPAK_STK_P2:TPAK_STK_P1;
        tpak_online_frame(r,8,TPAK_ONLINE_FILL,on?edge:TPAK_ONLINE_EDGE,has?3:2);
        if(has) {
            /* Sube desde abajo del cuadro hasta su sitio y, al acabar su
             * tiempo, baja por el mismo camino hasta desaparecer (recortado
             * al cuadro: no asoma por debajo). Si llega otro igual, vuelve a
             * subir y se nota que es nuevo. */
            const unsigned t=o->slot_ms[k],M=TPAK_STICKER_MOVE_MS;
            float hide=0.0f;
            if(t<M)hide=1.0f-tpak_ease((float)t/(float)M);
            else if(t+M>TPAK_STICKER_SHOW_MS){const float u=(float)(t+M-TPAK_STICKER_SHOW_MS)/(float)M;hide=u*u;}
            const int rise=(int)lroundf(hide*(float)(PS2_STICKER_BIG+3));
            tpak_sticker_y1=r.y+r.h-3;
            tpak_sticker_blit(r.x+(r.w-PS2_STICKER_BIG)/2,r.y+r.h-PS2_STICKER_BIG-3+rise,PS2_STICKER_BIG,ps2_sticker_big[st],255u,r.x+3,r.x+r.w-3);
            tpak_sticker_y1=240;
            /* El saludo, con el dibujo; solo mientras cabe entero dentro del cuadro. */
            if(r.y+8+rise+(int)pix_glyphs[1]['A'-32].height<r.y+r.h-3)tpak_sticker_caption((TpakRect){r.x,r.y+rise,r.w,r.h},st,1,255u);
        }
    }
    /* El carrusel, recortado a su franja. */
    const int x0=TPAK_STK_CAR_X,x1=TPAK_STK_CAR_X+TPAK_STK_CAR_W;
    for(int i=0;i<PS2_STICKER_COUNT;++i) {
        TpakRect r=tpak_sticker_cell(i,o->sticker_scroll);
        if(r.x+r.w<=x0||r.x>=x1)continue;
        const bool pr=on&&o->pressed==TPAK_ONLINE_STICKER0+i;
        const int dy=pr?1:0;
        /* Las tarjetas a medias: se recortan al borde del carrusel. */
        const int cx0=r.x<x0?x0:r.x,cx1=r.x+r.w>x1?x1:r.x+r.w;
        if(r.x>=x0&&r.x+r.w<=x1)tpak_online_frame((TpakRect){r.x,r.y+dy,r.w,r.h},8,pr?0x2a2a2a:TPAK_ONLINE_FILL,pr?PG_ACCENT:TPAK_ONLINE_EDGE,pr?2:1);
        else ui_box(false,cx0,r.y+1,cx1-cx0,r.h-2,TPAK_ONLINE_FILL);
        const unsigned sa=!on?70u:o->sticker_locked?110u:255u;
        tpak_sticker_blit(r.x+(r.w-PS2_STICKER_SMALL)/2,r.y+(r.h-PS2_STICKER_SMALL)/2+dy,PS2_STICKER_SMALL,ps2_sticker_small[i],sa,cx0,cx1);
        pix_clip_x0=cx0;pix_clip_x1=cx1;
        tpak_sticker_caption((TpakRect){r.x,r.y+dy,r.w,r.h},i,0,sa);
        pix_clip_x0=0;pix_clip_x1=400;
    }
    if(on&&o->sticker_scroll>0.05f)pg_triangle(false,TPAK_STK_CAR_X-8,TPAK_STK_CAR_Y+TPAK_STK_CELL_H/2,4,-1,PG_TEXT_DIM);
    if(on&&o->sticker_scroll<(float)(PS2_STICKER_COUNT-4)-0.05f)pg_triangle(false,TPAK_STK_CAR_X+TPAK_STK_CAR_W+8,TPAK_STK_CAR_Y+TPAK_STK_CELL_H/2,4,1,PG_TEXT_DIM);
    if(!on){
        const int cx=160,cy=TPAK_STK_CAR_Y+TPAK_STK_CELL_H/2,tw=pix_width("Chat is off.",1,1)+24;
        pg_rbox(false,cx-tw/2,cy-14,tw,28,14,0x101010);
        pix_text(false,cx,cy-pix_caps(1)/2-1,"Chat is off.",PG_TEXT,1,1,1);
    }
}
static void tpak_draw_online(const TpakOnline* o) {
    tpak_draw_bg(false);
    const float t=o->kb_t;
    if(o->over){tpak_draw_panel(o);return;}
    switch(o->kb_anim) {
    case TPAK_KB_ANIM_PANEL_OUT:
        tpak_strip_dy=-(int)(TPAK_STRIP_OUT*tpak_ease(t)); ui_shift_y=(int)(240.0f*tpak_ease_in(t)); tpak_draw_panel(o); break;
    case TPAK_KB_ANIM_KB_IN: {
        /* Las teclas suben en el primer 70 %; Cancel / Send asoman después. */
        const float tk=t/0.7f,tb=(t-0.45f)/0.55f;
        const int dy=(int)(240.0f*(1.0f-tpak_ease(tk)));
        tpak_draw_keyboard(o,dy,dy+(int)(40.0f*(1.0f-tpak_ease(tb))));
        break;
    }
    case TPAK_KB_ANIM_KB_OUT: { const int dy=(int)(240.0f*tpak_ease_in(t)); tpak_draw_keyboard(o,dy,dy); break; }
    case TPAK_KB_ANIM_PANEL_IN:
        tpak_strip_dy=-(int)(TPAK_STRIP_OUT*(1.0f-tpak_ease(t))); ui_shift_y=(int)(240.0f*(1.0f-tpak_ease(t))); tpak_draw_panel(o); break;
    default: if(o->kb_open)tpak_draw_keyboard(o,0,0); else tpak_draw_panel(o); break;
    }
    ui_shift_y=0; tpak_strip_dy=0;
}
static void tpak_draw_panel(const TpakOnline* o) {
    /* La tira de arriba: el nombre del otro y, en sesión, el ping (o el aviso
     * de desincronización) junto al interruptor del chat. */
    const int body_dy=ui_shift_y;
    ui_shift_y=tpak_strip_dy;
    {
        enum { H=TPAK_ONLINE_STRIP };
        pix_clip_x0=8;pix_clip_x1=o->over?312:tpak_toggle_rect.x-70;
        /* Acabada la sesión, aquí va lo que pasó ("GOLD left the room"); en rojo si se perdió la conexión. */
        static const char* const ended[5]={"","You left the room","Player left the room","Connection lost","Session ended"};
        char head[128];
        if(o->over==2)snprintf(head,sizeof(head),tpak_tr("%s left the room"),o->peer?o->peer:"Player");
        else snprintf(head,sizeof(head),"%s",o->over>0&&o->over<5?ended[o->over]:o->peer?o->peer:"");
        pix_text(false,13,(H-(int)pix_glyphs[5]['A'-32].height)/2+2,head,o->over==3?PG_WARN:PG_TEXT,5,1,0);
        pix_clip_x0=0;pix_clip_x1=400;
        if(!o->over) {
            /* La conexión: el icono de señal (como en la sala de espera, por
             * el ping) o, desincronizados, el aviso en rojo. */
            int lw;
            if(o->desync) {
                pix_text(false,tpak_toggle_rect.x-10,(H-(int)pix_glyphs[1]['A'-32].height)/2+2,"OUT OF SYNC",PG_WARN,1,1,2);
                lw=pix_width("OUT OF SYNC",1,1);
            } else {
                tpak_signal_icon_big(false,tpak_toggle_rect.x-10-28,(H-28)/2+1,o->signal);
                lw=28;
            }
            /* Guardando en la SD: la rueda pequeña a la izquierda, sin tapar el chat. */
            if(o->saving)tpak_spinner(false,tpak_toggle_rect.x-10-lw-16,H/2+1,7,o->ms);
        }
    }
    ui_shift_y=body_dy;
    if(!o->over&&o->chat_mode==TPAK_CHAT_STICKERS){tpak_draw_stickers(o);goto buttons;}
    /* La conversación, en letra clara sobre un cuadro oscuro como el de escribir. */
    /* Tocado (abre el teclado), con el filo naranja. */
    tpak_online_frame(tpak_online_box,10,o->pressed==TPAK_ONLINE_TYPE?0x1c1c1c:TPAK_ONLINE_FILL,o->pressed==TPAK_ONLINE_TYPE?PG_ACCENT:TPAK_ONLINE_EDGE,o->pressed==TPAK_ONLINE_TYPE?2:1);
    const TpakRect b={tpak_online_box.x+6,tpak_online_box.y+6,tpak_online_box.w-12,tpak_online_box.h-12};
    if(o->over) {
        /* La partida no sigue sin el otro: el juego vuelve solo al menú del port. */
        char why[128]; snprintf(why,sizeof(why),tpak_tr("The game will restart in %d"),o->restart_in>0?o->restart_in:1);
        if(o->over==4) {   /* el motivo encima, en dos líneas */
            pix_text(false,b.x+b.w/2,b.y+b.h/2-34,"The GB Tower isn't",PG_WARN,1,1,1);
            pix_text(false,b.x+b.w/2,b.y+b.h/2-17,"available online.",PG_WARN,1,1,1);
            pix_text(false,b.x+b.w/2,b.y+b.h/2+8,why,PG_TEXT,1,1,1);
        } else pix_text(false,b.x+b.w/2,b.y+b.h/2-8,why,PG_TEXT,1,1,1);   /* sola, en el centro del cuadro */
        pix_clip_x0=0;pix_clip_x1=400;
        return;
    }
    if(!o->chat_on||o->chat_mode==TPAK_CHAT_NONE) pix_text(false,b.x+b.w/2,b.y+b.h/2-8,o->chat_mode==TPAK_CHAT_NONE?"This room has no chat.":"Chat is off.",PG_TEXT_DIM,1,1,1);
    else {
        /* Solo los mensajes (sin avisos de la sala), y solo enteros: desde el
         * último hacia atrás, los que quepan; el que quedaría cortado por
         * arriba no se dibuja. */
        enum { LH=17 };
        const int x=b.x+6,w=b.w-12,ytop=b.y+2;
        /* Al pie del cuadro, si el otro ha apagado su chat: que no verá los mensajes. */
        int note_h=0;
        if(o->peer_chat_off) {
            enum { NOTE_LH=14 };
            char note[256]; snprintf(note,sizeof(note),tpak_tr("%s turned the chat off and won't see your messages."),o->peer&&o->peer[0]?o->peer:tpak_tr("The other player"));
            const int nl_=pix_paragraph_n(false,x,0,w,NOTE_LH,3,note,0,0,0);   /* cuántas líneas ocupa */
            note_h=nl_*NOTE_LH+6;
            pix_paragraph(false,x,b.y+b.h-note_h+3,w,NOTE_LH,3,note,PG_WARN,0);
        }
        const int room=b.h-6-note_h;
        char who[TPAK_CHAT_LINES][24]; int high[TPAK_CHAT_LINES];
        int total=0,first=o->lines;
        for(int i=o->lines-1;i>=0;--i) {
            high[i]=0;
            if(o->sys[i])continue;
            snprintf(who[i],sizeof(who[0]),"%s: ",o->who[i]);
            high[i]=LH*tpak_chat_wrap(x,0,w,LH,who[i],0,o->text[i],0,0,false);
            if(total+high[i]>room&&total>0)break;
            total+=high[i]; first=i;
        }
        /* Sin mensajes todavía: una invitación, en el centro. */
        if(!total&&!o->peer_chat_off)pix_text(false,b.x+b.w/2,b.y+b.h/2-8,"Tap here to say hi!",PG_TEXT,1,1,1);
        int y=b.y+b.h-4-note_h-total;
        pix_clip_x0=b.x+3;pix_clip_x1=b.x+b.w-3;
        for(int i=first;i<o->lines;++i) {
            if(o->sys[i])continue;
            tpak_chat_wrap(x,y,w,LH,who[i],o->mine[i]?TPAK_CHAT_ME:PG_ACCENT,o->text[i],PG_TEXT,ytop,true);
            y+=high[i];
        }
        pix_clip_x0=0;pix_clip_x1=400;
    }
buttons:
    /* El botón del chat, en la tira: el globo con la cara si está encendido,
     * la X roja si está apagado; al tocarlo baja un píxel. Sin chat en la
     * sala, no hay botón. */
    if(o->chat_mode!=TPAK_CHAT_NONE) {
        const TpakRect t=tpak_toggle_rect;
        ui_shift_y=tpak_strip_dy;
        ui_image_rgba(false,t.x,t.y+(o->pressed==TPAK_ONLINE_TOGGLE?1:0),CHAT_ICON_SIZE,CHAT_ICON_SIZE,o->chat_on?chat_icon_on_rgba:chat_icon_off_rgba,255u);
        ui_shift_y=body_dy;
    }
    /* Leave, pegado al borde de abajo como Enable / Disable en Netplay: solo
     * las esquinas de arriba redondeadas, gris con un degradado y la palabra
     * oscura; al tocarlo se aclara. Armado (el primer toque), rojo: "Tap again". */
    {
        const TpakRect b=tpak_leave_rect;
        const bool pressed=o->pressed==TPAK_ONLINE_LEAVE;
        const int dy=pressed?1:0;
        enum { R=14 };
        const bool armed=o->leave_armed;
        pg_rbox(false,b.x,b.y+dy,b.w,b.h+R,R,armed?0x7a2a22:0x5a5a5a);
        const uint32_t hi=armed?(pressed?0xff9a8a:0xf06a5a):(pressed?0xd0d0d0:0x9c9c9c);
        const uint32_t lo=armed?(pressed?0xc04a3a:0x9a3226):(pressed?0x8a8a8a:0x5a5a5a);
        pg_rbox(false,b.x+1,b.y+dy+1,b.w-2,b.h+R,R-1,hi);
        for(int j=R;j<b.h;++j)ui_box(false,b.x+1,b.y+dy+j,b.w-2,1,tpak_mix(hi,lo,(float)(j-R)/(float)(b.h-R)));
        pix_text(false,b.x+b.w/2,b.y+dy+(b.h-pix_caps(5)+1)/2,armed?"Tap again":"Leave",0x101010,5,1,1);
    }
}
