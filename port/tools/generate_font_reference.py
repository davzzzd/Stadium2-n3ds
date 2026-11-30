from pathlib import Path
import struct,zlib
root=Path(__file__).resolve().parents[2];rom=(root/'Pokemon Stadium 2 (USA).z64').read_bytes();lines=['#ifndef PS2_FONT_REFERENCE_H','#define PS2_FONT_REFERENCE_H']
for name,source,length,expected in [('FONT24',0x43f900,19456,102128),('FONT20',0x43b060,18592,85056)]:
    data=rom[source:source+length];assert data[:8]==b'PERS-SZP';y=data[24:];assert y[:4]==b'Yay0';size,link,lit=struct.unpack_from('>3I',y,4);assert size==expected;maskpos=16;bits=0;out=bytearray()
    while len(out)<size:
        if not bits:mask=struct.unpack_from('>I',y,maskpos)[0];maskpos+=4;bits=32
        if mask&0x80000000:out.append(y[lit]);lit+=1
        else:
            token=struct.unpack_from('>H',y,link)[0];link+=2;distance=(token&4095)+1;count=token>>12
            if count:count+=2
            else:count=y[lit]+18;lit+=1
            assert distance<=len(out) and len(out)+count<=size
            for i in range(count):out.append(out[-distance])
        mask=(mask<<1)&0xffffffff;bits-=1
    crc=zlib.crc32(out);lines.append('#define PS2_'+name+'_CRC 0x%08Xu'%crc);print('Independent',name,size,'bytes CRC',hex(crc))
lines.append('#endif');(root/'port/include/ps2_font_reference.generated.h').write_text('\n'.join(lines)+'\n')
