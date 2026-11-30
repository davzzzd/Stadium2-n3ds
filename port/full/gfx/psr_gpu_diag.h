#ifndef PSR_GPU_DIAG_H
#define PSR_GPU_DIAG_H
#include <stdint.h>
#include <stdbool.h>
#include <string.h>
enum { PSR_TEXDIAG_ITEMS=64 };
typedef struct {
 uint64_t key; unsigned source,flags,bytes,w,h,tw,th,stamp,task,frame,ci;
 unsigned loads,evicts,reloads,recoveries,failures,reclaimed,total_loads;
 bool used,absent;
} PsrTexDiagItem;
typedef struct {
 PsrTexDiagItem items[PSR_TEXDIAG_ITEMS];
 unsigned task,frame,ci;
 unsigned serial,replacements,allocs,recoveries,failures,evicts,reclaimed,victims,attempts;
 unsigned tasks,slow_tasks,max_us,uploads,batches,fences;
 uint64_t sum_us;
} PsrTexDiag;
static inline PsrTexDiagItem* psr_texdiag_find(PsrTexDiag* d,uint64_t key) {
 for(unsigned i=0;i<PSR_TEXDIAG_ITEMS;++i)if(d->items[i].used&&d->items[i].key==key)return &d->items[i];
 return NULL;
}
static inline void psr_texdiag_alloc(PsrTexDiag* d,uint64_t key,uint32_t source,
 unsigned w,unsigned h,unsigned tw,unsigned th,uint32_t flags,unsigned bytes,
 bool ok,unsigned reclaimed,unsigned victims,unsigned attempts) {
 ++d->allocs;d->attempts+=attempts;d->reclaimed+=reclaimed;d->victims+=victims;
 if(victims)++d->recoveries;
 if(!ok)++d->failures;
 /* Never scan this table on texture hits or triangles. Only allocations and
  * evictions; small successful allocations stay in aggregate counters. */
 if(bytes<65536u&&!victims&&ok)return;
 PsrTexDiagItem* e=psr_texdiag_find(d,key);
 if(!e){
  e=&d->items[0];
  for(unsigned i=0;i<PSR_TEXDIAG_ITEMS;++i){PsrTexDiagItem* p=&d->items[i];if(!p->used){e=p;break;}if(p->stamp<e->stamp)e=p;}
  if(e->used)++d->replacements;
  memset(e,0,sizeof(*e));e->used=true;e->key=key;
 }
 e->task=d->task;e->frame=d->frame;e->ci=d->ci;
 e->source=source;e->w=w;e->h=h;e->tw=tw;e->th=th;e->flags=flags;e->bytes=bytes;e->stamp=++d->serial;
 e->reclaimed+=reclaimed;if(victims)++e->recoveries;
 if(ok){++e->loads;if(e->absent&&e->total_loads)++e->reloads;++e->total_loads;e->absent=false;}else ++e->failures;
}
static inline void psr_texdiag_evict(PsrTexDiag* d,uint64_t key) {
 ++d->evicts;PsrTexDiagItem* e=psr_texdiag_find(d,key);if(e){++e->evicts;e->absent=true;e->stamp=++d->serial;}
}
static inline uint32_t psr_texdiag_score(const PsrTexDiagItem* e){return e->recoveries*4u+e->reloads*4u+e->failures*4u+e->loads+e->evicts;}
static inline void psr_texdiag_reset_window(PsrTexDiag* d) {
 d->allocs=d->recoveries=d->failures=d->evicts=d->reclaimed=d->victims=d->attempts=0;
 d->tasks=d->slow_tasks=d->max_us=d->uploads=d->batches=d->fences=0;d->sum_us=0;
 for(unsigned i=0;i<PSR_TEXDIAG_ITEMS;++i){PsrTexDiagItem* e=&d->items[i];e->loads=e->evicts=e->reloads=e->recoveries=e->failures=e->reclaimed=0;}
}
/* Newlib has only committed the arena it requested via sbrk. fordblks alone
 * omits the remaining heap. Reject an out-of-range break instead of wrapping. */
static inline bool psr_heap_available(uintptr_t base,unsigned total,uintptr_t brk,unsigned reusable,unsigned* unclaimed,unsigned* available){
 if(brk<base||brk-base>total){*unclaimed=*available=0;return false;}
 *unclaimed=total-(unsigned)(brk-base);uint64_t n=(uint64_t)*unclaimed+reusable;
 *available=(unsigned)(n>total?total:n);return true;
}
#endif
