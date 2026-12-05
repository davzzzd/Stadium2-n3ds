#include "ps2_rom.h"
#include "ps2_game.generated.h"
#include <stdlib.h>
#include <string.h>
#include <limits.h>
enum { CHUNK=65536 };
bool ps2_rom_init(Ps2Rom *r) {
    memset(r,0,sizeof(*r));r->scratch=malloc(CHUNK);return r->scratch!=NULL;
}
void ps2_rom_close(Ps2Rom *r) {
    for(unsigned i=0;i<r->count;++i)fclose(r->source[i].file);
    for(unsigned i=0;i<r->handles;++i)fclose(r->handle[i]);
    free(r->scratch);free(r->ahead_buf);free(r->cache);free(r->slot_of);free(r->block_of);free(r->used);free(r->pinned);free(r->seen);memset(r,0,sizeof(*r));
}
enum { BLOCK=32768 };
bool ps2_rom_cache(Ps2Rom *r,size_t bytes) { return ps2_rom_cache_ex(r,bytes,NULL,0); }
bool ps2_rom_cache_ex(Ps2Rom *r,size_t bytes,void *extra,size_t extra_bytes) { return ps2_rom_cache_buf(r,NULL,bytes,extra,extra_bytes); }
/* Quita la memoria de la caché a `r` (ps2_rom_close ya no la libera) para
 * pasársela a ps2_rom_cache_buf de otra ROM: al cambiar de idioma, el montón
 * fragmentado ya no dejaba volver a pedir los 32 MiB y la caché bajaba a 24. */
void *ps2_rom_take_cache(Ps2Rom *r,size_t *bytes) {
    void *c=r->cache;*bytes=c?(size_t)r->heap_slots*BLOCK:0;r->cache=NULL;return c;
}
bool ps2_rom_cache_buf(Ps2Rom *r,void *buf,size_t bytes,void *extra,size_t extra_bytes) {
    Ps2Source *s=r->count?&r->source[0]:NULL;
    if(!s||s->base!=0||r->cache)return false;
    unsigned blocks=(s->size+BLOCK-1)/BLOCK,slots=(unsigned)(bytes/BLOCK),more=extra?(unsigned)(extra_bytes/BLOCK):0;
    if(slots>blocks)slots=blocks;
    if(more>blocks-slots)more=blocks-slots;
    if(!slots)return false;
    r->cache=buf?buf:malloc((size_t)slots*BLOCK);r->slot_of=malloc(blocks*sizeof(int32_t));
    r->block_of=malloc((slots+more)*sizeof(uint32_t));r->used=calloc(slots+more,1);r->pinned=calloc(slots+more,1);
    if(!r->cache||!r->slot_of||!r->block_of||!r->used||!r->pinned){if(!buf)free(r->cache);free(r->slot_of);free(r->block_of);free(r->used);free(r->pinned);
        r->cache=NULL;r->slot_of=NULL;r->block_of=NULL;r->used=NULL;r->pinned=NULL;return false;}
    r->seen=calloc((blocks+7)/8,1);
    for(unsigned i=0;i<blocks;++i)r->slot_of[i]=-1;
    for(unsigned i=0;i<slots+more;++i)r->block_of[i]=UINT32_MAX;
    r->heap_slots=slots;r->extra=extra;r->slots=slots+more;r->blocks=blocks;r->hand=0;r->last_block=UINT32_MAX-1;
    return true;
}
/* Los primeros heap_slots huecos están en `cache`; el resto en la memoria extra. */
static uint8_t *slot_data(Ps2Rom *r,int32_t slot) {
    return (unsigned)slot<r->heap_slots?r->cache+(size_t)slot*BLOCK:r->extra+(size_t)((unsigned)slot-r->heap_slots)*BLOCK;
}
/* Un hueco libre por reloj; lo que hubiera en él sale de la caché. */
static int32_t take_slot(Ps2Rom *r) {
    while(r->used[r->hand]||r->pinned[r->hand]){r->used[r->hand]=0;r->hand=(r->hand+1)%r->slots;}
    int32_t slot=(int32_t)r->hand;r->hand=(r->hand+1)%r->slots;
    if(r->block_of[slot]!=UINT32_MAX)r->slot_of[r->block_of[slot]]=-1;else r->filled++;
    r->block_of[slot]=UINT32_MAX;r->used[slot]=1;
    return slot;
}
/* Bloque en caché (reemplazo por reloj); NULL si la lectura de la SD falla. */
static const uint8_t *cached_block(Ps2Rom *r,uint32_t block) {
    const uint32_t prev=r->last_block;r->last_block=block;
    int32_t slot=r->slot_of[block];
    if(slot>=0){r->used[slot]=1;r->hits++;return slot_data(r,slot);}
    Ps2Source *s=&r->source[0];uint32_t offset=block*BLOCK;
    /* Lectura anticipada: si el juego sigue por el bloque siguiente al último
     * que pidió (una DMA larga, o las de 4 KiB cada 32 KiB al lanzar una
     * Poké Ball), los siguientes que falten van en la misma lectura: cada
     * lectura de la SD cuesta unos 5 ms, casi todo latencia. */
    unsigned count=1;
    if(r->ahead>1&&r->ahead_buf&&block==prev+1)
        while(count<r->ahead&&block+count<r->blocks&&r->slot_of[block+count]<0)count++;
    size_t run=s->size-offset;if(run>(size_t)count*BLOCK)run=(size_t)count*BLOCK;
    int32_t slots[16];
    for(unsigned i=0;i<count;++i)slots[i]=take_slot(r);
    uint8_t *dst=count>1?r->ahead_buf:slot_data(r,slots[0]);
    /* El FILE que menos tiene que avanzar hasta `offset`; si todos están más
     * allá, el usado hace más tiempo (empieza desde el principio del archivo). */
    FILE *file=s->file;unsigned h=UINT32_MAX;uint32_t jump=offset;
    for(unsigned i=0;i<r->handles;++i)
        if(r->handle_pos[i]<=offset&&offset-r->handle_pos[i]<jump){jump=offset-r->handle_pos[i];h=i;}
    if(r->handles&&h==UINT32_MAX){h=0;for(unsigned i=1;i<r->handles;++i)if(r->handle_age[i]<r->handle_age[h])h=i;jump=offset;}
    if(h!=UINT32_MAX)file=r->handle[h];
    uint64_t t0=r->ticks?r->ticks():0;
    if(fseek(file,(long)offset,SEEK_SET)||fread(dst,1,run,file)!=run){
        for(unsigned i=0;i<count;++i)r->used[slots[i]]=0;
        return NULL;
    }
    if(h!=UINT32_MAX){r->handle_pos[h]=offset+(uint32_t)run;r->handle_age[h]=++r->clock;}
    uint64_t took=0;
    if(r->ticks){uint64_t t=took=r->ticks()-t0;
        if(t>r->miss_max){r->miss_max=t;r->miss_max_offset=offset;r->miss_max_jump=jump;r->miss_max_handle=h;}
        if(r->on_miss)r->on_miss(offset,t,h);}
    for(unsigned i=0;i<count;++i) {
        if(count>1)memcpy(slot_data(r,slots[i]),dst+(size_t)i*BLOCK,i+1<count?BLOCK:run-(size_t)i*BLOCK);
        r->block_of[slots[i]]=block+i;r->slot_of[block+i]=slots[i];
    }
    /* Sólo el pedido queda marcado como usado: los anticipados que no se
     * lleguen a pedir salen en la siguiente vuelta del reloj. */
    for(unsigned i=1;i<count;++i)r->used[slots[i]]=0;
    r->misses+=count;r->reads++;
    if(r->seen) {
        const bool again=(r->seen[block>>3]>>(block&7))&1;
        if(again)r->miss_again++;else r->miss_new++;
        if(r->miss_log_n<64u)r->miss_log[r->miss_log_n++]=(uint16_t)(block|(again?0x8000u:0u));
        if(!again&&r->learn_on&&r->learn_n<256u)r->learn[r->learn_n++]=(uint16_t)block;
        for(unsigned i=0;i<count;++i)r->seen[(block+i)>>3]|=(uint8_t)(1u<<((block+i)&7));
    }
    /* Las lecturas lentas de la SD (130-170 ms en vez de 5) se repiten en los
     * mismos bloques de una partida a otra: el bloque se queda fijo. */
    if(r->pin_slow&&took>r->pin_slow&&count==1&&r->pins<r->pin_max) {
        r->pinned[slots[0]]=1;r->pins++;
        if(r->on_slow)r->on_slow(offset,took);
    }
    return slot_data(r,slots[0]);
}
static void rom_lock(Ps2Rom *r){if(r->lock)r->lock(r->lock_ctx);}
static void rom_unlock(Ps2Rom *r){if(r->unlock)r->unlock(r->lock_ctx);}
size_t ps2_rom_cache_shrink(Ps2Rom *r,size_t bytes) {
    if(!r->cache||!r->heap_slots)return 0;
    rom_lock(r);
    unsigned drop=(unsigned)((bytes+BLOCK-1)/BLOCK);
    if(drop+8>r->heap_slots)drop=r->heap_slots>8?r->heap_slots-8:0;   /* quedan al menos 8 huecos */
    if(!drop){rom_unlock(r);return 0;}
    const unsigned keep=r->heap_slots-drop;
    /* Los huecos que desaparecen (los últimos del montón): sus bloques salen. */
    for(unsigned i=keep;i<r->heap_slots;++i)
        if(r->block_of[i]!=UINT32_MAX){r->slot_of[r->block_of[i]]=-1;r->block_of[i]=UINT32_MAX;r->filled--;}
    /* Los de la memoria extra van detrás de los del montón: bajan `drop` posiciones. */
    const unsigned extra_n=r->slots-r->heap_slots;
    for(unsigned k=0;k<extra_n;++k) {
        const unsigned from=r->heap_slots+k,to=keep+k;
        r->block_of[to]=r->block_of[from];r->used[to]=r->used[from];r->pinned[to]=r->pinned[from];
        if(r->block_of[to]!=UINT32_MAX)r->slot_of[r->block_of[to]]=(int32_t)to;
    }
    r->slots-=drop;r->heap_slots=keep;r->hand=0;
    /* realloc a menos no mueve el bloque: el final vuelve al montón. */
    uint8_t *c=realloc(r->cache,(size_t)keep*BLOCK);
    if(c)r->cache=c;
    rom_unlock(r);
    return (size_t)drop*BLOCK;
}
bool ps2_rom_cached(Ps2Rom *r,uint32_t offset) {
    if(!r->cache||offset>=r->source[0].size)return false;
    rom_lock(r);const bool in=r->slot_of[offset/BLOCK]>=0;rom_unlock(r);
    return in;
}
bool ps2_rom_insert(Ps2Rom *r,uint32_t offset,const uint8_t *data,unsigned spare) {
    if(!r->cache||offset>=r->source[0].size)return false;
    const uint32_t block=offset/BLOCK;
    rom_lock(r);
    bool done=false;
    if(r->slot_of[block]<0&&r->filled+spare<r->slots) {
        /* Con huecos libres el reloj da con uno vacío: nada sale de la caché. */
        const int32_t slot=take_slot(r);
        size_t run=r->source[0].size-offset;if(run>BLOCK)run=BLOCK;
        memcpy(slot_data(r,slot),data,run);
        r->block_of[slot]=block;r->slot_of[block]=slot;r->used[slot]=0;
        if(r->seen)r->seen[block>>3]|=(uint8_t)(1u<<(block&7));
        r->inserted++;done=true;
    }
    rom_unlock(r);
    return done;
}
unsigned ps2_rom_take_learned(Ps2Rom *r,uint16_t *out,unsigned cap) {
    rom_lock(r);
    unsigned n=r->learn_n<cap?r->learn_n:cap;
    memcpy(out,r->learn,n*sizeof(*out));r->learn_n=0;
    rom_unlock(r);
    return n;
}
bool ps2_rom_pin(Ps2Rom *r,uint32_t offset) {
    if(!r->cache||offset>=r->source[0].size||r->pins>=r->pin_max)return false;
    uint32_t block=offset/BLOCK;
    if(r->slot_of[block]<0&&!cached_block(r,block))return false;
    int32_t slot=r->slot_of[block];
    if(!r->pinned[slot]){r->pinned[slot]=1;r->pins++;}
    return true;
}
unsigned ps2_rom_readahead(Ps2Rom *r,unsigned n) {
    if(n>16)n=16;
    if(n>1&&!r->ahead_buf)r->ahead_buf=malloc((size_t)n*BLOCK);
    r->ahead=r->ahead_buf?n:1;
    return r->ahead;
}
unsigned ps2_rom_preload(Ps2Rom *r,uint32_t from,uint32_t to) {
    if(!r->cache||from>=to)return 0;
    if(to>r->source[0].size)to=r->source[0].size;
    unsigned n=0;
    for(uint32_t b=from/BLOCK;b<(to+BLOCK-1)/BLOCK&&n<r->slots;++b,++n)if(!cached_block(r,b))break;
    return n;
}
unsigned ps2_rom_handles(Ps2Rom *r,const char *path,unsigned n) {
    if(!r->count||r->source[0].base!=0)return 0;
    if(n>8)n=8;
    while(r->handles<n) {
        FILE *f=fopen(path,"rb");if(!f)break;
        setvbuf(f,NULL,_IONBF,0);
        r->handle[r->handles]=f;r->handle_pos[r->handles]=0;r->handle_age[r->handles]=0;r->handles++;
    }
    return r->handles;
}
bool ps2_rom_add(Ps2Rom *r,const char *path,uint32_t base,uint32_t size) {
    uint64_t end=(uint64_t)base+size;
    if(!r->scratch||!size||end>UINT32_MAX||r->count==4)return false;
    for(unsigned i=0;i<r->count;++i) {
        Ps2Source *s=&r->source[i];
        if((uint64_t)base<s->base+(uint64_t)s->size&&s->base<end)return false;
    }
    FILE *f=fopen(path,"rb");if(!f)return false;
    if(fseek(f,0,SEEK_END)||ftell(f)!=(long)size){fclose(f);return false;}
    r->source[r->count++]=(Ps2Source){f,base,size};return true;
}
static Ps2Source *source_for(Ps2Rom *r,uint32_t a) {
    for(unsigned i=0;i<r->count;++i) {
        Ps2Source *s=&r->source[i];
        if(a>=s->base&&a-s->base<s->size)return s;
    }
    return NULL;
}
static bool range_ok(Ps2Rom *r,uint32_t a,size_t n) {
    if(!r->scratch||n>UINT32_MAX||(uint64_t)a+n>UINT32_MAX)return false;
    while(n) {
        Ps2Source *s=source_for(r,a);if(!s)return false;
        size_t run=s->size-(a-s->base);if(run>n)run=n;
        a+=(uint32_t)run;n-=run;
    }
    return true;
}
bool ps2_rom_read(Ps2Rom *r,uint32_t a,void *out,size_t n) {
    if((n&&!out)||!range_ok(r,a,n))return false;
    uint8_t *p=out;
    if(r->cache&&a<r->source[0].size&&(uint64_t)a+n<=r->source[0].size) {
        /* Bajo el candado hasta copiar: el otro hilo no puede tomar el hueco. */
        rom_lock(r);
        while(n) {
            const uint8_t *b=cached_block(r,a/BLOCK);if(!b){rom_unlock(r);return false;}
            size_t off=a%BLOCK,run=BLOCK-off;if(run>n)run=n;
            memcpy(p,b+off,run);p+=run;a+=(uint32_t)run;n-=run;
        }
        rom_unlock(r);
        return true;
    }
    while(n) {
        Ps2Source *s=source_for(r,a);uint32_t offset=a-s->base;
        size_t run=s->size-offset;if(run>n)run=n;
        #if LONG_MAX < UINT32_MAX
        if(offset>(uint32_t)LONG_MAX)return false;
#endif
        if(fseek(s->file,(long)offset,SEEK_SET)||fread(p,1,run,s->file)!=run)return false;
        p+=run;a+=(uint32_t)run;n-=run;
    }
    return true;
}
bool ps2_rom_dma(Ps2Rom *r,uint32_t a,uint8_t *ram,size_t cap,uint32_t dst,size_t n) {
    if(!ram||(cap&3u)||dst>cap||n>cap-dst||!range_ok(r,a,n))return false;
    while(n) {
        size_t run=n>CHUNK?CHUNK:n;
        if(!ps2_rom_read(r,a,r->scratch,run))return false;
        size_t j=0;
        if(!(dst&3u))  /* palabras alineadas: de big-endian a la disposición de la RDRAM */
            for(;j+4<=run;j+=4){const uint8_t *q=r->scratch+j;
                *(uint32_t*)(ram+dst+(uint32_t)j)=(uint32_t)q[0]<<24|(uint32_t)q[1]<<16|(uint32_t)q[2]<<8|q[3];}
        for(;j<run;++j)ram[(dst+(uint32_t)j)^3u]=r->scratch[j];
        a+=(uint32_t)run;dst+=(uint32_t)run;n-=run;
    }
    return true;
}
bool ps2_rom_validate(Ps2Rom *r) {
    uint8_t h[64];const uint8_t magic[]={0x80,0x37,0x12,0x40};
    const uint8_t revision[]={0xee,0x4f,0xd7,0xc2,0x9c,0xf1,0xd9,0x38};   /* JP (NP3J) */
    Ps2Source *s=source_for(r,0);
    return s&&s->base==0&&s->size==PS2_ROM_SIZE&&ps2_rom_read(r,0,h,sizeof(h))&&
        !memcmp(h,magic,4)&&!memcmp(h+16,revision,8)&&!memcmp(h+59,"NP3J",4)&&h[63]==0;
}
bool ps2_rom_prepare(Ps2Rom *r,uint8_t *ram,size_t cap) {
    if(cap<PS2_RAM_SIZE||!ps2_rom_validate(r))return false;
    if(!ps2_rom_dma(r,PS2_RESIDENT_ROM,ram,cap,PS2_RESIDENT_RAM,PS2_RESIDENT_SIZE))return false;
    for(uint32_t i=0;i<PS2_BSS_SIZE;++i)ram[(PS2_BSS_RAM+i)^3u]=0;
    for(unsigned i=0;i<4;++i)ram[(0x318u+i)^3u]=(uint8_t)(PS2_RAM_SIZE>>(24-8*i));
    return true;
}
