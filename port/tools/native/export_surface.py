"""Offline Bulbasaur normals, RGBA16 expression textures and native eye tracks.

Format facts contrasted with Stadium 2 Importer's fragment.lua / DECOMP_NOTES;
this implementation reads the known USA ROM and validates against our dump.
The preview's idle blink interval is a demo policy, not original battle logic.
"""
import argparse
import hashlib
import json
import math
import pathlib
import struct
from rom_animation import Animation, Model, entry, unwrap, matrices, blend_rotation


def export(rom_path, dump_path, sources_path, mesh_path, out):
    rom = rom_path.read_bytes()
    assert hashlib.md5(rom).hexdigest() == '1561c75d11cedf356a8ddb1a4a5f9d5d'
    model = Model(unwrap(entry(rom, 0x27ed000, 1)))
    d = model.data
    data = mesh_path.read_bytes()
    header = list(struct.unpack_from('<16I', data))
    assert header[:3] == [0x314d4e50, 1, 64]
    nv, nb = header[3:5]
    textures = [(w,h,data[header[10]+off:header[10]+off+size])
                for w,h,off,size in struct.iter_unpack('<4I', data[header[9]:header[10]])]
    # Decode all 15 ROM textures and require the captured ones to match byte
    # for byte. This checks expansion, row order, ownership and expression 4.
    rom_textures = []
    for i in range(15):
        fmt,size,w,h,texels,address = struct.unpack_from('>BBhHHI', d, 0x6300+i*12)
        assert fmt == 0 and size == 2 and texels == w*h
        address -= 0x8ff00000
        rgba = bytearray()
        for value in struct.unpack_from('>%dH' % texels, d, address):
            rgba.extend([((value>>s)&31)*255//31 for s in (11,6,1)]+[(value&1)*255])
        rom_textures.append((w,h,bytes(rgba)))
    assert len(textures) == 11
    for texture in textures:
        assert texture in rom_textures or texture == (1,1,b'\xff'*4)
    eye_open = textures.index(rom_textures[4])
    eye_map = {}
    for i in range(4,10):
        if rom_textures[i] not in textures:
            textures.append(rom_textures[i])
        eye_map[i] = textures.index(rom_textures[i])
    batches = list(struct.iter_unpack('<4I', data[header[8]:header[9]]))
    animated = [int(texture == eye_open) for first,count,texture,flags in batches]
    assert sum(animated) == 1
    # The only animated material in this model is channel 0 / texture 4.
    assert d[0xbca0:0xbca4] == bytes.fromhex('23 01 00 00')
    assert struct.unpack_from('>h',d,0xbca8)[0] == 4

    block = d[model.vertex_base:model.vertex_base+model.vertex_count*16]
    swapped = b''.join(block[i:i+4][::-1] for i in range(0,len(block),4))
    base = dump_path.read_bytes()[80:].find(swapped)
    assert base >= 0
    relocation = base-model.vertex_base
    normals = []
    for rec in struct.iter_unpack('<3fI16f', sources_path.read_bytes()):
        at = rec[3]-relocation
        assert rec[:3] == struct.unpack_from('>3h',d,at)
        n = struct.unpack_from('>3b',d,at+12)
        length = math.sqrt(sum(x*x for x in n))
        assert 100 < length < 140
        normals.append(tuple(x/length for x in n))
    assert len(normals) == nv

    tracks, samples = [], []
    aux_ptr = model.ptr(model.root+16)
    sequences = []
    for index in range(9):
        at = model.ptr(aux_ptr+4*index)
        flags,reserved,start,loop,channels,frames,table,pixels = struct.unpack_from('>6H2I',d,at)
        assert (flags,reserved,start,loop,channels) == (2,0,0,0,1)
        count,offset = struct.unpack_from('>2H',d,table-0x8ff00000)
        assert count == frames
        values = list(d[pixels-0x8ff00000+offset:pixels-0x8ff00000+offset+count])
        assert len(values) == count and all(v in eye_map for v in values)
        sequences.append(values)
        tracks.append((len(samples),count,index,0))
        samples.extend(eye_map[v] for v in values)
    assert sequences[4] == [4,5,9,6,6,6,6,9,5,4,4]
    # The viewer's six one-shot clips have unique durations matching exactly
    # one auxiliary stream each. Combat dispatch semantics remain separate.
    anim = json.loads((out/'animation-manifest.json').read_text())
    clip_map = [-1]
    for clip in anim['clips'][1:]:
        matches = [i for i,track in enumerate(tracks) if track[1] == clip['frames']]
        assert len(matches) == 1
        clip_map.append(matches[0])
    assert clip_map == [-1,0,1,2,3,6,7]
    vo,bo,to,co,so = 64,64+nv*24,64+nv*24+nb*4,64+nv*24+nb*4+9*16,64+nv*24+nb*4+9*16+7*4
    total = so+len(samples)*4
    surface = bytearray(struct.pack('<16I',0x31535350,1,total,nv,nb,9,7,len(samples),vo,bo,to,co,so,len(textures),4,0))
    for normal in normals:
        surface.extend(struct.pack('<6f',*normal,1,1,1))
    surface.extend(struct.pack('<%dI'%nb,*animated))
    for track in tracks:
        surface.extend(struct.pack('<4I',*track))
    surface.extend(struct.pack('<7i',*clip_map))
    surface.extend(struct.pack('<%dI'%len(samples),*samples))
    assert len(surface) == total
    (out/'bulbasaur.psns').write_bytes(surface)

    # Preserve all vertices, UVs, colors and batch ranges; append five eye maps.
    header[5] = len(textures)
    header[6] = sum(len(t[2]) for t in textures)
    header[10] = header[9]+len(textures)*16
    header[11] = header[10]+header[6]
    augmented = bytearray(struct.pack('<16I',*header))
    augmented.extend(data[64:header[9]])
    offset = 0
    for w,h,rgba in textures:
        augmented.extend(struct.pack('<4I',w,h,offset,len(rgba)))
        offset += len(rgba)
    for w,h,rgba in textures:
        augmented.extend(rgba)
    assert len(augmented) == header[11]
    mesh_path.write_bytes(augmented)
    report = dict(vertices=nv,batches=nb,textures=len(textures),bytes=total,
                  animated_batches=[i for i,b in enumerate(animated) if b],
                  eye_rom_to_native=eye_map,clip_to_aux=clip_map,
                  auxiliary_tracks=[dict(source=i,frames=len(v),rom_textures=v) for i,v in enumerate(sequences)],
                  clip_association='viewer inference from unique matching durations; not combat dispatch',
                  idle_blink='original aux 4; demo schedules it once every 4 seconds',
                  lighting='normalized original normals; native ambient + directional diffuse; white primitive verified by capture',
                  sha256=hashlib.sha256(surface).hexdigest(),mesh_sha256=hashlib.sha256(augmented).hexdigest())
    (out/'surface-manifest.json').write_text(json.dumps(report,indent=2))
    # Independent lighting oracle: rotate source normals into camera space
    # using Python matrix products, then dot with the camera-space lamp.
    poses = entry(rom,0x2d7d000,1)
    cases = [(0,0.0,math.radians(25),.12,-.5),(1,81.5,.6,.3,1.1),(4,37.5,-2.,-.5,-1.3)]
    reference = bytearray(struct.pack('<3I',0x31465253,nv,len(cases)))
    for clip,frame,yaw,pitch,azimuth in cases:
        a = Animation(unwrap(entry(poses,0,clip)))
        f0,f1,blend = int(frame),min(int(frame)+1,a.frames-1),frame-int(frame)
        rotations = []
        for bone in model.bones:
            rotations.append(blend_rotation(a.sample(bone,f0)[1],a.sample(bone,f1)[1],blend))
        joint = matrices(model.bones,[((0,0,0),(0,0,0),(1,1,1)) for b in model.bones],rotations)
        bindings = model.vertex_bones()
        reference.extend(struct.pack('<I4f',clip,frame,yaw,pitch,azimuth))
        lamp = (math.sin(azimuth)*.8,.6,math.cos(azimuth)*.8)
        for normal,rec in zip(normals,struct.iter_unpack('<3fI16f',sources_path.read_bytes())):
            bone = bindings[rec[3]-relocation]
            x,y,z = [sum(joint[bone][j][k]*normal[k] for k in range(3)) for j in range(3)]
            x,z = math.cos(yaw)*x+math.sin(yaw)*z,-math.sin(yaw)*x+math.cos(yaw)*z
            y,z = math.cos(pitch)*y-math.sin(pitch)*z,math.sin(pitch)*y+math.cos(pitch)*z
            diffuse = max(0,sum(v*l for v,l in zip((x,y,z),lamp)))
            value = min(1,.35+.65*diffuse)
            reference.extend(struct.pack('<3f',value,value,value))
    (out/'surface-reference.bin').write_bytes(reference)
    print('Native surface:',nv,'normals,',len(textures),'textures, 9 expression tracks,',total,'bytes')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('rom','dump','sources','mesh','out'):
        parser.add_argument('--'+name,type=pathlib.Path,required=True)
    args = parser.parse_args()
    export(args.rom,args.dump,args.sources,args.mesh,args.out)
