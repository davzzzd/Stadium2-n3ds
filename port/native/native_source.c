#include "native_source.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
_Static_assert(sizeof(NativeSourceHeader)==80&&sizeof(NativeSourceRelocation)==12&&sizeof(NativeSourceDraw)==40&&
 sizeof(NativeSourceMaterial)==24&&sizeof(NativeSourceClip)==28,"PAB1 layout");
_Static_assert(sizeof(NativeSourceInitializer)==16,"PAB2 initializer layout");
_Static_assert(sizeof(NativeSourceBinding)==20,"PAB3 binding layout");
/* Material kind is the shader index; 0, 5 and 10 are flat, 5 and 10 unadmitted. */
static bool textured(uint32_t kind){return kind&&kind<15&&kind!=5&&kind!=10;}
static bool node_type(uint32_t t){return t==0||t==0xb||t==0x1d||t==0xe||t==0x18||t==0xf||t==0x13||t==0x14||t==0x15||t==0x19||t==0x1a||t==0x1b;}
/* Draw-time effects confined to their own lists or effect nodes. */
static bool texture_callback(uint32_t callback){
 return callback==0x81000088u||callback==0x81000068u||callback==0x81000048u||callback==0x81000050u||callback==0x81000140u;}
static bool bound_callback(uint32_t callback){
 return callback==0x81000080u||callback==0x81000078u||callback==0x81000058u||callback==0x81000060u||callback==0x81000030u||callback==0x81000040u||callback==0x81000038u||callback==0x81000070u||
        texture_callback(callback);}
/* FNV-1a 64. The prime is 2^40+0x1B3: shift and small multiply, exactly equal
 * to the generic product but far cheaper on the 32-bit ARM11. */
static inline uint64_t fnv_step(uint64_t h,unsigned byte){h^=byte;return (h<<40)+h*0x1b3u;}
static uint64_t hash_bytes(const void *data,size_t bytes) {
 const uint8_t *p=data;uint64_t h=UINT64_C(0xcbf29ce484222325);
 for(size_t i=0;i<bytes;i++)h=fnv_step(h,p[i]);return h;
}
static bool equal_hash(uint64_t v,const uint32_t h[2]){return (uint32_t)v==h[0]&&(uint32_t)(v>>32)==h[1];}
static uint32_t word(const uint8_t *p,size_t at){uint32_t v;memcpy(&v,p+at,4);return v;}
static uint64_t hash_word(uint64_t h,uint32_t v){for(int s=24;s>=0;s-=8)h=fnv_step(h,(v>>s)&255);return h;}
bool native_source_view(const void *data,size_t bytes,const NativeActor *actor,NativeSource *out) {
 if(!data||((uintptr_t)data&3)||bytes<80||bytes>1048576||!actor||!actor->header||!out)return false;
 const NativeSourceHeader *h=data;
 if(h->magic!=NATIVE_SOURCE_MAGIC||h->version<1||h->version>3||h->bytes!=bytes||h->record!=actor->header->record||(h->reserved[2]&~(h->version==3?0xffffff03u:0u))||
    /* v3 reserved[2] bit 0: live texture state, matching the embedded mesh;
     * bit 1: the root runs the phase-6 joint pass (resource flag 1);
     * bits 8-31: loader-reserved working storage after the body. */
    ((h->reserved[2]>>8)&7)||
    !!(h->reserved[2]&1)!=!!(actor->mesh.header->reserved[0]&NATIVE_MESH_LIVE_TEXTURE)||
    (h->version==1&&(h->reserved[0]||h->reserved[1]))||
    /* v3 may have no rows when it only declares live texture state. */
    (h->version>=2&&((!h->reserved[0]&&!(h->version==3&&h->reserved[2]))||h->reserved[0]>h->reserved[1]||!h->reserved[1]||h->reserved[1]>1024))||
    h->body<64||h->body>1048576||(h->body&3)||h->root>h->body-24||(h->root&3)||h->resource>h->body-20||(h->resource&3)||
    h->cache>h->body-4||(h->cache&3)||h->scale>h->body-16||(h->scale&3)||
    h->relocations>65536||!h->draws||h->draws>NATIVE_SOURCE_MAX_DRAWS||!h->materials||h->materials>1024||
    h->clips!=actor->animation.header->clips||h->clips>64||
    !equal_hash(hash_bytes(actor->header,actor->header->bytes),h->actor_hash))return false;
 size_t total=80+(size_t)h->relocations*12+(size_t)h->draws*40+(size_t)h->materials*24+(size_t)h->clips*28+(size_t)h->reserved[0]*(h->version==3?20:16);
 if(total!=bytes)return false;
 const uint8_t *p=data;NativeSource s={0};s.header=h;s.relocations=(const void*)(p+80);
 s.draws=(const void*)(s.relocations+h->relocations);s.materials=(const void*)(s.draws+h->draws);s.clips=(const void*)(s.materials+h->materials);
 if(h->version==3)s.bindings=(const void*)(s.clips+h->clips);else s.initializers=(const void*)(s.clips+h->clips);
 for(unsigned i=0;h->version==3&&i<h->reserved[0];i++) {
  const NativeSourceBinding *v=&s.bindings[i];
  if(v->node>=h->reserved[1]||(i&&v->node<=s.bindings[i-1].node)||!node_type(v->type)||(v->flags&~5u)||(!v->flags&&!v->callback)||
     (v->callback&&!bound_callback(v->callback))||(!v->callback&&v->param)||(v->callback==0x81000080u&&v->param)||
     (v->param&&(v->param<0x8ff00000u||v->param-0x8ff00000u>=h->body))||
     (texture_callback(v->callback)&&!(h->reserved[2]&1)))return false;
 }
 for(unsigned i=0;h->version==2&&i<h->reserved[0];i++) {
  const NativeSourceInitializer *v=&s.initializers[i];
  if(v->node>=h->reserved[1]||(i&&v->node<=s.initializers[i-1].node)||v->callback!=0x81000080u||v->param||!node_type(v->type))return false;
 }
 for(unsigned i=0;i<h->relocations;i++) {
  const NativeSourceRelocation *v=&s.relocations[i];
  if((v->offset&3)||v->offset>h->body-4||(i&&v->offset<=s.relocations[i-1].offset)||
     (v->kind!=2&&v->kind!=4&&v->kind!=5&&v->kind!=6))return false;
  if(v->kind<5){if(v->pair)return false;}
  else {unsigned n=0;while(n<h->relocations&&s.relocations[n].offset!=v->pair)n++;
   if(n==h->relocations||s.relocations[n].kind!=(v->kind==5?6u:5u)||s.relocations[n].pair!=v->offset)return false;}
 }
 unsigned next=0,batch=0;bool live_material=false;
 for(unsigned i=0;i<h->draws;i++){const NativeSourceDraw *d=&s.draws[i];
  if((d->dl&7)||d->dl>h->body-8||(d->type!=0x15&&d->type!=0x19)||d->bone>=actor->header->bones||
     d->material>=h->materials||(d->layer!=1&&d->layer!=4&&d->layer!=6&&d->layer!=7&&d->layer!=0x84)||(d->type==0x19?d->name!=-1:d->name<0||d->name>255)||
     d->first!=next||d->vertices%3||d->vertices>actor->header->vertices-next)return false;
  unsigned end=next+d->vertices;
  while(next<end){if(batch>=actor->mesh.header->batches)return false;
   const NativeBatch *b=&actor->mesh.batches[batch++];if(b->first!=next||b->count>end-next)return false;next+=b->count;}
  /* Lists may also clear G_LIGHTING (unlit batches) and set it again. */
  if((d->geometry_and|0x20600u)!=UINT32_MAX&&(d->geometry_and|0x20600u)!=0xffffffu)return false;
  if(d->geometry_or&~0x20601u)return false;
  if(d->layer!=1)live_material=true;
 }
 if(next!=actor->header->vertices)return false;
 for(unsigned i=0;i<h->materials;i++){const NativeSourceMaterial *m=&s.materials[i];
  if((m->kind!=0&&!textured(m->kind))||m->channel<-1||m->channel>=64||m->texture<-1||m->texture>=256||m->palette<-1||m->palette>=256||
     /* Without a bank index the texture comes from a live-texture callback. */
     (textured(m->kind)&&m->texture<0&&!(h->reserved[2]&1))||
     (m->setup&&(m->setup&7||m->setup>h->body-8)))return false;}
 for(unsigned i=0;i<h->materials;i++)if(s.materials[i].kind>1||(s.materials[i].kind==0&&s.materials[i].rgba!=0xffffffffu))live_material=true;
 if(!!(actor->mesh.header->reserved[0]&NATIVE_MESH_LIVE_MATERIAL)!=live_material)return false;
 for(unsigned i=0;i<h->clips;i++){const NativeSourceClip *c=&s.clips[i];
  if(c->bytes<32||c->bytes>1048576||(c->bytes&3)||(c->header&3)||c->header>c->bytes-28||c->flags>15||
     c->channels>384||c->channels%3||c->frames!=actor->animation.clips[i].frames)return false;}
 for(unsigned i=0;i<h->clips;i++) {
  const NativeSourceClip *c=&s.clips[i];const NativeKeyedClip *k=&actor->keyed[i];
  if(!!(c->flags&8)!=!!k->data)return false;
  if(k->data&&(c->bytes!=k->bytes||c->flags!=k->flags||c->channels!=k->channels||
      !equal_hash(hash_bytes(k->data,k->bytes),c->hash)))return false;
 }
 *out=s;return true;
}
bool native_source_load(const char *path,const NativeActor *actor,NativeSource *out) {
 if(!path||!out)return false;FILE *f=fopen(path,"rb");if(!f)return false;
 if(fseek(f,0,SEEK_END)){fclose(f);return false;}long n=ftell(f);
 if(n<80||n>1048576||fseek(f,0,SEEK_SET)){fclose(f);return false;}
 void *p=malloc((size_t)n);if(!p){fclose(f);return false;}bool ok=fread(p,1,(size_t)n,f)==(size_t)n;if(fclose(f))ok=false;
 NativeSource s;if(!ok||!native_source_view(p,(size_t)n,actor,&s)){free(p);return false;}s.storage=p;*out=s;return true;
}
void native_source_free(NativeSource *s){if(s){free(s->storage);memset(s,0,sizeof(*s));}}
bool native_source_model(const NativeSource *s,const void *words,size_t bytes,uint32_t module) {
 if(!s||!s->header||!words||bytes<s->header->body)return false;
 const NativeSourceHeader *h=s->header;
 /* Data pointers may also reach the working storage; it is not part of the identity. */
 uint32_t limit=h->body+(h->version==3?h->reserved[2]>>8:0);const uint8_t *p=words;uint64_t digest=UINT64_C(0xcbf29ce484222325);unsigned ri=0;
 for(unsigned at=0;at<h->body;at+=4) {
  uint32_t v=word(p,at);const NativeSourceRelocation *r=NULL;
  if(ri<h->relocations&&s->relocations[ri].offset==at)r=&s->relocations[ri++];
  if(at==h->cache||at==h->root+20)v=0;
  else if(r) {
   uint32_t address;
   if(r->kind==2){address=v;if(address<module||address-module>=limit)return false;v=address-module+0x8ff00000u;}
   else if(r->kind==4){address=0x80000000u|((v&0x3ffffffu)<<2);if(address<module||address-module>=h->body)return false;
    v=(v&0xfc000000u)|(((address-module+0x8ff00000u)&0xfffffffu)>>2);}
   else {uint32_t hi=r->kind==5?v:word(p,r->pair),lo=r->kind==6?v:word(p,r->pair);
    address=((hi&65535u)<<16)+(int16_t)lo;if(address<module||address-module>=limit)return false;
    address=address-module+0x8ff00000u;v=(v&0xffff0000u)|(r->kind==5?((address+0x8000u)>>16)&65535u:address&65535u);}
  }
  if(at==h->root)v&=~0x100u;
  digest=hash_word(digest,v);
 }
 return equal_hash(digest,h->model_hash);
}
bool native_source_clip(const NativeSourceClip *c,const void *words,size_t bytes,uint32_t base) {
 if(!c||!words||bytes<c->bytes)return false;const uint8_t *p=words;uint64_t digest=UINT64_C(0xcbf29ce484222325);
 for(unsigned at=0;at<c->bytes;at+=4){uint32_t v=word(p,at);
  if(at>=c->header+12&&at<c->header+28){if(v<base||v-base>=c->bytes)return false;v-=base;}
  digest=hash_word(digest,v);
 }
 return equal_hash(digest,c->hash);
}
