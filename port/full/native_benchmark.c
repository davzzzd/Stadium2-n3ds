/* Identical captured inputs, isolated scratch RAM, no real RDRAM writes. */
#include "native_benchmark.h"
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
enum { RAM_BYTES=0x130000, HEADER=0x10000, TABLE=0x10100, SCALES=0x11000,
       ROTATIONS=0x21000, TRANSLATIONS=0x31000, CONTEXT=0x1263b0 };
typedef struct {uint32_t kind;int32_t channel;uint8_t a[64],b[64],scale[12];} Case;
typedef struct {
    uint64_t hz,pose,camera,effects,input,time[5][2];
    uint32_t actor,frame,eye,calls[5],status,mismatches,mismatch_mask;
} Sample;
static Sample samples[PS2_NATIVE_BENCH_SAMPLES];
static Case cases[PS2_NATIVE_BENCH_CASES];
static unsigned count,idles,ncases,error;
static unsigned track_bytes[3];
static uint32_t actor,current_actor;
static bool collecting,prepared,have_channels,saved;
static uint8_t *scratch;
static char filename[256];
static const char columns[]="sample,schema,actor,clip,frame,eye,hz,reps,original_first,status,mismatches,mismatch_mask,pose_hash,camera_hash,effects_hash,input_hash,calls_rotate,calls_concat,calls_scale,calls_local,calls_channels,original_rotate,native_rotate,original_concat,native_concat,original_scale,native_scale,original_local,native_local,original_channels,native_channels\n";
static bool span(uint32_t a,unsigned n){return (a&0xff800000u)==0x80000000u&&n<=0x800000&&(a&0x7fffff)<=0x800000-n;}
static uint32_t word(const uint8_t *r,uint32_t a){uint32_t v;memcpy(&v,r+(a&0x7fffff),4);return v;}
static unsigned byte(const uint8_t *r,uint32_t a){return r[(a&0x7fffff)^3];}
static unsigned half(const uint8_t *r,uint32_t a){return byte(r,a)*256+byte(r,a+1);}
static void put(uint32_t at,uint32_t v){memcpy(scratch+at,&v,4);}
static uint64_t hash(uint64_t h,const void *p,size_t n){const uint8_t *b=p;for(size_t i=0;i<n;i++)h=(h^b[i])*UINT64_C(1099511628211);return h;}
static uint64_t digest(const void *p,size_t n){return hash(UINT64_C(14695981039346656037),p,n);}
void ps2_native_benchmark_init(const char *directory) {
    free(scratch);scratch=calloc(1,RAM_BYTES);
    count=idles=ncases=0;actor=current_actor=0;collecting=prepared=have_channels=saved=false;error=scratch?0:1;
    snprintf(filename,sizeof(filename),"%s/native-benchmark-v6.csv",directory);
    FILE *f=fopen(filename,"w");if(f){fputs(columns,f);fclose(f);}
}
unsigned ps2_native_benchmark_count(void){return count;}
unsigned ps2_native_benchmark_error(void){return error;}
bool ps2_native_benchmark_begin(const Ps2NativePacket *p) {
    collecting=scratch&&!error&&count<PS2_NATIVE_BENCH_SAMPLES&&p&&p->clip==0&&(!actor||p->actor==actor)&&idles%PS2_NATIVE_BENCH_STRIDE==0;
    ncases=0;prepared=have_channels=false;memset(track_bytes,0,sizeof(track_bytes));current_actor=p?p->actor:0;
    return true;
}
static bool channel_context(const uint8_t *r) {
    int active=(int32_t)word(r,0x80127ae0);if(active<0||active>1)return false;
    uint32_t c=0x80127ab0+24*active,h=word(r,c+4),t=word(r,c+8);
    if(byte(r,c)!=1||(byte(r,c+1)&~7u)||!span(h,28)||!span(t,540)||h!=word(r,current_actor+0x44)||half(r,h+8)!=54)return false;
    unsigned lengths[3]={0};
    for(unsigned i=0;i<54;i++) {
        uint32_t at=t+i*10;unsigned ns=byte(r,at),nr=byte(r,at+1),nt=byte(r,at+2);
        if(!ns||!nr||!nt||byte(r,at+3))return false;
        unsigned sizes[3]={ns>1?2*(half(r,at+4)+ns):0,
            nr>1?((half(r,at+6)+nr)*12+7)/8+3:0,
            nt>1?((half(r,at+8)+nt)*((byte(r,c+1)&4)?16:12)+7)/8+3:0};
        for(unsigned k=0;k<3;k++)if(sizes[k]>lengths[k])lengths[k]=sizes[k];
    }
    const unsigned dest[3]={SCALES,ROTATIONS,TRANSLATIONS};
    for(unsigned k=0;k<3;k++) {
        uint32_t source=word(r,c+12+4*k);
        if(lengths[k]>65536||(lengths[k]&&!span(source,lengths[k])))return false;
        if(lengths[k])for(unsigned i=0;i<lengths[k];i++)scratch[(dest[k]+i)^3]=byte(r,source+i);
        track_bytes[k]=lengths[k];
    }
    for(unsigned i=0;i<28;i++)scratch[(HEADER+i)^3]=byte(r,h+i);
    for(unsigned i=0;i<540;i++)scratch[(TABLE+i)^3]=byte(r,t+i);
    put(HEADER+12,0x80000000u+TABLE);
    for(unsigned k=0;k<3;k++)put(HEADER+16+4*k,0x80000000u+dest[k]);
    memcpy(scratch+CONTEXT,r+(c&0x7fffff),4);put(CONTEXT+4,0x80000000u+HEADER);put(CONTEXT+8,0x80000000u+TABLE);
    for(unsigned k=0;k<3;k++)put(CONTEXT+12+4*k,0x80000000u+dest[k]);
    put(0x1263e0,0);put((PS2_BENCH_ACTOR&0x7fffff)+0x44,0x80000000u+HEADER);
    return true;
}
void ps2_native_benchmark_capture(const uint8_t *r,unsigned kind,uint32_t a,uint32_t b,uint32_t scale,int channel) {
    if(!collecting||error)return;
    if(ncases>=PS2_NATIVE_BENCH_CASES||kind>PS2_NATIVE_BENCH_CHANNELS){error=2;return;}
    if(!prepared){memcpy(scratch+0x87e50,r+0x87e50,5120*4);prepared=true;}
    Case *p=&cases[ncases];memset(p,0,sizeof(*p));p->kind=kind;p->channel=channel;
    unsigned na=(kind==0||kind==3||kind==4)?12:64;
    unsigned nb=kind==1?64:kind==2?12:6;
    if(!span(a,na)||!span(b,nb)||((kind==0||kind==3||kind==4)&&!span(scale,12))){error=2;return;}
    memcpy(p->a,r+(a&0x7fffff),na);
    if(nb==6)for(unsigned i=0;i<6;i++)p->b[i]=byte(r,b+i);
    else memcpy(p->b,r+(b&0x7fffff),nb);
    if(kind==0||kind==3||kind==4)memcpy(p->scale,r+(scale&0x7fffff),12);
    if(kind==4&&!have_channels){have_channels=channel_context(r);if(!have_channels){error=2;return;}}
    ncases++;
}
static void prepare(const Case *p) {
    memcpy(scratch+(PS2_BENCH_A&0x7fffff),p->a,64);
    if(p->kind==0||p->kind==3||p->kind==4)for(unsigned i=0;i<6;i++)scratch[((PS2_BENCH_B&0x7fffff)+i)^3]=p->b[i];
    else memcpy(scratch+(PS2_BENCH_B&0x7fffff),p->b,64);
    memcpy(scratch+(PS2_BENCH_SCALE&0x7fffff),p->scale,12);
    memset(scratch+(PS2_BENCH_OUT&0x7fffff),0,96);
    if(p->kind==4){memcpy(scratch+(PS2_BENCH_OUT&0x7fffff),p->a,12);
        for(unsigned i=0;i<6;i++)scratch[((PS2_BENCH_OUT&0x7fffff)+32+i)^3]=p->b[i];
        memcpy(scratch+(PS2_BENCH_OUT&0x7fffff)+64,p->scale,12);}
}
static unsigned output(unsigned kind,uint8_t result[64]) {
    unsigned at=PS2_BENCH_OUT&0x7fffff;
    if(kind!=4){memcpy(result,scratch+at,64);return 64;}
    memcpy(result,scratch+at,12);for(unsigned i=0;i<6;i++)result[12+i]=scratch[(at+32+i)^3];
    memcpy(result+18,scratch+at+64,12);return 30;
}
void ps2_native_benchmark_record(const uint8_t *r,const Ps2NativePosePacket *p,bool native_math,uint64_t elapsed,uint64_t hz,
    unsigned geometry,unsigned omitted,unsigned restored,unsigned packed,unsigned channels,unsigned transforms,Ps2NativeMathRunner runner) {
    (void)elapsed;bool measure=collecting;collecting=false;
    if(!r||!p||!native_math||!hz||p->base.clip||p->base.magic!=PS2_NATIVE_SHARED_PACKET||p->bone_mask!=PS2_NATIVE_ALL_BONES||
       p->bytes!=sizeof(*p)||geometry!=79||omitted!=22||restored!=1||packed!=32||channels!=18||transforms!=62)return;
    unsigned at=p->base.actor&0x7fffff;
    if(!span(p->base.actor,0x168)||r[(at+0xa7)^3]!=10||(actor&&actor!=p->base.actor))return;
    actor=p->base.actor;idles++;
    if(!measure||!runner||!scratch||count>=PS2_NATIVE_BENCH_SAMPLES)return;
    Sample *s=&samples[count];memset(s,0,sizeof(*s));s->hz=hz;s->actor=actor;s->frame=(unsigned)p->base.frame;s->eye=p->base.texture;
    s->pose=digest(p,sizeof(*p));s->effects=digest(r+at+0xa8,160);s->input=digest(cases,ncases*sizeof(*cases));
    if(prepared)s->input=hash(s->input,scratch+0x87e50,5120*4);
    if(have_channels){const unsigned locations[3]={SCALES,ROTATIONS,TRANSLATIONS};
        s->input=hash(s->input,scratch+CONTEXT,4);s->input=hash(s->input,scratch+HEADER,28);s->input=hash(s->input,scratch+TABLE,540);
        for(unsigned k=0;k<3;k++)s->input=hash(s->input,scratch+locations[k],track_bytes[k]);}
    uint32_t camera=word(r,0x800961E8);s->camera=digest(&camera,0);
    if(camera&&span(camera,0xa4)){
        const uint8_t *c=r+(camera&0x7fffff);s->camera=digest(c+0x64,64);
        s->camera=hash(s->camera,c+0x1c,8);s->camera=hash(s->camera,c+0x28,24);s->camera=hash(s->camera,c+0x44,28);
    }
    if(error||ncases!=80||!have_channels){s->status=error?error:2;error=s->status;}
    else for(unsigned i=0;i<ncases&&!s->status;i++) {
        Case *c=&cases[i];s->calls[c->kind]++;uint8_t expected[2][64],actual[64];unsigned bytes=0;uint64_t ticks;
        for(unsigned mode=0;mode<2;mode++) {
            prepare(c);if(!runner(scratch,c->kind,c->channel,mode==0,&ticks)){s->status=3;break;}
            bytes=output(c->kind,expected[mode]);
        }
        if(s->status)break;
        bool mismatch=memcmp(expected[0],expected[1],bytes)!=0;
        for(unsigned rep=0;rep<4&&!s->status;rep++)for(unsigned position=0;position<2;position++) {
            unsigned first=((rep==1||rep==2)^(count&1))?1:0,mode=first^position;
            prepare(c);if(!runner(scratch,c->kind,c->channel,mode==0,&ticks)){s->status=3;break;}
            s->time[c->kind][mode]+=ticks;output(c->kind,actual);
            mismatch|=memcmp(expected[mode],actual,bytes)!=0;
        }
        if(mismatch){s->mismatches++;s->mismatch_mask|=1u<<c->kind;}
    }
    count++;if(s->status)error=s->status;
    if(count==32||error)ps2_native_benchmark_finish();
}
void ps2_native_benchmark_finish(void) {
    if(!saved&&count&&filename[0]) {
        FILE *f=fopen(filename,"w");if(f){bool ok=fputs(columns,f)>=0;
            for(unsigned i=0;i<count&&ok;i++){
                const Sample *s=&samples[i];ok=fprintf(f,"%u,6,%08" PRIx32 ",0,%u,%u,%" PRIu64 ",4,%u,%u,%u,%u,%016" PRIx64 ",%016" PRIx64 ",%016" PRIx64 ",%016" PRIx64,
                    i,s->actor,s->frame,s->eye,s->hz,!(i&1),s->status,s->mismatches,s->mismatch_mask,s->pose,s->camera,s->effects,s->input)>0;
                for(unsigned k=0;k<5&&ok;k++)ok=fprintf(f,",%u",s->calls[k])>0;
                for(unsigned k=0;k<5&&ok;k++)ok=fprintf(f,",%" PRIu64 ",%" PRIu64,s->time[k][0],s->time[k][1])>0;
                if(ok)ok=fputc('\n',f)!=EOF;
            }
            if(fclose(f))ok=false;saved=ok;
        }
    }
    free(scratch);scratch=NULL;collecting=false;
}
