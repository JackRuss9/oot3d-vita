# The letters for the text in high definition: font.py font.ttf(or woff2) out.bin. Each letter of Latin-1 as large as
# capitals 60 high, cut to what is there: x and y of its corner from the origin on the line, width, height, the advance.
import sys, io, struct
from PIL import Image, ImageDraw, ImageFont
from fontTools.ttLib import TTFont
t = TTFont(sys.argv[1]); t.flavor = None; b = io.BytesIO(); t.save(b)
def at(n): b.seek(0); return ImageFont.truetype(b, n)
f = at(600); q = f.getbbox('H', anchor='ls'); size = round(600 * 60 / (q[3] - q[1])); f = at(size); have = t.getBestCmap()
head = []; data = b''
for c in range(0x20, 0x100):
    ch = chr(c); x0, y0, x1, y1 = f.getbbox(ch, anchor='ls') if c in have and not 0x7F <= c <= 0xA0 else (0, 0, 0, 0)
    w, h = max(0, x1 - x0), max(0, y1 - y0)
    if w * h == 0: head.append((0, 0, 0, 0, round(f.getlength(ch)) if c in have else 0, len(data))); continue
    im = Image.new('L', (w, h), 0); ImageDraw.Draw(im).text((-x0, -y0), ch, font=f, fill=255, anchor='ls'); head.append((x0, y0, w, h, round(f.getlength(ch)), len(data))); data += im.tobytes()
q = f.getbbox('H', anchor='ls'); print('capitals', q[3] - q[1], 'letters', sum(1 for h in head if h[2]), 'bytes', len(data))
open(sys.argv[2], 'wb').write(struct.pack('<4sI', b'TXT1', len(head)) + b''.join(struct.pack('<hhHHHHI', *h[:5], 0, h[5]) for h in head) + data)
