#include "ps2_entry.h"
#include "ps2_game.generated.h"
#include "recomp.h"
#include "funcs.h"
#include <string.h>
#include <assert.h>
static uint32_t checkpoints;
void ps2_entry_checkpoint(uint32_t pc) {
    assert(pc==0x8000041cu);
    ++checkpoints;
    assert(checkpoints<PS2_BSS_SIZE/8u);
    if(!(checkpoints&1023u))ps2_entry_yield();
}
bool ps2_entry_probe(uint8_t *ram,size_t capacity,Ps2EntryResult *out) {
    if(!ram||!out||capacity<PS2_RAM_SIZE)return false;
    recomp_context ctx={0};checkpoints=0;
    uint8_t before=ram[(PS2_BSS_RAM-1)^3u],after=ram[(PS2_BSS_RAM+PS2_BSS_SIZE)^3u];
    memset(ram+PS2_BSS_RAM,0xa5,PS2_BSS_SIZE);
    recomp_entrypoint(ram,&ctx);
    *out=(Ps2EntryResult){(uint32_t)ctx.tailcall_target,(uint32_t)ctx.r29,checkpoints,true,
        before==ram[(PS2_BSS_RAM-1)^3u]&&after==ram[(PS2_BSS_RAM+PS2_BSS_SIZE)^3u]};
    for(uint32_t i=0;i<PS2_BSS_SIZE;++i)if(ram[PS2_BSS_RAM+i])out->bss_zero=false;
    return ctx.tailcall_pending==1&&out->target==PS2_MAIN&&out->stack==PS2_STACK&&
        !ctx.tailcall_func&&out->checkpoints==PS2_BSS_SIZE/8u-1&&out->bss_zero&&out->guards_ok;
}