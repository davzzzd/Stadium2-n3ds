#ifndef PSR_MENU_TRANSITION_H
#define PSR_MENU_TRANSITION_H
#include <stdint.h>
#include <stdbool.h>
/* One clock for menu opacity and the paused game's dimming. */
typedef struct { uint64_t since; unsigned from,level; bool open,moving; } PsrMenuTransition;
static void psr_menu_transition_update(PsrMenuTransition* f,uint64_t now) {
    if(!f->moving)return;
    uint64_t elapsed=now>=f->since?now-f->since:0u;
    if(elapsed>=200u){f->level=f->open?255u:0u;f->moving=false;return;}
    float t=(float)elapsed/200.0f;t=t*t*(3.0f-2.0f*t);
    float target=f->open?255.0f:0.0f;
    f->level=(unsigned)((float)f->from+(target-(float)f->from)*t+0.5f);
}
static void psr_menu_transition_set(PsrMenuTransition* f,bool open,uint64_t now) {
    psr_menu_transition_update(f,now);
    f->since=now;f->from=f->level;f->open=open;f->moving=true;
}
#endif
