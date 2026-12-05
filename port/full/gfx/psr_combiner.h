/* Shared TEV planner; the host test supplies a small register-model shim. */
#ifndef PSR_COMBINER_H
#define PSR_COMBINER_H
/* PICA TEV constants use AABBGGRR; RDP color words use RRGGBBAA. */
static uint32_t constant(uint32_t v) { return __builtin_bswap32(v); }
enum { COMBINED,TEX0,TEX1,PRIM,SHADE,ENV,ONE,ZERO,LOD,PRIMLOD,FOG,LITERAL,BUFFER,NOISE };
/* Colour for LITERAL, a constant this planner computes itself. */
static uint32_t literal_color;
/* A spare vertex-colour input can carry ENV when a two-cycle combiner
 * otherwise needs seven TEV stages. The vertex writer makes the same choice. */
static bool environment_in_shade;
/* A full six-stage material leaves no room for the first blender's fog.
 * Try an exact shorter shade expression only when that fade needs a stage. */
static bool compact_fog_plan;
typedef struct { unsigned id; bool alpha; } Source;
static Source source(unsigned field,unsigned term,bool alpha) {
    Source x={ZERO,alpha};
    if(alpha) {
        if(term==2) { unsigned map[8]={LOD,TEX0,TEX1,PRIM,SHADE,ENV,PRIMLOD,ZERO}; x.id=map[field&7]; }
        else { unsigned map[8]={COMBINED,TEX0,TEX1,PRIM,SHADE,ENV,ONE,ZERO}; x.id=map[field&7]; }
    } else {
        if(field<=5) x.id=field;
        else if(term==2) {
            if(field>=7&&field<=12) { x.id=field-7; x.alpha=true; }
            else if(field==13) x.id=LOD;
            else if(field==14) x.id=PRIMLOD;
        } else if(field==6 && term!=1) x.id=ONE;
        /* A = 7: the RDP's per-pixel random value -- the static on the Lab's
         * computer screens. psr_gpu.c samples a noise texture on unit 2. */
        else if(field==7 && term==0) x.id=NOISE;
    }
    return x;
}
static GPU_TEVSRC tev_source(Source x,const PsrDrawState* d,uint32_t* c) {
    switch(x.id) {
    case COMBINED:return GPU_PREVIOUS; case TEX0:return GPU_TEXTURE0; case TEX1:return GPU_TEXTURE1;
    case SHADE:return GPU_PRIMARY_COLOR;
    case PRIM:*c=d->primitive; break;
    case ENV:if(environment_in_shade) return GPU_PRIMARY_COLOR; *c=d->environment; break;
    case ONE:*c=~0u; break; case FOG:*c=d->fog; break; case PRIMLOD:*c=(uint32_t)(d->prim_lod*255)*0x01010101u; break;
    case LITERAL:*c=literal_color; break;
    case BUFFER:return GPU_PREVIOUS_BUFFER;
    case NOISE:return GPU_TEXTURE2;
    default:*c=0; break;
    } return GPU_CONSTANT;
}
static unsigned stages_used;
/* combiner() first plans without writing any stage, to learn whether the
 * exact signed form (channel) fits in the six stages. */
static bool plan_only;
/* Stages whose output goes into the TEV combiner buffer (bit n = stage n). */
static unsigned buffer_mask_rgb,buffer_mask_alpha;
static void operation(unsigned stage,bool alpha,GPU_COMBINEFUNC op,Source a,Source b,Source c,const PsrDrawState* d) {
    if(stage+1>stages_used) stages_used=stage+1;
    if(plan_only||stage>=6) return;
    C3D_TexEnv* e=C3D_GetTexEnv(stage);
    uint32_t color=0;
    GPU_TEVSRC sa=tev_source(a,d,&color),sb=tev_source(b,d,&color),sc=tev_source(c,d,&color);
    /* Unused operands must not overwrite the stage's constant. */
    if(op==GPU_REPLACE) sa=tev_source(a,d,&color);
    else if(op==GPU_MODULATE||op==GPU_ADD||op==GPU_SUBTRACT||op==GPU_ADD_SIGNED) { sb=tev_source(b,d,&color); if(sa==GPU_CONSTANT) sa=tev_source(a,d,&color); }
    C3D_TexEnvSrc(e,alpha?C3D_Alpha:C3D_RGB,sa,sb,sc);
    C3D_TexEnvFunc(e,alpha?C3D_Alpha:C3D_RGB,op);
    if(!alpha) {
        C3D_TexEnvOpRgb(e,a.alpha?GPU_TEVOP_RGB_SRC_ALPHA:GPU_TEVOP_RGB_SRC_COLOR,
            b.alpha?GPU_TEVOP_RGB_SRC_ALPHA:GPU_TEVOP_RGB_SRC_COLOR,c.alpha?GPU_TEVOP_RGB_SRC_ALPHA:GPU_TEVOP_RGB_SRC_COLOR);
        /* Preserve alpha's independently selected constant component --
         * unless this colour operation reads the constant's alpha itself
         * (ENV_ALPHA as C): then the stage's alpha byte has to be that one.
         * The alpha half of such a stage is a pass-through here. */
        const bool reads_constant_alpha=(sa==GPU_CONSTANT&&a.alpha)||(sb==GPU_CONSTANT&&b.alpha)||
                                        (sc==GPU_CONSTANT&&c.alpha);
        e->color=reads_constant_alpha?constant(color)
                                     :(e->color&0xff000000u)|(constant(color)&0x00ffffffu);
    } else e->color=(e->color&0xffffffu)|(constant(color)&0xff000000u);
}
static bool eq(Source a,Source b) { return a.id==b.id&&a.alpha==b.alpha; }
/* The RDP's second two-cycle pass sees the texels one step on: its TEXEL0 is
 * the first pass's TEXEL1 (tile + 1) and its TEXEL1 the next pixel's TEXEL0
 * (angrylion: texel0 = texel1; texel1 = nexttexel), i.e. the base tile again.
 * Without the swap the minigame instructions' glyphs -- alpha from TEXEL1 in
 * the second pass -- took the tile + 1 gradient's alpha: solid bars
 *. */
static Source second_pass(Source x) {
    if(x.id==TEX0) x.id=TEX1; else if(x.id==TEX1) x.id=TEX0;
    return x;
}
static void operands(const unsigned fields[4],bool alpha,bool swap,Source* a,Source* b,Source* c,Source* dd) {
    *a=source(fields[0],0,alpha); *b=source(fields[1],1,alpha); *c=source(fields[2],2,alpha); *dd=source(fields[3],3,alpha);
    if(swap) { *a=second_pass(*a); *b=second_pass(*b); *c=second_pass(*c); *dd=second_pass(*dd); }
}
static void mux_fields(const PsrDrawState* d,unsigned rgb[2][4],unsigned alpha[2][4]);
/* (T1 - PRIM) * PRIM_LOD + T0, then (PRIM - ENV) * COMBINED + ENV
 * needs 5 + 2 stages with one constant register per stage (Icy Wind).
 * If SHADE is unused, carry ENV in the vertex colour instead: the last
 * interpolation now uses PRIM's constant plus PRIMARY_COLOR and takes one
 * stage. Keep actual shade/fog and blender shade-alpha draws on their usual
 * path. Match the equations, not a particular primitive/environment colour. */
static bool combiner_environment_in_shade(const PsrDrawState* d,bool rect) {
    /* A rectangle has no shade of its own (SHADE reads 0 in 1/2-cycle modes):
     * when its combiner never reads SHADE, ENV can ride in the vertex colour
     * too, and rectangles that differ only in ENV share one batch (draw_key
     * leaves ENV out). The results screen after a battle draws its gradient
     * as ~550 strips whose ENV alpha steps by one: a batch each before. */
    if(rect) {
        if(((d->other_h>>20)&3u)>1u||(d->geometry&0x10000u)) return false;
        if(((d->other_l>>30)&3u)==3u||((d->other_l>>26)&3u)==2u||((d->other_l>>24)&3u)==2u) return false;
        unsigned rgb[2][4],alpha[2][4]; mux_fields(d,rgb,alpha);
        for(unsigned i=0;i<2u;++i)
            for(unsigned j=0;j<4u;++j)
                if(rgb[i][j]==4u||(j==2u&&rgb[i][j]==11u)||alpha[i][j]==4u) return false;
        return true;
    }
    if((d->combine_h>>20&15u)!=2u||!d->texture||((d->other_h>>20)&3u)!=1u||(d->geometry&0x10000u)) return false;
    if(((d->other_l>>30)&3u)==3u||((d->other_l>>26)&3u)==2u||((d->other_l>>24)&3u)==2u) return false;
    unsigned rgb[2][4],alpha[2][4]; mux_fields(d,rgb,alpha);
    if(rgb[0][0]!=2u||rgb[0][1]!=3u||rgb[0][2]!=14u||rgb[0][3]!=1u||
       rgb[1][0]!=3u||rgb[1][1]!=5u||rgb[1][2]!=0u||rgb[1][3]!=5u) return false;
    for(unsigned i=0;i<2u;++i)
        for(unsigned j=0;j<4u;++j) if(alpha[i][j]==4u) return false;
    return true;
}
/* Sources that reach a TEV stage as its single constant color. */
static bool is_constant(Source x) {
    return x.id==PRIM||(x.id==ENV&&!environment_in_shade)||x.id==ONE||x.id==PRIMLOD||x.id==FOG||x.id==LITERAL;
}
static uint32_t constant_word(Source x,const PsrDrawState* d) {
    uint32_t c=0; (void)tev_source(x,d,&c); return c;
}
/* The byte an operand contributes to component i (0 = A, 1 = B, 2 = G, 3 = R
 * of an RRGGBBAA word): its own component, or the alpha it selects. */
static unsigned operand_byte(Source x,uint32_t word,unsigned i) {
    return (word>>(8u*(x.alpha?0u:i)))&255u;
}
static unsigned mul_bytes(unsigned x,unsigned y) { return (x*y+127u)/255u; }
/* 1 when a >= b in every component this channel uses, -1 when a <= b in every
 * one, else 0: which way round a difference of two constant colors can be
 * folded into a single constant without losing a channel to the clamp.
 * `use_alpha` selects the low byte (the colors are RRGGBBAA); otherwise only
 * the colour bytes are compared. */
static int constant_direction(uint32_t a,uint32_t b,bool use_alpha) {
    bool ge=true,le=true;
    for(unsigned i=use_alpha?0u:1u;i<(use_alpha?1u:4u);++i) {
        const unsigned x=(a>>(8*i))&255,y=(b>>(8*i))&255;
        if(x<y) ge=false;
        if(x>y) le=false;
    }
    return ge?1:le?-1:0;
}
/* Per component, saturating like the RDP's own clamp. */
static uint32_t subtract_words(uint32_t a,uint32_t b) {
    uint32_t r=0;
    for(unsigned i=0;i<4;++i) {
        const unsigned shift=8*i,x=(a>>shift)&255,y=(b>>shift)&255;
        r|=(uint32_t)(x>y?x-y:0)<<shift;
    }
    return r;
}
static void mux_fields(const PsrDrawState* d,unsigned rgb[2][4],unsigned alpha[2][4]) {
    uint32_t h=d->combine_h,l=d->combine_l;
    rgb[0][0]=(h>>20)&15; rgb[0][1]=(l>>28)&15; rgb[0][2]=(h>>15)&31; rgb[0][3]=(l>>15)&7;
    rgb[1][0]=(h>>5)&15;  rgb[1][1]=(l>>24)&15; rgb[1][2]=h&31;       rgb[1][3]=(l>>6)&7;
    alpha[0][0]=(h>>12)&7; alpha[0][1]=(l>>12)&7; alpha[0][2]=(h>>9)&7; alpha[0][3]=(l>>9)&7;
    alpha[1][0]=(l>>21)&7; alpha[1][1]=(l>>3)&7;  alpha[1][2]=(l>>18)&7; alpha[1][3]=l&7;
}
/* Mirrors channel()'s own operand reduction, so this reports TEXEL1 only for
 * the operands that actually reach a TEV stage. */
static bool channel_uses_tex1(const unsigned fields[4],bool alpha,bool swap) {
    Source a,b,c,dd; operands(fields,alpha,swap,&a,&b,&c,&dd);
    if(eq(a,b)||c.id==ZERO) return dd.id==TEX1;
    if(b.id==ZERO) return a.id==TEX1||c.id==TEX1||dd.id==TEX1;
    if(eq(b,dd)) return a.id==TEX1||b.id==TEX1||c.id==TEX1;
    return a.id==TEX1||b.id==TEX1||c.id==TEX1||dd.id==TEX1;
}
/* Whether the draw samples TEXEL1, so the second tile is uploaded only then. */
static bool uses_tex1(const PsrDrawState* d,bool rect) {
    unsigned cycle=(d->other_h>>20)&3;
    if(cycle>=2||(rect&&!d->texture)) return false;
    unsigned rgb[2][4],alpha[2][4]; mux_fields(d,rgb,alpha);
    if(cycle==0) return channel_uses_tex1(rgb[1],false,false)||channel_uses_tex1(alpha[1],true,false);
    for(unsigned i=0;i<2;++i)
        if(channel_uses_tex1(rgb[i],false,i==1)||channel_uses_tex1(alpha[i],true,i==1)) return true;
    return false;
}
/* (A - B) * C + D with a non-zero D takes the exact signed form below. */
static bool takes_signed(Source a,Source b,Source c,Source dd) {
    return !eq(a,b)&&c.id!=ZERO&&b.id!=ZERO&&!eq(b,dd)&&dd.id!=ZERO&&
           !(is_constant(a)&&is_constant(b));
}
/* Two constants in one stage only work when they are the same register. */
static bool one_constant(Source x,Source y,const PsrDrawState* d) {
    return !is_constant(x)||!is_constant(y)||constant_word(x,d)==constant_word(y,d);
}
/* Emits one mux cycle's channel from stage `base`; returns the first stage
 * after it. `extra` (a constant, or ZERO) is subtracted from the result as
 * well -- the second cycle's (COMBINED - K) folded into this one. */
static unsigned channel(unsigned base,bool alpha,unsigned fields[4],bool swap,bool signed_ok,Source extra,
                        const PsrDrawState* d) {
    Source a,b,c,dd; operands(fields,alpha,swap,&a,&b,&c,&dd);
    Source prev={COMBINED,alpha},zero={ZERO,alpha},buffer={BUFFER,alpha};
    /* Every operand a constant ((PRIM - ENV) * PRIM_LOD + ENV, (1 - ENV) * PRIM
     * + ENV): a stage has one constant register, so fold the whole equation
     * into one literal, signed and clamped like the RDP. */
    if(extra.id==ZERO&&(is_constant(a)||a.id==ZERO)&&(is_constant(b)||b.id==ZERO)&&
       (is_constant(c)||c.id==ZERO)&&(is_constant(dd)||dd.id==ZERO)&&
       !(a.id==ZERO&&b.id==ZERO&&c.id==ZERO&&dd.id==ZERO)) {
        const uint32_t av=constant_word(a,d),bv=constant_word(b,d),cv=constant_word(c,d),dv=constant_word(dd,d);
        uint32_t folded=0;
        for(unsigned i=0;i<4u;++i) {
            const int x=(int)operand_byte(a,av,i)-(int)operand_byte(b,bv,i);
            int v=(int)operand_byte(dd,dv,i)+(x*(int)operand_byte(c,cv,i)+(x<0?-127:127))/255;
            v=v<0?0:v>255?255:v;
            folded|=(uint32_t)v<<(8u*i);
        }
        literal_color=folded;
        Source k={LITERAL,false};
        operation(base,alpha,GPU_REPLACE,k,zero,zero,d);
        return base+1;
    }
    /* (COMBINED - K) * C + COMBINED with constants K and C = COMBINED * (1 + C)
     * - K*C. The signed form below reads COMBINED again after overwriting it:
     * the Gym Leader Castle's torch flames, alpha (COMBINED - ENV) * PRIM +
     * COMBINED, came out 0 and the fires never showed. At half scale, so
     * nothing leaves [0, 1] before the end: COMBINED * (1 + C)/2, minus K*C/2,
     * doubled (the TEV clamps the doubled result, as the RDP clamps the sum). */
    if(a.id==COMBINED&&dd.id==COMBINED&&a.alpha==alpha&&dd.alpha==alpha&&is_constant(b)&&is_constant(c)&&
       extra.id==ZERO&&base+1u<6u) {
        const uint32_t kv=constant_word(b,d),cv=constant_word(c,d);
        uint32_t m=0,s=0;
        for(unsigned i=alpha?0u:1u;i<(alpha?1u:4u);++i) {
            const unsigned kb=operand_byte(b,kv,i),cb=operand_byte(c,cv,i);
            m|=((255u+cb+1u)/2u)<<(8u*i);
            s|=((mul_bytes(kb,cb)+1u)/2u)<<(8u*i);
        }
        Source k={LITERAL,false};
        literal_color=m; operation(base,alpha,GPU_MODULATE,prev,k,zero,d);
        literal_color=s; operation(base+1u,alpha,GPU_SUBTRACT,prev,k,zero,d);
        if(!plan_only) C3D_TexEnvScale(C3D_GetTexEnv(base+1u),alpha?C3D_Alpha:C3D_RGB,GPU_TEVSCALE_2);
        return base+2u;
    }
    /* (A - K) * SHADE + SHADE = A*SHADE + (1-K)*SHADE.
     * Both terms are nonnegative, so only the final sum needs a clamp.
     * This takes two stages rather than five for the signed difference.
     * If A is COMBINED, save the preceding cycle before the first product;
     * the two-stage buffer delay makes it available to the multiply-add.
     * With A = COMBINED, always: the signed form below reads COMBINED again
     * after overwriting it (Prime Cup's floor, T1 * T0 then (COMBINED - PRIM)
     * * SHADE + SHADE, lost its tiles and patterned band except under fog). */
    if((compact_fog_plan||a.id==COMBINED)&&!alpha&&extra.id==ZERO&&c.id==SHADE&&!c.alpha&&eq(c,dd)&&
       is_constant(b)&&!b.alpha&&!a.alpha&&!eq(a,b)&&base+1u<6u&&
       (a.id!=COMBINED||(base>=1u&&base-1u<=3u))) {
        if(a.id==COMBINED) {
            if(!plan_only)buffer_mask_rgb|=1u<<(base-1u);
            a.id=BUFFER;
        }
        Source k={LITERAL,false};literal_color=~constant_word(b,d);
        operation(base,false,GPU_MODULATE,c,k,zero,d);
        operation(base+1u,false,GPU_MULTIPLY_ADD,a,c,prev,d);
        return base+2u;
    }
    /* The RDP's (A - B) is signed: only the final sum is clamped. The PICA
     * clamps every stage at 0. Per component only one of p = max(A - B, 0) and
     * n = max(B - A, 0) is non-zero, so
     *     result = max(min(D + p*C, 1) - n*C, 0)
     * is exact. n*C goes into the combiner buffer (only stages 0-3 can
     * write it) while D + p*C is formed. */
    /* (COMBINED - K) * C + D with constants K, C (the previous cycle's result
     * minus a constant: the Free Battle floor is (T1 - T0) * SHADE_A + T0, then
     * (COMBINED - PRIM) * ENV + SHADE). The signed form below reads A twice and
     * COMBINED is gone by then. As COMBINED*C + (0.5 - K*C), then ADD_SIGNED D
     * (+ D - 0.5): three stages, exact while 0.5 - K*C and C + 0.5 - K*C stay
     * within [0, 1] in every channel (K*C <= 0.5, C - K*C <= 0.5). */
    if(!alpha&&a.id==COMBINED&&!a.alpha&&is_constant(b)&&!b.alpha&&is_constant(c)&&
       dd.id!=ZERO&&dd.id!=COMBINED&&!is_constant(dd)&&extra.id==ZERO&&base+2u<6u) {
        const uint32_t bv=constant_word(b,d),cv=constant_word(c,d);
        uint32_t offset=0; bool fits=true;
        for(unsigned i=1;i<4u&&fits;++i) {
            const unsigned kb=operand_byte(b,bv,i),cb=operand_byte(c,cv,i),kc=mul_bytes(kb,cb);
            fits=kc<=128u&&cb<=kc+127u;
            offset|=(uint32_t)(128u-kc)<<(8u*i);
        }
        if(fits) {
            Source k={LITERAL,false};
            operation(base,false,GPU_MODULATE,prev,c,zero,d);
            literal_color=offset|(cv&255u); operation(base+1u,false,GPU_ADD,prev,k,zero,d);
            operation(base+2u,false,GPU_ADD_SIGNED,prev,dd,zero,d);
            return base+3u;
        }
    }
    /* (COMBINED - K) * S + E, constants K and E, S varying (Free Battle's grass
     * and buildings: (COMBINED - PRIM) * SHADE + ENV). Equal to
     * S * (COMBINED + E - K) + E * (1 - S): ADD_SIGNED with E - K + 0.5, then
     * INTERPOLATE towards E by S. Two stages; exact while COMBINED + E - K stays
     * within [0, 1] (the RDP clamps only the sum). Needs |E - K| <= 0.5. */
    if(!alpha&&a.id==COMBINED&&!a.alpha&&is_constant(b)&&!b.alpha&&!is_constant(c)&&c.id!=COMBINED&&
       is_constant(dd)&&!dd.alpha&&extra.id==ZERO&&base+1u<6u) {
        const uint32_t kv=constant_word(b,d),ev=constant_word(dd,d);
        uint32_t shift=0; bool fits=true;
        for(unsigned i=1;i<4u&&fits;++i) {
            const int delta=(int)operand_byte(dd,ev,i)-(int)operand_byte(b,kv,i)+128;
            fits=delta>=0&&delta<=255;
            shift|=(uint32_t)(delta<0?0:delta>255?255:delta)<<(8u*i);
        }
        /* With four stages free, exact: the same at half scale plus 1/4, so no
         * intermediate leaves [0, 1] -- X/2, + (E - K)/2 + 1/4, INTERPOLATE
         * towards E/2 + 1/4 by S, then - 1/4 at 2x scale. */
        if(fits&&base+3u<6u) {
            uint32_t half_shift=0,half_e=0;
            for(unsigned i=1;i<4u;++i) {
                const int e=(int)operand_byte(dd,ev,i),k=(int)operand_byte(b,kv,i);
                half_shift|=(uint32_t)((e-k+128+1)/2)<<(8u*i);   /* (E - K)/2 + 64, in [0, 128] */
                half_e|=(uint32_t)((e+1)/2+64)<<(8u*i);
            }
            Source k={LITERAL,false};
            literal_color=0x80808000u|255u; operation(base,false,GPU_MODULATE,prev,k,zero,d);
            literal_color=half_shift|255u; operation(base+1u,false,GPU_ADD,prev,k,zero,d);
            literal_color=half_e|255u; operation(base+2u,false,GPU_INTERPOLATE,prev,k,c,d);
            literal_color=0x40404000u|255u; operation(base+3u,false,GPU_SUBTRACT,prev,k,zero,d);
            if(!plan_only) C3D_TexEnvScale(C3D_GetTexEnv(base+3u),C3D_RGB,GPU_TEVSCALE_2);
            return base+4u;
        }
        if(fits) {
            Source k={LITERAL,false};
            literal_color=shift|(kv&255u); operation(base,false,GPU_ADD_SIGNED,prev,k,zero,d);
            operation(base+1u,false,GPU_INTERPOLATE,prev,dd,c,d);
            return base+2u;
        }
    }
    /* (0 - B) * C + D = D - B * C: two stages, exact (B * C >= 0 and both the
     * RDP and the PICA clamp the result at 0). Without it, when the signed
     * form does not fit, 0 - B clamped to 0 and left D alone (Shadow Ball's
     * glow rings, (0 - T1) * PRIM_LOD + T0, drew T0 at full strength). */
    if(a.id==ZERO&&b.id!=ZERO&&c.id!=ZERO&&dd.id!=ZERO&&dd.id!=COMBINED&&extra.id==ZERO&&
       one_constant(b,c,d)&&base+1u<6u) {
        operation(base,alpha,GPU_MODULATE,b,c,zero,d);
        operation(base+1u,alpha,GPU_SUBTRACT,dd,prev,zero,d);
        return base+2u;
    }
    if(signed_ok&&takes_signed(a,b,c,dd)&&base<=2u&&one_constant(c,dd,d)&&
       one_constant(c,extra,d)&&(extra.id==ZERO||is_constant(extra))) {
        operation(base,alpha,GPU_SUBTRACT,b,a,zero,d);                   /* n */
        if(extra.id!=ZERO) operation(base+1,alpha,GPU_MULTIPLY_ADD,prev,c,extra,d); /* n*C + K */
        else operation(base+1,alpha,GPU_MODULATE,prev,c,zero,d);          /* n*C */
        if(!plan_only) { if(alpha) buffer_mask_alpha|=1u<<(base+1); else buffer_mask_rgb|=1u<<(base+1); }
        operation(base+2,alpha,GPU_SUBTRACT,a,b,zero,d);                 /* p */
        operation(base+3,alpha,GPU_MULTIPLY_ADD,prev,c,dd,d);            /* D + p*C */
        operation(base+4,alpha,GPU_SUBTRACT,prev,buffer,zero,d);         /* - n*C (- K) */
        return base+5;
    }
    /* A second cycle of 0 * 0 + COMBINED passes the first cycle through: the
     * unused stages already do that, and the stage it would take is the one
     * the blender's fog needs (Rain Dance darkens the arena floor, whose first
     * cycle is the five-stage signed (SHADE - PRIM) * PRIM_A + TEX0). */
    if((eq(a,b)||c.id==ZERO)&&swap&&dd.id==COMBINED&&dd.alpha==alpha&&base>0u) return base;
    if(eq(a,b)||c.id==ZERO) { operation(base,alpha,GPU_REPLACE,dd,zero,zero,d); return base+1; }
    else if(b.id==ZERO) {
        /* (1 - 0) * C: ONE and a constant C would share the stage's one
         * constant register (the intro's Pichu backdrop, alpha (1 - 0) * PRIM,
         * came out 1 instead of PRIM's 0.5 and drew opaque). */
        /* A colour times a constant's alpha (TEX0 * ENV_ALPHA): carry that alpha
         * in the RGB bytes of a literal, so the stage's alpha byte stays free
         * for the alpha half (Free Battle: alpha TEX0 * PRIM in the same stage). */
        if(!alpha&&c.alpha&&is_constant(c)&&!is_constant(a)) {
            const unsigned v=constant_word(c,d)&255u;
            literal_color=(v<<24)|(v<<16)|(v<<8)|255u; c=(Source){LITERAL,false};
        }
        /* A * C + COMBINED: in one stage, since COMBINED is the previous stage
         * and a stage holding A * C first would replace it (Shadow Ball's ball,
         * second cycle (1 - 0) * PRIM_LOD + COMBINED, came out 2 * PRIM_LOD:
         * a flat pink blob instead of the dark sphere). */
        if(dd.id==COMBINED) {
            if(a.id==ONE&&a.alpha==c.alpha) operation(base,alpha,GPU_ADD,c,dd,zero,d);
            else if(c.id==ONE&&a.alpha==c.alpha) operation(base,alpha,GPU_ADD,a,dd,zero,d);
            else if(is_constant(a)&&is_constant(c)&&!one_constant(a,c,d)) {
                const uint32_t av=constant_word(a,d),cv=constant_word(c,d);
                uint32_t product=0;
                for(unsigned i=0;i<4u;++i) product|=(uint32_t)mul_bytes(operand_byte(a,av,i),operand_byte(c,cv,i))<<(8u*i);
                literal_color=product;
                Source k={LITERAL,false};
                operation(base,alpha,GPU_ADD,k,dd,zero,d);
            } else operation(base,alpha,GPU_MULTIPLY_ADD,a,c,dd,d);
            return base+1;
        }
        if(a.id==ONE&&a.alpha==c.alpha) operation(base,alpha,GPU_REPLACE,c,zero,zero,d);
        else if(c.id==ONE&&a.alpha==c.alpha) operation(base,alpha,GPU_REPLACE,a,zero,zero,d);
        else operation(base,alpha,GPU_MODULATE,a,c,zero,d);
        if(dd.id!=ZERO) { operation(base+1,alpha,GPU_ADD,prev,dd,zero,d); return base+2; }
        return base+1;
    } else if(eq(b,dd)) {
        const bool constants=is_constant(a)&&is_constant(b)&&!eq(a,b)&&a.alpha==b.alpha;
        /* (PRIM - ENV) * COMBINED + ENV: fold the two constants into their
         * difference, keeping the stage's other operand free for COMBINED. */
        if(constants&&c.id==COMBINED) {
            const uint32_t av=constant_word(a,d),bv=constant_word(b,d);
            /* A component where A < B saturates to B under the positive form;
             * that is still closer than the flat color the fallback gives. */
            const int dir=constant_direction(av,bv,alpha||a.alpha);
            /* Mixed signs (Stadium 2 intro, Pichu: PRIM yellow, ENV cyan --
             * red rises with COMBINED, blue falls): the folded difference
             * would lose the falling channels. Exact form A*C + B*(1 - C):
             * C goes into the combiner buffer from the stage that formed it,
             * then C*A and (1 - buffer)*B + previous, one constant each. */
            if(dir==0&&!alpha&&!a.alpha&&!b.alpha&&base>=1u&&base-1u<=3u&&base+1u<6u) {
                operation(base,alpha,GPU_MODULATE,prev,a,zero,d);
                if(base+2u>stages_used) stages_used=base+2u;
                if(!plan_only) {
                    buffer_mask_rgb|=1u<<(base-1u);
                    C3D_TexEnv* e=C3D_GetTexEnv(base+1u);
                    C3D_TexEnvSrc(e,C3D_RGB,GPU_PREVIOUS_BUFFER,GPU_CONSTANT,GPU_PREVIOUS);
                    C3D_TexEnvFunc(e,C3D_RGB,GPU_MULTIPLY_ADD);
                    C3D_TexEnvOpRgb(e,GPU_TEVOP_RGB_ONE_MINUS_SRC_COLOR,GPU_TEVOP_RGB_SRC_COLOR,GPU_TEVOP_RGB_SRC_COLOR);
                    e->color=(e->color&0xff000000u)|(constant(bv)&0x00ffffffu);
                }
                return base+2;
            }
            Source k={LITERAL,a.alpha},kb={LITERAL,b.alpha};
            literal_color=dir<0?subtract_words(bv,av):subtract_words(av,bv);
            operation(base,alpha,GPU_MODULATE,k,c,zero,d);
            literal_color=bv;
            /* A - B kept its sign in `dir`: add B back, or subtract the
             * difference from it. */
            if(dir<0) operation(base+1,alpha,GPU_SUBTRACT,kb,prev,zero,d);
            else operation(base+1,alpha,GPU_ADD,prev,kb,zero,d);
            return base+2;
        }
        /* Fade by a constant factor: A * C + B * (1 - C) with C constant and
         * one of A, B constant too (e.g. (ENV - SHADE) * ENV_ALPHA + SHADE).
         * Both products are known, so each stage gets a single constant. */
        if(is_constant(c)&&(is_constant(a)||is_constant(b))&&!(is_constant(a)&&is_constant(b))) {
            const uint32_t cv=constant_word(c,d);
            const bool fold_a=is_constant(a);
            const uint32_t fv=constant_word(fold_a?a:b,d);
            const Source other=fold_a?b:a;
            uint32_t scale=0,offset=0;
            for(unsigned i=0;i<4;++i) {
                const unsigned cb=operand_byte(c,cv,i),fb=operand_byte(fold_a?a:b,fv,i);
                /* fold_a: prev = B * (1 - C), then + A * C.
                 * else:   prev = A * C,       then + B * (1 - C). */
                scale|=(uint32_t)(fold_a?255u-cb:cb)<<(8u*i);
                offset|=(uint32_t)mul_bytes(fb,fold_a?cb:255u-cb)<<(8u*i);
            }
            Source k={LITERAL,false};
            literal_color=scale; operation(base,alpha,GPU_MODULATE,other,k,zero,d);
            literal_color=offset; operation(base+1,alpha,GPU_ADD,prev,k,zero,d);
            return base+2;
        }
        /* N64 background: (ENV - PRIM) * TEXEL0 + PRIM. A PICA stage
         * has ONE constant color; assigning both constants there erases
         * the texture modulation. Preserve A in the preceding stage. */
        if(constants && (c.id==TEX0||c.id==TEX1||c.id==SHADE)) {
            operation(base,alpha,GPU_REPLACE,a,zero,zero,d);
            operation(base+1,alpha,GPU_INTERPOLATE,prev,b,c,d);
            return base+2;
        }
        operation(base,alpha,GPU_INTERPOLATE,a,b,c,d);
        return base+1;
    }
    else {
        /* One PICA stage holds one constant color: (A - B) with two constants
         * is subtracted here, leaving the stage's other operand free for
         * COMBINED. */
        unsigned stage=base;
        if(is_constant(a)&&is_constant(b)&&!eq(a,b)&&a.alpha==b.alpha&&!is_constant(c)) {
            literal_color=subtract_words(constant_word(a,d),constant_word(b,d));
            Source k={LITERAL,a.alpha};
            operation(stage++,alpha,GPU_MODULATE,k,c,zero,d);
        } else {
            operation(stage++,alpha,GPU_SUBTRACT,a,b,zero,d);
            if(stage<6) operation(stage++,alpha,GPU_MODULATE,prev,c,zero,d);
        }
        /* The trailing ADD is only emitted when D contributes, so this fits in
         * the three stages a two-cycle half has. */
        if(dd.id!=ZERO&&stage<6) operation(stage++,alpha,GPU_ADD,prev,dd,zero,d);
        return stage;
    }
    return base+1;
}
/* Both cycles' channels; returns the stages they need. The second cycle
 * starts after the longer half of the first (COMBINED is the previous
 * stage). `signed_ok` allows the exact signed form. */
static unsigned combiner_cycles(const PsrDrawState* d,unsigned cycle,bool signed_ok) {
    unsigned rgb[2][4],alpha[2][4]; mux_fields(d,rgb,alpha);
    const Source none_rgb={ZERO,false},none_alpha={ZERO,true};
    stages_used=0;
    /* In one-cycle mode RDP uses the second mux cycle. */
    if(cycle==0) {
        channel(0,false,rgb[1],false,signed_ok,none_rgb,d);
        channel(0,true,alpha[1],false,signed_ok,none_alpha,d);
        return stages_used;
    }
    /* A second cycle of (COMBINED - K) * C with a constant K and no D folds K
     * into the first cycle's signed form, which leaves one stage for C: the
     * arena floor is (T0 - T1) * ENV_A + SHADE, then (COMBINED - ENV) * PRIM. */
    Source a1,b1,c1,d1,a2,b2,c2,d2;
    operands(rgb[0],false,false,&a1,&b1,&c1,&d1);
    operands(rgb[1],false,true,&a2,&b2,&c2,&d2);
    const bool fold=signed_ok&&takes_signed(a1,b1,c1,d1)&&one_constant(c1,d1,d)&&one_constant(c1,b2,d)&&
                    a2.id==COMBINED&&!a2.alpha&&is_constant(b2)&&!b2.alpha&&c2.id!=ZERO&&d2.id==ZERO;
    const unsigned rgb_end=channel(0,false,rgb[0],false,signed_ok,fold?b2:none_rgb,d);
    const unsigned alpha_end=channel(0,true,alpha[0],false,signed_ok,none_alpha,d);
    const unsigned base=rgb_end>alpha_end?rgb_end:alpha_end;
    if(fold) { Source prev={COMBINED,false},z={ZERO,false}; operation(base,false,GPU_MODULATE,prev,c2,z,d); }
    else channel(base,false,rgb[1],true,signed_ok,none_rgb,d);
    /* A second alpha cycle that is plain 0 needs no constant and reads
     * nothing: write it right after the first alpha cycle, so it does not
     * take a stage past the colour's (the Rain Dance floor needs that one for
     * its fog). Only when the colour's second cycle does not read COMBINED
     * alpha, which would then see 0 instead of the first cycle's alpha. */
    Source aa,ab,ac,ad; operands(alpha[1],true,true,&aa,&ab,&ac,&ad);
    const bool rgb_reads_alpha=(a2.id==COMBINED&&a2.alpha)||(b2.id==COMBINED&&b2.alpha)||
                               (c2.id==COMBINED&&c2.alpha)||(d2.id==COMBINED&&d2.alpha);
    const bool alpha_zero=(eq(aa,ab)||ac.id==ZERO)&&ad.id==ZERO;
    if(alpha_zero&&!rgb_reads_alpha&&!fold&&alpha_end<base) {
        /* PREVIOUS - PREVIOUS: 0 without touching the stage's constant, whose
         * alpha byte the colour half may be reading (PRIM_A). */
        if(!plan_only) {
            C3D_TexEnv* e=C3D_GetTexEnv(alpha_end);
            C3D_TexEnvSrc(e,C3D_Alpha,GPU_PREVIOUS,GPU_PREVIOUS,GPU_PREVIOUS);
            C3D_TexEnvOpAlpha(e,GPU_TEVOP_A_SRC_ALPHA,GPU_TEVOP_A_SRC_ALPHA,GPU_TEVOP_A_SRC_ALPHA);
            C3D_TexEnvFunc(e,C3D_Alpha,GPU_SUBTRACT);
        }
    }
    else channel(base,true,alpha[1],true,signed_ok,none_alpha,d);
    return stages_used;
}
/* A first cycle (A - K) * C + D with constants K and D, then COMBINED or
 * COMBINED * X: the signed form takes five stages and the second cycle the
 * sixth, so the first blender's fog had no stage (the Poké Ball darkening on
 * the floor of Earl's classroom: (T1 - PRIM) * T0 + ENV, then * SHADE; its
 * light layer (T0 - PRIM) * SHADE + ENV). Exactly:
 * (A - K) * C + D = lerp(A, K, C) + (D - K), one INTERPOLATE stage, then the
 * positive channels of D - K added and the negative ones subtracted, each
 * clamped like the RDP's result. Returns false when the draw does not match
 * or would not leave stage 6 free. Plans when plan_only, else writes. */
static bool lerp_split_plan(const PsrDrawState* d) {
    unsigned rgb[2][4],alpha[2][4]; mux_fields(d,rgb,alpha);
    const Source none_alpha={ZERO,true},z={ZERO,false},prev={COMBINED,false};
    Source a1,b1,c1,d1,a2,b2,c2,d2;
    operands(rgb[0],false,false,&a1,&b1,&c1,&d1);
    operands(rgb[1],false,true,&a2,&b2,&c2,&d2);
    if(a1.id==COMBINED||is_constant(a1)||a1.id==ZERO||a1.id==NOISE||!is_constant(b1)||b1.alpha||
       c1.id==COMBINED||is_constant(c1)||c1.id==ZERO||(d1.id!=ZERO&&(!is_constant(d1)||d1.alpha))) return false;
    const bool pass=(c2.id==ZERO||eq(a2,b2))&&d2.id==COMBINED&&!d2.alpha;
    const bool modulate=a2.id==COMBINED&&!a2.alpha&&b2.id==ZERO&&d2.id==ZERO&&c2.id!=ZERO&&c2.id!=COMBINED;
    if(!pass&&!modulate) return false;
    const uint32_t k=constant_word(b1,d),dv=d1.id==ZERO?0u:constant_word(d1,d);
    uint32_t up=0,down=0;
    for(unsigned i=1;i<4u;++i) {   /* R, G, B bytes of RRGGBBAA */
        const unsigned x=(dv>>(8*i))&255u,y=(k>>(8*i))&255u;
        if(x>y) up|=(x-y)<<(8*i); else down|=(y-x)<<(8*i);
    }
    stages_used=0;
    operation(0,false,GPU_INTERPOLATE,a1,b1,c1,d);
    unsigned s=1;
    const Source lit={LITERAL,false};
    if(up) { literal_color=up|0xffu; operation(s++,false,GPU_ADD,prev,lit,z,d); }
    if(down) { literal_color=down|0xffu; operation(s++,false,GPU_SUBTRACT,prev,lit,z,d); }
    const unsigned alpha_end=channel(0,true,alpha[0],false,true,none_alpha,d);
    const unsigned base=s>alpha_end?s:alpha_end;
    if(modulate) operation(base,false,GPU_MODULATE,prev,c2,z,d);
    channel(base,true,alpha[1],true,true,none_alpha,d);
    return stages_used<6u;
}
/* Un rectángulo sin textura en modo de 1/2 ciclos pasa por el combinador de
 * verdad en el RDP. Si este solo lee constantes (PRIM, ENV, 1, 0), el
 * resultado es el del combinador, no el color del vértice: los recuadros de
 * las respuestas del quiz japonés son (0,0,0,0x64) de PRIM, negro
 * translúcido, y salían con el ENV opaco (blanco, o negro el elegido). */
static bool rect_combiner_constant(const PsrDrawState* d,unsigned cycle) {
    unsigned rgb[2][4],alpha[2][4]; mux_fields(d,rgb,alpha);
    const unsigned passes=cycle==1u?2u:1u;
    for(unsigned i=0;i<passes;++i)
        for(unsigned j=0;j<4u;++j) {
            const Source c=source(rgb[i][j],j,false),a=source(alpha[i][j],j,true);
            const unsigned ids[2]={c.id,a.id};
            for(unsigned k=0;k<2u;++k)
                if(ids[k]==TEX0||ids[k]==TEX1||ids[k]==SHADE||ids[k]==NOISE||ids[k]==LOD) return false;
        }
    return true;
}
static void combiner(const PsrDrawState* d,bool rect) {
    environment_in_shade=combiner_environment_in_shade(d,rect);
    compact_fog_plan=false;
    for(unsigned i=0;i<6;++i) C3D_TexEnvInit(C3D_GetTexEnv(i));
    stages_used=0; buffer_mask_rgb=buffer_mask_alpha=0;
    unsigned cycle=(d->other_h>>20)&3;
    if(cycle>=2 || (rect&&!d->texture&&!rect_combiner_constant(d,cycle))) {
        C3D_TexEnvBufUpdate(C3D_Both,0);
        Source a={d->texture?TEX0:SHADE,false},z={ZERO,false};
        operation(0,false,GPU_REPLACE,a,z,z,d); a.alpha=true; operation(0,true,GPU_REPLACE,a,z,z,d); return;
    }
    plan_only=true;
    bool signed_ok=combiner_cycles(d,cycle,true)<=6u;
    /* Preserve ordinary draws' plans. Only compact when a supported first
     * blender fog fade would otherwise be discarded for lack of stage 6.
     * Keep the same exact plan at fog alpha zero too: a second-cycle shade
     * expression still needs the preceding COMBINED value preserved. */
    unsigned needed=signed_ok?stages_used:combiner_cycles(d,cycle,false);
    unsigned ol=d->other_l,p=ol>>30&3u,a=ol>>26&3u,m=ol>>22&3u,b=ol>>18&3u;
    bool fog=cycle==1u&&p==3u&&m==0u&&b==0u&&(a==2u||a==1u);
    bool lerp_plan=false;
    if(fog&&needed>=6u) {
        compact_fog_plan=true;
        if(combiner_cycles(d,cycle,true)<=5u)signed_ok=true;
        else { compact_fog_plan=false; lerp_plan=lerp_split_plan(d); }
    }
    plan_only=false;
    if(lerp_plan) { buffer_mask_rgb=buffer_mask_alpha=0; lerp_split_plan(d); }
    else combiner_cycles(d,cycle,signed_ok);
    C3D_TexEnvBufUpdate(C3D_RGB,(int)buffer_mask_rgb);
    C3D_TexEnvBufUpdate(C3D_Alpha,(int)buffer_mask_alpha);
    /* RDP fog blend, first blender cycle G_BL_CLR_FOG x G_BL_A_SHADE +
     * G_BL_CLR_IN x G_BL_1MA: fade the combined color toward the fog color by
     * shade alpha, which psr_gfx.c sets to the fog factor under G_FOG.  The
     * intro's clouds, water and models all draw this way.  It takes the last
     * TEV stage; the rare combiner that needs all six keeps its colors. */
    if(((d->other_l>>30)&3)==3 && ((d->other_l>>26)&3)==2 && stages_used<6) {
        Source fog={FOG,false},prev={COMBINED,false},shade_alpha={SHADE,true},prev_alpha={COMBINED,true},none={ZERO,true};
        operation(5,false,GPU_INTERPOLATE,fog,prev,shade_alpha,d);
        operation(5,true,GPU_REPLACE,prev_alpha,none,none,d);
    }
    /* G_RM_FOG_PRIM_A, G_BL_CLR_FOG x G_BL_A_FOG: the same fade by the fog
     * color's own alpha, a flat tint over the whole model (Recover). */
    else if(((d->other_l>>30)&3)==3 && ((d->other_l>>26)&3)==1 && stages_used<6) {
        Source fog={FOG,false},prev={COMBINED,false},fog_alpha={FOG,true},prev_alpha={COMBINED,true},none={ZERO,true};
        /* Alpha first: its pass-through writes the stage constant's alpha
         * byte, which the colour half then sets to the fog alpha it reads. */
        operation(5,true,GPU_REPLACE,prev_alpha,none,none,d);
        operation(5,false,GPU_INTERPOLATE,fog,prev,fog_alpha,d);
    }
}
#endif
