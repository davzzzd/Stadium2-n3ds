"""Build bootstrap metadata from the verified Pocket Monsters Stadium GS (Japan) ROM and ELF."""
import hashlib,json,pathlib,struct
root=pathlib.Path(__file__).resolve().parents[2]
rom=(root/'Pocket Monsters Stadium GS (J).z64').read_bytes()
if hashlib.md5(rom).hexdigest()!='a17aadcc962393d476edc321e59c504b':
    raise SystemExit('Unexpected ROM identity')
elf=(root/'pokestadiumgs/build/pokestadiumgs-jp.elf').read_bytes()
if elf[:6]!=b'\x7fELF\x01\x02': raise SystemExit('Expected big-endian ELF32')
h=struct.unpack_from('>16sHHIIIIIHHHHHH',elf)
loads=[struct.unpack_from('>IIIIIIII',elf,h[5]+i*h[9]) for i in range(h[10])]
resident=next(p for p in loads if p[0]==1 and p[2]==0x80000400 and p[4])
bss=next(p for p in loads if p[0]==1 and p[2]==resident[2]+resident[4] and not p[4] and p[5])
sections=[struct.unpack_from('>IIIIIIIIII',elf,h[6]+i*h[11]) for i in range(h[12])]
symbols={}
for s in sections:
    if s[1]!=2: continue
    strings=sections[s[6]]
    names=elf[strings[4]:strings[4]+strings[5]]
    for pos in range(s[4],s[4]+s[5],s[9]):
        name,value,_,_,_,_=struct.unpack_from('>IIIBBH',elf,pos)
        symbols[names[name:names.find(b'\0',name)].decode('ascii')]=value
values=dict(ROM_SIZE=len(rom),RAM_SIZE=8*1024*1024,RESIDENT_ROM=resident[3],
            RESIDENT_RAM=resident[2]&0x1fffffff,RESIDENT_SIZE=resident[4],
            BSS_RAM=bss[2]&0x1fffffff,BSS_SIZE=bss[5],
            ENTRY=h[4],MAIN=symbols['Main'],STACK=symbols['gIdleThread'])
assert values['BSS_RAM']+values['BSS_SIZE']<=values['RAM_SIZE']
(root/'port/include/ps2_game.generated.h').write_text(
    '/* Generated from verified Stadium 2 Japan ROM/ELF. */\n#ifndef PS2_GAME_H\n#define PS2_GAME_H\n'+
    ''.join(f'#define PS2_{k} 0x{v:08X}u\n' for k,v in values.items())+'#endif\n')
(root/'port/game.json').write_text(json.dumps(dict(values,
    ROM_MD5=hashlib.md5(rom).hexdigest(),ELF_SHA256=hashlib.sha256(elf).hexdigest()),indent=2)+'\n')
print('Descriptor generated:',values)
