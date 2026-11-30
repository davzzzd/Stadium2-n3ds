"""Generate a bounded Main closure from verified ELF symbols and assembly words."""
import hashlib,json,pathlib,re,runpy,struct,sys
root=pathlib.Path(__file__).resolve().parents[2];port=root/'port'
verify='--verify-output' in sys.argv
scene_draw='--scene-draw' in sys.argv
frame_setup='--frame-setup' in sys.argv or scene_draw
video_cycle='--video-cycle' in sys.argv or frame_setup
video_setup='--video-setup' in sys.argv or video_cycle
video='--video' in sys.argv or video_setup
audio_queue='--audio-queue' in sys.argv or video
audio_state='--audio-state' in sys.argv or audio_queue
audio='--audio' in sys.argv or audio_state
scene_init='--scene-init' in sys.argv or audio
scene='--scene' in sys.argv or scene_init
fonts='--fonts' in sys.argv or scene
texture='--texture' in sys.argv or fonts
catalogs='--catalogs' in sys.argv or texture
buffers='--buffers' in sys.argv or catalogs
overlay='--overlay' in sys.argv or buffers
fragment='--fragment' in sys.argv or overlay
loop='--loop' in sys.argv or fragment
resources='--resources' in sys.argv or loop
game='--game' in sys.argv or resources
dma='--dma' in sys.argv or game
threads='--threads' in sys.argv or dma
idle='--idle' in sys.argv or threads
stem='scene-draw' if scene_draw else 'frame-setup' if frame_setup else 'video-cycle' if video_cycle else 'video-setup' if video_setup else 'video' if video else 'audio-queue' if audio_queue else 'audio-state' if audio_state else 'audio' if audio else 'scene-init' if scene_init else 'scene' if scene else 'fonts' if fonts else 'texture' if texture else 'catalogs' if catalogs else 'buffers' if buffers else 'overlay' if overlay else 'fragment' if fragment else 'loop' if loop else ('resources' if resources else ('game' if game else ('dma' if dma else ('threads' if threads else ('idle' if idle else 'main')))))
(port/f'generated-{stem}').mkdir(exist_ok=True)
if not verify:runpy.run_path(str(port/'tools/generate_game.py'))
rom=(root/'Pokemon Stadium 2 (USA).z64').read_bytes()
assert hashlib.md5(rom).hexdigest()=='1561c75d11cedf356a8ddb1a4a5f9d5d'
elf=(root/'pokestadiumgs/build/pokestadiumgs-us.elf').read_bytes()
h=struct.unpack_from('>16sHHIIIIIHHHHHH',elf)
sections=[struct.unpack_from('>IIIIIIIIII',elf,h[6]+i*h[11]) for i in range(h[12])]
syms={}
for s in sections:
    if s[1]!=2:continue
    strings=sections[s[6]];names=elf[strings[4]:strings[4]+strings[5]]
    for pos in range(s[4],s[4]+s[5],s[9]):
        name,value,size,info,other,index=struct.unpack_from('>IIIBBH',elf,pos)
        name=names[name:names.find(b'\0',name)].decode('ascii')
        if name and ((info>>4)!=0 or name in {'viEventQueue','viEventBuf','viRetraceMsg','viCounterMsg','piEventQueue','piEventBuf','piAccessBuf'}):syms[name]=(value,size,index)
asm_functions={}
paths=['asm/us/entry.s','asm/us/exception_set.s',
    'asm/us/nonmatchings/3E40/Util_InitMainPools.s',
    'asm/us/nonmatchings/3280/func_80002680.s',
    'asm/us/nonmatchings/3280/func_80002740.s',
    'asm/us/nonmatchings/3280/func_80002984.s',
    'asm/us/nonmatchings/3A00/func_80002E00.s',
    'asm/us/nonmatchings/3A00/func_80002E48.s',
    'asm/us/nonmatchings/4420/func_80003CD0.s']
for relative in paths:
    text=(root/'pokestadiumgs'/relative).read_text()
    for name,body in re.findall(r'glabel (\w+)\s*\n(.*?)(?=\nglabel |\Z)',text,re.S):
        rows=[tuple(int(v,16) for v in row) for row in re.findall(
            r'/\*\s+([0-9A-F]{6})\s+([0-9A-F]{8})\s+([0-9A-F]{8})\s+\*/',body)]
        if name=='func_80000400':rows=rows[:14]
        if name=='trigger_fault':continue
        assert rows
        for i,(offset,address,word) in enumerate(rows):
            assert offset==rows[0][0]+4*i and address==rows[0][1]+4*i
            assert rom[offset:offset+4]==word.to_bytes(4,'big')
        assert syms[name][0]==rows[0][1]
        asm_functions[name]=(rows[0][1],len(rows)*4,relative)
compiled={name:(syms[name][0],syms[name][1],'ELF FUNC') for name in ['Main','osCreateThread']}
compiled.update(asm_functions)
compiled['ps2_guest_osCreateThread']=compiled.pop('osCreateThread')
hle=['__osInitialize_common','osCartRomInit','osGetMemSize','osCreateMesgQueue',
     'osSendMesg','osRecvMesg','osStartThread','__osDisableInt','__osRestoreInt']
if idle:
    hle += ['osCreateViManager','osCreatePiManager','osSetThreadPri','osWritebackDCache','func_80003F74']
    if threads:
        hle += ['__osSetFpcCsr','osGetTime','osAfterPreNMI','osStopThread',
                'func_800092C8','func_80009940','func_800050A0','func_80004D4C',
                'func_80004EA8','func_80005110','func_80064DF4','func_800353BC']
    if dma:
        hle += ['bzero','osInvalDCache','osFlashReadId','osJamMesg','func_800065DC',
                'func_80006664','func_80006778','func_80006800','func_80006870']
    game_guards=[]
    if game:
        hle.remove('func_80003F74')
        hle += ['_bzero','osContInit','osEepromProbe','func_80003D00','func_800040D0']
        allowed={'func_80064ED0','__osSetFpcCsr','func_8000644C','func_80035140','func_80035620','main_pool_push_state'}
        if resources:
            allowed |= {'func_8004C020','func_80046980'}
            hle += ['_bcopy','osInvalICache']
        if loop:
            allowed |= {'func_80041B84','func_8006D240','func_80064DFC','func_80064C20'}
            hle += ['osSetIntMask','func_800416C8','func_80041780','func_8004186C','func_80041A18']
            game_guards += ['func_800416C8','func_80041780','func_8004186C','func_80041A18']
        if fragment:
            allowed |= {'func_800354B4','func_80065B20'}
            hle += ['func_8003539C','func_80025D44','func_800260C0','func_80026298','func_800262F0','func_80004718']
            game_guards += ['func_8003539C','func_80025D44','func_800260C0','func_80026298','func_800262F0']
        if overlay:
            hle.remove('func_80004718')
            overlay_guards=['func_80006CD0','func_800082E0','func_8004C09C','func_8004C8C0','func_80047588','func_80004638','func_83F00020','func_80008514','func_83F00298','func_80008574','func_80047610','func_8004C398','func_80006D3C']
            hle += overlay_guards
            game_guards += [n for n in overlay_guards if n!='func_80006CD0']
        if buffers:
            for n in ['func_80006CD0','func_800082E0']:
                hle.remove(n)
                if n in game_guards:game_guards.remove(n)
            game_guards.remove('func_8004C09C')
        if catalogs:
            hle.remove('func_8004C09C')
            game_guards.remove('func_8004C8C0')
        if texture:
            hle.remove('func_8004C8C0');hle.remove('func_80003D00')
            game_guards.remove('func_80047588')
        if fonts:
            hle.remove('func_80047588');game_guards.remove('func_80004638')
        if scene:
            hle.remove('func_80004638');game_guards.remove('func_83F00020')
        if scene_init:
            hle.remove('func_80008514');hle.remove('func_83F00020');game_guards.remove('func_80008514');game_guards.remove('func_8003539C')
            hle.append('func_800080B8');game_guards.append('func_800080B8')
        if audio:
            hle.remove('func_8003539C')
            audio_limits=['func_80027490','func_80028340','func_80031638','func_800239C8','func_800187AC']
            hle += audio_limits;game_guards += audio_limits[1:]
        if audio_state:
            for n in ['func_80027490','func_80028340','func_80031638','func_800239C8']:
                hle.remove(n)
                if n in game_guards:game_guards.remove(n)
            game_guards.remove('func_800187AC')
            maintenance_limits=['func_80027634','func_80018C60','func_80026ED8','func_80019230','func_8002818C','func_800314D4','func_8002390C']
            hle += maintenance_limits;game_guards += maintenance_limits
        if audio_queue:hle.remove('func_800187AC')
        if video:
            video_limits=['func_80001AC8','func_8000A080','func_8000177C','func_800017F8']
            hle += video_limits;game_guards += video_limits
        if video_setup:
            for n in ['func_8000A080','func_8000177C']:
                hle.remove(n);game_guards.remove(n)
            game_guards.remove('func_800017F8')
        if video_cycle:
            hle.remove('func_800017F8');game_guards.remove('func_800080B8')
            cycle_limits=['func_80004BEC','func_80001684','func_80009EB4','osViRepeatLine']
            hle += cycle_limits;game_guards += cycle_limits
        if frame_setup:
            hle.remove('func_800080B8');game_guards.remove('func_83F00298')
            hle.append('__osProbeTLB')
        if scene_draw:hle.append('func_80008648')
        for file in ['65820/Game_Thread.s','65820/func_80064ED0.s']:
            for n in re.findall(r'\bjal\s+(\w+)',(root/'pokestadiumgs/asm/us/nonmatchings'/file).read_text()):
                if n not in allowed and n not in hle:
                    hle.append(n);game_guards.append(n)
    native=set(hle)
    aliases={'osCreateThread':'ps2_guest_osCreateThread'}
    for n in ['osViSetMode','osViSetSpecialFeatures','osViBlack','osViSetYScale','osSetEventMesg','osViSetEvent','osFlashInit','osEPiLinkHandle','osEPiStartDma','osPiGetCmdQueue','bzero']:
        aliases[n]='ps2_guest_'+n
    if game:aliases['func_80003F74']='ps2_guest_rom_copy'
    if resources:aliases['func_8004C020']='ps2_guest_assets_init'
    if loop:
        aliases['func_80041B84']='ps2_guest_extra_init'
        aliases['func_80064C20']='ps2_guest_state_check'
    if fragment:aliases['func_800354B4']='ps2_guest_scene_select'
    if overlay:aliases['func_80004718']='ps2_guest_fragment_link'
    if buffers:
        aliases['func_80006CD0']='ps2_guest_workspace_init'
        aliases['func_800082E0']='ps2_guest_video_buffers'
    if catalogs:aliases['func_8004C09C']='ps2_guest_graphics_catalogs'
    if texture:
        aliases['func_8004C8C0']='ps2_guest_texture_select'
        aliases['func_80003D00']='ps2_guest_szp_decode'
    if fonts:aliases['func_80047588']='ps2_guest_font_init'
    if scene:aliases['func_80004638']='ps2_guest_scene_load'
    if scene_init:aliases['func_80008514']='ps2_guest_video_begin'
    if audio:
        aliases['func_8003539C']='ps2_guest_audio_prepare'
        aliases['func_800186B8']='ps2_guest_audio_enqueue'
    if audio_state:
        aliases.update({'func_80027490':'ps2_guest_audio_sequences','func_80028340':'ps2_guest_audio_slots','func_80031638':'ps2_guest_audio_streams','func_800239C8':'ps2_guest_audio_delayed'})
    if frame_setup:aliases.update({'func_800080B8':'ps2_guest_frame_begin','osVirtualToPhysical':'ps2_guest_virtual_to_physical'})
    if video_cycle:aliases.update({'func_800017F8':'ps2_guest_video_display','osViSwapBuffer':'ps2_guest_vi_swap'})
    if video_setup:aliases.update({'func_8000A080':'ps2_guest_video_profile','func_8000177C':'ps2_guest_video_select'})
    if video:aliases.update({'func_80001F08':'ps2_guest_video_wait','func_800015C0':'ps2_guest_video_task_init'})
    if audio_queue:aliases.update({'func_8001951C':'ps2_guest_audio_queue_init','func_800187AC':'ps2_guest_audio_flush','func_80001F34':'ps2_guest_video_request'})
    by_address={v[0]:n for n,v in syms.items() if n not in native}
    asm_paths={p.stem:p for p in (root/'pokestadiumgs/asm/us/nonmatchings').rglob('*.s')}
    pending=['Idle_ThreadEntry']+(['func_80009E04','func_800053D4'] if threads else [])
    if dma:pending += ['func_800068C4','func_80006ACC','func_800033B4','func_800033DC']
    if game:pending += ['Game_Thread','func_80003F74']
    if loop:pending += ['func_80041A78']
    if buffers:pending += ['func_80006CD0','func_800082E0']
    if catalogs:pending += ['func_8004C09C']
    if texture:pending += ['func_8004C8C0','func_80003D00']
    if fonts:pending += ['func_80047588']
    if scene:pending += ['func_80004638']
    if scene_init:pending += ['func_80008514']
    if audio:pending += ['func_8003539C']
    if audio_state:pending += ['func_80027490','func_80028340','func_80031638','func_800239C8']
    if audio_queue:pending += ['func_8001951C','func_800187AC']
    if video:pending += ['func_80001B20','func_800015C0']
    if video_setup:pending += ['func_8000A080','func_8000177C']
    if scene_draw:pending += ['func_8004C990','func_800088DC','func_80007820','func_8004D19C']
    if frame_setup:pending += ['func_800080B8']
    if video_cycle:pending += ['func_800017F8','osViSwapBuffer']
    done=set()
    while pending:
        n=pending.pop()
        if n in done or n in native:continue
        done.add(n)
        addr,size,index=syms[n]
        if not size:
            text=asm_paths[n].read_text()
            rows=[tuple(int(v,16) for v in row) for row in re.findall(r'/\*\s+([0-9A-F]{6})\s+([0-9A-F]{8})\s+([0-9A-F]{8})\s+\*/',text)]
            assert rows and rows[0][1]==addr,n
            for i,(off,a,w) in enumerate(rows):
                assert a==addr+4*i and off==addr-0x80000400+0x1000+4*i
                assert rom[off:off+4]==w.to_bytes(4,'big')
            size=len(rows)*4;source=str(asm_paths[n].relative_to(root/'pokestadiumgs'))
        else:source='ELF FUNC'
        compiled[aliases.get(n,n)]=(addr,size,source)
        off=addr-0x80000400+0x1000
        for p in range(off,off+size,4):
            w=int.from_bytes(rom[p:p+4],'big')
            if w>>26 in (2,3):
                target=(addr&0xf0000000)|((w&0x3ffffff)<<2)
                if addr<=target<addr+size:continue
                if target in [syms[x][0] for x in native]:continue
                assert target in by_address,(n,hex(target))
                pending.append(by_address[target])
overlay_offsets={}
if overlay:
    overlay_selection=[('ps2_guest_scene_reset',0x83f00020,0x10cf90,12)] if scene_init else []
    if scene_draw:overlay_selection += [('ps2_guest_scene_draw',0x83f0002c,0x10cf9c,256)]
    for name,addr,offset,size in overlay_selection+[('func_83F002F4',0x83f002f4,0x10d264,252),('ps2_guest_overlay_trampoline',0x83f00000,0x10cf70,8)]:
        compiled[name]=(addr,size,'verified fragment15 ROM/ELF')
        overlay_offsets[addr]=offset
        section=next(s for s in sections if s[1]==1 and s[3]<=addr and addr+size<=s[3]+s[5])
        start=section[4]+addr-section[3]
        assert elf[start:start+size]==rom[offset:offset+size]
    runpy.run_path(str(port/'tools/generate_overlay_reference.py'))
if texture:runpy.run_path(str(port/'tools/generate_texture_reference.py'))
if scene:runpy.run_path(str(port/'tools/generate_scene_reference.py'))
if fonts:runpy.run_path(str(port/'tools/generate_font_reference.py'))
if scene_draw:runpy.run_path(str(port/'tools/generate_scene_draw_reference.py'))
unique_hle={}
for name in hle:
    if syms[name][0] not in unique_hle:unique_hle[syms[name][0]]=name
functions={**{name:(syms[name][0],0,'native service') for name in unique_hle.values()},**compiled}
for name,(address,size,source) in compiled.items():
    assert 0<size<4096 and not(size&3),(name,size)
    assert address in overlay_offsets or (0x80000400<=address and address+size<=0x800a7e80)
    offset=overlay_offsets.get(address,address-0x80000400+0x1000)
    if source=='ELF FUNC':
        section=next(s for s in sections if s[1]==1 and s[3]<=address and address+size<=s[3]+s[5])
        start=section[4]+address-section[3]
        assert elf[start:start+size]==rom[offset:offset+size]
    for p in range(offset,offset+size,4):
        word=int.from_bytes(rom[p:p+4],'big')
        if word>>26 in (2,3):
            target=(address&0xf0000000)|((word&0x3ffffff)<<2)
            assert address<=target<address+size or target in [v[0] for v in functions.values()],(name,hex(target))
provenance=json.loads((port/'vendor/N64Recomp/provenance.json').read_text())
for name,digest in provenance['files'].items():
    assert hashlib.sha256((port/'vendor/N64Recomp'/name).read_bytes()).hexdigest()==digest
if verify:
    log=(port/f'build/recompile-{stem}.log').read_text()
    assert not re.search(r'\[Warn\]|Failed|Unhandled',log),log
    generated=''.join(p.read_text() for p in sorted((port/f'generated-{stem}').glob('funcs_*.c')))
    emitted=re.findall(r'RECOMP_FUNC void (\w+)\(',generated)
    expected=(set(compiled)-{'func_80000400'})|{'recomp_entrypoint'}
    assert expected.issubset(set(emitted)),emitted
    blocks=re.split(r'(?=RECOMP_FUNC void \w+\()',generated)
    selected={re.match(r'RECOMP_FUNC void (\w+)\(',b).group(1):b
        for b in blocks if re.match(r'RECOMP_FUNC void (\w+)\(',b)}
    clean='#include "recomp.h"\n#include "funcs.h"\n'+''.join(selected[name] for name in sorted(expected))
    if idle:
        # The pinned generator emits ignored custom services as an empty internal
        # function, unlike built-in SDK services. Redirect this verified address.
        for name in hle:
            addr=syms[name][0]
            calls=set(re.findall(r'(static_\d+_'+f'{addr:08X}'+r')\(rdram, ctx\);',clean))
            if name=='func_80003F74':assert len(calls)==1,calls
            for call in calls:clean=clean.replace(call+'(rdram, ctx);',name+'_recomp(rdram, ctx);')
            clean=clean.replace('#include "funcs.h"', '#include "funcs.h"\nextern void '+name+'_recomp(uint8_t*,recomp_context*);')
    if game:
        clean=clean.replace('    ps2_guest_rom_copy(rdram, ctx);','    func_80003F74_recomp(rdram, ctx);')
        clean=clean.replace('#include "funcs.h"','#include "funcs.h"\nextern void func_80003F74_recomp(uint8_t*,recomp_context*);')
    if resources:
        clean=clean.replace('    ps2_guest_assets_init(rdram, ctx);','    func_8004C020_recomp(rdram, ctx);')
        clean=clean.replace('#include "funcs.h"','#include "funcs.h"\nextern void func_8004C020_recomp(uint8_t*,recomp_context*);')
    if loop:
        for source,target in [('ps2_guest_scene_select','func_800354B4_recomp')] if fragment else []:
            clean=clean.replace('    '+source+'(rdram, ctx);','    '+target+'(rdram, ctx);')
            clean=clean.replace('#include "funcs.h"','#include "funcs.h"\nextern void '+target+'(uint8_t*,recomp_context*);')
        for source,target in [('ps2_guest_frame_begin','func_800080B8_recomp')] if frame_setup else []:
            clean=clean.replace('    '+source+'(rdram, ctx);','    '+target+'(rdram, ctx);')
            clean=clean.replace('#include "funcs.h"','#include "funcs.h"\nextern void '+target+'(uint8_t*,recomp_context*);')
        for source,target in [('ps2_guest_video_display','func_800017F8_recomp'),('ps2_guest_vi_swap','osViSwapBuffer_recomp')] if video_cycle else []:
            clean=clean.replace('    '+source+'(rdram, ctx);','    '+target+'(rdram, ctx);')
            clean=clean.replace('#include "funcs.h"','#include "funcs.h"\nextern void '+target+'(uint8_t*,recomp_context*);')
        for source,target in [('ps2_guest_video_profile','func_8000A080_recomp'),('ps2_guest_video_select','func_8000177C_recomp')] if video_setup else []:
            clean=clean.replace('    '+source+'(rdram, ctx);','    '+target+'(rdram, ctx);')
            clean=clean.replace('#include "funcs.h"','#include "funcs.h"\nextern void '+target+'(uint8_t*,recomp_context*);')
        for source,target in [('ps2_guest_video_wait','func_80001F08_recomp'),('ps2_guest_video_task_init','func_800015C0_recomp')] if video else []:
            clean=clean.replace('    '+source+'(rdram, ctx);','    '+target+'(rdram, ctx);')
            clean=clean.replace('#include "funcs.h"','#include "funcs.h"\nextern void '+target+'(uint8_t*,recomp_context*);')
        for source,target in [('ps2_guest_audio_flush','func_800187AC_recomp'),('ps2_guest_video_request','func_80001F34_recomp')] if audio_queue else []:
            clean=clean.replace('    '+source+'(rdram, ctx);','    '+target+'(rdram, ctx);')
            clean=clean.replace('#include "funcs.h"','#include "funcs.h"\nextern void '+target+'(uint8_t*,recomp_context*);')
        for source,target in [('ps2_guest_audio_sequences','func_80027490_recomp'),('ps2_guest_audio_slots','func_80028340_recomp'),('ps2_guest_audio_streams','func_80031638_recomp'),('ps2_guest_audio_delayed','func_800239C8_recomp')] if audio_state else []:
            clean=clean.replace('    '+source+'(rdram, ctx);','    '+target+'(rdram, ctx);')
            clean=clean.replace('#include "funcs.h"','#include "funcs.h"\nextern void '+target+'(uint8_t*,recomp_context*);')
        for source,target in [('ps2_guest_audio_prepare','func_8003539C_recomp'),('ps2_guest_audio_enqueue','func_800186B8_recomp')] if audio else []:
            clean=clean.replace('    '+source+'(rdram, ctx);','    '+target+'(rdram, ctx);')
            clean=clean.replace('#include "funcs.h"','#include "funcs.h"\nextern void '+target+'(uint8_t*,recomp_context*);')
        for source,target in [('ps2_guest_video_begin','func_80008514_recomp'),('ps2_guest_scene_reset','func_83F00020_recomp')] if scene_init else []:
            clean=clean.replace('    '+source+'(rdram, ctx);','    '+target+'(rdram, ctx);')
            clean=clean.replace('#include "funcs.h"','#include "funcs.h"\nextern void '+target+'(uint8_t*,recomp_context*);')
        for source,target in [('ps2_guest_scene_load','func_80004638_recomp')] if scene else []:
            clean=clean.replace('    '+source+'(rdram, ctx);','    '+target+'(rdram, ctx);')
            clean=clean.replace('#include "funcs.h"','#include "funcs.h"\nextern void '+target+'(uint8_t*,recomp_context*);')
        for source,target in [('ps2_guest_font_init','func_80047588_recomp')] if fonts else []:
            clean=clean.replace('    '+source+'(rdram, ctx);','    '+target+'(rdram, ctx);')
            clean=clean.replace('#include "funcs.h"','#include "funcs.h"\nextern void '+target+'(uint8_t*,recomp_context*);')
        for source,target in [('ps2_guest_texture_select','func_8004C8C0_recomp'),('ps2_guest_szp_decode','func_80003D00_recomp')] if texture else []:
            clean=clean.replace('    '+source+'(rdram, ctx);','    '+target+'(rdram, ctx);')
            clean=clean.replace('#include "funcs.h"','#include "funcs.h"\nextern void '+target+'(uint8_t*,recomp_context*);')
        for source,target in [('ps2_guest_graphics_catalogs','func_8004C09C_recomp')] if catalogs else []:
            clean=clean.replace('    '+source+'(rdram, ctx);','    '+target+'(rdram, ctx);')
            clean=clean.replace('#include "funcs.h"','#include "funcs.h"\nextern void '+target+'(uint8_t*,recomp_context*);')
        for source,target in [('ps2_guest_workspace_init','func_80006CD0_recomp'),('ps2_guest_video_buffers','func_800082E0_recomp')] if buffers else []:
            clean=clean.replace('    '+source+'(rdram, ctx);','    '+target+'(rdram, ctx);')
            clean=clean.replace('#include "funcs.h"','#include "funcs.h"\nextern void '+target+'(uint8_t*,recomp_context*);')
        for source,target in [('ps2_guest_fragment_link','func_80004718_recomp')] if overlay else []:
            clean=clean.replace('    '+source+'(rdram, ctx);','    '+target+'(rdram, ctx);')
            clean=clean.replace('#include "funcs.h"','#include "funcs.h"\nextern void '+target+'(uint8_t*,recomp_context*);')
        for source,target in [('ps2_guest_extra_init','func_80041B84_recomp'),('ps2_guest_state_check','func_80064C20_recomp')]:
            clean=clean.replace('    '+source+'(rdram, ctx);','    '+target+'(rdram, ctx);')
            clean=clean.replace('#include "funcs.h"','#include "funcs.h"\nextern void '+target+'(uint8_t*,recomp_context*);')
    assert not re.search(r'\bstatic_\d+_[0-9A-F]+\(',clean), 'Unexpected continuation dependency'
    (port/f'generated-{stem}/{stem}_selected.c').write_text(clean)
    assert 'recomp_unhandled_' not in generated
    print('PASS:',stem,'closure translated without unresolved instructions or calls')
else:
    native_rom=next(p for p in range(0x1000,0x1100,4) if rom[p:p+8]==bytes(8))
    output=['# Per-function sections prevent synthesis of unselected gap functions.']
    for name,(address,size,_) in sorted(functions.items(),key=lambda x:x[1][0]):
        output+=['[[section]]',f'name = ".{name}"',
            f'rom = 0x{native_rom if name in hle else overlay_offsets.get(address,address-0x80000400+0x1000):X}',f'vram = 0x{address:X}',f'size = 0x{max(size,8):X}',
            '[[section.functions]]',f'name = "{name}"',f'vram = 0x{address:X}',f'size = 0x{size:X}']
    (port/f'recomp/{stem}.symbols.toml').write_text('\n'.join(output)+'\n')
    ordered=sorted(functions.items(),key=lambda x:x[1][0])
    values=','.join(f'(int32_t)0x{item[1][0]:08X}u' for item in ordered)
    dispatch=['#include "recomp.h"','#include "funcs.h"',
        'extern void ps2_boot_fail(const char *,uint32_t);','extern void func_80003F74_recomp(uint8_t*,recomp_context*);','extern void func_8004C020_recomp(uint8_t*,recomp_context*);','extern void func_80041B84_recomp(uint8_t*,recomp_context*);','extern void func_80064C20_recomp(uint8_t*,recomp_context*);','extern void func_800354B4_recomp(uint8_t*,recomp_context*);','extern void func_80004718_recomp(uint8_t*,recomp_context*);','extern void func_80006CD0_recomp(uint8_t*,recomp_context*);','extern void func_800082E0_recomp(uint8_t*,recomp_context*);','extern void func_8004C09C_recomp(uint8_t*,recomp_context*);','extern void func_8004C8C0_recomp(uint8_t*,recomp_context*);','extern void func_80003D00_recomp(uint8_t*,recomp_context*);','extern void func_80047588_recomp(uint8_t*,recomp_context*);','extern void func_80004638_recomp(uint8_t*,recomp_context*);','extern void func_80008514_recomp(uint8_t*,recomp_context*);','extern void func_83F00020_recomp(uint8_t*,recomp_context*);','extern void func_8003539C_recomp(uint8_t*,recomp_context*);','extern void func_800186B8_recomp(uint8_t*,recomp_context*);','extern void func_80027490_recomp(uint8_t*,recomp_context*);','extern void func_80028340_recomp(uint8_t*,recomp_context*);','extern void func_80031638_recomp(uint8_t*,recomp_context*);','extern void func_800239C8_recomp(uint8_t*,recomp_context*);','extern void func_800187AC_recomp(uint8_t*,recomp_context*);','extern void func_80001F34_recomp(uint8_t*,recomp_context*);','extern void func_80001F08_recomp(uint8_t*,recomp_context*);','extern void func_800015C0_recomp(uint8_t*,recomp_context*);','extern void func_8000A080_recomp(uint8_t*,recomp_context*);','extern void func_8000177C_recomp(uint8_t*,recomp_context*);','extern void func_800017F8_recomp(uint8_t*,recomp_context*);','extern void osViSwapBuffer_recomp(uint8_t*,recomp_context*);','extern void func_800080B8_recomp(uint8_t*,recomp_context*);',
        f'static int32_t boot_sections[]={{ {values} }};',
        'int32_t *section_addresses=boot_sections;',
        'recomp_func_t *get_function(int32_t address) { switch((uint32_t)address) {']
    if overlay:
        dispatch.insert(2,'extern recomp_func_t *ps2_overlay_lookup(uint32_t);')
        dispatch[-1]='recomp_func_t *get_function(int32_t address) { recomp_func_t *overlay=ps2_overlay_lookup((uint32_t)address);if(overlay)return overlay;switch((uint32_t)address) {'
    dispatch += ['extern void '+n+'_recomp(uint8_t*,recomp_context*);' for n in hle]
    for name,(address,_,_) in ordered:
        target='func_8004C020_recomp' if name=='ps2_guest_assets_init' else ('func_80003F74_recomp' if name=='ps2_guest_rom_copy' else ('recomp_entrypoint' if name=='func_80000400' else name+('_recomp' if name in hle else '')))
        if name=='ps2_guest_scene_select':target='func_800354B4_recomp'
        if name in {'ps2_guest_audio_sequences','ps2_guest_audio_slots','ps2_guest_audio_streams','ps2_guest_audio_delayed'}:target={'ps2_guest_audio_sequences':'func_80027490_recomp','ps2_guest_audio_slots':'func_80028340_recomp','ps2_guest_audio_streams':'func_80031638_recomp','ps2_guest_audio_delayed':'func_800239C8_recomp'}[name]
        if name=='ps2_guest_frame_begin':target='func_800080B8_recomp'
        if name=='ps2_guest_video_display':target='func_800017F8_recomp'
        if name=='ps2_guest_vi_swap':target='osViSwapBuffer_recomp'
        if name=='ps2_guest_video_profile':target='func_8000A080_recomp'
        if name=='ps2_guest_video_select':target='func_8000177C_recomp'
        if name=='ps2_guest_video_wait':target='func_80001F08_recomp'
        if name=='ps2_guest_video_task_init':target='func_800015C0_recomp'
        if name=='ps2_guest_audio_flush':target='func_800187AC_recomp'
        if name=='ps2_guest_video_request':target='func_80001F34_recomp'
        if name=='ps2_guest_audio_prepare':target='func_8003539C_recomp'
        if name=='ps2_guest_audio_enqueue':target='func_800186B8_recomp'
        if name=='ps2_guest_scene_reset':target='func_83F00020_recomp'
        if name=='ps2_guest_video_begin':target='func_80008514_recomp'
        if name=='ps2_guest_scene_load':target='func_80004638_recomp'
        if name=='ps2_guest_font_init':target='func_80047588_recomp'
        if name=='ps2_guest_texture_select':target='func_8004C8C0_recomp'
        if name=='ps2_guest_szp_decode':target='func_80003D00_recomp'
        if name=='ps2_guest_graphics_catalogs':target='func_8004C09C_recomp'
        if name=='ps2_guest_workspace_init':target='func_80006CD0_recomp'
        if name=='ps2_guest_video_buffers':target='func_800082E0_recomp'
        if name=='ps2_guest_fragment_link':target='func_80004718_recomp'
        if name=='ps2_guest_extra_init':target='func_80041B84_recomp'
        if name=='ps2_guest_state_check':target='func_80064C20_recomp'
        dispatch.append(f'case 0x{address:08X}u:return {target};')
    dispatch+=['default:ps2_boot_fail("Destino sin traducir",(uint32_t)address);return 0;','}}']
    (port/f'generated-{stem}/dispatch.c').write_text('\n'.join(dispatch)+'\n')
    addresses=['gIdleThread','pThreads','Idle_ThreadEntry','__CartRomHandle','__osPiTable',
        '__osThreadTail','__osRunQueue','__osActiveQueue','__osRunningThread','__osCleanupThread',
        'osClockRate','osViClock','__OSGlobalIntMask','__osExceptionPreamble',
        '__Dom1SpeedParam','__Dom2SpeedParam','D_800CCDB0','D_800CCDF0','D_80134470']
    if idle:
        addresses += ['__osViCurr','__osViNext','__osViDevMgr','__osPiDevMgr','__osEventStateTab','osViModeTable','leoDiskID','D_800AB4A0']
    if threads:addresses += ['D_800D05B0','D_800CD020','D_800CDA10']
    if loop:addresses += ['D_80126530','D_80126F00','D_8009DE94','D_800CCDE0','D_80128BF0']
    if resources:addresses += ['D_80097124','D_80097128','D_80126F58']
    if game:addresses += ['Game_Thread','D_80124D00','D_800CD000']
    if dma:addresses += ['D_800CE170','D_800D045C','D_800D0474','__osFlashHandler','__osFlashVersion','__osFlashID']
    (port/'include/ps2_boot.generated.h').write_text('#ifndef PS2_BOOT_GENERATED_H\n#define PS2_BOOT_GENERATED_H\n'+
        ''.join(f'#define PS2_ADDR_{name} 0x{syms[name][0]:08X}u\n' for name in addresses)+'#endif\n')
    (port/f'build/{stem}-provenance.json').write_text(json.dumps(dict(
        functions=functions,elf_sha256=hashlib.sha256(elf).hexdigest(),recompiler=provenance),indent=2)+'\n')
    if game:
        guards='#include "recomp.h"\nextern void ps2_boot_fail(const char*,uint32_t);\n'
        for n in game_guards+['func_80003D00','func_800040D0']:
            if texture and n=='func_80003D00':continue
            if n==('func_800354B4' if loop else ('func_80041B84' if resources else 'func_8004C020')):continue
            guards+='void '+n+'_recomp(uint8_t* ram,recomp_context* ctx){(void)ram;ps2_boot_fail("'+n+'",U32(ctx->r4));}\n'
        (port/f'generated-{stem}/game_guards.c').write_text(guards)
    print('Prepared',len(compiled),'original functions and',len(hle),'native services')