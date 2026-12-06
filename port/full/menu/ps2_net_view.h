/* La pestaña Netplay del menú (ps2_tpak_view.h la incluye): una sucesión
 * de pantallas sobre negro, con poco texto, en el estilo del Pokégear.
 *
 *   Inicio    abajo solo ROOMS (salas del servidor), HOST (crear) y JOIN (por
 *             IP); arriba NETPLAY y los controles.
 *   Rooms     arriba la lista (3 a la vista); abajo la elegida y JOIN ROOM.
 *   Create    nombre, tipo (público, privado o local) y contraseña.
 *   Direct    la IP y el puerto del anfitrión local.
 *   Joining   el invitado conectando: los pasos, con su marca.
 *   Lobby     ya conectados (o el anfitrión esperando): P1 y P2, cada uno
 *             marca READY y la partida empieza con los dos listos.
 * Abajo de cada pantalla, los controles (A, B, X, Y), que también se tocan.
 * ps2_tpak_menu_3ds.c llena la instantánea (TpakView) y atiende los controles. */

/* ---- Geometría (también para los toques) ---------------------------------- */

/* Centradas: en horizontal (8 px a cada lado) y entre las pestañas y el botón. */
static TpakRect tpak_net_card_rect(int i) { TpakRect r={8+i*103,70,98,98}; return r; }
/* "Enable" / "Disable" (la red), bajo las tarjetas. */
static const TpakRect tpak_connect_net_rect={36,206,248,34};
/* Los submenús no llevan pestañas: empiezan arriba del todo. */
/* Create room: cuatro filas en un marco como el de la lista de salas, centrado
 * entre la franja de arriba y la de abajo; a la derecha de cada una, su caja. */
enum { TPAK_CREATE_ROW_Y=40, TPAK_CREATE_ROW_H=37 };
static TpakRect tpak_create_row(int k) { TpakRect r={22,TPAK_CREATE_ROW_Y+k*TPAK_CREATE_ROW_H,276,TPAK_CREATE_ROW_H}; return r; }
static TpakRect tpak_create_box(int k) { TpakRect r={111,TPAK_CREATE_ROW_Y+k*TPAK_CREATE_ROW_H+4,178,28}; return r; }
/* Direct connect: lo mismo con dos filas (ADDRESS y PORT). */
enum { TPAK_DIRECT_ROW_Y=78 };
static TpakRect tpak_direct_row(int k) { TpakRect r={22,TPAK_DIRECT_ROW_Y+k*TPAK_CREATE_ROW_H,276,TPAK_CREATE_ROW_H}; return r; }
static TpakRect tpak_direct_box(int k) { TpakRect r={111,TPAK_DIRECT_ROW_Y+k*TPAK_CREATE_ROW_H+6,178,28}; return r; }
/* Los botones de TYPE (tres) o de CHAT (dos) dentro de su caja: tocar uno lo elige. */
static int tpak_create_pill_count(int row) { return row==TPAK_CREATE_CHAT?2:3; }
static TpakRect tpak_create_pill_rect(int row,int k) {
    const TpakRect b=tpak_create_box(row);
    const int n=tpak_create_pill_count(row),sw=(b.w-2*(n-1))/n;
    TpakRect r={b.x+k*(sw+2),b.y,sw,b.h};
    return r;
}
/* Rooms: la lista abajo (3 a la vista, se tocan para entrar); los datos de la
 * elegida, arriba. */
/* Como la lista de salas de PictoChat (en oscuro): una franja arriba con la
 * frase, cuatro salas seguidas en un marco, el cursor de cuatro esquinas y
 * abajo dos botones, Go back y Join. */
enum { TPAK_ROOM_ROWS=4, TPAK_ROOM_ROW_Y=38, TPAK_ROOM_ROW_H=38, TPAK_ROOM_ROW_STEP=38 };
static TpakRect tpak_room_row_rect(int k) { TpakRect r={22,TPAK_ROOM_ROW_Y+k*TPAK_ROOM_ROW_STEP,276,TPAK_ROOM_ROW_H}; return r; }
static const TpakRect tpak_room_back_rect={12,208,140,26},tpak_room_join_rect={168,208,140,26};
static int tpak_rooms_first(const TpakView* v) {
    int first=v->room_sel-1;
    if(first>v->room_count-TPAK_ROOM_ROWS)first=v->room_count-TPAK_ROOM_ROWS;
    return first<0?0:first;
}
static TpakRect tpak_net_button_rect(const TpakView* v) {
    TpakRect r={16,154,288,32};
    if(v->net_phase==TPAK_PHASE_LOBBY)r.y=158;
    else if(v->net_screen==TPAK_NET_ROOMS)r.y=162;
    else if(v->net_screen==TPAK_NET_DIRECT)r.y=114;
    return r;
}
enum { TPAK_HINT_Y_BOTTOM=214, TPAK_HINT_Y_TOP=216 };
static bool tpak_net_busy(const TpakView* v) { return v->net_state==TPAK_NET_PREPARING||v->net_state==TPAK_NET_WAITING||v->net_state==TPAK_NET_CONNECTED; }
static const TpakRoom* tpak_room_sel(const TpakView* v) {
    return v->room_count>0&&v->room_sel>=0&&v->room_sel<v->room_count?&v->rooms[v->room_sel]:NULL;
}
static bool tpak_room_joinable(const TpakRoom* r) { return r&&!r->full&&!r->other_game; }

/* ---- Controles al pie: "A:Join|X:Private|B:Back" ---------------------------- */

typedef struct { char key; const char* label; int x,w; } TpakHint;
static int tpak_hint_parse(const char* spec,TpakHint* out,int max,int cx,int* total) {
    static char buf[256]; snprintf(buf,sizeof(buf),"%s",spec);
    int n=0,w=0;
    for(char* p=strtok(buf,"|");p&&n<max;p=strtok(NULL,"|")) {
        out[n].key=p[0]; out[n].label=p+2;
        out[n].w=15+5+pix_width(out[n].label,1,1);
        w+=out[n].w+(n?14:0); ++n;
    }
    int x=cx-w/2;
    for(int i=0;i<n;++i){out[i].x=x;x+=out[i].w+14;}
    if(total)*total=w;
    return n;
}
/* Una máscara alfa (ps2_net_icons.h) teñida de un color. */
static void tpak_mask(bool top,int x,int y,int size,const unsigned char* mask,uint32_t c) {
    for(int j=0;j<size;++j)for(int i=0;i<size;++i) {
        const unsigned a=mask[j*size+i];
        if(a)ui_blend_pixel(top,x+i,y+j,c,a);
    }
}
/* El botón de la 3DS: A y B con su icono (un círculo fino con la letra); X e
 * Y, dibujados igual. */
static void tpak_button_glyph_ink(bool top,int x,int y,char key,uint32_t ink) {
    if(key=='A'){tpak_mask(top,x,y,PS2_NET_ICON_BUTTON_A_SIZE,ps2_net_icon_button_a,ink);return;}
    if(key=='B'){tpak_mask(top,x,y,PS2_NET_ICON_BUTTON_B_SIZE,ps2_net_icon_button_b,ink);return;}
    if(key=='X'){tpak_mask(top,x,y,PS2_NET_ICON_BUTTON_X_SIZE,ps2_net_icon_button_x,ink);return;}
    if(key=='Y'){tpak_mask(top,x,y,PS2_NET_ICON_BUTTON_Y_SIZE,ps2_net_icon_button_y,ink);return;}
    pg_rring(top,x,y,15,15,7,1,ink);
    const char k[2]={key,0};
    pix_text(top,x+8,y+(15-pix_caps(0)+1)/2,k,ink,0,1,1);
}
static void tpak_button_glyph(bool top,int x,int y,char key) { tpak_button_glyph_ink(top,x,y,key,PG_TEXT); }
static void tpak_hints(bool top,int cx,int y,const char* spec) {
    TpakHint h[5]; const int n=tpak_hint_parse(spec,h,5,cx,NULL);
    for(int i=0;i<n;++i) {
        tpak_button_glyph(top,h[i].x,y-1,h[i].key);
        /* La letra mediana: la pequeña, escalada (Azahar), juntaba los trazos. */
        pix_text(top,h[i].x+20,y+(15-pix_caps(1)+1)/2-1,h[i].label,PG_TEXT,1,1,0);
    }
}
static char tpak_hint_hit(const char* spec,int cx,int y0,int x,int y) {
    if(y<y0-6||y>=y0+20)return 0;
    TpakHint h[5]; const int n=tpak_hint_parse(spec,h,5,cx,NULL);
    for(int i=0;i<n;++i)if(x>=h[i].x-4&&x<h[i].x+h[i].w+4)return h[i].key;
    return 0;
}
/* Los controles de abajo de cada pantalla. */
static const char* tpak_net_bottom_hints(const TpakView* v) {
    if(v->net_phase==TPAK_PHASE_JOINING)return "";   /* entrando: la sala de espera, con Leave */
    if(v->net_phase==TPAK_PHASE_LOBBY)return "";   /* Leave y Ready son botones, como Go back y Confirm */
    switch(v->net_screen) {
    case TPAK_NET_HOME: return "";   /* arriba */
    case TPAK_NET_ROOMS: return "";   /* Go back y Join son botones */
    case TPAK_NET_CREATE: return "";  /* Go back y Confirm, igual */
    default: return "";               /* Direct: Go back y Confirm */
    }
}
static const char* tpak_rooms_top_hints="X:Private|Y:Refresh";

/* Un texto en partes separadas por un punto pequeño ("4 ROOMS · 5 PLAYERS"). */
static void tpak_dotted(bool top,int cx,int y,const char* const* parts,int n,uint32_t c,unsigned font) {
    int w=0; for(int i=0;i<n;++i)w+=pix_width(parts[i],font,1)+(i?13:0);
    int x=cx-w/2;
    const int dy=y+pix_caps(font)/2;
    for(int i=0;i<n;++i) {
        if(i){ui_box(top,x+5,dy,3,3,c);x+=13;}
        pix_text(top,x,y,parts[i],c,font,1,0); x+=pix_width(parts[i],font,1);
    }
}

static int tpak_net_hit(const TpakView* v,int x,int y) {
    const char key=tpak_hint_hit(tpak_net_bottom_hints(v),160,TPAK_HINT_Y_BOTTOM,x,y);
    if(key)return TPAK_ID_NET_HINT+(key=='A'?0:key=='B'?1:key=='X'?2:3);
    if(v->net_phase==TPAK_PHASE_JOINING)return tpak_in(tpak_room_back_rect,x,y)?TPAK_ID_NET_HINT+1:0;   /* Leave cancela */
    if(v->net_phase==TPAK_PHASE_LOBBY) {
        if(tpak_in(tpak_room_back_rect,x,y))return TPAK_ID_NET_HINT+1;
        return v->peer_present&&!v->me_ready&&v->net_state==TPAK_NET_CONNECTED&&tpak_in(tpak_room_join_rect,x,y)?TPAK_ID_NET_BUTTON:0;
    }
    switch(v->net_screen) {
    case TPAK_NET_HOME:
        if(tpak_in(tpak_connect_net_rect,x,y))return TPAK_ID_NET_BUTTON;
        if(!v->net_online)return 0;
        for(int i=0;i<3;++i)if(tpak_in(tpak_net_card_rect(i),x,y))return TPAK_ID_NET_ROW0+i;
        return 0;
    case TPAK_NET_ROOMS:
        if(tpak_in(tpak_room_back_rect,x,y))return TPAK_ID_NET_HINT+1;
        if(tpak_in(tpak_room_join_rect,x,y))return TPAK_ID_NET_BUTTON;
        if(v->room_info)return 0;   /* la ficha tapa la lista */
        for(int k=0,first=tpak_rooms_first(v);k<TPAK_ROOM_ROWS&&first+k<v->room_count;++k)
            if(tpak_in(tpak_room_row_rect(k),x,y))return TPAK_ID_NET_ROOM0+first+k;
        return 0;
    case TPAK_NET_CREATE:
        if(tpak_in(tpak_room_back_rect,x,y))return TPAK_ID_NET_HINT+1;
        if(tpak_in(tpak_room_join_rect,x,y))return TPAK_ID_NET_BUTTON;
        for(int k=0;k<3;++k)if(tpak_in(tpak_create_pill_rect(TPAK_CREATE_TYPE,k),x,y))return TPAK_ID_NET_TYPE0+k;
        for(int k=0;k<2;++k)if(tpak_in(tpak_create_pill_rect(TPAK_CREATE_CHAT,k),x,y))return TPAK_ID_NET_CHAT0+k;
        for(int i=0;i<TPAK_CREATE_BUTTON;++i)if(tpak_in(tpak_create_row(i),x,y))return TPAK_ID_NET_ROW0+i;
        return 0;
    case TPAK_NET_DIRECT:
        if(tpak_in(tpak_room_back_rect,x,y))return TPAK_ID_NET_HINT+1;
        if(tpak_in(tpak_room_join_rect,x,y))return TPAK_ID_NET_BUTTON;
        for(int i=0;i<TPAK_DIRECT_BUTTON;++i)if(tpak_in(tpak_direct_row(i),x,y))return TPAK_ID_NET_ROW0+i;
        return 0;
    }
    if(tpak_in(tpak_net_button_rect(v),x,y))return TPAK_ID_NET_BUTTON;
    return 0;
}

/* ---- Piezas ------------------------------------------------------------------ */

/* Un candado pequeño. */
static void tpak_lock_icon(bool top,int x,int y,uint32_t c,uint32_t face) {
    pg_rring(top,x+1,y,7,8,3,2,c);
    pg_rbox(top,x,y+4,9,7,1,c);
    ui_box(top,x+4,y+6,1,3,face);
}
/* Un icono genérico de usuario: cabeza y hombros. */
static void tpak_user_icon(int cx,int cy,uint32_t c) {
    pg_rbox(false,cx-9,cy-16,18,18,9,c);
    pg_rbox(false,cx-16,cy+5,32,16,8,c);
}
/* Una marca de hecho (verde), en curso (puntos que giran) o pendiente. */
/* El mismo paso en la ventana blanca de arriba: la palomita verde oscura, la
 * rueda con puntos grises claros y el círculo pendiente en gris. */
static void tpak_step_icon_top(int cx,int cy,int state,unsigned ms) {
    if(state==2) {
        for(int i=0;i<4;++i)ui_box(true,cx-6+i,cy-1+i,2,2,WIN_OK);
        for(int i=0;i<7;++i)ui_box(true,cx-2+i,cy+2-i,2,2,WIN_OK);
        return;
    }
    if(state==1) {
        const int lit=(int)((ms/120u)%8u);
        static const signed char px[8]={0,5,7,5,0,-5,-7,-5},py[8]={-7,-5,0,5,7,5,0,-5};
        for(int i=0;i<8;++i)pg_rbox(true,cx+px[i]-1,cy+py[i]-1,3,3,1,i==lit?PG_ACCENT:0xc0c0c0);
        return;
    }
    pg_rring(true,cx-6,cy-6,12,12,6,1,0xa0a0a0);
}
static void tpak_step_icon(int cx,int cy,int state,unsigned ms) {
    if(state==2) {   /* hecho: una palomita */
        for(int i=0;i<4;++i)ui_box(false,cx-6+i,cy-1+i,2,2,PG_OK);
        for(int i=0;i<7;++i)ui_box(false,cx-2+i,cy+2-i,2,2,PG_OK);
        return;
    }
    if(state==1) {   /* en curso: ocho puntos, uno encendido que gira */
        const int lit=(int)((ms/120u)%8u);
        static const signed char px[8]={0,5,7,5,0,-5,-7,-5},py[8]={-7,-5,0,5,7,5,0,-5};
        for(int i=0;i<8;++i)pg_rbox(false,cx+px[i]-1,cy+py[i]-1,3,3,1,i==lit?PG_ACCENT:PG_BODY_HI);
        return;
    }
    pg_rring(false,cx-6,cy-6,12,12,6,1,PG_TEXT_DIM);
}
static void tpak_spinner_top(int cx,int cy,unsigned ms) {
    const int lit=(int)((ms/120u)%8u);
    static const signed char px[8]={0,11,16,11,0,-11,-16,-11},py[8]={-16,-11,0,11,16,11,0,-11};
    for(int i=0;i<8;++i)pg_rbox(true,cx+px[i]-3,cy+py[i]-3,6,6,3,i==lit?PG_ACCENT:i==(lit+7)%8?PG_TEXT_DIM:PG_BODY_HI);
}
/* El botón ancho: naranja si se puede usar; si no, solo el contorno. */
static void tpak_net_button(const TpakView* v,const char* label,bool enabled,bool focused) {
    const TpakRect r=tpak_net_button_rect(v);
    const int dy=v->pressed==TPAK_ID_NET_BUTTON&&enabled?1:0;
    if(focused&&enabled)pg_rbox(false,r.x-2,r.y-2+dy,r.w+4,r.h+4,10,PG_TEXT);
    if(enabled)pg_rbox(false,r.x,r.y+dy,r.w,r.h,8,PG_ACCENT);
    else pg_rring(false,r.x,r.y,r.w,r.h,8,1,PG_BODY_HI);
    pix_text(false,r.x+r.w/2,r.y+dy+(r.h-pix_caps(5)+1)/2,label,enabled?TPAK_BG:PG_TOP_DIM,5,1,1);
}
/* Una fila con su campo: la etiqueta y, a la derecha, una caja con el valor. */
/* Una caja con el degradado de PictoChat (más clara arriba) y su filo. */
static void tpak_grad_box(int x,int y,int w,int h,int r,uint32_t top,uint32_t bottom,uint32_t edge) {
    pg_rbox(false,x,y,w,h,r,edge);
    pg_rbox(false,x+1,y+1,w-2,h-2,r-1,top);
    pg_rbox(false,x+1,y+h-1-2*r,w-2,2*r,r-1,bottom);
    for(int j=r;j<h-r;++j)ui_box(false,x+1,y+j,w-2,1,tpak_mix(top,bottom,(float)(j-r)/(float)(h-2*r)));
}
/* El estado de una sala: verde esperando, rojo llena, gris de otro juego. */
static uint32_t tpak_room_dot(const TpakRoom* r) { return r->other_game?PG_TEXT_DIM:r->full?PG_WARN:PG_OK; }
static const char* const tpak_room_types[3]={"Public","Private","Local"};
static const char* const tpak_chat_modes[2]={"Text","Stickers"};
static const char* const tpak_lang_names[5]={"English","Español","Français","Deutsch","Italiano"};
static const char* tpak_lang_name(int l) { return l>=0&&l<5?tpak_lang_names[l]:"?"; }
/* Por qué no se puede entrar en una sala (NULL si se puede). */
static const char* tpak_room_why_not(const TpakRoom* r,char* out,size_t size) {
    if(r->full)return "This room is full.";
    if(r->other_language){(void)out;(void)size;return "This room plays in another language.";}
    if(r->other_game)return "This room uses another ROM or port version.";
    return NULL;
}
/* La ficha de una sala (Rooms, con A): el porqué no se puede entrar, en
 * una línea si cabe (no2 vacío) o partido por el espacio más cercano a la
 * mitad; y dónde va, ya subida (siempre del mismo tamaño). También para el
 * táctil: tocar fuera la cierra. */
static const char* tpak_room_card_why(const TpakRoom* sel,char no1[64],char no2[64]) {
    char why[160]; const char* no=tpak_room_why_not(sel,why,sizeof(why));
    no1[0]=no2[0]=0;
    if(no) {
        const char* t=tpak_tr(no);
        if(pix_width(t,0,1)>232-28) {
            const int n=(int)strlen(t);int cut=-1;
            for(int i=0;i<n;++i)if(t[i]==' '&&(cut<0||abs(i-n/2)<abs(cut-n/2)))cut=i;
            if(cut>0&&cut<63&&n-cut-1<63){memcpy(no1,t,(size_t)cut);no1[cut]=0;strcpy(no2,t+cut+1);}
        }
    }
    return no;
}
static TpakRect tpak_room_card_rect(const TpakRoom* sel) {
    (void)sel;   /* todas iguales: cuatro filas y sitio para dos líneas debajo */
    const int h=132;
    const TpakRect r={44,44+(144-h)/2,232,h};
    return r;
}
/* Los indicadores de señal (port/tools/net_icons/signal_0..3.png): 0 barras
 * en rojo, 1 en amarillo, 2 y 3 en verde. */
static int tpak_signal_level(unsigned ping) { return ping<80?3:ping<150?2:ping<250?1:0; }
static void tpak_rgba_icon(bool top,int x,int y,int size,const unsigned char* rgba) {
    for(int j=0;j<size;++j)for(int i=0;i<size;++i) {
        const unsigned char* p=rgba+4*(j*size+i);
        if(p[3])ui_blend_pixel(top,x+i,y+j,(uint32_t)p[0]<<16|(uint32_t)p[1]<<8|p[2],p[3]);
    }
}
/* El icono de 20 px a `dst` px, con muestreo bilineal (las barras de señal, más grandes). */
static void tpak_rgba_icon_scaled(bool top,int x,int y,int size,int dst,const unsigned char* rgba) {
    for(int j=0;j<dst;++j)for(int i=0;i<dst;++i) {
        const float u=((float)i+0.5f)*(float)size/(float)dst-0.5f,v=((float)j+0.5f)*(float)size/(float)dst-0.5f;
        int iu=(int)floorf(u),iv=(int)floorf(v); const float fu=u-(float)iu,fv=v-(float)iv;
        float acc[4]={0,0,0,0};
        for(int k=0;k<4;++k) {
            int sx=iu+(k&1),sy=iv+(k>>1); if(sx<0)sx=0; if(sy<0)sy=0; if(sx>=size)sx=size-1; if(sy>=size)sy=size-1;
            const float w=((k&1)?fu:1.0f-fu)*((k>>1)?fv:1.0f-fv);
            const unsigned char* p=rgba+4*(sy*size+sx);
            acc[0]+=p[0]*p[3]*w; acc[1]+=p[1]*p[3]*w; acc[2]+=p[2]*p[3]*w; acc[3]+=p[3]*w;
        }
        if(acc[3]<1.0f)continue;
        ui_blend_pixel(top,x+i,y+j,(uint32_t)(acc[0]/acc[3])<<16|(uint32_t)(acc[1]/acc[3])<<8|(uint32_t)(acc[2]/acc[3]),(unsigned)(acc[3]+0.5f));
    }
}
/* Las barras de señal grandes (28 px), en la tira de la partida y en la sala de espera. */
static void tpak_signal_icon_big(bool top,int x,int y,int level) {
    static const unsigned char* const s20[4]={ps2_net_signal20_0,ps2_net_signal20_1,ps2_net_signal20_2,ps2_net_signal20_3};
    tpak_rgba_icon_scaled(top,x,y,20,28,s20[level&3]);
}
static void tpak_signal_icon(bool top,int x,int y,int level,bool big) {
    static const unsigned char* const s20[4]={ps2_net_signal20_0,ps2_net_signal20_1,ps2_net_signal20_2,ps2_net_signal20_3};
    static const unsigned char* const s16[4]={ps2_net_signal16_0,ps2_net_signal16_1,ps2_net_signal16_2,ps2_net_signal16_3};
    tpak_rgba_icon(top,x,y,big?20:16,big?s20[level&3]:s16[level&3]);
}
/* El ping como señal (16 px), con su lo alto en y. */
static void tpak_signal_bars(bool top,int x,int y,unsigned ping) { tpak_signal_icon(top,x,y-2,tpak_signal_level(ping),false); }

/* ---- Mensaje pasajero (avisos) --------------------------------------------------- */

static const char* tpak_net_prompt(const TpakView* v,char* out,size_t size) {
    (void)out;(void)size;
    if(v->status&&v->status[0])return v->status;
    return "";
}

/* ---- Pantalla inferior ---------------------------------------------------------- */

/* ---- Animaciones -------------------------------------------------------------- */

/* El mismo suavizado para todo: rápido al principio, se posa al final. */
static float tpak_ease(float t) { if(t<=0.0f)return 0.0f; if(t>=1.0f)return 1.0f; const float u=1.0f-t; return 1.0f-u*u*u; }
enum { TPAK_ENTER_MS=180, TPAK_CASCADE_MS=160, TPAK_CASCADE_STEP=40, TPAK_CASCADE_DX=28, TPAK_LOADING_MS=450 };
/* Las tarjetas del inicio, como en el boceto: gris con un degradado suave
 * (más claro arriba) y un filo gris; la elegida, marrón anaranjado con el
 * borde naranja. */
enum { TPAK_CARD_ORANGE=0xf59a2c };
/* f: cuánto tiene el foco (0..1, al pasar de una a otra); glow: el brillo
 * blanco del borde al recibirlo, que se apaga enseguida. */
/* lift: pulsada, el relleno se aclara (el destello antes de actuar). */
static void tpak_card_lit(int x,int y,int w,int h,float f,float glow,float lift) {
    enum { R=10 };
    const uint32_t edge=tpak_mix(tpak_mix(0x3a3a3a,TPAK_CARD_ORANGE,f),0xffffff,glow);
    /* De un solo color: el degradado de antes salía a franjas en la pantalla
     * de 16 bits de la 3DS. */
    const uint32_t fill=tpak_mix(tpak_mix(0x222222,0x43280e,f),0x7a5230,lift);
    const int bw=f>=0.5f?2:1;
    pg_rbox(false,x,y,w,h,R,edge);
    pg_rbox(false,x+bw,y+bw,w-2*bw,h-2*bw,R-bw,fill);
}
static void tpak_card_mix(int x,int y,int w,int h,float f,float glow) { tpak_card_lit(x,y,w,h,f,glow,0.0f); }
static void tpak_card(int x,int y,int w,int h,bool focus) { tpak_card_mix(x,y,w,h,focus?1.0f:0.0f,0.0f); }
static void tpak_lift_fade_dir(int y0,int y1,float hide,int dir);
#define tpak_lift_fade(y0,y1,hide) tpak_lift_fade_dir(y0,y1,hide,1)
static void tpak_net_draw_home(const TpakView* v) {
    static const char* const titles[3]={"ROOMS","HOST","JOIN"};
    for(int i=0;i<3;++i) {
        const TpakRect r=tpak_net_card_rect(i);
        /* Sin red, apagadas: gris, sin foco y sin naranja. */
        const bool on=v->net_online;
        /* Con el cursor en las pestañas, nada de la página está elegido. */
        const bool focus=on&&v->focus!=TPAK_ID_NET&&v->net_focus==i,pressed=on&&v->pressed==TPAK_ID_NET_ROW0+i;
        const int dy=pressed?1:0;
        /* El foco pasa de una tarjeta a otra con un brillo breve. */
        const float ct=tpak_ease(v->card_t);
        const float f=focus?ct:(on&&i==v->card_prev?1.0f-ct:0.0f);
        tpak_card_lit(r.x,r.y+dy,r.w,r.h,pressed?1.0f:f,pressed?0.55f:focus?(1.0f-ct)*0.7f:0.0f,pressed?0.6f:0.0f);
        static const unsigned char* const icons[3]={ps2_net_icon_rooms,ps2_net_icon_host,ps2_net_icon_join};
        /* El icono grande y el nombre (de gris a naranja al conectar); la descripción va arriba. */
        const float o=tpak_ease(v->online_t),lit=on?o:1.0f-o;
        tpak_mask(false,r.x+r.w/2-PS2_NET_ICON_ROOMS_SIZE/2,r.y+14+dy,PS2_NET_ICON_ROOMS_SIZE,icons[i],tpak_mix(0x6a6a6a,TPAK_CARD_ORANGE,lit));
        {   /* el nombre; si no cabe en la letra grande (alemán, francés), en la normal */
            const unsigned tf=pix_width(titles[i],5,1)<=r.w-6?5u:1u;
            pix_text(false,r.x+r.w/2,r.y+68+dy+(tf==5u?0:(pix_caps(5)-pix_caps(1))/2),titles[i],tpak_mix(0x8a8a8a,PG_TEXT,lit),tf,1,1);
        }
    }
    /* El botón de la red, pegado al borde de abajo como el de la lista de
     * amigos de la 3DS: solo las esquinas de arriba redondeadas (las de abajo
     * quedan fuera de la pantalla). */
    /* Las pestañas suben al irse y bajan al volver; las tarjetas suben al
     * irse y, al volver, suben desde abajo como la barra. */
    tpak_lift_fade(0,44,v->net_content_hide);
    tpak_lift_fade_dir(44,200,v->net_content_hide,v->net_content_rise?-1:1);
    TpakRect b=tpak_connect_net_rect;
    b.y+=(int)lroundf(v->net_band_hide*(float)(240-b.y));   /* entra y sale por abajo */
    const bool bfocus=v->focus!=TPAK_ID_NET&&v->net_focus==TPAK_NET_FOCUS_BUTTON,bpressed=v->pressed==TPAK_ID_NET_BUTTON;
    const int dy=bpressed?1:0;
    enum { R=14 };
    if(bfocus)pg_rbox(false,b.x-2,b.y-2+dy,b.w+4,b.h+R+4,R+2,TPAK_CARD_ORANGE);
    pg_rbox(false,b.x,b.y+dy,b.w,b.h+R,R,0x5a5a5a);
    const uint32_t hi=bpressed?0xd0d0d0:0x9c9c9c,lo=bpressed?0x8a8a8a:0x5a5a5a;   /* pulsado: se ilumina */
    pg_rbox(false,b.x+1,b.y+dy+1,b.w-2,b.h+R,R-1,hi);
    for(int j=R;j<b.h;++j)ui_box(false,b.x+1,b.y+dy+j,b.w-2,1,tpak_mix(hi,lo,(float)(j-R)/(float)(b.h-R)));
    pix_text(false,b.x+b.w/2,b.y+dy+(b.h-pix_caps(5)+1)/2,v->net_online?"Disable":"Enable",0x101010,5,1,1);
}
/* Un muñeco pequeño (jugadores de la sala). */
static void tpak_person_icon(int x,int y,uint32_t c) {
    pg_rbox(false,x+2,y,6,6,3,c);
    pg_rbox(false,x,y+7,10,6,3,c);
}
/* El indicador de cada sala, como en PictoChat: la señal con el servidor si
 * se puede entrar; sin barras (rojo) si está llena o es de otro juego. */
static void tpak_room_signal(int x,int y,const TpakRoom* r,unsigned ping) {
    tpak_signal_icon(false,x,y,tpak_room_joinable(r)?tpak_signal_level(ping):0,true);
}
/* Las franjas de arriba y abajo de la lista, con el degradado de PictoChat. */
static void tpak_band(int y,int h) {
    for(int j=0;j<h;++j)ui_box(false,0,y+j,320,1,tpak_mix(0x3a3a3a,0x161616,(float)j/(float)(h-1)));
}
static void tpak_footer_button(TpakRect r,char key,const char* label,bool pressed,bool enabled,bool focused) {
    const int dy=pressed?1:0;
    if(focused&&enabled)pg_rbox(false,r.x-2,r.y-2+dy,r.w+4,r.h+4,8,PG_ACCENT);
    pg_rbox(false,r.x,r.y+dy,r.w,r.h,6,PG_BODY_HI);
    pg_rbox(false,r.x+1,r.y+dy+1,r.w-2,r.h-2,5,pressed?0x5a5a5a:0x262626);   /* pulsado: se ilumina */
    const int w=15+6+pix_width(label,1,1),x=r.x+(r.w-w)/2;
    tpak_button_glyph_ink(false,x,r.y+dy+(r.h-15)/2,key,enabled?PG_TEXT:PG_TEXT_DIM);   /* apagado, el icono sigue ahí, en gris */
    pix_text(false,x+21,r.y+dy+(r.h-pix_caps(1)+1)/2-1,label,enabled?PG_TEXT:PG_TEXT_DIM,1,1,0);
}
/* Lo dibujado en las filas [y0,y1) de la pantalla inferior se desplaza
 * `hide`*10 píxeles (dir 1: hacia arriba; -1: hacia abajo) y se funde con el
 * fondo, que no se mueve ni se oscurece: un píxel que es fondo en su origen
 * deja el fondo de su destino. Sobre lo ya dibujado; se recorre en el sentido
 * que no pisa lo que aún falta por leer. */
static void tpak_lift_fade_dir(int y0,int y1,float hide,int dir) {
    if(hide<=0.0f)return;
    if(hide>1.0f)hide=1.0f;
    const int dy=(int)lroundf(hide*10.0f)*dir;
    const unsigned keep=(unsigned)((1.0f-hide)*256.0f);
    for(int x=0;x<320;++x)for(int k=0;k<y1-y0;++k) {
        const int y=dir>0?y0+k:y1-1-k;
        uint8_t* d=ui_at(false,x,y);
        uint8_t bg[3],from[3]; tpak_bg_bgr(x,y,bg);
        if(y+dy>=y1||y+dy<y0||!keep){d[0]=bg[0];d[1]=bg[1];d[2]=bg[2];continue;}
        const uint8_t* s=ui_at(false,x,y+dy);
        tpak_bg_bgr(x,y+dy,from);
        if(s[0]==from[0]&&s[1]==from[1]&&s[2]==from[2]){d[0]=bg[0];d[1]=bg[1];d[2]=bg[2];continue;}
        for(int c=0;c<3;++c)d[c]=(uint8_t)((s[c]*keep+bg[c]*(256u-keep))>>8);
    }
}
/* La franja de abajo con Go back y el botón de A; entra y sale por abajo. */
static void tpak_footer(const TpakView* v,const char* label,bool enabled,bool focused) {
    const int oy=(int)lroundf(v->net_band_hide*41.0f);
    TpakRect b=tpak_room_back_rect,j=tpak_room_join_rect; b.y+=oy; j.y+=oy;
    tpak_band(200+oy,40); ui_box(false,0,200+oy,320,1,PG_BODY_HI);
    tpak_footer_button(b,'B',"Go back",v->pressed==TPAK_ID_NET_HINT+1,true,v->net_focus==TPAK_NET_FOCUS_BACK);
    tpak_footer_button(j,'A',label,v->pressed==TPAK_ID_NET_BUTTON,enabled,focused);
}
static void tpak_net_draw_rooms(const TpakView* v) {
    /* La franja de abajo y la ficha se dibujan al final; la de arriba, con la
     * frase, entra y sale por arriba. */
    const int ty=-(int)lroundf(v->net_band_hide*29.0f);
    /* Sin salas, el marco de la lista vacío (sin texto: el refresco
     * automático no hace parpadear nada). "Loading rooms..." solo al entrar,
     * el primer momento, mientras llegan los datos. */
    const bool entering=v->net_enter_ms<TPAK_LOADING_MS;
    if(entering||!v->room_count) {
        const TpakRect f=tpak_room_row_rect(0);
        pg_rbox(false,f.x-1,f.y-1,f.w+2,TPAK_ROOM_ROWS*TPAK_ROOM_ROW_STEP+2,4,PG_BODY_HI);
        for(int k=0;k<TPAK_ROOM_ROWS;++k) {
            const TpakRect rr=tpak_room_row_rect(k);
            ui_box(false,rr.x,rr.y,rr.w,rr.h-1,0x1c1c1c);
        }
    } else {
        const int first=tpak_rooms_first(v),n=v->room_count-first<TPAK_ROOM_ROWS?v->room_count-first:TPAK_ROOM_ROWS;
        /* El marco entero de la lista, con sus cuatro filas vacías, y encima
         * las salas que haya, seguidas, con un hilo entre ellas. */
        const TpakRect f=tpak_room_row_rect(0);
        pg_rbox(false,f.x-1,f.y-1,f.w+2,TPAK_ROOM_ROWS*TPAK_ROOM_ROW_STEP+2,4,PG_BODY_HI);
        for(int k=n;k<TPAK_ROOM_ROWS;++k) {
            const TpakRect rr=tpak_room_row_rect(k);
            ui_box(false,rr.x,rr.y,rr.w,rr.h-1,0x1c1c1c);
        }
        for(int k=0;k<n;++k) {
            const int i=first+k; const TpakRoom* r=&v->rooms[i];
            /* Al entrar, las salas llegan una tras otra desde la derecha. */
            TpakRect rr=tpak_room_row_rect(k);
            const float ck=tpak_ease(((float)v->net_enter_ms-(float)TPAK_LOADING_MS-(float)(TPAK_CASCADE_STEP*k))/(float)TPAK_CASCADE_MS);
            rr.x+=(int)lroundf((1.0f-ck)*TPAK_CASCADE_DX);
            const bool sel=i==v->room_sel,pressed=v->pressed==TPAK_ID_NET_ROOM0+i;
            ui_box(false,rr.x,rr.y,rr.w,rr.h-1,pressed?0x553a22:sel?0x2a2a2a:0x1c1c1c);   /* pulsada: naranja oscuro */
            const int ty=rr.y+(rr.h-pix_caps(1))/2-1;
            pix_clip_x0=rr.x+12;pix_clip_x1=rr.x+rr.w-118;
            pix_text(false,rr.x+14,ty,r->name,r->other_game?PG_TEXT_DIM:PG_TEXT,1,1,0);
            pix_clip_x0=0;pix_clip_x1=400;
            /* Jugadores en su cajita, el candado y el indicador. */
            /* La cajita de jugadores, con el degradado de PictoChat (más clara arriba). */
            enum { BH=22 };
            const int bx=rr.x+rr.w-110,by=rr.y+(rr.h-BH)/2;
            pg_rbox(false,bx,by,62,BH,4,PG_BODY_HI);
            pg_rbox(false,bx+1,by+1,60,BH-2,3,0x3a3a3a);
            pg_rbox(false,bx+1,by+BH-8,60,7,3,0x121212);
            for(int j=3;j<BH-4;++j)ui_box(false,bx+1,by+j,60,1,tpak_mix(0x3a3a3a,0x121212,(float)(j-3)/(float)(BH-7)));
            tpak_person_icon(bx+8,by+5,PG_TEXT_DIM);
            char pl[8]; snprintf(pl,sizeof(pl),"%d/2",r->players);
            pix_text(false,bx+54,by+(BH-pix_caps(1))/2-1,pl,PG_TEXT,1,1,2);
            if(r->locked)tpak_lock_icon(false,bx-16,by+5,PG_TEXT_DIM,sel?0x2a2a2a:0x1c1c1c);
            tpak_room_signal(rr.x+rr.w-34,rr.y+(rr.h-20)/2,r,v->ping_ms);
        }
        /* El cursor: cuatro esquinas naranjas alrededor de la elegida. */
        const float kc=v->room_cursor-(float)first;
        if(kc>-1.0f&&kc<(float)n&&v->room_info_t<=0.0f) {
            const TpakRect r0=tpak_room_row_rect(0);
            const int ry=r0.y+(int)lroundf(kc*TPAK_ROOM_ROW_STEP);
            const int x0=r0.x-5,y0=ry-4,x1=r0.x+r0.w+4,y1=ry+r0.h+2;
            for(int c=0;c<4;++c) {
                ui_box(false,c&1?x1-9:x0,c&2?y1-2:y0,10,3,PG_ACCENT);
                ui_box(false,c&1?x1-2:x0,c&2?y1-9:y0,3,10,PG_ACCENT);
            }
        }
        if(first>0)pg_triangle(false,310,TPAK_ROOM_ROW_Y+8,4,-2,PG_TEXT_DIM);
        if(first+TPAK_ROOM_ROWS<v->room_count)pg_triangle(false,310,TPAK_ROOM_ROW_Y+TPAK_ROOM_ROWS*TPAK_ROOM_ROW_STEP-10,4,2,PG_TEXT_DIM);
    }
    /* A: la ficha de la sala, encima de la lista (B la cierra, A otra vez entra). */
    const TpakRoom* sel=tpak_room_sel(v);
    if(v->room_info_t>0.0f&&sel) {
        {   /* La lista, oscurecida debajo de la ficha (los botones de abajo, no). */
            const unsigned keep=256u-(unsigned)lroundf(tpak_ease(v->room_info_t)*140.0f);
            for(int y=29;y<200;++y)for(int x=0;x<320;++x) {
                uint8_t* d=ui_at(false,x,y);
                d[0]=(uint8_t)(d[0]*keep>>8);d[1]=(uint8_t)(d[1]*keep>>8);d[2]=(uint8_t)(d[2]*keep>>8);
            }
        }
        /* Sube desde abajo al abrirse y baja al cerrarse. Compacta y centrada
         * donde estaba la lista; un poco más alta si hay que decir por qué no se puede entrar. */
        char no1[64],no2[64]; const char* no=tpak_room_card_why(sel,no1,no2);
        /* Cuadrada y sin el nombre (la sala ya se ve elegida en la lista). */
        const TpakRect card=tpak_room_card_rect(sel);
        const int x=card.x,w=card.w,h=card.h,y=card.y+(int)lroundf((1.0f-tpak_ease(v->room_info_t))*36.0f);
        ui_box(false,x-1,y-1,w+2,h+2,PG_ACCENT);
        ui_box(false,x,y,w,h,0x161616);
        const char* labels[4]={"HOSTED BY","PASSWORD","LANGUAGE","CHAT"};
        const char* values[4]={sel->host,sel->locked?"Yes":"No",tpak_lang_name(sel->language),tpak_chat_modes[sel->chat==1?1:0]};
        int ry=y+12;
        for(int i=0;i<4;++i,ry+=20) {
            pix_text(false,x+14,ry,labels[i],PG_TEXT_DIM,1,1,0);
            pix_text(false,x+w-14,ry,values[i],i==2&&sel->other_language?PG_WARN:PG_TEXT,1,1,2);
        }
        /* Debajo, en el hueco de dos líneas: por qué no se puede entrar (en
         * letra pequeña, en una o dos líneas) o, si se puede, "Join?". */
        const int lh=(int)pix_glyphs[0]['A'-32].height,area=lh*2+3;
        if(!no)pix_text(false,x+w/2,ry+4+(area-pix_caps(1))/2,"Join?",PG_TEXT,1,1,1);
        else if(!no2[0])pix_text(false,x+w/2,ry+4+(area-lh)/2,no,PG_WARN,0,1,1);
        else {
            pix_text(false,x+w/2,ry+4,no1,PG_WARN,0,1,1);
            pix_text(false,x+w/2,ry+4+lh+3,no2,PG_WARN,0,1,1);
        }
    }
    tpak_lift_fade(29,200,v->net_content_hide);
    /* Las franjas, encima de la lista mientras se deslizan. */
    tpak_band(ty,28); ui_box(false,0,28+ty,320,1,PG_BODY_HI);
    pix_text(false,160,ty+(28-pix_caps(1))/2,"Choose a room to join",PG_TEXT,1,1,1);
    tpak_footer(v,"Join",tpak_room_joinable(sel),false);
}
static void tpak_form_label(TpakRect r,const char* label,bool enabled) {
    pix_text(false,r.x+10,r.y+(r.h-pix_caps(0)+1)/2-1,label,enabled?PG_TOP_DIM:0x5a5a5a,0,1,0);
}
/* La caja del valor; apagada, solo su contorno. */
static void tpak_form_value(TpakRect b,const char* value,bool enabled,uint32_t ink) {
    if(enabled)tpak_grad_box(b.x,b.y,b.w,b.h,6,0x3a3a3a,0x121212,PG_BODY_HI);
    else pg_rring(false,b.x,b.y,b.w,b.h,6,1,0x333333);
    pix_clip_x0=b.x+6;pix_clip_x1=b.x+b.w-6;
    pix_text(false,b.x+10,b.y+(b.h-pix_caps(1)+1)/2,value,enabled?ink:0x5a5a5a,1,1,0);
    pix_clip_x0=0;pix_clip_x1=400;
}
/* Create room, con las piezas de Rooms y de la sala previa: arriba la franja
 * con la instrucción (lo que significa cada tipo lo dice la pantalla
 * superior); en el marco, NAME, TYPE y PASSWORD; el cursor de cuatro
 * esquinas en la fila con el foco; abajo, Go back y Confirm. */
static void tpak_create_label(int k,const char* label,bool enabled) { tpak_form_label(tpak_create_row(k),label,enabled); }
static void tpak_create_value(int k,const char* value,bool enabled,uint32_t ink) { tpak_form_value(tpak_create_box(k),value,enabled,ink); }
/* El marco de un formulario de `rows` filas desde `first` (la del foco, más
 * clara) y el cursor de cuatro esquinas naranjas alrededor de la del foco. */
static void tpak_form_frame(TpakRect first,int rows,int focus) {
    pg_rbox(false,first.x-1,first.y-1,first.w+2,rows*first.h+2,4,PG_BODY_HI);
    for(int k=0;k<rows;++k)ui_box(false,first.x,first.y+k*first.h,first.w,first.h-1,focus==k?0x2a2a2a:0x1c1c1c);
}
static void tpak_form_cursor(TpakRect r) {
    const int x0=r.x-5,y0=r.y-4,x1=r.x+r.w+4,y1=r.y+r.h+2;
    for(int c=0;c<4;++c) {
        ui_box(false,c&1?x1-9:x0,c&2?y1-2:y0,10,3,PG_ACCENT);
        ui_box(false,c&1?x1-2:x0,c&2?y1-9:y0,3,10,PG_ACCENT);
    }
}
/* Tres pastillas con su nombre, la elegida en naranja; la que se toca, iluminada. */
static void tpak_create_pills(const TpakView* v,int row,const char* const* names,int chosen,int id0) {
    for(int k=0;k<tpak_create_pill_count(row);++k) {
        const TpakRect r=tpak_create_pill_rect(row,k);
        const bool on=chosen==k,pressed=v->pressed==id0+k;
        if(on)tpak_grad_box(r.x,r.y,r.w,r.h,6,0xff9a50,0xd8601a,0xb84e10);
        else if(pressed)tpak_grad_box(r.x,r.y,r.w,r.h,6,0x6a6a6a,0x3a3a3a,0x8a8a8a);
        else tpak_grad_box(r.x,r.y,r.w,r.h,6,0x3a3a3a,0x121212,0x5a5a5a);   /* el filo, a la vista: las tres pastillas se ven del mismo tamaño */
        pix_text_fit(false,r.x+r.w/2,r.y,r.h,names[k],on?TPAK_BG:PG_TOP_DIM,1,r.w-4);
    }
}
static void tpak_net_draw_create(const TpakView* v) {
    const bool local=v->net_room_type==TPAK_ROOM_LOCAL,priv=v->net_room_type==TPAK_ROOM_PRIVATE;
    /* El marco con las tres filas y un hilo entre ellas; la del foco, más clara. */
    const TpakRect f=tpak_create_row(0);
    pg_rbox(false,f.x-1,f.y-1,f.w+2,TPAK_CREATE_BUTTON*TPAK_CREATE_ROW_H+2,4,PG_BODY_HI);
    for(int k=0;k<TPAK_CREATE_BUTTON;++k) { const TpakRect r=tpak_create_row(k); ui_box(false,r.x,r.y,r.w,r.h-1,v->net_focus==k?0x2a2a2a:0x1c1c1c); }
    /* NAME (o la dirección, en Local). */
    if(local) { tpak_create_label(TPAK_CREATE_NAME,"ADDRESS",true); tpak_create_value(TPAK_CREATE_NAME,v->net_ip[0]?v->net_ip:"No Wi-Fi",true,v->net_ip[0]?PG_ACCENT:PG_WARN); }
    else { tpak_create_label(TPAK_CREATE_NAME,"NAME",true); tpak_create_value(TPAK_CREATE_NAME,v->net_room_name[0]?v->net_room_name:"Type it",true,v->net_room_name[0]?PG_TEXT:PG_TEXT_DIM); }
    /* TYPE: tres botones con su nombre, el elegido en naranja; el que se toca, iluminado. */
    tpak_create_label(TPAK_CREATE_TYPE,"TYPE",true);
    tpak_create_pills(v,TPAK_CREATE_TYPE,tpak_room_types,v->net_room_type,TPAK_ID_NET_TYPE0);
    /* CHAT: igual, Text o Stickers. */
    tpak_create_label(TPAK_CREATE_CHAT,"CHAT",true);
    tpak_create_pills(v,TPAK_CREATE_CHAT,tpak_chat_modes,v->net_chat,TPAK_ID_NET_CHAT0);
    /* PASSWORD: sin caja, la palabra sola y centrada en su fila; apagada si
     * el tipo no la usa, y con los dígitos al lado cuando hay una puesta. */
    {
        const TpakRect r=tpak_create_row(TPAK_CREATE_PASS);
        char t[64];
        if(priv&&v->net_has_password)snprintf(t,sizeof(t),tpak_tr("PASSWORD  %s"),v->net_pass&&v->net_pass[0]?v->net_pass:"****");
        else snprintf(t,sizeof(t),"PASSWORD");
        pix_text(false,r.x+r.w/2,r.y+(r.h-pix_caps(0)+1)/2-1,t,priv?PG_TOP_DIM:0x5a5a5a,0,1,1);
    }
    /* El cursor: cuatro esquinas naranjas alrededor de la fila con el foco. */
    if(v->net_focus>=0&&v->net_focus<TPAK_CREATE_BUTTON) {
        const TpakRect r=tpak_create_row(v->net_focus);
        const int x0=r.x-5,y0=r.y-4,x1=r.x+r.w+4,y1=r.y+r.h+2;
        for(int c=0;c<4;++c) {
            ui_box(false,c&1?x1-9:x0,c&2?y1-2:y0,10,3,PG_ACCENT);
            ui_box(false,c&1?x1-2:x0,c&2?y1-9:y0,3,10,PG_ACCENT);
        }
    }
    tpak_lift_fade_dir(29,200,v->net_content_hide,v->net_content_rise?-1:1);
    /* Las franjas, como en Rooms: arriba la instrucción; abajo Go back y Confirm. */
    const int ty=-(int)lroundf(v->net_band_hide*29.0f);
    tpak_band(ty,28); ui_box(false,0,28+ty,320,1,PG_BODY_HI);
    pix_text(false,160,ty+(28-pix_caps(1))/2,"Set up your room",PG_TEXT,1,1,1);
    const bool ready=local?v->net_ip[0]!=0:(v->net_server[0]&&v->net_room_name[0]);
    tpak_footer(v,"Confirm",ready,v->net_focus==TPAK_NET_FOCUS_BUTTON);
}
/* Direct connect, con el mismo diseño que Create room: arriba la franja con
 * la instrucción; en el marco, ADDRESS y PORT; el cursor de cuatro esquinas
 * en la fila con el foco; abajo, Go back y Confirm. */
static void tpak_net_draw_direct(const TpakView* v) {
    char port[12]; snprintf(port,sizeof(port),"%u",v->net_port);
    tpak_form_frame(tpak_direct_row(0),TPAK_DIRECT_BUTTON,v->net_focus);
    tpak_form_label(tpak_direct_row(TPAK_DIRECT_ADDRESS),"ADDRESS",true);
    tpak_form_value(tpak_direct_box(TPAK_DIRECT_ADDRESS),v->net_address[0]?v->net_address:"Type it",true,v->net_address[0]?PG_TEXT:PG_TEXT_DIM);
    tpak_form_label(tpak_direct_row(TPAK_DIRECT_PORT),"PORT",true);
    tpak_form_value(tpak_direct_box(TPAK_DIRECT_PORT),port,true,PG_TEXT);
    if(v->net_focus>=0&&v->net_focus<TPAK_DIRECT_BUTTON)tpak_form_cursor(tpak_direct_row(v->net_focus));
    tpak_lift_fade_dir(29,200,v->net_content_hide,v->net_content_rise?-1:1);
    /* Las franjas, como en Rooms y Create: arriba la instrucción; abajo Go back y Confirm. */
    const int ty=-(int)lroundf(v->net_band_hide*29.0f);
    tpak_band(ty,28); ui_box(false,0,28+ty,320,1,PG_BODY_HI);
    pix_text(false,160,ty+(28-pix_caps(1))/2,"Enter the host's address",PG_TEXT,1,1,1);
    tpak_footer(v,"Confirm",v->net_address[0]!=0,v->net_focus==TPAK_NET_FOCUS_BUTTON);
}
/* El invitado conectando: los pasos, cada uno con su marca. */
static void tpak_net_draw_joining(const TpakView* v) {
    pg_rbox(false,8,24,304,132,12,PG_BODY);
    char second[160];
    if(v->net_kind==TPAK_KIND_ROOM_JOIN)snprintf(second,sizeof(second),tpak_tr("Joining %s"),v->net_room_active);
    else snprintf(second,sizeof(second),tpak_tr("Connecting to %s"),v->net_address);
    const char* steps[3]={"Loading the game",second,"Waiting for host"};
    for(int i=0;i<3;++i) {
        const int y=38+i*40;
        const int state=i<v->join_step?2:i==v->join_step?1:0;
        if(i)ui_box(false,24,y-8,272,1,PG_BODY_HI);
        tpak_step_icon(32,y+10,state,v->ms);
        pix_clip_x0=50;pix_clip_x1=300;
        pix_text(false,52,y+10-pix_caps(1)/2,steps[i],state?PG_TEXT:PG_TEXT_DIM,1,1,0);
        pix_clip_x0=0;pix_clip_x1=400;
    }
}
/* La sala previa, con las piezas de la lista de salas: arriba la franja con
 * la frase de Create room; en el marco, una fila por jugador (P1 el anfitrión,
 * P2 el invitado) con su estado y la señal; debajo, mientras se comparten las
 * partidas, la barra del avance; abajo la franja con Leave y Ready. Las
 * cuatro esquinas naranjas marcan la fila propia. */
static void tpak_net_draw_lobby(const TpakView* v) {
    enum { ROW_Y=66, ROW_H=38 };   /* la lista y la barra, centradas entre las dos franjas */
    const bool host=v->me_host;
    const bool joining=v->net_phase==TPAK_PHASE_JOINING;   /* el invitado entrando: aún sin el anfitrión */
    const bool sharing=v->peer_present&&v->net_sync<100;
    const bool can_ready=v->peer_present&&!v->me_ready&&!sharing&&v->net_state==TPAK_NET_CONNECTED;
    /* Las dos filas en su marco, con un hilo entre ellas. */
    const TpakRect f={22,ROW_Y,276,ROW_H};
    pg_rbox(false,f.x-1,f.y-1,f.w+2,2*ROW_H+2,4,PG_BODY_HI);
    for(int k=0;k<2;++k) {
        const bool me=(k==0)==host;
        const bool present=me||v->peer_present;
        const char* name=me?v->net_player:v->peer_name;
        const bool ready=me?v->me_ready:v->peer_ready;
        const TpakRect rr={f.x,ROW_Y+k*ROW_H,f.w,ROW_H};
        ui_box(false,rr.x,rr.y,rr.w,rr.h-1,me?0x2a2a2a:0x1c1c1c);
        /* P1 / P2, el nombre, el estado y la señal. */
        pg_rbox(false,rr.x+10,rr.y+(rr.h-16)/2,28,16,8,present?PG_ACCENT:PG_BODY_HI);
        pix_text(false,rr.x+24,rr.y+(rr.h-16)/2+(16-pix_caps(0)+1)/2,k?"P2":"P1",present?TPAK_BG:PG_TEXT_DIM,0,1,1);
        const int ty=rr.y+(rr.h-pix_caps(1))/2-1;
        pix_clip_x0=rr.x+46;pix_clip_x1=rr.x+rr.w-34-8-PS2_TICK_SIZE-6;
        /* Quien falta: "Waiting" con sus puntos, que van apareciendo. */
        char wait[64]; snprintf(wait,sizeof(wait),tpak_tr("Waiting%.*s"),(int)((v->ms/TPAK_DOTS_MS)%4u),"...");
        /* Entrando (invitado): el anfitrión, "Connecting..." hasta estar en la sala. */
        if(joining&&!me&&v->join_step<2)snprintf(wait,sizeof(wait),"%s",tpak_tr("Connecting..."));
        pix_text(false,rr.x+48,ty,present?name:wait,present?PG_TEXT:PG_TEXT_DIM,1,1,0);
        pix_clip_x0=0;pix_clip_x1=400;
        if(present) {
            /* Listo o no: un tick, gris hasta que el jugador está listo y
             * entonces verde (cargando la partida, también listo). */
            const bool ok=ready||(v->net_state==TPAK_NET_PREPARING&&me&&!joining);
            const int tx=rr.x+rr.w-34-8-PS2_TICK_SIZE,tyk=rr.y+(rr.h-PS2_TICK_SIZE)/2;
            tpak_mask(false,tx,tyk,PS2_TICK_SIZE,ps2_tick_circle,ok?0x8bc34a:0x444444);
            tpak_mask(false,tx,tyk,PS2_TICK_SIZE,ps2_tick_mark,ok?0xffffff:0x777777);
            if(!joining)tpak_signal_icon_big(false,rr.x+rr.w-36,rr.y+(rr.h-28)/2,me?v->me_signal:v->peer_signal);
        }
        if(me) {   /* las esquinas del cursor, alrededor de la fila propia */
            const int x0=rr.x-5,y0=rr.y-4,x1=rr.x+rr.w+4,y1=rr.y+rr.h+2;
            for(int c=0;c<4;++c) {
                ui_box(false,c&1?x1-9:x0,c&2?y1-2:y0,10,3,PG_ACCENT);
                ui_box(false,c&1?x1-2:x0,c&2?y1-9:y0,3,10,PG_ACCENT);
            }
        }
    }
    /* El avance de compartir las partidas: una barra con su tanto por ciento. */
    if(sharing) {
        /* Fina, y el tanto por ciento a su derecha (no encima del naranja). */
        char pc[8]; snprintf(pc,sizeof(pc),"%u%%",v->net_sync);
        const int tw=pix_width("100%",0,1);
        const TpakRect bar={160-(150+8+tw)/2,ROW_Y+2*ROW_H+24,150,8};
        pg_rbox(false,bar.x,bar.y,bar.w,bar.h,4,0x161616);
        const int fill=(int)(bar.w*(v->net_sync>100u?100u:v->net_sync)/100u);
        if(fill>=bar.h)pg_rbox(false,bar.x,bar.y,fill,bar.h,4,PG_ACCENT);
        pix_text(false,bar.x+bar.w+8,bar.y+(bar.h-pix_caps(0))/2,pc,PG_TEXT,0,1,0);
    }
    /* Arriba, la franja con la misma frase que en Create room (o el aviso
     * pasajero); en qué está la sala ya lo dicen las filas, la barra y la
     * pantalla superior. */
    tpak_band(0,28); ui_box(false,0,28,320,1,PG_BODY_HI);
    pix_clip_x0=8;pix_clip_x1=312;
    pix_text(false,160,(28-pix_caps(1))/2,v->status&&v->status[0]?v->status:"Set up your room",PG_TEXT,1,1,1);
    pix_clip_x0=0;pix_clip_x1=400;
    /* Abajo, como en Rooms y Create: la franja con Leave y Ready. */
    tpak_band(200,40); ui_box(false,0,200,320,1,PG_BODY_HI);
    tpak_footer_button(tpak_room_back_rect,'B',"Leave",v->pressed==TPAK_ID_NET_HINT+1,true,false);
    tpak_footer_button(tpak_room_join_rect,'A',"Ready",v->pressed==TPAK_ID_NET_BUTTON,can_ready,can_ready);
}
static void tpak_draw_bottom_net(const TpakView* v) {
    if(v->net_phase==TPAK_PHASE_NONE&&v->net_screen==TPAK_NET_HOME)tpak_draw_tabs(v);
    if(v->net_phase==TPAK_PHASE_JOINING)tpak_net_draw_lobby(v);   /* entrando: ya la sala de espera */
    else if(v->net_phase==TPAK_PHASE_LOBBY)tpak_net_draw_lobby(v);
    else switch(v->net_screen) {
    case TPAK_NET_HOME: tpak_net_draw_home(v); break;
    case TPAK_NET_ROOMS: tpak_net_draw_rooms(v); break;
    case TPAK_NET_CREATE: tpak_net_draw_create(v); break;
    default: tpak_net_draw_direct(v); break;
    }
    /* Al pie: un aviso pasajero o los controles (en el inicio, el aviso va
     * arriba y el pie es el botón de la red). */
    /* En los submenús, el aviso va arriba (abajo están Go back y Confirm). */
    if(v->net_phase==TPAK_PHASE_NONE||v->net_phase==TPAK_PHASE_LOBBY)return;   /* la sala previa pone el suyo sobre su franja */
    if(v->status&&v->status[0]) {
        pix_clip_x0=8;pix_clip_x1=312;
        pix_text(false,160,TPAK_HINT_Y_BOTTOM+1,v->status,PG_TEXT,0,1,1);
        pix_clip_x0=0;pix_clip_x1=400;
    } else tpak_hints(false,160,TPAK_HINT_Y_BOTTOM,tpak_net_bottom_hints(v));
}

/* ---- Pantalla superior: los textos, en una ventana ------------------------------- */

/* El aviso del momento (de Rooms, Create o Direct) en la pantalla superior,
 * donde van los controles. false si no hay. */
static bool tpak_top_status(const TpakView* v) {
    if(!v->status||!v->status[0])return false;
    pix_clip_x0=8;pix_clip_x1=392;
    pix_text(true,200,TPAK_HINT_Y_TOP+1,v->status,PG_TEXT,1,1,1);
    pix_clip_x0=0;pix_clip_x1=400;
    return true;
}
/* La ventana con el título en la franja y, debajo, la descripción, que se escribe. */
static TpakRect tpak_net_top_title(const TpakView* v,const char* title,const char* sub,uint32_t sub_ink) {
    const TpakRect c=tpak_top_window(title);
    if(sub&&sub[0])pix_paragraph_n(true,c.x+12,c.y+10,c.w-24,(int)pix_glyphs[1]['A'-32].height+3,3,sub,sub_ink,1,tpak_typed(sub,v->ms));
    return c;
}
static void tpak_net_top_rooms(const TpakView* v) {
    /* La ventana de siempre: cuántas salas y, debajo, cuánta gente. */
    const TpakRect c=tpak_top_window("PUBLIC ROOMS");
    const int h1=pix_glyphs[1]['A'-32].height;
    if(v->list_state==TPAK_LIST_OK) {
        char a[24],b[32];
        snprintf(a,sizeof(a),tpak_tr(v->room_count==1?"%d ROOM":"%d ROOMS"),v->room_count);
        snprintf(b,sizeof(b),tpak_tr(v->online_players==1?"%u PLAYER ONLINE":"%u PLAYERS ONLINE"),v->online_players);
        pix_text(true,c.x+12,c.y+10,a,WIN_INK,1,1,0);
        pix_text(true,c.x+12,c.y+10+h1+3,b,WIN_INK,1,1,0);
    } else if(v->list_state!=TPAK_LIST_FAILED&&v->net_server[0]) {
        tpak_spinner_top(c.x+c.w/2,c.y+c.h/2,v->ms);   /* buscando salas: el indicador de carga, como en Joining */
    } else {
        /* Que el servidor no responde, en negrita; que no hay servidor, en letra normal. */
        const bool failed=v->list_state==TPAK_LIST_FAILED;
        const char* t=failed?"The server isn't responding. Check it with X.":"Press X and enter a server.";
        const unsigned font=failed?5u:1u;
        pix_paragraph_n(true,c.x+12,c.y+10,c.w-24,(int)pix_glyphs[font]['A'-32].height+3,3,t,failed?WIN_WARN:WIN_DIM,font,tpak_typed(t,v->ms));
    }
    if(!tpak_top_status(v))tpak_hints(true,200,TPAK_HINT_Y_TOP,tpak_rooms_top_hints);
}
/* Arriba, mientras se entra y en la sala de espera: NETPLAY en la franja y,
 * en la ventana, el paso de ahora con la rueda (uno a la vez) y, acabados,
 * el mensaje final con la palomita. Invitado: cargar el juego, entrar en la sala (o
 * conectar con la IP), esperar al anfitrión y compartir las partidas.
 * Anfitrión: cargar el juego, la sala abierta (o su dirección, para
 * pasarla), esperar a un jugador y compartir las partidas. */
static void tpak_net_top_lobby(const TpakView* v) {
    const TpakRect c=tpak_top_window("NETPLAY");
    char second[160];
    const bool host=v->me_host;
    if(v->net_kind==TPAK_KIND_ROOM_JOIN)snprintf(second,sizeof(second),tpak_tr("Joining %s"),v->net_room_active);
    else if(v->net_kind==TPAK_KIND_DIRECT_JOIN)snprintf(second,sizeof(second),tpak_tr("Connecting to %s"),v->net_address);
    else if(v->net_kind==TPAK_KIND_DIRECT_HOST) {
        if(v->net_ip[0])snprintf(second,sizeof(second),tpak_tr("Your address: %s : %u"),v->net_ip,v->net_port);
        else snprintf(second,sizeof(second),"%s",tpak_tr("No Wi-Fi"));
    }
    else snprintf(second,sizeof(second),tpak_tr(v->net_room_type==TPAK_ROOM_PRIVATE?"Private room: %s":"Room: %s"),v->net_room_active);
    const char* steps[4]={"Loading the game",second,host?"Waiting for a player":"Waiting for host","Sharing saves"};
    /* En qué paso va: los de antes, hechos; los de después, pendientes. */
    int at;
    if(v->net_phase==TPAK_PHASE_JOINING)at=v->join_step;
    else if(v->net_state==TPAK_NET_PREPARING&&!v->peer_present)at=0;
    else if(!v->peer_present)at=2;
    else if(v->net_sync<100)at=3;
    else at=4;
    /* Un paso a la vez, con la rueda. Compartidas las partidas, "Done!" con
     * la palomita unos segundos y luego "Waiting for players..." hasta que
     * los dos pulsan Ready (entonces, la carga de la partida). */
    enum { DONE_MS=2500 };
    const char* msg; bool tick=false;
    if(at<4)msg=steps[at];
    else if(v->net_state==TPAK_NET_PREPARING)msg="Loading the game";
    else if(v->net_sync_done_ms&&v->net_sync_done_ms<DONE_MS){msg="Done!";tick=true;}
    else msg="Waiting for players...";
    /* De compartir en adelante ("Done!", "Waiting for players..."), sin
     * marca; los pasos de antes, con la rueda. */
    const bool plain=tick||at>=2;   /* "Waiting for a player/host" tampoco lleva rueda */
    const int cy=c.y+c.h/2-6,tx=plain?c.x+12:c.x+36;
    if(!plain)tpak_step_icon_top(c.x+20,cy,1,v->ms);
    pix_clip_x0=c.x+8;pix_clip_x1=c.x+c.w-8;
    pix_text(true,tx,cy-pix_caps(1)/2,msg,WIN_INK,1,1,0);
    pix_clip_x0=0;pix_clip_x1=400;
}
static void tpak_net_draw_top(const TpakView* v) {
    const int h1=pix_glyphs[1]['A'-32].height;
    if(v->net_state==TPAK_NET_FAILED) {
        tpak_net_top_title(v,"NOT CONNECTED",v->net_message,WIN_WARN);
        return;
    }
    if(v->net_phase==TPAK_PHASE_JOINING||v->net_phase==TPAK_PHASE_LOBBY) { tpak_net_top_lobby(v); return; }
    switch(v->net_screen) {
    case TPAK_NET_HOME:
    {   /* NETPLAY en la franja; debajo el estado de la red (o el aviso del momento) y qué hace lo que tiene el cursor. */
        const TpakRect c=tpak_top_window("NETPLAY");
        int y=c.y+10;
        /* Connected y Disconnected, en negrita desde el primer momento (también
         * cuando llegan como aviso al pulsar el botón); otro aviso pasajero, en
         * letra normal. */
        const bool notice=v->status&&v->status[0]&&strcmp(v->status,"Connected")&&strcmp(v->status,"Disconnected");
        const char* msg=notice?v->status:v->net_online?"Connected":"Disconnected";
        pix_clip_x0=c.x+6;pix_clip_x1=c.x+c.w-6;
        pix_text(true,c.x+12,notice?y:y-1,msg,v->net_online?WIN_OK:WIN_INK,notice?1:5,1,0); y+=h1+5;
        pix_clip_x0=0;pix_clip_x1=400;
        static const char* const about[3]={
            "See who is in a waiting room.",
            "Open a public, private or local room.",
            "Play with a 3DS on your home network: type the address shown on its screen.",
        };
        const char* help;
        if(v->focus==TPAK_ID_NET)help=NULL;   /* en la pestaña: solo el estado */
        else if(!v->net_online)help=NULL;   /* sin red: solo el estado */
        else if(v->net_focus<0||v->net_focus>2)help="Disable closes the connection.";
        else help=about[v->net_focus];
        /* El netplay usa un solo Pak por consola: con P1 y P2, que se quite uno
         * antes de crear una sala o entrar en una (net_begin no deja). */
        const bool two=v->net_two_paks&&!notice;
        if(two)help="Netplay uses one Transfer Pak. Remove P1 or P2 in the cartridge tab first.";
        if(help)pix_paragraph_n(true,c.x+12,y,c.w-24,h1+3,3,help,two?WIN_WARN:WIN_INK,1,two?100000u:tpak_typed(help,v->ms));
        tpak_hints(true,200,TPAK_HINT_Y_TOP,"X:Set server");   /* A y B: las tarjetas y las pestañas ya lo dicen */
    }
        break;
    case TPAK_NET_ROOMS: tpak_net_top_rooms(v); break;
    case TPAK_NET_CREATE: {
        static const char* const help[3]={"It will appear in the public room list.","It will be hidden. Share its name and password.","Play with someone on your same Wi-Fi network."};
        tpak_net_top_title(v,"CREATE ROOM",help[v->net_room_type],WIN_INK);
        tpak_top_status(v);
        break;
    }
    default: tpak_net_top_title(v,"DIRECT CONNECT","For a 3DS hosting a local game.",WIN_INK); tpak_top_status(v); break;
    }
}
