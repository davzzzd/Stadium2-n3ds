#include "native_expression.h"
#include <string.h>
_Static_assert(sizeof(NativeExpressionHeader)==64,"EXP1 header");
bool native_expression_view(const void *data,size_t bytes,const NativeMesh *mesh,NativeExpressions *out) {
    if(!data||((uintptr_t)data&3)||bytes<64||bytes>NATIVE_MAX_BYTES||!mesh||!mesh->header||!out)return false;
    const NativeExpressionHeader *h=data;
    if(h->magic!=NATIVE_EXPRESSION_MAGIC||h->version!=1||h->bytes!=bytes||h->reserved[0]||h->reserved[1]||
       h->batches!=mesh->header->batches||h->textures!=mesh->header->textures||h->programs>64||h->tracks>4096||
       h->samples>262144||h->mappings>65536)return false;
    size_t at=64;
    if(h->batch_offset!=at)return false;at+=(size_t)h->batches*12;
    if(h->program_offset!=at)return false;at+=(size_t)h->programs*24;
    if(h->track_offset!=at)return false;at+=(size_t)h->tracks*8;
    if(h->sample_offset!=at)return false;at+=(size_t)h->samples*4;
    if(h->mapping_offset!=at)return false;at+=(size_t)h->mappings*8;
    if(at!=bytes)return false;
    const uint8_t *p=data;
    NativeExpressions e={h,(const void*)(p+h->batch_offset),(const void*)(p+h->program_offset),
        (const void*)(p+h->track_offset),(const void*)(p+h->sample_offset),(const void*)(p+h->mapping_offset)};
    uint32_t next=0;
    for(unsigned i=0;i<h->programs;i++) {
        const NativeExpressionProgram *v=&e.programs[i];
        if(v->first!=next||v->channels>64||!v->frames||v->frames>4096||v->start>=v->frames||v->loop>=v->frames||v->flags!=2)return false;
        next+=v->channels;if(next>h->tracks)return false;
    }
    if(next!=h->tracks)return false;next=0;
    for(unsigned i=0;i<h->tracks;i++) {
        const NativeExpressionTrack *t=&e.tracks[i];
        if(t->first!=next||!t->count||t->count>4096)return false;
        next+=t->count;if(next>h->samples)return false;
    }
    if(next!=h->samples)return false;
    for(unsigned i=0;i<h->samples;i++)if(e.samples[i]>255)return false;
    next=0;
    for(unsigned b=0;b<h->batches;b++) {
        const NativeExpressionBatch *v=&e.batches[b];
        if(v->channel<-1||v->channel>=64||v->first!=next||v->count>256||(!v->count)!=(v->channel<0))return false;
        next+=v->count;if(next>h->mappings)return false;
        for(unsigned i=0;i<v->count;i++) {
            const NativeExpressionMapping *m=&e.mappings[v->first+i];
            if(m->source>255||m->texture>=h->textures||(i&&m->source<=e.mappings[v->first+i-1].source))return false;
            const NativeTexture *base=&mesh->textures[mesh->batches[b].texture],*t=&mesh->textures[m->texture];
            if(t->width!=base->width||t->height!=base->height)return false;
        }
        // All reachable values must have a mapping for this material, even
        // when several batches use the same channel with different palettes.
        if(v->channel>=0)for(unsigned i=0;i<h->programs;i++) {
            const NativeExpressionProgram *program=&e.programs[i];
            if((unsigned)v->channel>=program->channels)continue;
            const NativeExpressionTrack *t=&e.tracks[program->first+v->channel];
            for(unsigned s=0;s<t->count;s++) {
                unsigned source=e.samples[t->first+s],j=0;
                while(j<v->count&&e.mappings[v->first+j].source!=source)j++;
                if(j==v->count)return false;
            }
        }
    }
    if(next!=h->mappings)return false;*out=e;return true;
}
bool native_expression_texture(const NativeExpressions *e,const NativeMesh *mesh,unsigned batch,const NativeExpressionState *state,unsigned *out) {
    if(!e||!e->header||!mesh||!mesh->header||!out||batch>=e->header->batches)return false;
    unsigned value=mesh->batches[batch].texture;const NativeExpressionBatch *b=&e->batches[batch];
    if(state&&state->program!=NATIVE_EXPRESSION_NONE) {
        if(state->program>=e->header->programs)return false;
        const NativeExpressionProgram *p=&e->programs[state->program];
        if(b->channel>=0&&(unsigned)b->channel<p->channels) {
            const NativeExpressionTrack *t=&e->tracks[p->first+b->channel];
            unsigned at=state->frame<t->count?state->frame:t->count-1,source=e->samples[t->first+at];
            unsigned i=0;while(i<b->count&&e->mappings[b->first+i].source!=source)i++;
            if(i==b->count)return false;value=e->mappings[b->first+i].texture;
        }
    }
    *out=value;return true;
}
