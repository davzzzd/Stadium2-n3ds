"""Measure the ARM diagnostic; these figures do not describe the full game."""
import hashlib,json,pathlib,struct,subprocess,sys
root=pathlib.Path(__file__).resolve().parents[2]
name=sys.argv[1] if len(sys.argv)>1 else 'stadium2-entry'
assert name in {'stadium2-entry','stadium2-main','stadium2-idle','stadium2-threads','stadium2-dma','stadium2-game','stadium2-resources','stadium2-loop','stadium2-fragment','stadium2-overlay','stadium2-buffers','stadium2-catalogs','stadium2-texture','stadium2-fonts','stadium2-scene','stadium2-scene-init','stadium2-audio','stadium2-audio-state','stadium2-audio-queue','stadium2-video','stadium2-video-setup','stadium2-video-cycle','stadium2-frame-setup','stadium2-scene-draw'}
kind=name.removeprefix('stadium2-')
build=root/'port/build';path=build/(name+'.elf');elf=path.read_bytes()
assert elf[:6]==b'\x7fELF\x01\x01'
h=struct.unpack_from('<16sHHIIIIIHHHHHH',elf)
sections=[struct.unpack_from('<IIIIIIIIII',elf,h[6]+i*h[11]) for i in range(h[12])]
strings=sections[h[13]];names=elf[strings[4]:strings[4]+strings[5]]
section_sizes={names[s[0]:names.find(b'\0',s[0])].decode():s[5] for s in sections}
nm=subprocess.check_output(['C:/devkitPro/devkitARM/bin/arm-none-eabi-nm.exe',
    '-S','--defined-only',str(path)],text=True)
end=None;entry_size=None
for line in nm.splitlines():
    row=line.split()
    if row[-1]=='__end__':end=int(row[0],16)
    if row[-1]=='recomp_entrypoint':entry_size=int(row[1],16)
assert end is not None and end<0x03ff0000, 'ARM image exceeds the conservative project limit'
result=dict(scope='isolated '+kind+' diagnostic, not full game',
    sections={name:section_sizes.get(name,0) for name in ['.text','.rodata','.data','.bss','.tbss']},
    image_end=hex(end),recompiled_entry_arm_bytes=entry_size,
    file_3dsx_bytes=(build/(name+'.3dsx')).stat().st_size,
    file_3dsx_sha256=hashlib.sha256((build/(name+'.3dsx')).read_bytes()).hexdigest(),
    dynamic_cooperative_stacks_bytes=393984 if kind in {'video','video-setup','video-cycle','frame-setup','scene-draw'} else 328320 if kind in {'loop','fragment','overlay','buffers','catalogs','texture','fonts','scene','scene-init','audio','audio-state','audio-queue'} else (262656 if kind in {'game','resources'} else (196992 if kind=='dma' else (131328 if kind=='threads' else 0))),
    dynamic_guest_ram_bytes=8388608,dynamic_reader_buffer_bytes=65536)
(build/(kind+'-metrics.json')).write_text(json.dumps(result,indent=2)+'\n')
print(json.dumps(result,indent=2))