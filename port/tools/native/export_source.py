"""Bind conservative PACT1 resources to exact relocated source data (PAB v1-v3)."""
import argparse,hashlib,json,pathlib,struct
from rom_animation import Model,Animation,entry,unwrap,u32
from rom_geometry import ROOT,BASE,Geometry,require
MASK=(1<<64)-1
def fnv(data):
 value=0xcbf29ce484222325
 for b in data:value=((value^b)*0x100000001b3)&MASK
 return value
def relocations(m):
 d=m.data;end=u32(d,20);pending={};rows={}
 for i in range(u32(d,end)):
  v=u32(d,end+4+4*i);kind=v>>24&127;at=v&0xffffff
  require(kind in (2,4,5,6) and at%4==0 and at+4<=end and at not in rows,'Relocation contract')
  rows[at]=[at,kind,0]
  if kind==2:require(BASE<=u32(d,at)<BASE+u32(d,28),'External pointer requires source contract') # body or its working storage
  if kind==5:pending[u32(d,at)>>16&31]=at
  if kind==6:
   hi=pending[u32(d,at)>>21&31];require(not rows[hi][2],'Multiple LO relocations')
   rows[hi][2]=at;rows[at][2]=hi
 return [rows[k] for k in sorted(rows)]
def export():
 out=ROOT/'port/build/native-actors';rom=(ROOT/'Pokemon Stadium 2 (USA).z64').read_bytes()
 records=json.loads((out/'actors.json').read_text())['entries'];manifest=[];catalog=[]
 fixture=bytearray(struct.pack('<I',len(records)))
 for row in records:
  record=row['record'];m=Model(unwrap(entry(rom,0x27ed000,record)));g=Geometry(m);end=u32(m.data,20)
  catalog.append((record,end,fnv(m.data[:end])))
  cache=m.ptr(m.root+8);scale=[at for at,op,_ in m.scene_commands if op==0x1c];require(len(scale)==1,'Single source model scale')
  canonical=bytearray(m.data[:end]);struct.pack_into('>I',canonical,cache,0);struct.pack_into('>I',canonical,m.root+20,0)
  struct.pack_into('>I',canonical,m.root,u32(canonical,m.root)&~0x100)
  rel=relocations(m);draws=[]
  for d in g.draws:
   op=m.data[d['source']];name=struct.unpack_from('>h',m.data,d['source']+2)[0] if op==0x1e else -1
   keep,bits=0xffffffff,0
   for at in range(d['dl'],end-7,8):
    w0,w1=struct.unpack_from('>2I',m.data,at)
    if w0>>24==0xdf:break
    if w0>>24==0xd9:keep&=w0&0xffffff;bits=(bits&(w0&0xffffff))|w1
   draws.append((d['dl'],0x15 if op==0x1e else 0x19,d['bone'],name,d['material'],d['layer'],d['first'],d['count'],keep,bits))
  materials=[(v['kind'],v['channel'],v['texture'],v['palette'],v['setup'],u32(m.data,v['source']+12)) for v in g.materials]
  archive=entry(rom,0x2d7d000,record);blobs=[unwrap(entry(archive,0,i)) for i in range(u32(archive,12))];clips=[]
  for blob in blobs:
   a=Animation(blob,expected_channels=None);digest=fnv(blob)
   require(len(blob)%4==0,'Source animation word alignment')
   clips.append((len(blob),u32(blob,0),a.flags,a.channels,a.frames,digest&0xffffffff,digest>>32))
  model_hash=fnv(canonical);actor_hash=fnv((out/f'model-{record:03d}.pact').read_bytes())
  # v1/v2 bytes stay unchanged; v3 binds every flagged or callback node exactly.
  extended=g.extended_bindings or g.live_texture or g.root_prepass or g.bss>0
  initializers=[] if extended else sorted(g.initializers)
  bindings=[(n,b['type'],b['flags'],b['callback'],b['param']) for n,b in sorted(g.bindings.items())] if extended else []
  rows=len(bindings) if extended else len(initializers)
  size=80+12*len(rel)+40*len(draws)+24*len(materials)+28*len(clips)+(20*len(bindings) if extended else 16*len(initializers))
  require(extended or not g.live_texture,'Live texture requires PAB v3')
  values=[0x31424150,3 if extended else 2 if initializers else 1,size,record,end,m.root,g.resource_command,cache,len(rel),len(draws),len(materials),len(clips),
   model_hash&0xffffffff,model_hash>>32,actor_hash&0xffffffff,actor_hash>>32,scale[0],rows,g.scene_nodes if rows or extended else 0,int(g.live_texture)|(2 if g.root_prepass else 0)|g.bss<<8]
  data=bytearray(struct.pack('<20I',*values))
  for v in rel:data.extend(struct.pack('<3I',*v))
  for v in draws:data.extend(struct.pack('<3Ii6I',*v))
  for v in materials:data.extend(struct.pack('<I3i2I',*v))
  for v in clips:data.extend(struct.pack('<7I',*v))
  for v in initializers:data.extend(struct.pack('<4I',*v))
  for v in bindings:data.extend(struct.pack('<5I',*v))
  require(len(data)==size,'Source binding serialization');path=out/f'model-{record:03d}.pabs';path.write_bytes(data)
  geo=m.ptr(cache);fixture.extend(struct.pack('<4I',record,len(m.data),geo,len(blobs)));fixture.extend(m.data)
  for blob in blobs:fixture.extend(struct.pack('<I',len(blob)));fixture.extend(blob)
  manifest.append(dict(record=record,bytes=size,body_bytes=end,draws=len(draws),materials=len(materials),relocations=len(rel),clips=len(clips),initializers=initializers,bindings=bindings,live_texture=g.live_texture,root_prepass=g.root_prepass,storage_bytes=g.bss,bank_issues=sorted(g.bank_issues),scene_nodes=g.scene_nodes,sha256=hashlib.sha256(data).hexdigest()))
 (out/'source-fixtures.bin').write_bytes(fixture)
 (out/'sources.json').write_text(json.dumps(dict(models=len(manifest),entries=manifest),indent=2)+'\n')
 catalog_path=ROOT/'port/native/native_source_catalog.inc'
 catalog_text='/* Generated from verified USA ROM by export_source.py; unrelocated body identity. */\n'+''.join(
  '{%uu,%uu,UINT64_C(0x%016x)},\n'%v for v in catalog)
 if not catalog_path.exists() or catalog_path.read_text()!=catalog_text:catalog_path.write_text(catalog_text)
 print('PAB1 source bindings:',len(manifest),'models;',sum(r['draws'] for r in manifest),'ordered draw submissions')
if __name__=='__main__':export()
