/* Game-thread residency, driven by exact original module load/reuse events.
 * Only dynamically owned pairs are reclaimed; pinned/borrowed resources stay.
 * The original loader must not reuse a module while its DLs remain pending.
 *
 * PACT/PAB pairs are read and validated by an optional background runner;
 * installation (barrier, retirement, registration) stays on the game thread.
 * Until a pair is installed its actor uses the original draws. Retired pairs
 * are kept in a bounded memory cache so a returning model needs no SD read. */
typedef struct {unsigned record,bytes;uint64_t hash;} SourceCatalogEntry;
static const SourceCatalogEntry source_catalog[]={
#include "../native/native_source_catalog.inc"
};
enum {SOURCE_MODULES=128,SOURCE_BUDGET=8u*1024u*1024u,SOURCE_CACHE_BUDGET=6u*1024u*1024u,SOURCE_CACHE_ENTRIES=4};
typedef struct {uint32_t base;unsigned bytes,record;} SourceModule;
/* A loaded, validated pair outside the registry: a finished read or a cache entry. */
typedef struct {NativeActor actor;NativeSource source;unsigned record;uint64_t age;} SourcePair;
enum {JOB_IDLE,JOB_RUNNING,JOB_READY,JOB_FAILED};
typedef struct {SourcePair pair;unsigned record,body;char directory[192];int state;} SourceJob;
static SourceModule source_modules[SOURCE_MODULES];
static SourcePair source_retired[SOURCE_CACHE_ENTRIES];
static SourceJob source_job;
static uint64_t source_retired_clock;
static uint32_t source_wanted[9],source_failed[9]; /* 282 records */
static char residency_directory[192];
static Ps2NativeQuiesce residency_quiesce;
static Ps2NativeAsync residency_async;
static void (*residency_yield)(void);
static void *residency_user;
static bool residency_busy,residency_tracking_lost;
static Ps2NativeResidencyStats residency_stats;
static bool record_bit(const uint32_t *set,unsigned record){return record<282&&(set[record>>5]>>(record&31)&1);}
static void record_set(uint32_t *set,unsigned record,bool on){if(record<282){if(on)set[record>>5]|=1u<<(record&31);else set[record>>5]&=~(1u<<(record&31));}}
static int job_state(void){return __atomic_load_n(&source_job.state,__ATOMIC_ACQUIRE);}
static void pair_free(SourcePair *p){native_source_free(&p->source);native_actor_free(&p->actor);memset(p,0,sizeof(*p));}
static size_t pair_bytes(const SourcePair *p){return p->actor.header?p->actor.header->bytes+(p->source.header?p->source.header->bytes:0):0;}
static void residency_reset(void) {
    /* A running read owns only its job slot; wait before releasing it. */
    while(job_state()==JOB_RUNNING){}
    pair_free(&source_job.pair);source_job.state=JOB_IDLE;
    for(unsigned i=0;i<SOURCE_CACHE_ENTRIES;i++)pair_free(&source_retired[i]);
    memset(source_modules,0,sizeof(source_modules));memset(&residency_stats,0,sizeof(residency_stats));
    memset(source_wanted,0,sizeof(source_wanted));memset(source_failed,0,sizeof(source_failed));source_retired_clock=0;
    residency_directory[0]=0;residency_quiesce=NULL;residency_async=NULL;residency_yield=NULL;residency_user=NULL;residency_busy=residency_tracking_lost=false;
}
static void residency_init(const char *directory) {
    residency_reset();if(directory&&strlen(directory)<sizeof(residency_directory))strcpy(residency_directory,directory);
}
bool ps2_native_residency_enable(const char *directory,Ps2NativeQuiesce quiesce,void *user) {
    if(!ready||!quiesce||residency_quiesce||!residency_directory[0])return false;
    if(directory){if(!*directory||strlen(directory)>=sizeof(residency_directory))return false;strcpy(residency_directory,directory);}
    residency_user=user;residency_quiesce=quiesce;return true;
}
void ps2_native_residency_async(Ps2NativeAsync run,void (*yield)(void)){if(job_state()!=JOB_RUNNING){residency_async=run;residency_yield=yield;}}
static size_t residency_bytes(void) {
    size_t bytes=owned_actor.header?owned_actor.header->bytes:0;if(owned_actor_source.header)bytes+=owned_actor_source.header->bytes;
    for(unsigned i=0;i<PS2_NATIVE_MODELS-2;i++) {
        if(source_actors[i].header)bytes+=source_actors[i].header->bytes;
        if(source_bindings[i].header)bytes+=source_bindings[i].header->bytes;
    }return bytes;
}
Ps2NativeResidencyStats ps2_native_residency_stats(void) {
    Ps2NativeResidencyStats s=residency_stats;s.bytes=residency_bytes();s.modules=0;
    for(unsigned i=0;i<SOURCE_MODULES;i++)if(source_modules[i].base)s.modules++;return s;
}
static bool residency_live(unsigned record) {
    if(residency_tracking_lost)return true; /* Cannot prove retirement after overflow. */
    for(unsigned i=0;i<SOURCE_MODULES;i++)if(source_modules[i].base&&source_modules[i].record==record)return true;
    return false;
}
static unsigned residency_body(unsigned record){
    for(unsigned i=0;i<sizeof(source_catalog)/sizeof(*source_catalog);i++)if(source_catalog[i].record==record)return source_catalog[i].bytes;
    return 0;
}
/* Reads in 32-KiB chunks: one multi-MiB read would hold the SD card while the
 * game streams the same Pokemon from its ROM image. */
static void *read_chunked(const char *path,size_t limit,size_t *size) {
    FILE *f=fopen(path,"rb");if(!f)return NULL;
    long n=-1;if(!fseek(f,0,SEEK_END))n=ftell(f);
    uint8_t *data=n>0&&(size_t)n<=limit&&!fseek(f,0,SEEK_SET)?malloc((size_t)n):NULL;
    size_t at=0;
    while(data&&at<(size_t)n) {
        size_t step=(size_t)n-at<32768?(size_t)n-at:32768;
        if(fread(data+at,1,step,f)!=step){free(data);data=NULL;break;}
        at+=step;if(residency_yield&&at<(size_t)n)residency_yield();
    }
    if(fclose(f)&&data){free(data);data=NULL;}
    *size=data?(size_t)n:0;return data;
}
/* Background body: file reads and validation only; no registry, RAM or GPU state. */
static void source_job_run(void *arg) {
    SourceJob *j=arg;char path[256],error[160];size_t bytes;bool ok=false;
    snprintf(path,sizeof(path),"%s/model-%03u.pact",j->directory,j->record);
    void *data=read_chunked(path,NATIVE_MAX_BYTES,&bytes);
    if(data&&native_actor_view(data,bytes,&j->pair.actor,error,sizeof(error))&&j->pair.actor.header->record==j->record) {
        j->pair.actor.storage=data;data=NULL;
        snprintf(path,sizeof(path),"%s/model-%03u.pabs",j->directory,j->record);
        void *binding=read_chunked(path,1048576,&bytes);
        if(binding&&native_source_view(binding,bytes,&j->pair.actor,&j->pair.source)&&j->pair.source.header->body==j->body){
            j->pair.source.storage=binding;ok=true;}
        else free(binding);
    }
    free(data);
    if(!ok){native_source_free(&j->pair.source);native_actor_free(&j->pair.actor);}
    j->pair.record=j->record;
    __atomic_store_n(&j->state,ok?JOB_READY:JOB_FAILED,__ATOMIC_RELEASE);
}
static void cache_put(SourcePair *p) {
    if(!p->actor.header)return;
    if(pair_bytes(p)>SOURCE_CACHE_BUDGET){pair_free(p);return;}
    for(;;){ /* Evict the oldest entries until the pair fits. */
        size_t used=0;int free_slot=-1,oldest=-1;
        for(int i=0;i<SOURCE_CACHE_ENTRIES;i++){
            if(!source_retired[i].actor.header){if(free_slot<0)free_slot=i;continue;}
            used+=pair_bytes(&source_retired[i]);if(oldest<0||source_retired[i].age<source_retired[oldest].age)oldest=i;
        }
        if(free_slot>=0&&used+pair_bytes(p)<=SOURCE_CACHE_BUDGET){p->age=++source_retired_clock;source_retired[free_slot]=*p;memset(p,0,sizeof(*p));return;}
        pair_free(&source_retired[oldest]);
    }
}
static bool cache_take(unsigned record,SourcePair *out) {
    for(unsigned i=0;i<SOURCE_CACHE_ENTRIES;i++)if(source_retired[i].actor.header&&source_retired[i].record==record){
        *out=source_retired[i];memset(&source_retired[i],0,sizeof(source_retired[i]));return true;}
    return false;
}
static bool residency_retire_needed(void) {
    for(unsigned i=0;i<PS2_NATIVE_MODELS-2;i++)if(source_actors[i].header&&!source_pinned[i]&&!residency_live(source_actors[i].header->record))return true;
    return false;
}
/* Barrier held: retire every non-live dynamic pair into the cache. */
static void residency_retire(void) {
    for(unsigned i=0;i<PS2_NATIVE_MODELS-2;i++)if(source_actors[i].header&&!source_pinned[i]&&!residency_live(source_actors[i].header->record)) {
        unsigned old=source_actors[i].header->record;
        const Ps2NativeDrawModel *m=ps2_native_battle_draw_model(0x10000u+old,0);
        if(m&&m->actor==&source_actors[i]&&m->source==&source_bindings[i]) {
            ps2_native_source_invalidate(0,0);memset((void*)m,0,sizeof(*m));
            SourcePair p={source_actors[i],source_bindings[i],old,0};
            memset(&source_actors[i],0,sizeof(source_actors[i]));memset(&source_bindings[i],0,sizeof(source_bindings[i]));
            cache_put(&p);residency_stats.unloads++;
            if(trace)fprintf(trace,"source retired: record=%u\n",old);
        }
    }
}
/* Barrier held: register a validated pair, or keep it in the cache. */
static void residency_install(SourcePair *p,const char *how) {
    unsigned i=0;while(i<PS2_NATIVE_MODELS-2&&source_actors[i].header)i++;
    if(i==PS2_NATIVE_MODELS-2||residency_bytes()+pair_bytes(p)>SOURCE_BUDGET){residency_stats.budget_rejects++;cache_put(p);return;}
    source_actors[i]=p->actor;source_bindings[i]=p->source;
    /* The views stay inside their storage; only the owning structs moved. The
     * pair was validated by its read job, so registration skips re-hashing. */
    const Ps2NativeDrawModel *m=ps2_native_battle_register_actor(0x10000u+p->record,&source_actors[i]);
    if(m)((Ps2NativeDrawModel*)m)->source=&source_bindings[i];
    if(!m) {
        SourcePair back={source_actors[i],source_bindings[i],p->record,0};
        memset(&source_actors[i],0,sizeof(source_actors[i]));memset(&source_bindings[i],0,sizeof(source_bindings[i]));
        residency_stats.budget_rejects++;cache_put(&back);memset(p,0,sizeof(*p));return;
    }
    source_pinned[i]=false;residency_stats.loads++;memset(p,0,sizeof(*p));
    if(trace)fprintf(trace,"source %s: record=%u CPU_asset_bytes=%lu\n",how,source_actors[i].header->record,(unsigned long)residency_bytes());
}
/* Game thread. Installs finished reads, starts the next one and retires
 * pairs whose modules were reused. Every registry change follows a barrier. */

static void residency_poll(void);
void ps2_native_residency_frame(void){residency_frame_driven=true;residency_poll();}
static void residency_poll(void) {
    if(!ready||!residency_quiesce||residency_busy)return;
    residency_busy=true;SourcePair ready_pair={0};const char *how="automatic";
    int state=job_state();
    if(state==JOB_READY||state==JOB_FAILED) {
        unsigned record=source_job.record;
        if(state==JOB_FAILED){residency_stats.unavailable++;record_set(source_failed,record,true);record_set(source_wanted,record,false);}
        else if(record_bit(source_wanted,record)&&residency_live(record)&&!ps2_native_battle_draw_model(0x10000u+record,0))ready_pair=source_job.pair;
        else cache_put(&source_job.pair);
        memset(&source_job.pair,0,sizeof(source_job.pair));__atomic_store_n(&source_job.state,JOB_IDLE,__ATOMIC_RELEASE);
        record_set(source_wanted,record,false);state=JOB_IDLE;
    }
    if(!ready_pair.actor.header)for(unsigned r=0;r<282&&state==JOB_IDLE;r++) {
        if(!record_bit(source_wanted,r))continue;
        if(!residency_live(r)||ps2_native_battle_draw_model(0x10000u+r,0)){record_set(source_wanted,r,false);continue;}
        if(cache_take(r,&ready_pair)){record_set(source_wanted,r,false);how="cached";residency_stats.cache_hits++;break;}
        source_job.record=r;source_job.body=residency_body(r);strcpy(source_job.directory,residency_directory);
        __atomic_store_n(&source_job.state,JOB_RUNNING,__ATOMIC_RELEASE);residency_stats.reads++;
        if(residency_async){residency_stats.async_reads++;residency_async(source_job_run,&source_job);}
        else source_job_run(&source_job);
        if(residency_async)break;
        /* Synchronous runner: install in the same call, as before. */
        residency_busy=false;residency_poll();return;
    }
    if(ready_pair.actor.header||residency_retire_needed()) {
        /* This callback must finish before touching the descriptor table, views,
         * textures' CPU source data or any allocations. A failed barrier changes
         * nothing: the pair waits in the cache and every registered view stays. */
        residency_stats.barriers++;
        if(!residency_quiesce(residency_user)){cache_put(&ready_pair);if(ready_pair.record<282)record_set(source_wanted,ready_pair.record,false);goto done;}
        residency_retire();
        if(ready_pair.actor.header)residency_install(&ready_pair,how);
    }
done:
    residency_busy=false;
}
void ps2_native_residency_module(uint32_t module,unsigned bytes,uint64_t hash) {
    if(!ready||!residency_quiesce||residency_busy||!bytes||bytes>0x800000u||!span(module,bytes))return;
    unsigned record=UINT32_MAX;
    for(unsigned i=0;i<sizeof(source_catalog)/sizeof(*source_catalog);i++)
        if(source_catalog[i].bytes==bytes&&source_catalog[i].hash==hash){record=source_catalog[i].record;break;}
    for(unsigned i=0;i<SOURCE_MODULES;i++)if(source_modules[i].base&&
        (uint64_t)module<(uint64_t)source_modules[i].base+source_modules[i].bytes&&
        (uint64_t)source_modules[i].base<(uint64_t)module+bytes)source_modules[i]=(SourceModule){0};
    if(record!=UINT32_MAX) {
        unsigned i=0;while(i<SOURCE_MODULES&&source_modules[i].base)i++;
        if(i<SOURCE_MODULES)source_modules[i]=(SourceModule){module,bytes,record};
        else {residency_tracking_lost=true;residency_stats.tracking_overflow++;}
        /* A new load event retries records that were missing or over budget. */
        if(!ps2_native_battle_draw_model(0x10000u+record,0)){record_set(source_failed,record,false);record_set(source_wanted,record,true);}
    }
    residency_poll();
}
