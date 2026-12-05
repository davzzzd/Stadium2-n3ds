"""Export the immutable resident flame mesh/profile as typed native data."""
import pathlib,struct
root=pathlib.Path(__file__).resolve().parents[3];rom=(root / 'Pocket Monsters Stadium GS (J).z64').read_bytes()
def data(at,n):return rom[at+0xc00:at+0xc00+n]
def half(at):return struct.unpack('>h',data(at,2))[0]
ids=[half(0xa0b78+2*i) for i in range(10)]
groups=[half(0x9f7a0+2*i) for i in ids];weights=[max(0,half(0x9f9a4+2*i)) for i in ids]
classes=[]
for index in ids:
 classes.append(next((kind for kind,base in enumerate([0x9fdac,0x9fba8,0x9ffb0,0xa01b4,0xa03b8,0xa05bc,0xa07c0]) if half(base+2*index)>0),index))
assert half(0xa0b90)==11 and half(0xa0b94)==10
assert classes==[6]*8+[0,0] and [half(0xa07c0+2*i) for i in ids]==[2]*4+[1]*6
assert [half(0xa0aa8+2*i) for i in range(10)]==list(range(10))
order=sorted(range(10),key=lambda i:groups[i]);starts=[];neighbors=[];cursor=0
for i in range(10):
 starts.append(cursor);row=[]
 while (value:=half(0xa0b20+2*cursor))!=-1:
  assert 0<=value<10;row.append(value);cursor+=1;assert cursor<=44
 cursor+=1;neighbors.append(row)
edges=[(i,j,classes[i],classes[j]) for i in order for j in neighbors[i] if groups[i]<groups[j] and weights[i]==weights[j] and weights[i]>0]
assert len(edges)==8
lines=['/* Generated from the resident effect resource; no executable code. */','#ifdef PS2_EFFECT_FLAME_CORE',
 'static const int16_t flame_initial[10][9]={']
for i in range(10):
 v=data(0xa0a08+16*i,16);xyz=struct.unpack_from('>3h',v);uv=struct.unpack_from('>2h',v,8)
 colors=struct.unpack_from('>3bB',v,12);lines.append('{'+','.join(map(str,xyz+uv+colors))+'},')
lines+=['};','static const int16_t flame_order[10]={'+','.join(map(str,order))+'};',
 'static const int16_t flame_starts[10]={'+','.join(map(str,starts))+'};',
 'static const int16_t flame_edges[8][4]={'+','.join('{'+','.join(map(str,e))+'}' for e in edges)+'};',
 '#else','static const uint8_t flame_profile_bytes[]={']
# Versión JP: datos 0x17E0 después que en la USA.
body=data(0xa0a08,0x1a8)
for i in range(0,len(body),16):lines.append(','.join(f'0x{x:02x}' for x in body[i:i+16])+',')
lines+=['};','static const struct {uint32_t at;uint16_t value;} flame_profile_cells[]={']
for i in range(10):
 index=half(0xa0b78+2*i)
 for base in [0x9f7a0,0x9f9a4,0x9fba8,0x9fdac,0x9ffb0,0xa01b4,0xa03b8,0xa05bc,0xa07c0]:
  at=base+2*index;lines.append('{0x%08xu,%du},'%(at|0x80000000,half(at)&65535))
lines+=['};','#endif','']
path=root/'port/native/native_effect_flame_profile.h';value='\n'.join(lines)
if not path.exists() or path.read_text()!=value:path.write_text(value)
print('Native flame profile: 10 vertices, 8 distance constraints, resident resource and metadata signatures.')
