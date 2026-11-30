"""Independent SDK command model for the bounded 640x480 RGBA16 logo draw.
Builds words from geometry/texture dimensions, never from recompiled output.
"""
from pathlib import Path
import json,struct,zlib
root=Path(__file__).resolve().parents[2];port=root/'port'
words=[]
def put(a,b=0):words.append((a,b))
for i in range(16):put(0xdb060000+i*4,0 if i==0 else 0x1b2670 if i==1 else 0xffffffff)
for a,b in [(0xe7000000,0),(0xe3000800,0x800000),(0xe3000f00,0),(0xe3001001,0),(0xe3000d01,0),(0xe3000c00,0x80000),(0xe3001201,0x2000),(0xe3001402,0xc00),(0xe3001700,0),(0xe2001e01,0),(0xe3001801,0),(0xe3001a01,0),(0xe3000a01,0),(0xe200001c,0xf0a4000),(0xfcffffff,0xfffe793c),(0xe7000000,0),(0xd9c0f9fb,0),(0xd9ffffff,0x200404),(0xd7000000,0)]:put(a,b)
for a,b in [(0xe7000000,0),(0xff100000|(640-1),0x769a80),(0xe7000000,0),(0xed000000,((640*4)<<12)|(480*4)),(0xe3000a01,0),(0xe7000000,0),(0xe3000a01,0x300000),(0xe200001c,0),(0xe7000000,0),(0xf7000000,0x10001),(0xf6000000|((639*4)<<12)|(479*4),0),(0xde000000,0x80094e38),(0xe200001c,0xf0a4000)]:put(a,b)
# TMEM holds 4096 bytes: 256 RGBA16 pixels x eight rows per strip.
for row in range(0,224,8):
 for a,b in [(0xfd100000,0x80168a00+row*256*2),(0xf5100000,0x07080200),(0xe6000000,0),(0xf3000000,0x07000000|((256*8-1)<<12)),(0xe7000000,0),(0xf5100000|(64<<9),0x00080200),(0xf2000000,((255*4)<<12)|(7*4)),(0xe4000000|((448*4)<<12)|((128+row+8)*4),((192*4)<<12)|((128+row)*4)),(0xe1000000,0),(0xf1000000,(1024<<16)|1024)]:put(a,b)
put(0xde000000,0x80094f50)
raw=b''.join(struct.pack('>II',a,b) for a,b in words)
assert len(words)==329
header='#ifndef PS2_SCENE_DRAW_REFERENCE_H\n#define PS2_SCENE_DRAW_REFERENCE_H\n#define PS2_SCENE_DRAW_CRC 0x%08Xu\nstatic const uint32_t ps2_scene_draw_words[][2]={\n'%zlib.crc32(raw)
header+=''.join('{0x%08Xu,0x%08Xu},\n'%(a,b) for a,b in words)+'};\n#endif\n'
(port/'include/ps2_scene_draw_reference.generated.h').write_text(header)
(port/'build/scene-draw-reference.json').write_text(json.dumps({'commands':329,'bytes':len(raw),'crc':'%08X'%zlib.crc32(raw),'rectangles':28,'texture_bytes':256*224*2,'origin':[192,128],'dimensions':[256,224],'source':'independent SDK command/geometry model'},indent=2)+'\n')
print('Independent scene draw model:',len(words),'commands, CRC %08X'%zlib.crc32(raw))
