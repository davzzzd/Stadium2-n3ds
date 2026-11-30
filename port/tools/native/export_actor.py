"""Join admitted geometry, packed/keyed skeletal clips and independent aux programs.

PACT is an immutable native resource bundle (v1 packed; v2 keyed extension). It does not choose game clips,
advance their clocks or admit another Pokemon to the battle recognizer.
"""
import argparse,hashlib,json,pathlib,struct
from rom_geometry import ROOT,BASE,Geometry,GeometryError,require,textured
from rom_animation import Model,Animation,entry,unwrap,u32

def source_actor_records(rom,records):
    """All geometry-qualified records support packed and keyed actor clips."""
    return list(records),[]


def auxiliary(model):
    d=model.data;count=d[model.root+5];programs=[]
    table=model.ptr(model.root+16)
    require(count<=64 and table+4*count<=len(d),'Auxiliary program table')
    for i in range(count):
        at=model.ptr(table+4*i)
        flags,zero,start,loop,channels,frames,tb,pixels=struct.unpack_from('>6H2I',d,at)
        require(flags==2 and zero==0 and 0<=start<frames<=4096 and loop<frames and channels<=64,'Auxiliary header')
        tb-=BASE;pixels-=BASE;require(0<=tb and tb+channels*4<=len(d) and 0<=pixels<=len(d),'Auxiliary ranges')
        tracks=[]
        for ch in range(channels):
            n,off=struct.unpack_from('>2H',d,tb+ch*4)
            require(0<n<=4096 and pixels+off+n<=len(d),'Auxiliary track range')
            tracks.append(list(d[pixels+off:pixels+off+n]))
        programs.append(dict(frames=frames,start=start,loop=loop,flags=flags,tracks=tracks,source=at))
    return programs


def expression_mesh(g,mesh,programs):
    h=list(struct.unpack_from('<16I',mesh));textures=[]
    for w,t,offset,size in struct.iter_unpack('<4I',mesh[h[9]:h[10]]):textures.append((w,t,mesh[h[10]+offset:h[10]+offset+size]))
    lookup={t:i for i,t in enumerate(textures)};batches=[];mappings=[]
    for batch in g.batches:
        material=g.materials[g.draws[batch['draw']]['material']]
        channel=material['channel'] if textured(material['kind']) else -1;first=len(mappings)
        if channel>=0 and g.live_texture:
            # The original material producer loads the selected texture into live TMEM.
            values={material['texture']}
            for p in programs:
                if channel<len(p['tracks']):values.update(p['tracks'][channel])
            # Lookups only use track samples (bytes); a missing base texture (-1) is never a key.
            mappings.extend((value,0) for value in sorted(values) if value>=0)
        elif channel>=0:
            values={material['texture']}
            for p in programs:
                if channel<len(p['tracks']):values.update(p['tracks'][channel])
            base=g.material_texture(material)[0]
            for value in sorted(values):
                t=g.material_texture(dict(material,texture=value))[0]
                require(t[:2]==base[:2],'Expression changes render dimensions')
                if t not in lookup:lookup[t]=len(textures);textures.append(t)
                mappings.append((value,lookup[t]))
        batches.append((channel,first,len(mappings)-first))
    require(len(textures)<=256,'Expression texture bank capacity')
    h[5]=len(textures);h[6]=sum(len(t[2]) for t in textures);h[10]=h[9]+16*h[5];h[11]=h[10]+h[6]
    augmented=bytearray(struct.pack('<16I',*h));augmented.extend(mesh[64:h[9]])
    offset=0
    for w,t,rgba in textures:augmented.extend(struct.pack('<4I',w,t,offset,len(rgba)));offset+=len(rgba)
    for w,t,rgba in textures:augmented.extend(rgba)
    tracks=[];samples=[];rows=[]
    for program in programs:
        rows.append((len(tracks),len(program['tracks']),program['frames'],program['start'],program['loop'],program['flags']))
        for values in program['tracks']:tracks.append((len(samples),len(values)));samples.extend(values)
    bo=64;po=bo+12*len(batches);to=po+24*len(rows);so=to+8*len(tracks);mo=so+4*len(samples);total=mo+8*len(mappings)
    blob=bytearray(struct.pack('<16I',0x31505845,1,total,len(batches),len(rows),len(tracks),len(samples),len(mappings),bo,po,to,so,mo,len(textures),0,0))
    for b in batches:blob.extend(struct.pack('<i2I',*b))
    for p in rows:blob.extend(struct.pack('<6I',*p))
    for t in tracks:blob.extend(struct.pack('<2I',*t))
    for s in samples:blob.extend(struct.pack('<I',s))
    for m in mappings:blob.extend(struct.pack('<2I',*m))
    require(len(blob)==total,'Expression serialization')
    return bytes(augmented),bytes(blob),dict(programs=len(rows),tracks=len(tracks),samples=len(samples),textures=len(textures),
        dynamic_batches=sum(b[0]>=0 for b in batches),channels=sorted({b[0] for b in batches if b[0]>=0}))


def animation(model,g,clips):
    nb=len(model.bones);nv=len(g.vertices);rows=[];samples=[];masks=[]
    for index,a in enumerate(clips):
        rows.append((len(samples),a.frames,a.start,0 if a.loop==65535 else a.loop,int(bool(a.flags&1)),index))
        for b in model.bones:
            mask=0
            if not a.flags&8 and 0<=b['chan'] and b['chan']*3+2<a.channels:
                for axis in range(3):
                    ns=struct.unpack_from('>B',a.data,a.table+(b['chan']*3+axis)*10)[0]
                    if ns:mask|=1<<axis
            masks.append(mask)
        for frame in range(a.frames):
            for bone in model.bones:samples.append(sum(a.sample(bone,frame),[]))
    require(len(samples)<=200000,'Sampled bundle capacity')
    vo=64+4*nb;co=vo+16*nv;so=co+24*len(rows);total=so+36*len(samples)
    result=bytearray(struct.pack('<12I4f',0x31415350,1,total,nb,nv,len(rows),len(samples),64,vo,co,so,0,0,0,0,1))
    for b in model.bones:result.extend(struct.pack('<i',b['parent']))
    for vertex in g.vertices:result.extend(struct.pack('<I3f',vertex[0],*vertex[2:5]))
    for row in rows:result.extend(struct.pack('<6I',*row))
    for sample in samples:result.extend(struct.pack('<9f',*sample))
    require(len(result)==total,'Animation serialization')
    return bytes(result),masks


def export(rom,out,records):
    require(bool(records) and len(set(records))==len(records) and all(0<=r<282 for r in records),'Record selection')
    out.mkdir(parents=True,exist_ok=True);manifest=[];fixture=bytearray(struct.pack('<I',len(records)))
    for record in records:
        model=Model(unwrap(entry(rom,0x27ed000,record)));g=Geometry(model)
        archive=entry(rom,0x2d7d000,record)
        blobs=[unwrap(entry(archive,0,i)) for i in range(u32(archive,12))]
        clips=[Animation(b,expected_channels=None) for b in blobs]
        programs=auxiliary(model)
        mesh,expressions,info=expression_mesh(g,g.mesh(source_material=True),programs)
        anim,masks=animation(model,g,clips);nb=len(model.bones);nv=len(g.vertices)
        mo=64;ao=mo+len(mesh);eo=ao+len(anim);bo=eo+len(expressions);no=bo+16*nb+4*len(masks)+4*len(g.batches);total=no+12*nv
        keyed=[blob if clip.flags&8 else b'' for blob,clip in zip(blobs,clips)]
        directory=total if any(keyed) else 0
        tail=bytearray()
        if directory:
            offset=directory+8*len(clips)
            for blob in keyed:
                require(len(blob)%4==0,'Keyed alignment')
                tail.extend(struct.pack('<2I',offset if blob else 0,len(blob)));offset+=len(blob)
            for blob in keyed:tail.extend(blob)
            total+=len(tail)
        require(total<=8*1024*1024,'Bundle byte capacity')
        bundle=bytearray(struct.pack('<16I',0x31544341,2 if directory else 1,total,record,nb,nv,len(g.batches),mo,len(mesh),ao,len(anim),eo,len(expressions),bo,no,directory))
        bundle.extend(mesh);bundle.extend(anim);bundle.extend(expressions)
        for b in model.bones:bundle.extend(struct.pack('<iIIi',b['parent'],b['id'],b['mode'],b['chan']))
        for mask in masks:bundle.extend(struct.pack('<I',mask))
        for batch in g.batches:bundle.extend(struct.pack('<I',batch['geometry']))
        for v in g.vertices:
            n=struct.unpack('>3b',v[7].to_bytes(4,'big')[:3]);bundle.extend(struct.pack('<3f',*(x/127 for x in n)))
        bundle.extend(tail)
        require(len(bundle)==total,'Bundle serialization')
        path=out/f'model-{record:03d}.pact';path.write_bytes(bundle)
        row=dict(record=record,bones=nb,vertices=nv,clips=len(clips),frames=sum(c.frames for c in clips),bytes=total,
            keyed_clips=[i for i,c in enumerate(clips) if c.flags&8],modes=sorted({b['mode'] for b in model.bones}),sha256=hashlib.sha256(bundle).hexdigest(),expressions=info,
            clip_and_expression_clocks_independent=True,runtime_admission_changed=False)
        manifest.append(row)
        fixture.extend(struct.pack('<3I',record,len(model.data),len(blobs)));fixture.extend(model.data);fixture.extend(b'\0'*((-len(model.data))%4))
        offsets=[at for at,op,stack in model.scene_commands if op==0x1d]
        require(len(offsets)==nb,'Bone source offsets')
        for at in offsets:fixture.extend(struct.pack('<I',at))
        for batch in g.batches:
            m=g.materials[g.draws[batch['draw']]['material']]
            fixture.extend(struct.pack('<iI',m['channel'] if textured(m['kind']) else -1,m['texture']&0xffffffff))
        fixture.extend(struct.pack('<I',g.texture_table))
        for blob in blobs:fixture.extend(struct.pack('<I',len(blob)));fixture.extend(blob);fixture.extend(b'\0'*((-len(blob))%4))
    (out/'actor-fixtures.bin').write_bytes(fixture)
    (out/'actors.json').write_text(json.dumps(dict(models=len(manifest),entries=manifest,rom_sha256=hashlib.sha256(rom).hexdigest()),indent=2)+'\n')
    return manifest


if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--out',type=pathlib.Path,default=ROOT/'port/build/native-actors')
    parser.add_argument('--records',type=int,nargs='*')
    args=parser.parse_args();rom=(ROOT/'Pokemon Stadium 2 (USA).z64').read_bytes()
    require(hashlib.md5(rom).hexdigest()=='1561c75d11cedf356a8ddb1a4a5f9d5d','Verified USA ROM required')
    records=args.records if args.records is not None else json.loads((ROOT/'port/build/native-geometry/validation.json').read_text())['source_bound_candidates']
    deferred=[]
    if args.records is None:records,deferred=source_actor_records(rom,records)
    rows=export(rom,args.out,records)
    manifest=args.out/'actors.json';data=json.loads(manifest.read_text());data['deferred_records']=deferred;manifest.write_text(json.dumps(data,indent=2)+'\n')
    if deferred:print('Deferred actor records:',json.dumps(deferred))
    print('Native actor bundles:',len(rows),'models;',sum(r['clips'] for r in rows),'clips;',sum(r['bytes'] for r in rows),'bytes')
