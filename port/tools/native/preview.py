"""CPU preview of PNM1 mesh data; no N64 interpreter. Standard library only.
This checks geometry/material extraction, not physical PICA rasterization.
"""
import argparse
import math
import pathlib
import struct
import zlib


def read_mesh(path):
    data = pathlib.Path(path).read_bytes()
    h = struct.unpack_from('<16I', data)
    assert h[:3] == (0x314D4E50, 1, 64) and h[11] == len(data)
    verts = list(struct.iter_unpack('<9f', data[h[7]:h[8]]))
    batches = list(struct.iter_unpack('<4I', data[h[8]:h[9]]))
    textures = [(w, height, data[h[10]+off:h[10]+off+size])
                for w, height, off, size in struct.iter_unpack('<4I', data[h[9]:h[10]])]
    return verts, batches, textures


def render(path, yaw, pitch=.12, width=400, height=240):
    vertices, batches, textures = read_mesh(path)
    pixels = bytearray(bytes((32, 40, 51)) * width * height)
    zbuf = [math.inf] * (width*height)
    cy, sy, cx, sx = math.cos(yaw), math.sin(yaw), math.cos(pitch), math.sin(pitch)
    f = 1/math.tan(math.radians(20))
    projected = []
    for x, y, z, u, v, r, g, b, a in vertices:
        x, z = cy*x+sy*z, -sy*x+cy*z
        y, z = cx*y-sx*z, sx*y+cx*z
        depth = 3.7-z
        projected.append(((x*f/(width/height)/depth+1)*width/2,
                          (1-y*f/depth)*height/2, depth, u, v, r, g, b))

    def texel(texture, u, v):
        w, h, image = texture
        x, y = min(w-1, max(0, u*w-.5)), min(h-1, max(0, v*h-.5))
        x0, y0 = int(x), int(y)
        x1, y1, fx, fy = min(w-1,x0+1), min(h-1,y0+1), x-x0, y-y0
        return [sum(image[4*(yy*w+xx)+ch]*wt for xx, yy, wt in
                    ((x0,y0,(1-fx)*(1-fy)), (x1,y0,fx*(1-fy)),
                     (x0,y1,(1-fx)*fy), (x1,y1,fx*fy))) for ch in range(3)]

    for first, count, texture, flags in batches:
        for tri in range(first, first+count, 3):
            a, b, c = projected[tri:tri+3]
            det = (b[1]-c[1])*(a[0]-c[0])+(c[0]-b[0])*(a[1]-c[1])
            if abs(det) < 1e-9:
                continue
            x0, x1 = max(0, int(math.floor(min(a[0],b[0],c[0])))), min(width-1, int(math.ceil(max(a[0],b[0],c[0]))))
            y0, y1 = max(0, int(math.floor(min(a[1],b[1],c[1])))), min(height-1, int(math.ceil(max(a[1],b[1],c[1]))))
            for py in range(y0,y1+1):
                for px in range(x0,x1+1):
                    wa = ((b[1]-c[1])*(px+.5-c[0])+(c[0]-b[0])*(py+.5-c[1]))/det
                    wb = ((c[1]-a[1])*(px+.5-c[0])+(a[0]-c[0])*(py+.5-c[1]))/det
                    wc = 1-wa-wb
                    if min(wa,wb,wc) < -1e-6:
                        continue
                    q = wa/a[2]+wb/b[2]+wc/c[2]
                    depth = 1/q
                    index = py*width+px
                    if depth > zbuf[index]:
                        continue
                    zbuf[index] = depth
                    vals = [(wa*a[k]/a[2]+wb*b[k]/b[2]+wc*c[k]/c[2])/q for k in range(3,8)]
                    color = texel(textures[texture],vals[0],vals[1])
                    for ch in range(3):
                        pixels[3*index+ch] = min(255,max(0,round(color[ch]*vals[2+ch])))
    return pixels


def png(path, pixels, width=400, height=240):
    def chunk(kind, content):
        return struct.pack('>I',len(content))+kind+content+struct.pack('>I',zlib.crc32(kind+content))
    raw = b''.join(b'\0'+pixels[y*width*3:(y+1)*width*3] for y in range(height))
    pathlib.Path(path).write_bytes(b'\x89PNG\r\n\x1a\n'+
        chunk(b'IHDR',struct.pack('>2I5B',width,height,8,2,0,0,0))+
        chunk(b'IDAT',zlib.compress(raw,9))+chunk(b'IEND',b''))


if __name__ == '__main__':
    ap = argparse.ArgumentParser()
    ap.add_argument('mesh')
    ap.add_argument('output')
    ap.add_argument('--yaw',type=float,default=270)
    args = ap.parse_args()
    png(args.output,render(args.mesh,math.radians(args.yaw)))
