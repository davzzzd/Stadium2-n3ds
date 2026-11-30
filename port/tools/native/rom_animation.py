"""Offline Stadium 2 ROM data inspection. Nothing here runs on the 3DS."""
import pathlib
import struct
import math
import json


def signed(value, bits):
    value &= (1 << bits) - 1
    return value - (1 << bits) if value & (1 << (bits - 1)) else value


def f32(value):
    """Round an offline operation to the original binary32 precision (nearest)."""
    return struct.unpack('<f', struct.pack('<f', value))[0]


class Animation:
    """Packed channels or keyed cubic curves. No auxiliary texture tracks.

    Offline keyed evaluation preserves each binary32 operation, including
    tangent units, rotation normalization and integer-angle truncation.
    """
    def __init__(self, data, expected_channels=54):
        self.data = data
        at = u32(data, 0)
        self.flags, reserved, self.start, self.loop, self.channels, self.frames, self.table, self.scales, self.rotations, self.translations = struct.unpack_from('>6H4I', data, at)
        assert not reserved, 'Reserved animation header field'
        assert self.flags < 16, f'Unknown animation flags {self.flags:#x}'
        assert self.channels <= 384 and self.channels % 3 == 0
        if expected_channels is not None:
            assert self.channels == expected_channels
        assert 0 <= self.start < self.frames <= 4096
        assert self.loop == 65535 or self.loop < self.frames
        assert self.table + self.channels * 10 <= len(data)
        if self.flags & 8:
            self.validate_keyed()

    def validate_keyed(self):
        for channel in range(self.channels):
            ns, nr, nt, kind, os, ort, ot = struct.unpack_from('>4B3H', self.data, self.table + channel * 10)
            for count, offset, base, bit in ((ns, os, self.scales, 4),
                                           (nr, ort, self.rotations, 2),
                                           (nt, ot, self.translations, 1)):
                if count < 2:
                    continue  # The offset itself is the signed constant.
                stride = 8 if kind & bit else 6
                at = base + offset * 2
                assert at + count * stride <= len(self.data), 'Truncated keyed track'
                times = [struct.unpack_from('>h', self.data, at + i * stride)[0] for i in range(count)]
                assert all(a < b for a, b in zip(times, times[1:])), 'Unordered key times'

    def curve(self, base, offset, count, frame, split):
        stride = 8 if split else 6
        at = base + offset * 2
        if frame <= struct.unpack_from('>h', self.data, at)[0]:
            return float(struct.unpack_from('>h', self.data, at + 2)[0])
        last = at + (count - 1) * stride
        if frame >= struct.unpack_from('>h', self.data, last)[0]:
            return float(struct.unpack_from('>h', self.data, last + 2)[0])
        while frame >= struct.unpack_from('>h', self.data, at + stride)[0]:
            at += stride
        a = struct.unpack_from('>4h' if split else '>3h', self.data, at)
        b = struct.unpack_from('>4h' if split else '>3h', self.data, at + stride)
        # Keep the evaluation order of 8003E054/8003E250. In particular, do
        # not replace this with a double-precision Hermite polynomial.
        u, v = f32((frame - a[0]) / 30), f32(30 / (b[0] - a[0]))
        u2, twice = f32(u * u), f32(u + u)
        cubic = f32(f32(f32(u2 * u) * v) * v)
        twice_u2 = f32(twice * u)
        quadratic = f32(f32(f32(f32(3 * u) * u) * v) * v)
        h00 = f32(f32(f32(f32(f32(f32(twice_u2 * u) * v) * v) * v) - quadratic) + 1)
        value = f32(a[1] * h00)
        h01 = f32(f32(f32(f32(f32(f32(f32(-2 * u) * u) * u) * v) * v) * v) + quadratic)
        value = f32(value + f32(b[1] * h01))
        h10 = f32(f32(cubic - f32(twice_u2 * v)) + u)
        value = f32(value + f32(a[3 if split else 2] * h10))
        h11 = f32(cubic - f32(u2 * v))
        return f32(f32(b[2] * h11) + value)

    def keyed_value(self, base, offset, count, frame, split):
        return float(signed(offset, 16)) if count < 2 else self.curve(base, offset, count, frame, split)

    def packed(self, base, index, bits):
        bit = index * bits
        byte, shift = divmod(bit, 8)
        word = int.from_bytes(self.data[base + byte:base + byte + 4], 'big')
        assert base + byte + 4 <= len(self.data)
        return signed(word >> (32 - shift - bits), bits)

    def sample(self, bone, frame):
        assert isinstance(frame, int) and 0 <= frame < self.frames, 'Invalid integer frame'
        out = [list(bone['t']), list(bone['r']), list(bone['s'])]
        if bone['chan'] < 0 or bone['chan'] * 3 + 2 >= self.channels:
            return out
        for axis in range(3):
            ns, nr, nt, interp, os, ort, ot = struct.unpack_from('>4B3H', self.data, self.table + (bone['chan'] * 3 + axis) * 10)
            if self.flags & 8:
                out[0][axis] = self.keyed_value(self.translations, ot, nt, frame, interp & 1)
                out[2][axis] = f32(self.keyed_value(self.scales, os, ns, frame, interp & 4) / 100)
                degrees = f32(self.keyed_value(self.rotations, ort, nr, frame, interp & 2) / 10)
                while degrees < 0:
                    degrees = f32(degrees + 360)
                while degrees >= 360:
                    degrees = f32(degrees - 360)
                out[1][axis] = signed(int(f32(f32(degrees / 360) * 65536)), 16)
                continue
            assert interp == 0, 'Packed channel has unexpected interpolation flags'
            if ns:
                out[2][axis] = (os if ns == 1 else struct.unpack_from('>h', self.data, self.scales + 2 * (os + min(frame, ns - 1)))[0]) / 1000
            if nr:
                out[1][axis] = signed((ort if nr == 1 else self.packed(self.rotations, ort + min(frame, nr - 1), 12)) * 16, 16)
            if nt:
                bits = 16 if self.flags & 4 else 12
                out[0][axis] = signed(ot, bits) if nt == 1 else self.packed(self.translations, ot + min(frame, nt - 1), bits)
        return out


IDENT = [[float(i == j) for j in range(4)] for i in range(4)]


def multiply(a, b):
    return [[sum(a[i][k] * b[k][j] for k in range(4)) for j in range(4)] for i in range(4)]


def matrices(bones, trs, rotations=None):
    pivots, draws, scales = [], [], []
    for index, (bone, (t, r, s)) in enumerate(zip(bones, trs)):
        # Apply X, then Y, then Z around the joint; column-vector convention.
        rotation = [row[:] for row in IDENT]
        for axis, angle in enumerate(r):
            mat = [row[:] for row in IDENT]
            i, j = (axis + 1) % 3, (axis + 2) % 3
            c, sn = math.cos(angle * math.tau / 65536), math.sin(angle * math.tau / 65536)
            mat[i][i] = mat[j][j] = c
            mat[i][j], mat[j][i] = -sn, sn
            rotation = multiply(mat, rotation)
        if rotations is not None:
            rotation = [row[:] for row in rotations[index]]
        parent = bone['parent']
        pa = scales[parent] if parent >= 0 else [1, 1, 1]
        for k in range(3):
            rotation[k][3] = t[k] * pa[k]
        pivot = multiply(pivots[parent] if parent >= 0 else IDENT, rotation)
        accum = [pa[k] * s[k] for k in range(3)]
        draw = [row[:] for row in pivot]
        for k in range(3):
            for j in range(3):
                draw[k][j] *= accum[j]
        pivots.append(pivot)
        draws.append(draw)
        scales.append(accum)
    return draws


def inverse(mat):
    rows = [row[:] + IDENT[i][:] for i, row in enumerate(mat)]
    for i in range(4):
        pivot = max(range(i, 4), key=lambda k: abs(rows[k][i]))
        rows[i], rows[pivot] = rows[pivot], rows[i]
        value = rows[i][i]
        assert abs(value) > 1e-12
        rows[i] = [v / value for v in rows[i]]
        for j in range(4):
            if i != j:
                value = rows[j][i]
                rows[j] = [a - value * b for a, b in zip(rows[j], rows[i])]
    return [row[4:] for row in rows]


def map_sources(model, dump, sources):
    block = model.data[model.vertex_base:model.vertex_base + model.vertex_count * 16]
    probe = b''.join(block[i:i+4][::-1] for i in range(0, len(block), 4))
    # PS2D holds host-word-endian RDRAM, following its 80-byte header.
    ram = dump[80:]
    base = ram.find(probe)
    assert base >= 0 and ram.find(probe, base + 1) < 0, 'Model vertex block absent or ambiguous'
    relocation = base - model.vertex_base
    bindings = model.vertex_bones()
    vertices, captured = [], {}
    for rec in struct.iter_unpack('<3fI16f', sources):
        at = rec[3] - relocation
        assert rec[:3] == struct.unpack_from('>3h', model.data, at)
        bone = bindings[at]
        vertices.append((bone, *rec[:3]))
        mat = [[rec[4 + j*4+i] for j in range(4)] for i in range(4)]
        if bone in captured:
            assert captured[bone] == mat, 'A joint used more than one transform'
        captured[bone] = mat
    return vertices, captured


def validate_capture(model, animations, vertices, captured):
    """Find the saved pose using *original game's* matrix loads as reference.

    One joint removes the scene placement/camera transform. All other joints
    are held out, so incorrect channels, parenting or rotation order fail.
    """
    results = []
    for clip, animation in enumerate(animations):
        for frame in range(animation.frames):
            draw = matrices(model.bones, [animation.sample(b, frame) for b in model.bones])
            scene = multiply(captured[1], inverse(draw[1]))
            predicted = {bone: multiply(scene, draw[bone]) for bone in captured}
            errors = []
            for bone, x, y, z in vertices:
                local = (x, y, z, 1)
                for axis in range(3):
                    a = sum(predicted[bone][axis][j] * local[j] for j in range(4))
                    b = sum(captured[bone][axis][j] * local[j] for j in range(4))
                    errors.append(a-b)
            results.append((math.sqrt(sum(e*e for e in errors)/len(errors)), max(map(abs, errors)), clip, frame))
    best = min(results)
    print('Original matrix comparison: RMS / max / clip / frame', best)
    assert best[0] < 0.02 and best[1] < 0.08, 'Skeleton does not reproduce the original pose'
    return dict(rms_world_units=best[0], max_world_units=best[1], clip=best[2], frame=best[3], joints=len(captured))


def u32(data, at):
    return struct.unpack_from('>I', data, at)[0]


def yay0(data):
    assert data[:4] == b'Yay0'
    size, link, chunk = struct.unpack_from('>III', data, 4)
    out = bytearray()
    mask_at, bits, left = 16, 0, 0
    while len(out) < size:
        if not left:
            bits, mask_at, left = u32(data, mask_at), mask_at + 4, 32
        if bits & 0x80000000:
            out.append(data[chunk])
            chunk += 1
        else:
            token = struct.unpack_from('>H', data, link)[0]
            link += 2
            n = token >> 12
            if n:
                n += 2
            else:
                n = data[chunk] + 18
                chunk += 1
            start = len(out) - (token & 4095) - 1
            for k in range(n):
                out.append(out[start + k])
        bits, left = (bits << 1) & 0xffffffff, left - 1
    assert len(out) == size
    return bytes(out)


def entry(data, base, index):
    tag, zero, size, count = struct.unpack_from('>4I', data, base)
    assert tag in (0, 0xef) and zero == 0 and index < count
    offset, length, z1, z2 = struct.unpack_from('>4I', data, base + 16 + index * 16)
    assert not z1 and not z2 and offset + length <= size
    return data[base + offset:base + offset + length]


def unwrap(data):
    if data[:8] == b'PERS-SZP':
        return yay0(data[u32(data, 8):])
    return data


class Model:
    SIZES = [8,4,8,8,4,4,4,8,12,4,8,24,4,4,4,4,4,4,4,8,12,12,4,20,
             8,8,4,16,16,28,8,24,20,16,8,16,4,4,20,8,4,4]

    def __init__(self, data):
        self.data = data
        self.root = ((u32(data, 0x2c) & 65535) << 16) + struct.unpack_from('>h', data, 0x32)[0] - 0x8ff00000
        self.bones = []
        self.draws = []
        self.named_draws = []
        self.scene_flag_commands = []
        self.scene_light_commands = []
        # Ordered source events are retained for geometry/material export.
        # Existing draw/bone consumers keep their historical ordering.
        self.scene_commands = []
        self.stack = [-1]
        geo = self.ptr(self.ptr(self.root + 8))
        self.walk(geo)
        by_id = {b['id']: i for i, b in enumerate(self.bones)}
        self.draws.extend((by_id[bone], at) for bone, at in self.named_draws)

    def vertex_bones(self):
        """G_VTX attaches vertices to the submitting joint, even across DL calls."""
        bindings = {}
        for bone, at in self.draws:
            for _ in range(5000):
                w0, w1 = struct.unpack_from('>II', self.data, at)
                op = w0 >> 24
                if op == 0xdf:
                    break
                if op == 1:
                    start = w1 - 0x8ff00000
                    count = (w0 >> 12) & 255
                    for k in range(count):
                        offset = start + k * 16
                        assert offset not in bindings or bindings[offset] == bone
                        bindings[offset] = bone
                assert op != 0xde, 'Nested display list needs explicit support'
                at += 8
            else:
                raise ValueError('unterminated display list')
        return bindings

    def ptr(self, at):
        value = u32(self.data, at)
        assert 0x8ff00000 <= value < 0x8ff00000 + len(self.data), hex(value)
        return value - 0x8ff00000

    def walk(self, at, depth=0):
        assert depth < 32
        for _ in range(5000):
            op = self.data[at]
            self.scene_commands.append((at,op,tuple(self.stack)))
            if op in (1, 4):
                return
            if op in (0, 3):
                self.walk(self.ptr(at + 4), depth + 1)
            elif op == 2:
                self.walk(self.ptr(at + 4), depth + 1)
                return
            elif op == 5:
                self.stack.append(self.stack[-1])
            elif op == 6:
                self.stack.pop()
            elif op == 0x1c:
                self.scale = [v / 65536 for v in struct.unpack_from('>3i', self.data, at + 4)]
            elif op == 0x1d:
                bone_id, flags, chan = struct.unpack_from('>BBb', self.data, at + 1)
                # 800407A0 flips the scale-inheritance bit before constructing
                # a runtime joint; billboard bit 2 retains precedence.
                mode = (0 if flags & 1 else 1) | (flags & 2)
                assert flags & ~3 == 0, 'Unknown source joint flags'
                self.bones.append(dict(id=bone_id, flags=flags, chan=chan,
                    mode=mode,
                    parent=self.stack[-2] if len(self.stack) > 1 else -1,
                    t=struct.unpack_from('>3h', self.data, at + 4),
                    r=struct.unpack_from('>3h', self.data, at + 10),
                    s=[v / 65536 for v in struct.unpack_from('>3i', self.data, at + 16)]))
                self.stack[-1] = len(self.bones) - 1
            elif op == 0x17:
                self.vertex_base = self.ptr(at + 16)
                self.vertex_count = struct.unpack_from('>h', self.data, at + 6)[0]
            elif op == 0x22:
                # A null DL changes material state without submitting geometry.
                if u32(self.data, at + 4):
                    self.draws.append((self.stack[-2], self.ptr(at + 4)))
            elif op == 0x1e:
                if u32(self.data, at + 4):
                    self.named_draws.append((struct.unpack_from('>h', self.data, at + 2)[0], self.ptr(at + 4)))
            elif op == 0x28:
                # 8004032C sets a flag on the current scene node. This is not
                # a joint or a matrix push; retain it for later scene export.
                self.scene_flag_commands.append(at)
            elif op == 0x29:
                # 80040370 creates a type-1D lighting-state node. Its draw
                # handler (8003B218) changes lights, not the matrix stack.
                self.scene_light_commands.append(at)
            elif op == 0x27:
                raise ValueError(f'Scene command {op:#x} needs explicit support')
            assert op < len(self.SIZES), hex(op)
            at += self.SIZES[op]
        raise ValueError('unterminated geometry')


def pose_positions(model, vertices, trs, center, scale, rotations=None):
    draw = matrices(model.bones, trs, rotations)
    return [tuple((sum(draw[bone][j][k] * (x, y, z, 1)[k] for k in range(4)) - center[j]) * scale for j in range(3))
            for bone, x, y, z in vertices]


def matrix_quaternion(m):
    """Derive a unit quaternion from a matrix, independently of ARM's Euler formula."""
    x, y, z = m[0][0], m[1][1], m[2][2]
    k = [[1+x-y-z, m[0][1]+m[1][0], m[0][2]+m[2][0], m[2][1]-m[1][2]],
         [m[0][1]+m[1][0], 1-x+y-z, m[1][2]+m[2][1], m[0][2]-m[2][0]],
         [m[0][2]+m[2][0], m[1][2]+m[2][1], 1-x-y+z, m[1][0]-m[0][1]],
         [m[2][1]-m[1][2], m[0][2]-m[2][0], m[1][0]-m[0][1], 1+x+y+z]]
    i = max(range(4), key=lambda j: k[j][j])
    denom = 2*math.sqrt(k[i][i])
    return [k[i][j]/denom for j in range(4)]


def blend_rotation(a, b, amount):
    rotations = []
    for angles in (a, b):
        rotations.append(matrices([dict(parent=-1)], [((0,0,0), angles, (1,1,1))])[0])
    qa, qb = map(matrix_quaternion, rotations)
    sign = -1 if sum(x*y for x,y in zip(qa,qb)) < 0 else 1
    q = [x*(1-amount)+sign*y*amount for x,y in zip(qa,qb)]
    length = math.sqrt(sum(x*x for x in q))
    u, w = [x/length for x in q[:3]], q[3]/length
    out = [row[:] for row in IDENT]
    # Rotate each basis vector using the quaternion vector product identity.
    u2 = sum(x*x for x in u)
    for col in range(3):
        v = [int(i == col) for i in range(3)]
        cross = [u[1]*v[2]-u[2]*v[1], u[2]*v[0]-u[0]*v[2], u[0]*v[1]-u[1]*v[0]]
        for row in range(3):
            out[row][col] = 2*u[col]*u[row] + (w*w-u2)*v[row] + 2*w*cross[row]
    return out


def export(rom_path, dump_path, sources_path, out):
    import hashlib
    rom = rom_path.read_bytes()
    assert hashlib.md5(rom).hexdigest() == '1561c75d11cedf356a8ddb1a4a5f9d5d', 'Only Stadium 2 USA is supported'
    model = Model(unwrap(entry(rom, 0x27ed000, 1)))
    assert struct.unpack_from('>H', model.data, model.root)[0] == 1
    poses = entry(rom, 0x2d7d000, 1)
    assert u32(poses, 12) == 7
    animations = [Animation(unwrap(entry(poses, 0, i))) for i in range(7)]
    vertices, captured = map_sources(model, dump_path.read_bytes(), sources_path.read_bytes())
    comparison = validate_capture(model, animations, vertices, captured)
    # Keep a fixed center/scale for the entire animation, derived from clip 0.
    neutral = pose_positions(model, vertices, [animations[0].sample(b, 0) for b in model.bones], (0,0,0), 1)
    lo = [min(v[j] for v in neutral) for j in range(3)]
    hi = [max(v[j] for v in neutral) for j in range(3)]
    center = [(a+b)/2 for a,b in zip(lo, hi)]
    scale = 2/max(b-a for a,b in zip(lo,hi))
    nb, nv = len(model.bones), len(vertices)
    samples, clips = [], []
    for index, animation in enumerate(animations):
        clips.append((len(samples), animation.frames, animation.start,
                      0 if animation.loop == 65535 else animation.loop,
                      int(bool(animation.flags & 1)), index))
        for frame in range(animation.frames):
            samples.extend(sum(animation.sample(b, frame), []) for b in model.bones)
    bone_offset = 64
    vertex_offset = bone_offset + nb*4
    clip_offset = vertex_offset + nv*16
    sample_offset = clip_offset + len(clips)*24
    total = sample_offset + len(samples)*36
    data = bytearray(struct.pack('<12I4f', 0x31415350, 1, total, nb, nv, len(clips), len(samples),
                                 bone_offset, vertex_offset, clip_offset, sample_offset, 0, *center, scale))
    data.extend(struct.pack('<%di' % nb, *[b['parent'] for b in model.bones]))
    for vertex in vertices:
        data.extend(struct.pack('<I3f', *vertex))
    for clip in clips:
        data.extend(struct.pack('<6I', *clip))
    for sample in samples:
        data.extend(struct.pack('<9f', *sample))
    assert len(data) == total
    (out/'bulbasaur.psna').write_bytes(data)

    # Independent Python matrix products vs native C's explicit TRS formulas.
    cases = []
    for i, animation in enumerate(animations):
        # Include the worst Euler discontinuity in each real ROM clip. V3's
        # reference repeated the same faulty per-axis rule as the C code.
        transitions = []
        for frame in range(animation.frames-1):
            for bone in model.bones:
                a,b = animation.sample(bone,frame)[1],animation.sample(bone,frame+1)[1]
                transitions.append((sum(((y-x+32768)%65536-32768)**2 for x,y in zip(a,b)),frame))
        critical = max(transitions)[1] + .5
        for frame in (0.0, 7.5, float(animation.frames-1), animation.frames-.5, critical):
            if not animation.flags&1:
                frame = min(frame,animation.frames-1)
            f0 = int(frame)
            f1 = f0+1 if f0+1 < animation.frames else (animation.loop if animation.flags&1 else f0)
            blend = frame-f0
            trs, rotations = [], []
            for bone in model.bones:
                a, b = animation.sample(bone, f0), animation.sample(bone, f1)
                value = [[x+blend*(y-x) for x,y in zip(aa,bb)] for aa,bb in zip(a,b)]
                trs.append(value)
                rotations.append(blend_rotation(a[1],b[1],blend))
            cases.append((i,frame,pose_positions(model,vertices,trs,center,scale,rotations)))
    reference = bytearray(struct.pack('<3I',0x31465241,nv,len(cases)))
    for clip,frame,positions in cases:
        reference.extend(struct.pack('<If',clip,frame))
        for position in positions:
            reference.extend(struct.pack('<3f',*position))
    (out/'animation-reference.bin').write_bytes(reference)
    report = dict(bones=nb, skinned_vertices=nv, clips=[dict(source=i, frames=a.frames, flags=a.flags,
                  start=a.start, loop=a.loop) for i,a in enumerate(animations)],
                  bytes=total, original_matrix_comparison=comparison,
                  sha256=hashlib.sha256(data).hexdigest(),
                  lighting='not stored in PSA1; native surface evaluator supplies live vertex lighting',
                  sampling='local joint TRS at 30 Hz; native quaternion nlerp, hierarchy and vertex skinning')
    (out/'animation-manifest.json').write_text(json.dumps(report,indent=2))
    print('Native animation:', nb, 'bones,', len(clips), 'clips,', total, 'bytes')


if __name__ == '__main__':
    import argparse
    root = pathlib.Path(__file__).resolve().parents[3]
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--rom', type=pathlib.Path, default=root/'Pokemon Stadium 2 (USA).z64')
    parser.add_argument('--dump', type=pathlib.Path, required=True)
    parser.add_argument('--sources', type=pathlib.Path, required=True)
    parser.add_argument('--out', type=pathlib.Path, required=True)
    args = parser.parse_args()
    export(args.rom,args.dump,args.sources,args.out)
