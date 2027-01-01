# Reads a capture (captures/*_NNN.bin): moment.py file [folder for its pictures]; then what each frame has that is wide on the
# screen: the corners by the matrices c[0..3] times c[4..6] (and c[20..22] when that is what the thing has).
import sys, zlib, struct, os
def read(name):
    b = zlib.decompress(open(name, 'rb').read()); magic, count, W, H = struct.unpack_from('<4I', b, 0); assert magic == 0x31544E4D; at = 16; F = []
    for _ in range(count):
        number, size = struct.unpack_from('<2I', b, at); at += 8; pic = b[at:at + W * H * 2]; at += W * H * 2; end = at + size; D = []
        while at < end:
            h = struct.unpack_from('<2I2Q9I12I4I3i7f3I', b, at); assert h[0] == 0x57415244, hex(at); p = at + 176; n = lambda k: 4 * k
            d = dict(size=h[1], vs=h[2], fs=h[3], count=h[4], prim=h[5] & 255, target=h[5] >> 8 & 255, blend=h[5] >> 16 & 255, z=h[5] >> 24, func=h[6], cull=h[7] & 255, wide=h[7] >> 8 & 1, kept=h[7] >> 16 & 1, off=h[7] >> 17 & 1, stride=h[8], n=h[9], lo=h[10], indices=h[11], attributes=[(a & 255, a >> 8 & 255, a >> 16 & 255, a >> 24) for a in h[13:13 + h[12]]], stream=h[25:29], texture=h[29:32], depth=h[32:34], view=h[34:38])
            vb, ib = h[39], h[40]; d['c'] = struct.unpack_from('<384f', b, p); p += 1536; d['fixed'] = struct.unpack_from('<48f', b, p); p += 192; d['tev'] = struct.unpack_from('<32f', b, p); p += 128; d['index'] = b[p:p + ib]; p += (ib + 7) & ~7; d['vertex'] = b[p:p + vb]; D.append(d); at += h[1]
        assert at == end; F.append((number, pic, D))
    return F, W, H
if __name__ == '__main__':
    F, W, H = read(sys.argv[1]); print(len(F), 'frames', [len(x[2]) for x in F])
    if len(sys.argv) > 2:
        import numpy as np; from PIL import Image
        os.makedirs(sys.argv[2], exist_ok=True)
        for number, pic, D in F:
            v = np.frombuffer(pic, '<u2').reshape(H, W); a = np.dstack([(v & 31) << 3, (v >> 5 & 63) << 2, (v >> 11) << 3]).astype('uint8'); Image.fromarray(a).save('%s/%d.png' % (sys.argv[2], number))
