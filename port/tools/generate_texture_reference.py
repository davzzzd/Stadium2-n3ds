from pathlib import Path
import struct,zlib,binascii
root=Path(__file__).resolve().parents[2];rom=(root/'Pokemon Stadium 2 (USA).z64').read_bytes();data=rom[0x1b7c860:0x1b7e490]
assert data[:8]==b'PERS-SZP' and len(data)==7216
y=data[24:];assert y[:4]==b'Yay0';size,link,lit=struct.unpack_from('>3I',y,4);maskpos=16;bits=0;out=bytearray()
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
assert size==114704 and struct.unpack_from('>3I',out)==(1,0x8ff00010,0x010000e0)
raw_crc=zlib.crc32(out);struct.pack_into('>I',out,4,16);normalized_crc=zlib.crc32(out)
frame=bytearray(320*240*3)
for row in range(224):
    for col in range(256):
        value=struct.unpack_from('>H',out,16+(row*256+col)*2)[0]
        if value&1:
            index=((col+32)*240+239-(row+8))*3
            frame[index:index+3]=bytes((((value>>1)&31)*255//31,((value>>6)&31)*255//31,((value>>11)&31)*255//31))
preview_crc=zlib.crc32(frame)
# The centered top preview adds 40 black columns on each side of the bottom frame.
top_frame=bytes(40*240*3)+frame+bytes(40*240*3)
top_preview_crc=zlib.crc32(top_frame)
(root/'port/include/ps2_texture_reference.generated.h').write_text('#ifndef PS2_TEXTURE_REFERENCE_H\n#define PS2_TEXTURE_REFERENCE_H\n#define PS2_TEXTURE_DECODED_CRC 0x%08Xu\n#define PS2_TEXTURE_NORMALIZED_CRC 0x%08Xu\n#define PS2_TEXTURE_PREVIEW_CRC 0x%08Xu\n#define PS2_TEXTURE_TOP_PREVIEW_CRC 0x%08Xu\n#endif\n'%(raw_crc,normalized_crc,preview_crc,top_preview_crc))
scan=bytearray()
for row in range(224):
    scan.append(0)
    for col in range(256):
        value=struct.unpack_from('>H',out,16+(row*256+col)*2)[0]
        scan.extend((((value>>11)&31)*255//31,((value>>6)&31)*255//31,((value>>1)&31)*255//31))
def chunk(t,b):return struct.pack('>I',len(b))+t+b+struct.pack('>I',binascii.crc32(t+b))
(root/'port/build/resource237-preview.png').write_bytes(b'\x89PNG\r\n\x1a\n'+chunk(b'IHDR',struct.pack('>2I5B',256,224,8,2,0,0,0))+chunk(b'IDAT',zlib.compress(scan))+chunk(b'IEND',b''))
print('Independent Yay0 reference:',size,'bytes; decoded CRC',hex(raw_crc),'normalized CRC',hex(normalized_crc))
