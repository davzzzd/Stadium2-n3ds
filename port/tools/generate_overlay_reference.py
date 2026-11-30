from pathlib import Path
import struct
root=Path(__file__).resolve().parents[2]
r=(root/'Pokemon Stadium 2 (USA).z64').read_bytes()[0x10cf70:0x10d470]
words=list(struct.unpack('>320I',r));count=words[256];assert count==60
patches={};hi={}
def target_expr(value):
    if 0x83f00000<=value<0x83f00410:return f'(base+0x{value-0x83f00000:x}u)'
    return f'0x{value:08x}u'
for record in words[257:257+count]:
    kind=(record>>24)&127;off=record&0xffffff;assert off%4==0 and off<0x400
    word=words[off//4]
    if kind==4:
        target=0x80000000|((word&0x3ffffff)<<2)
        patches[off//4]=f'0x{word&0xfc000000:08x}u|(({target_expr(target)}>>2)&0x03ffffffu)'
    elif kind==5:hi[(word>>16)&31]=(off,word)
    elif kind==6:
        reg=(word>>21)&31;assert reg in hi
        hoff,hword=hi[reg];low=word&0xffff;low=low if low<32768 else low-65536
        target=(((hword&0xffff)<<16)+low)&0xffffffff;expr=target_expr(target)
        patches[hoff//4]=f'0x{hword&0xffff0000:08x}u|((({expr}+0x8000u)>>16)&0xffffu)'
        patches[off//4]=f'0x{word&0xffff0000:08x}u|({expr}&0xffffu)'
    else:raise ValueError(kind)
lines=['#ifndef PS2_OVERLAY_REFERENCE_H','#define PS2_OVERLAY_REFERENCE_H','#include <stdint.h>',
       '/* Independent ROM fixture: expected image before the module writes its data. */',
       'static const uint32_t ps2_overlay_original_words[256]={'+','.join(f'0x{x:08x}u' for x in words[:256])+'};',
       'static uint32_t ps2_overlay_expected_word(unsigned index,uint32_t base){switch(index){']
lines += [f'case {i}:return {expr};' for i,expr in sorted(patches.items())]
lines += ['default:return ps2_overlay_original_words[index];}}','#endif']
(root/'port/include/ps2_overlay_reference.generated.h').write_text('\n'.join(lines)+'\n')
print('Verified independent fragment15 reference: 60 records,',len(patches),'patched word locations')
