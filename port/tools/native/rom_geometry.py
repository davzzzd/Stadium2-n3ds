"""Direct ROM geometry export; no captured pose, camera or baked lighting.

Source events/materials are retained explicitly. Export does not mean that a
model is admitted by the battle recognizer or that its scene behavior is native.
"""
import argparse,collections,hashlib,json,pathlib,struct
from rom_animation import Model,entry,unwrap,u32

ROOT=pathlib.Path(__file__).resolve().parents[3]
BASE=0x8ff00000
# Shared-fragment callbacks admitted at draw time.
SOURCE_CALLBACKS={0x81000080:'initializer',0x81000030:'one list',0x81000040:'two lists',
                  0x81000038:'flame',0x81000070:'particles',
                  0x81000068:'texture scroll',0x81000048:'double scroll',0x81000050:'texture frame',0x81000140:'surface',
                  # 81003C30/81003CC0 toggle the enabled bit of their previous sibling,
                  # a leaf effect node (0xF), from the clip/frame range.
                  0x81000058:'visibility',0x81000060:'inverted visibility',
                  # 81003DAC rewrites its material's texture index from the actor's
                  # expression program each draw; drawn with live texture state.
                  0x81000088:'expression texture',
                  # 81003680 animates a light node's colour and direction (live lights).
                  0x81000078:'light animation'}
# These load textures or move tiles for the following body draws; their
# models are drawn with the live TMEM/tile state instead of a texture bank.
TEXTURE_CALLBACKS={0x81000068,0x81000048,0x81000050,0x81000140,0x81000088}
# Material "kind" is the shader index into the combiner table of the material
# producer (8003D888). 0, 5 and 10 are flat; 1 forces white; 5 and 10 are unused.
def textured(kind):return 0<kind<15 and kind not in (5,10)
# Bank export limits that the backend's own decoder and tile handling cover.
BANK_ONLY_ERRORS=('Texture format requires decoder','Texture coordinate contract pending',
                  'Texture stride/format requires conversion','Partial/fractional tile load needs conversion')


class GeometryError(ValueError):
    pass


def require(ok,message):
    if not ok:raise GeometryError(message)


class Geometry:
    def __init__(self,model):
        self.model=model;self.vertices=[];self.batches=[];self.draws=[];self.events=[]
        self.opcodes=collections.Counter();self.reasons=set();self.materials=[]
        self._texture_cache={}
        data=model.data;cache=[None]*32;material=None;bone_number=0;visited={}
        self.bindings={};self.scene_nodes=0;node_stack=[None];self.live_texture=False;self.root_prepass=False
        # 8003FE2C (op 9) links an empty type-0 group node via 80037E9C.
        # 80040BD8 (op 0x21) links a type-0x18 billboard node (80038A70): list at +0x18,
        # translation +0x1C and scale +0x28. Only list-less anchors (e.g. particle
        # emitters facing the camera) are admitted; their callbacks bind normally.
        # 80040244 (op 0x14) links a light (0xB, handler 8003ADA4); 80040370 (op 0x29)
        # a lighting-state node (0x1D, handler 8003B218). Both emit live light commands.
        node_types={0x9:0x0,0x14:0xb,0x17:0xe,0x18:0xf,0x1c:0x13,0x1d:0x14,0x1e:0x15,0x21:0x18,0x22:0x19,0x23:0x1a,0x24:0x1b,0x29:0x1d}
        # Other builders that link a node (8003FD34); counts must never diverge silently.
        unmodeled_nodes={0x7,0xa,0xb,0xc,0xd,0xe,0xf,0x10,0x11,0x13,0x16,0x19,0x1a,0x1b,0x1f,0x20}
        resources=[at for at,op,stack in model.scene_commands if op==0x17]
        require(len(resources)==1,'Expected one resource table')
        at=resources[0]
        self.texture_count,self.palette_count=struct.unpack_from('>2H',data,at+2)
        self.texture_table=model.ptr(at+8)
        self.palette_table=model.ptr(at+12) if u32(data,at+12) else 0
        require(self.texture_table+self.texture_count*12<=len(data),'Texture table bounds')
        require(self.palette_table+self.palette_count*12<=len(data),'Palette table bounds')
        self.resource_command=at
        # Pointers past the body reach loader-reserved storage that PAB cannot bind yet.
        # +0x14 is the relocated body's end, +0x1C the loaded size: [end,total) is
        # loader-reserved working storage (e.g. lists written by texture callbacks).
        end,total=u32(data,20),u32(data,28);self.bss=total-end
        if total<end or self.bss>=1<<24 or self.bss&7:self.reasons.add('fragment_storage')
        for i in range(u32(data,end)):
            v=u32(data,end+4+4*i)
            if v>>24&127==2 and not BASE<=u32(data,v&0xffffff)<BASE+max(total,end):self.reasons.add('external_pointer');break
        # 80040420 stores bit 0 in the root (+40); 8003B350 then runs the phase-6
        # pass (8003A370) that fills the joint table before drawing.
        if data[at+1]&~1:self.reasons.add(f'resource_flags_{data[at+1]:#x}')
        self.root_prepass=bool(data[at+1]&1)
        by_id=collections.defaultdict(list)
        for i,b in enumerate(model.bones):by_id[b['id']].append(i)
        for at,op,stack in model.scene_commands:
            if op==5:node_stack.append(node_stack[-1])
            elif op==6:node_stack.pop()
            elif op in node_types:
                node_stack[-1]=(self.scene_nodes,node_types[op]);self.scene_nodes+=1
                if op==0x21 and u32(data,at+12):self.reasons.add('billboard_list')
            elif op in (8,0x25,0x28) and node_stack[-1] is not None:
                # 8003FDD0 and 80040D9C both act on D_80126498[D_80126518];
                # without a current node the original builder ignores them.
                ordinal,kind=node_stack[-1]
                row=self.bindings.setdefault(ordinal,dict(type=kind,callback=0,param=0,flags=0))
                if op==0x25:row['flags']|=4 # Material reset after the node's list (8003CD84).
                elif op==0x28:row['flags']|=1 # 8004032C: the same node byte, bit 0.
                else:
                    callback,param=struct.unpack_from('>2I',data,at+4)
                    if row['callback']:self.reasons.add('duplicate_scene_callback')
                    elif callback not in SOURCE_CALLBACKS:self.reasons.add(f'scene_callback_{callback:08x}')
                    elif callback==0x81000080 and param:self.reasons.add('scene_callback_parameter')
                    elif param and not BASE<=param<BASE+u32(data,20):self.reasons.add('scene_callback_parameter')
                    row['callback'],row['param']=callback,param
                    self.live_texture|=callback in TEXTURE_CALLBACKS
            if op==0x1d:
                visited[model.bones[bone_number]['id']]=bone_number;bone_number+=1
            if op==0x26 or op in unmodeled_nodes:self.reasons.add('scene_command_'+hex(op))
            if op==0x23:
                kind=data[at+1];channel,texture,palette=struct.unpack_from('>h4x2h',data,at+2)
                setup=model.ptr(at+4) if u32(data,at+4) else 0
                rgba=u32(data,at+12)
                require(texture<self.texture_count and palette<self.palette_count,'Material index bounds')
                require(palette<0 or self.palette_table,'Material refers to absent palette table')
                material=dict(source=at,kind=kind,channel=channel,texture=texture,palette=palette,
                              setup=setup,rgba=0xffffffff if kind==1 else rgba)
                self.materials.append(material);self.events.append((op,at,0,0))
            elif op==0x24:self.events.append((op,at,0,0)) # Effect attachment, retained by game.
            elif op in (0x22,0x1e):
                dl=model.ptr(at+4) if u32(data,at+4) else 0
                if not dl:continue
                require(material is not None,'Draw has no material')
                if op==0x22:
                    require(len(stack)>1 and stack[-2]>=0,'Draw outside indexed joint')
                    bone=stack[-2]
                else:
                    name=struct.unpack_from('>h',data,at+2)[0]
                    require(name in by_id,'Named draw has no joint')
                    if name not in visited:
                        # Valid only after the prepass has filled the joint table.
                        if not self.root_prepass:self.reasons.add('forward_joint_reference')
                        require(len(by_id[name])==1,'Ambiguous forward joint reference')
                    bone=visited.get(name,by_id[name][0])
                draw=dict(source=at,dl=dl,bone=bone,layer=data[at+1],material=len(self.materials)-1,
                          first=len(self.vertices))
                self.events.append((op,at,bone,len(self.draws)))
                geometry=0x20001
                for pc in range(dl,min(dl+5000*8,len(data)-7),8):
                    w0,w1=struct.unpack_from('>2I',data,pc);cmd=w0>>24;self.opcodes[cmd]+=1
                    if cmd==0xdf:break
                    if cmd==0xd9:geometry=(geometry&(w0&0xffffff))|w1;continue
                    if cmd==1:
                        count=(w0>>12)&255;end=(w0>>1)&127;first=end-count;source=w1-BASE
                        require(0<count<=32 and 0<=first and end<=32,'Vertex cache range')
                        require(model.vertex_base<=source and source+count*16<=model.vertex_base+model.vertex_count*16 and (source-model.vertex_base)%16==0,'Vertex source range')
                        for i in range(count):cache[first+i]=(bone,source+16*i)
                    elif cmd in (5,6):
                        for command in ((w0,) if cmd==5 else (w0,w1)):
                            for shift in (16,8,0):
                                raw=(command>>shift)&255;index=raw//2
                                require(raw%2==0 and index<32 and cache[index] is not None,'Uninitialized triangle vertex')
                                owner,source=cache[index]
                                x,y,z,flag,s,t=struct.unpack_from('>3hH2h',data,source)
                                normal=u32(data,source+12)
                                self.vertices.append((owner,source,float(x),float(y),float(z),s/32,t/32,normal))
                        if not self.batches or self.batches[-1]['draw']!=len(self.draws) or self.batches[-1]['geometry']!=geometry:
                            self.batches.append(dict(first=len(self.vertices)-(3 if cmd==5 else 6),count=0,draw=len(self.draws),geometry=geometry))
                        self.batches[-1]['count']+=3 if cmd==5 else 6
                    else:raise GeometryError(f'Unsupported display-list opcode {cmd:#x}')
                else:raise GeometryError('Unterminated display list')
                draw['count']=len(self.vertices)-draw['first'];self.draws.append(draw)
        require(0<len(self.vertices)<=196608 and len(self.batches)<=4096,'Geometry counts')
        # A texture the bank cannot reproduce is drawn from live TMEM/tile state;
        # the original setup lists still load it. Other errors block in mesh() if the material is drawn.
        self.bank_issues=set()
        for material in self.materials:
            if not textured(material['kind']) or material['texture']<0:continue
            try:self.material_texture(material)
            except GeometryError as e:
                if str(e).startswith(BANK_ONLY_ERRORS):self.bank_issues.add(str(e))
        self.live_texture|=bool(self.bank_issues)

    @property
    def initializers(self):
        """PAB v2 rows; only valid when every binding is the inert initializer."""
        return [(n,b['type'],b['callback'],b['param']) for n,b in sorted(self.bindings.items()) if b['callback']==0x81000080]

    @property
    def extended_bindings(self):
        """PAB v3 is needed for draw-time callbacks or node flags."""
        return any(b['flags'] or b['callback']!=0x81000080 for b in self.bindings.values())

    def texture(self,index,palette=-1):
        d=self.model.data
        require(0<=index<self.texture_count,'Texture index')
        fmt,size,w,h,count,address=struct.unpack_from('>BBhHHI',d,self.texture_table+12*index)
        require(0<w<=1024 and 0<h<=1024 and count==w*h,'Texture dimensions')
        address-=BASE
        require(0<=address and address+(count*(4<<size)+7)//8<=len(d),'Texture data bounds')
        if (fmt,size)==(0,2):
            rgba=b''.join(bytes([((v>>s)&31)*255//31 for s in (11,6,1)]+[(v&1)*255])
                          for v, in struct.iter_unpack('>H',d[address:address+count*2]))
        elif (fmt,size)==(0,3):rgba=bytes(d[address:address+count*4])
        elif (fmt,size)==(4,1):rgba=b''.join(bytes((v,v,v,v)) for v in d[address:address+count])
        elif fmt==2 and size in (0,1):
            require(0<=palette<self.palette_count and self.palette_table,'Missing indexed palette')
            at=self.palette_table+12*palette;kind,n,pixels=struct.unpack_from('>2HI',d,at);pixels-=BASE
            require(kind==0 and 0<n<=256 and 0<=pixels and pixels+2*n<=len(d),'Unsupported palette')
            colors=[]
            for value, in struct.iter_unpack('>H',d[pixels:pixels+2*n]):
                colors.append(bytes([((value>>s)&31)*255//31 for s in (11,6,1)]+[(value&1)*255]))
            indices=[d[address+i] for i in range(count)] if size==1 else [(d[address+i//2]>>(0 if i&1 else 4))&15 for i in range(count)]
            require(all(i<n for i in indices),'Palette index bounds');rgba=b''.join(colors[i] for i in indices)
        else:raise GeometryError(f'Texture format requires decoder {fmt}/{size}')
        return w,h,rgba

    def mesh(self,source_material=False):
        """Independent opaque-white mesh, or explicitly source-bound material.

        The material oracle checks the original handler's resulting state
        separately. Source-bound meshes require live material state rather
        than baking or flattening it. Export is not runtime admission.
        """
        require(not self.reasons,'Scene contracts need integration: '+','.join(sorted(self.reasons)))
        require(source_material or not self.bindings,'Scene initialization requires source contract')
        require(all(d['layer'] in ((1,4,6,7,0x84) if source_material else (1,)) for d in self.draws),'Draw layer needs source contract')
        live=any(d['layer']!=1 for d in self.draws) or any(m['kind'] not in (0,1) or m['kind']==0 and m['rgba']!=0xffffffff for m in self.materials)
        require(source_material or not live,'Live source material required')
        textures=[];texture_ids={};batches=[];vertices=[]
        require(source_material or not self.live_texture,'Live texture state required')
        for batch in self.batches:
            draw=self.draws[batch['draw']];material=self.materials[draw['material']]
            # 0x20001 lit (shade from lights); 0x1 unlit (shade is the vertex RGBA).
            require(batch['geometry']&~0x600 in ((0x20001,0x1) if source_material else (0x20001,)),'Unsupported geometry/lighting flags')
            unlit=not batch['geometry']&0x20000
            require(material['kind']==0 or textured(material['kind']) if source_material else material['kind'] in (0,1),'Unsupported material kind/color')
            key=(material['texture'],material['setup'],material['palette']) if textured(material['kind']) else (-1,0,-1)
            if self.live_texture:key=(-1,0,-1) # Live TMEM; one placeholder texel for the bank contract.
            value=self.material_texture(material)[0] if key[0]>=0 else (1,1,b'\xff'*4)
            if key not in texture_ids:texture_ids[key]=len(textures);textures.append(value)
            texture=texture_ids[key];w,h,rgba=value
            first=len(vertices)
            for v in self.vertices[batch['first']:batch['first']+batch['count']]:
                # Original gSPTexture uses 0xffff/65536 on both axes.
                # Live texture meshes keep the source S/T in texels (s/32), scaled by the live gSPTexture.
                uv=(v[5],v[6]) if self.live_texture else ((v[5]*(65535/65536)+.5)/w,(v[6]*(65535/65536)+.5)/h) if key[0]>=0 else (.5,.5)
                # Unlit colours keep the source byte exactly (byte/255); consumers rebuild the byte.
                color=tuple((v[7]>>s&255)/255 for s in (24,16,8,0)) if unlit else (1,1,1,1)
                vertices.append((*v[2:5],*uv,*color))
            batches.append((first,batch['count'],texture,0))
        nv,nb,nt=len(vertices),len(batches),len(textures)
        bo=64+36*nv;to=bo+16*nb;po=to+16*nt;np=sum(len(t[2]) for t in textures)
        result=bytearray(struct.pack('<16I',0x314d4e50,1,64,nv,nb,nt,np,64,bo,to,po,po+np,int(live)|(2 if self.live_texture else 0),0,0,0))
        result.extend(b''.join(struct.pack('<9f',*v) for v in vertices))
        result.extend(b''.join(struct.pack('<4I',*b) for b in batches))
        offset=0
        for w,h,rgba in textures:result.extend(struct.pack('<4I',w,h,offset,len(rgba)));offset+=len(rgba)
        for w,h,rgba in textures:result.extend(rgba)
        return bytes(result)

    def material_texture(self,material):
        """Decode the source image and bake its static clamp/mirror rectangle.

        setup is used offline only. Runtime assets contain RGBA, not RDP lists.
        Unknown setup operations or coordinate transforms are rejected.
        """
        key=(material['texture'],material['setup'],material['palette'])
        if key in self._texture_cache:return self._texture_cache[key]
        w,h,rgba=self.texture(material['texture'],material['palette']);tile={};load_tile=None;load_descriptor=None
        d=self.model.data;start=material['setup'];require(start,'Missing texture setup')
        for pc in range(start,min(start+4096,len(d)-7),8):
            a,b=struct.unpack_from('>2I',d,pc);op=a>>24
            if op==0xdf:break
            require(op in (0xf5,0xf2,0xe6,0xe7,0xe8,0xf3,0xf4),'Unsupported texture setup opcode')
            if op==0xf5 and ((b>>24)&7)==7:
                load_descriptor=dict(fmt=(a>>21)&7,size=(a>>19)&3,line=(a>>9)&511,tmem=a&511)
            elif op==0xf4:
                require(load_tile is None and ((b>>24)&7)==7,'Unsupported tile load sequence')
                load_tile=((a>>12)&4095,a&4095,(b>>12)&4095,b&4095)
            if op==0xf5 and ((b>>24)&7)==0:
                tile.update(fmt=(a>>21)&7,size=(a>>19)&3,line=(a>>9)&511,tmem=a&511,
                            cms=(b>>8)&3,cmt=(b>>18)&3,masks=(b>>4)&15,maskt=(b>>14)&15,
                            shifts=b&15,shiftt=(b>>10)&15)
            elif op==0xf2 and ((b>>24)&7)==0:
                tile.update(uls=(a>>12)&4095,ult=a&4095,lrs=(b>>12)&4095,lrt=b&4095)
        else:raise GeometryError('Unterminated texture setup')
        require('cms' in tile and 'lrs' in tile,'Incomplete render tile')
        require(tile['cms']&2 and tile['cmt']&2 and not any(tile[k] for k in ('uls','ult','shifts','shiftt','tmem')),'Texture coordinate contract pending')
        fmt,size=struct.unpack_from('>2B',d,self.texture_table+12*material['texture'])
        # RGBA32 occupies two 16-bit TMEM banks. Tile loads pad rows to
        # 64-bit boundaries; this does not add texels to the source image.
        row_bytes=(w*(4<<min(size,2))+7)//8
        stride=(row_bytes+7)//8*8 if load_tile else row_bytes
        if load_tile:
            # The game's CI4 tile loader addresses packed pairs as CI8.
            packed_ci4=fmt==2 and size==0 and w%2==0
            require(load_tile==(0,0,(w-1)*(2 if packed_ci4 else 4),(h-1)*4),'Partial/fractional tile load needs conversion')
            require(load_descriptor is not None and load_descriptor['fmt']==fmt and load_descriptor['size']==(1 if packed_ci4 else size) and
                    load_descriptor['line']==tile['line'] and not load_descriptor['tmem'],'Tile load descriptor mismatch')
        require((tile['fmt'],tile['size'])==(fmt,size) and tile['line']*8==stride,'Texture stride/format requires conversion')
        tw=(tile['lrs']-tile['uls'])//4+1;th=(tile['lrt']-tile['ult'])//4+1
        require(0<tw<=1024 and 0<th<=1024,'Render tile dimensions')
        def axis(i,mask,mode):
            if not mask:return i
            n=1<<mask;i%=2*n
            return (i if i<n else 2*n-1-i) if mode&1 else i%n
        baked=bytearray()
        for y in range(th):
            sy=axis(y,tile['maskt'],tile['cmt']);require(sy<h,'Texture row outside image')
            for x in range(tw):
                sx=axis(x,tile['masks'],tile['cms']);require(sx<w,'Texture column outside image')
                baked.extend(rgba[4*(sy*w+sx):4*(sy*w+sx)+4])
        result=(tw,th,bytes(baked)),tile;self._texture_cache[key]=result;return result

    def binary(self):return b''.join(struct.pack('<II5fI',*v) for v in self.vertices)

    def manifest(self,record):
        return dict(record=record,record_is_not_species_id=True,bones=len(self.model.bones),vertices=len(self.vertices),
                    triangles=len(self.vertices)//3,vertex_record_bytes=32,vertex_fields='u32 bone_slot, u32 ROM offset, f32 xyz, f32 raw_st, u32 normal_or_rgba',
                    textures=self.texture_count,palettes=self.palette_count,resource_command=self.resource_command,
                    source_sha256=hashlib.sha256(self.model.data).hexdigest(),geometry_sha256=hashlib.sha256(self.binary()).hexdigest(),
                    scene_contracts_pending=sorted(self.reasons),opcodes={hex(k):v for k,v in sorted(self.opcodes.items())},
                    draws=self.draws,materials=self.materials,batches=self.batches,
                    runtime_native_admission=False,expression_state='ROM base textures; no aux clock inference')


def export(rom,out,records):
    require(bool(records) and len(set(records))==len(records) and all(0<=r<282 for r in records),'Invalid/duplicate model records')
    out.mkdir(parents=True,exist_ok=True);rows=[]
    fixture=bytearray(struct.pack('<I',len(records)))
    for record in records:
        model=Model(unwrap(entry(rom,0x27ed000,record)));g=Geometry(model);manifest=g.manifest(record)
        prefix=out/f'model-{record:03d}'
        prefix.with_suffix('.geometry').write_bytes(g.binary())
        prefix.with_suffix('.resource').write_bytes(struct.pack('<5I',g.texture_table,g.palette_table,g.texture_count,g.palette_count,g.resource_command))
        try:
            mesh=g.mesh();prefix.with_suffix('.psnm').write_bytes(mesh)
            manifest['opaque_base_mesh']=dict(bytes=len(mesh),sha256=hashlib.sha256(mesh).hexdigest(),admission='Requires original material-oracle comparison and scene/aux integration')
        except GeometryError as e:
            manifest['opaque_base_mesh_rejection']=str(e)
            # Do not leave a previously admitted candidate beside a new
            # rejection after changing exporter policies.
            prefix.with_suffix('.psnm').unlink(missing_ok=True)
        source_path=prefix.with_suffix('.source.psnm')
        try:
            mesh=g.mesh(source_material=True);source_path.write_bytes(mesh)
            manifest['source_bound_mesh']=dict(bytes=len(mesh),sha256=hashlib.sha256(mesh).hexdigest(),
                live_material_required=bool(struct.unpack_from('<I',mesh,48)[0]),admission='Requires source-material oracle and complete source-bound traversal')
        except GeometryError as e:
            manifest['source_bound_mesh_rejection']=str(e);source_path.unlink(missing_ok=True)
        prefix.with_suffix('.json').write_text(json.dumps(manifest,indent=2)+'\n')
        fixture.extend(struct.pack('<4I',record,len(model.data),len(g.events),len(g.vertices)));fixture.extend(model.data)
        fixture.extend(b'\0'*((-len(model.data))%4))
        for event in g.events:fixture.extend(struct.pack('<4I',*event))
        rows.append({k:manifest[k] for k in ('record','vertices','triangles','bones','geometry_sha256','scene_contracts_pending') }|
                    {'opaque_base_mesh_written':'opaque_base_mesh' in manifest})
    (out/'reference-fixtures.bin').write_bytes(fixture)
    report=dict(records=len(rows),vertices=sum(r['vertices'] for r in rows),triangles=sum(r['triangles'] for r in rows),
                opaque_base_meshes=sum(r['opaque_base_mesh_written'] for r in rows),entries=rows,
                rom_sha256=hashlib.sha256(rom).hexdigest(),runtime_admission_changed=False)
    (out/'catalog.json').write_text(json.dumps(report,indent=2)+'\n');return report


if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--rom',type=pathlib.Path,default=ROOT/'Pokemon Stadium 2 (USA).z64')
    parser.add_argument('--out',type=pathlib.Path,default=ROOT/'port/build/native-geometry')
    parser.add_argument('--records',type=int,nargs='*')
    args=parser.parse_args();rom=args.rom.read_bytes()
    require(hashlib.md5(rom).hexdigest()=='1561c75d11cedf356a8ddb1a4a5f9d5d','Only verified USA ROM is supported')
    report=export(rom,args.out,list(range(282)) if args.records is None else args.records)
    print(json.dumps({k:v for k,v in report.items() if k!='entries'},indent=2))
