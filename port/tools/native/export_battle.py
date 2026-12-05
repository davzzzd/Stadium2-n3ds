"""Generate ROM-derived normals and an exact DL whitelist for the pilot."""
import pathlib
import sys
import struct
from rom_animation import Model,entry,unwrap
root=pathlib.Path(__file__).resolve().parents[3]
out=root/'port/build/native-battle'
out.mkdir(parents=True,exist_ok=True)
model=Model(unwrap(entry((root / 'Pocket Monsters Stadium GS (J).z64').read_bytes(),0x27ed000,1)))
data=model.data
dump=root/'port/build/gpubench/dumps/s11/dump-9969-0.bin'
if not dump.exists() and (out/'native_bulbasaur.inc').exists():
    # Sin el volcado de referencia (borrado al limpiar build/) se conserva la salida anterior.
    print('export_battle: falta', dump.name, '- se conserva native_bulbasaur.inc')
    sys.exit(0)
ram=dump.read_bytes()[80:]
v=data[model.vertex_base:model.vertex_base+model.vertex_count*16]
base=ram.find(b''.join(v[i:i+4][::-1] for i in range(0,len(v),4)))-model.vertex_base
assert base>0
lines=['/* Generated from the local USA ROM; do not commit. */', 'const float ps2_native_normals[1944][3]={']
normals=[]
for rec in struct.iter_unpack('<3fI16f',(root/'port/build/native-viewer/bulbasaur-sources.bin').read_bytes()):
    at=rec[3]-base
    assert rec[:3]==struct.unpack_from('>3h',data,at)
    n=struct.unpack_from('>3b',data,at+12)
    lines.append('{'+','.join(format(x/127,'.9e')+'f' for x in n)+'},')
    normals.append(n)
assert len(normals)==1944
lines.append('};')
dl=sorted({at for bone,at in model.draws})
lines.append('static const unsigned ps2_native_dl_offsets[]={'+','.join(hex(v) for v in dl)+'};')
lines.append('static const unsigned char ps2_native_bone_ids[]={'+','.join(str(b['id']) for b in model.bones)+'};')
lines.append('static const signed char ps2_native_bone_channels[]={'+','.join(str(b['chan']) for b in model.bones)+'};')
(out/'native_bulbasaur.inc').write_text('\n'.join(lines)+'\n')
print('Battle bridge:',len(normals),'raw normals;',len(dl),'display lists identified')
