#!/usr/bin/env python3
"""The pictures of the Vita's home screen: our own drawings, nothing of a game's.

    livearea.py oot3d|ct|dq9|tmc FOLDER

icon0.png (128x128), bg.png (840x500), startup.png (280x158) and pic0.png (960x544). Needs Pillow.
"""
from PIL import Image, ImageDraw, ImageFont, ImageFilter, ImageChops
import sys, os, math, random
FONT = '/usr/share/fonts/truetype/dejavu/DejaVuSerif-Bold.ttf'
def sky(W, H, stops):
    o = Image.new('RGB', (1, H)); p = o.load()
    for y in range(H):
        t = y / max(1, H - 1)
        for (a, c), (b, d) in zip(stops, stops[1:]):
            if a <= t <= b: k = (t - a) / (b - a); p[0, y] = tuple(int(c[i] + (d[i] - c[i]) * k) for i in range(3)); break
    return o.resize((W, H))
def glow(o, x, y, r, c, k=.8):
    W, H = o.size; s = 8; m = Image.new('L', (W // s, H // s), 0); ImageDraw.Draw(m).ellipse(((x - r) / s, (y - r) / s, (x + r) / s, (y + r) / s), fill=int(255 * k)); m = m.filter(ImageFilter.GaussianBlur(r / s * .45)).resize((W, H), Image.BICUBIC); o.paste(Image.new('RGB', (W, H), c), (0, 0), m)
def hills(q, W, H, y, a, f, ph, c): q.polygon([(0, H)] + [(x, H * (y + a * math.sin(f * x / H + ph) + a * .4 * math.sin(2.3 * f * x / H + ph * 2))) for x in range(0, W + 8, 8)] + [(W, H)], fill=c)
def turned(pts, x, y, a, s): ca, sa = math.cos(a), math.sin(a); return [(x + (u * ca - v * sa) * s, y + (u * sa + v * ca) * s) for u, v in pts]
def note(q, x, y, s, c, two):
    def head(x): q.ellipse((x - s * .2, y - s * .14, x + s * .2, y + s * .14), fill=c)
    head(x); q.line((x + s * .17, y, x + s * .17, y - s * .9), fill=c, width=max(1, int(s * .08)))
    if two: head(x + s * .6); q.line((x + s * .77, y, x + s * .77, y - s * .9), fill=c, width=max(1, int(s * .08))); q.polygon(((x + s * .13, y - s * .92), (x + s * .81, y - s * .92), (x + s * .81, y - s * .72), (x + s * .13, y - s * .72)), fill=c)
    else: q.polygon(((x + s * .17, y - s * .9), (x + s * .5, y - s * .6), (x + s * .42, y - s * .4), (x + s * .17, y - s * .62)), fill=c)

def oot3d(W, H, icon): # a clay ocarina at dawn, and a tune
    o = sky(W, H, [(0, (34, 62, 92)), (.45, (150, 138, 120)), (.72, (246, 200, 120)), (1, (250, 226, 160))]); cx, cy = (W * .5, H * .40) if icon else (W * .5, H * .36); glow(o, W * .5, H * .70, H * .42, (255, 236, 170), .9); q = ImageDraw.Draw(o)
    hills(q, W, H, .72, .035, 5, .4, (122, 158, 96)); hills(q, W, H, .80, .04, 4, 2.1, (78, 126, 74)); hills(q, W, H, .90, .03, 6, 4, (44, 90, 58))
    s = H * (.40 if icon else .30); a = -.30; body = [(-1.0, .02)]
    body = [(math.cos(t) * (1.05 if math.cos(t) < 0 else .92), math.sin(t) * (.46 + .10 * math.cos(t))) for t in [i * math.pi / 40 for i in range(80)]]
    mouth = [(.18, -.30), (.34, -.92), (.62, -.92), (.62, -.24)]; shade = [(u * 1.0 + .03, v + .07) for u, v in body]
    for P, c in ((mouth, (150, 78, 44)), (shade, (128, 62, 36)), (body, (196, 110, 62))): q.polygon(turned(P, cx, cy, a, s * .78), fill=c)
    q.polygon(turned([(u * .72 - .08, v * .5 - .16) for u, v in body], cx, cy, a, s * .78), fill=(214, 134, 82))
    for u, v, r in ((-.58, -.06, .085), (-.28, -.16, .10), (.02, -.17, .10), (-.42, .17, .075), (-.10, .14, .085), (.56, .02, .07)):
        (x, y), = turned([(u, v)], cx, cy, a, s * .78); r *= s * .78; q.ellipse((x - r, y - r, x + r, y + r), fill=(84, 38, 24))
    if not icon:
        for x, y, z, t in ((.14, .30, .11, 1), (.24, .50, .08, 0), (.80, .26, .10, 0), (.88, .48, .085, 1), (.70, .13, .07, 1), (.30, .14, .065, 0)): note(q, W * x, H * y, H * z * 1.3, (255, 244, 208), t)
    else: note(q, W * .16, H * .36, H * .2, (255, 244, 208), 0); note(q, W * .76, H * .62, H * .17, (255, 244, 208), 1)
    return o
def ct(W, H, icon): # an hourglass between the ages: a fern, a tower, a city
    o = sky(W, H, [(0, (18, 24, 54)), (.5, (62, 62, 120)), (.8, (196, 116, 110)), (1, (240, 176, 118))]); r = random.Random(5); q = ImageDraw.Draw(o)
    for _ in range(120): x, y, s = r.random() * W, r.random() * H * .6, r.uniform(.0012, .0035) * H; q.ellipse((x - s, y - s, x + s, y + s), fill=(214, 214, 240))
    def gear(x, y, R, n, c, c2):
        P = []
        for i in range(n * 4): a = i * math.pi / (2 * n); k = R if i % 4 in (1, 2) else R * .84; P.append((x + k * math.cos(a), y + k * math.sin(a)))
        q.polygon(P, fill=c); q.ellipse((x - R * .58, y - R * .58, x + R * .58, y + R * .58), fill=c2)
        for i in range(5): a = i * math.pi * .4 + .3; q.line((x, y, x + R * .7 * math.cos(a), y + R * .7 * math.sin(a)), fill=c, width=int(R * .13))
        q.ellipse((x - R * .17, y - R * .17, x + R * .17, y + R * .17), fill=c)
    if not icon: gear(W * .14, H * .25, H * .20, 12, (70, 72, 126), (44, 46, 92)); gear(W * .87, H * .34, H * .25, 14, (84, 76, 128), (54, 52, 98)); gear(W * .27, H * .05, H * .13, 9, (60, 62, 114), (38, 40, 82))
    else: gear(W * .16, H * .24, H * .24, 10, (70, 72, 126), (44, 46, 92)); gear(W * .88, H * .62, H * .26, 10, (96, 78, 126), (64, 56, 100))
    g = H * .88; d = (34, 28, 58); hills(q, W, H, .89, .015, 3, 1, d)
    if not icon:
        for b, h in ((.05, .15), (.105, .25), (.165, .19), (.22, .11)): # tree ferns
            x = W * b; y = g - H * h; q.polygon(((x - H * .012, g + 6), (x - H * .005, y), (x + H * .005, y), (x + H * .012, g + 6)), fill=d)
            for i in range(9):
                a = -math.pi * (i / 8); R = H * .085; P = [(x + R * 1.25 * t * math.cos(a), y + R * (1.0 * t * math.sin(a) + .9 * t * t * (.35 + abs(math.cos(a)) * .6))) for t in [k / 10 for k in range(11)]]; q.line(P, fill=d, width=max(2, int(H * .007)), joint='curve')
                for u, v in P[3:]: q.polygon(((u - H * .007, v), (u + H * .007, v), (u, v + H * .026)), fill=d)
        for x, w, h in ((.31, .05, .17), (.345, .035, .26), (.655, .035, .22)): q.rectangle((W * x, g - H * h, W * (x + w), g + 9), fill=d); q.polygon(((W * (x - .006), g - H * h), (W * (x + w / 2), g - H * (h + .10)), (W * (x + w + .006), g - H * h)), fill=d)
        for x, w, h in ((.72, .03, .16), (.755, .035, .27), (.795, .028, .2), (.828, .04, .32), (.872, .03, .24), (.906, .035, .15)):
            q.rectangle((W * x, g - H * h, W * (x + w), g + 9), fill=d)
            for i in range(int(h * 30)):
                for j in range(2):
                    if r.random() < .5: q.rectangle((W * (x + w * (.2 + .38 * j)), g - H * h + H * (.012 + .03 * i), W * (x + w * (.4 + .38 * j)), g - H * h + H * (.024 + .03 * i)), fill=(250, 206, 130))
    x, y, s = (W * .5, H * .42, H * .33) if icon else (W * .5, H * .31, H * .225); glow(o, x, y, s * 1.35, (255, 214, 150), .55); q = ImageDraw.Draw(o)
    def bulb(k, up): P = []; 
    L = [(.64 * math.sin(math.pi * .5 * min(1, (1 - t) * 1.5)) ** .8 * (1 if t < 1 else 0) + .05, t) for t in [i / 24 for i in range(25)]]
    for sg in (-1, 1):
        P = [(x + w * s, y + sg * (.02 + .84 * (1 - t)) * s) for w, t in L]; P += [(2 * x - a, b) for a, b in reversed(P)]; q.polygon(P, fill=(206, 224, 244))
        P = [(x + (w - .07) * s, y + sg * (.02 + .84 * (1 - t)) * s) for w, t in L if (t > .42 if sg < 0 else t < .5)]
        if P: P = [(max(a, x + s * .01), b) for a, b in P]; P += [(2 * x - a, b) for a, b in reversed(P)]; q.polygon(P, fill=(240, 178, 76))
    q.line((x, y - s * .05, x, y + s * .6), fill=(240, 178, 76), width=max(2, int(s * .05)))
    for sg in (-1, 1): q.rounded_rectangle((x - s * .82, y + sg * s * .94 - s * .10, x + s * .82, y + sg * s * .94 + s * .10), s * .08, fill=(150, 92, 52)); q.rounded_rectangle((x - s * .74, y + sg * s * .94 - s * .06, x + s * .74, y + sg * s * .94 - s * .01), s * .03, fill=(196, 132, 80))
    for sg in (-1, 1): q.rectangle((x + sg * s * .74 - s * .045, y - s * .88, x + sg * s * .74 + s * .045, y + s * .88), fill=(170, 108, 62))
    return o
def dq9(W, H, icon): # a traveller's night: constellations over an inn with its lights on
    o = sky(W, H, [(0, (10, 18, 58)), (.55, (30, 66, 130)), (.85, (92, 130, 178)), (1, (150, 176, 196))]); r = random.Random(11); m = Image.new('L', (W, H), 0); M = ImageDraw.Draw(m)
    for i in range(50): t = i / 49; M.ellipse((W * (t * 1.2 - .1) - H * .10, H * (.62 - .55 * t + .05 * math.sin(7 * t)) - H * .07, W * (t * 1.2 - .1) + H * .10, H * (.62 - .55 * t + .05 * math.sin(7 * t)) + H * .07), fill=78)
    o.paste(Image.new('RGB', (W, H), (176, 200, 244)), (0, 0), m.filter(ImageFilter.GaussianBlur(H * .05))); q = ImageDraw.Draw(o)
    def star(x, y, s, c): q.polygon([(x + (s if i % 2 == 0 else s * .3) * math.sin(i * math.pi / 4), y - (s if i % 2 == 0 else s * .3) * math.cos(i * math.pi / 4)) for i in range(8)], fill=c)
    for _ in range(60 if icon else 190): x, y, s = r.random() * W, r.random() * H * .8, r.uniform(.0012, .004) * H * (2 if icon else 1); q.ellipse((x - s, y - s, x + s, y + s), fill=(236, 242, 255))
    sets = [[(.18, .22), (.40, .12), (.62, .24), (.80, .14)], [(.62, .24), (.60, .46)]] if icon else [[(.06, .30), (.12, .16), (.20, .21), (.27, .09), (.35, .13)], [(.20, .21), (.22, .36)], [(.64, .12), (.72, .07), (.80, .17), (.90, .12), (.95, .27)], [(.80, .17), (.77, .31)]]
    for S in sets: q.line([(W * x, H * y) for x, y in S], fill=(150, 184, 232), width=max(2, int(H * .004)))
    for S in sets:
        for x, y in S: star(W * x, H * y, H * (.06 if icon else .028), (255, 246, 206))
    hills(q, W, H, .78, .05, 3.2, .2, (34, 70, 92)); hills(q, W, H, .86, .035, 4.2, 2.4, (22, 50, 66)); hills(q, W, H, .94, .02, 5, 1, (12, 32, 44))
    k = H * (.30 if icon else .15); x, y = (W * .5, H * .86) if icon else (W * .87, H * .885); glow(o, x, y - k * .3, k * 1.3, (255, 198, 110), .55); q = ImageDraw.Draw(o); w, lit = (74, 50, 40), (255, 212, 120)
    q.rectangle((x - k * .75, y - k * .62, x + k * .75, y + k * .12), fill=w); q.polygon(((x - k * .95, y - k * .58), (x - k * .55, y - k * 1.18), (x + k * .55, y - k * 1.18), (x + k * .95, y - k * .58)), fill=(140, 62, 48)); q.rectangle((x + k * .28, y - k * 1.38, x + k * .46, y - k * 1.0), fill=(104, 76, 62))
    for a in (-.52, .34): q.rectangle((x + k * a, y - k * .42, x + k * (a + .24), y - k * .14), fill=lit); q.line((x + k * (a + .12), y - k * .42, x + k * (a + .12), y - k * .14), fill=w, width=max(1, int(k * .03)))
    q.rounded_rectangle((x - k * .15, y - k * .46, x + k * .15, y + k * .12), k * .14, fill=lit)
    return o
def tmc(W, H, icon): # a wood as the very small see it
    o = sky(W, H, [(0, (120, 188, 150)), (.5, (190, 222, 150)), (1, (232, 238, 176))]); glow(o, W * .66, H * .20, H * .34, (255, 252, 214), .85); q = ImageDraw.Draw(o); r = random.Random(4)
    def blade(x, w, h, lean, c): q.polygon([(x - w / 2 + lean * (t ** 2) + w / 2 * t, H * 1.02 - h * t) for t in [i / 16 for i in range(17)]] + [(x + w / 2 + lean * (t ** 2) - w / 2 * t, H * 1.02 - h * t) for t in [i / 16 for i in range(16, -1, -1)]], fill=c)
    for i in range(9 if icon else 22): blade(W * r.uniform(-.05, 1.05), H * .07, H * r.uniform(.5, .95), H * r.uniform(-.25, .25), (146, 198, 120))
    def cap(x, y, s, c, c2, stem):
        q.polygon(((x - s * .17, y), (x + s * .17, y), (x + s * .24, y + stem), (x - s * .24, y + stem)), fill=(240, 226, 196)); q.polygon(((x + s * .03, y), (x + s * .17, y), (x + s * .24, y + stem), (x + s * .06, y + stem)), fill=(218, 198, 162))
        q.ellipse((x - s * .62, y - s * .12, x + s * .62, y + s * .14), fill=(226, 206, 172)); q.pieslice((x - s * .8, y - s * .78, x + s * .8, y + s * .78), 180, 360, fill=c); q.pieslice((x - s * .66, y - s * .70, x + s * .34, y + s * .40), 185, 300, fill=c2)
        for u, v, z in ((-.42, -.24, .12), (.02, -.50, .14), (.44, -.24, .11), (.0, -.14, .08)): q.ellipse((x + s * (u - z), y + s * (v - z * .7), x + s * (u + z), y + s * (v + z * .7)), fill=(255, 246, 224))
    if icon: cap(W * .5, H * .46, H * .50, (206, 74, 58), (222, 100, 78), H * .5)
    else: cap(W * .15, H * .50, H * .36, (206, 74, 58), (222, 100, 78), H * .5); cap(W * .29, H * .72, H * .19, (216, 140, 62), (232, 164, 88), H * .3); cap(W * .88, H * .58, H * .28, (216, 140, 62), (232, 164, 88), H * .45)
    for i in range(7 if icon else 20):
        x = W * (i + .5) / (7 if icon else 20) + r.uniform(-.02, .02) * W; h = H * r.uniform(.14, .40) * (.7 if icon or .3 < x / W < .7 else 1); blade(x, H * .08, h, H * r.uniform(-.14, .14), ((64, 134, 74), (82, 154, 82), (50, 114, 68))[i % 3])
    for x, y, s in (((.22, .80, .06),) if icon else ((.40, .87, .030), (.62, .90, .024), (.07, .86, .026), (.75, .84, .034))): q.ellipse((W * x - s * H, H * y - s * H, W * x + s * H, H * y + s * H), fill=(206, 238, 240)); q.ellipse((W * x - s * H * .6, H * y - s * H * .65, W * x - s * H * .05, H * y - s * H * .15), fill=(255, 255, 255))
    return o
WHAT = {'oot3d': (oot3d, 'Ocarina of Time 3D', 'OoT 3D', (.5, .68), (.5, .80), (30, 44, 50)), 'ct': (ct, 'Chrono Trigger', 'Chrono', (.5, .64), (.5, .84), (26, 20, 50)), 'dq9': (dq9, 'Dragon Quest IX', 'DQ IX', (.5, .46), (.40, .70), (8, 16, 48)), 'tmc': (tmc, 'The Minish Cap', 'Minish', (.5, .42), (.5, .70), (34, 78, 48))}
def title(o, t, cx, y, size, dark):
    W, H = o.size; q = ImageDraw.Draw(o); f = ImageFont.truetype(FONT, int(size)); w = q.textlength(t, font=f)
    most = W * (.80 if W == H else .92) # (the bubble is round)
    if w > most: size *= most / w; f = ImageFont.truetype(FONT, int(size)); w = q.textlength(t, font=f)
    x = W * cx - w / 2; q.text((x + size * .04, y + size * .05), t, font=f, fill=dark, stroke_width=int(size * .07), stroke_fill=dark); q.text((x, y), t, font=f, fill=(255, 244, 212), stroke_width=int(size * .035), stroke_fill=dark)
def make(what, folder):
    draw, name, short, mid, low, dark = WHAT[what]; os.makedirs(folder, exist_ok=True)
    for file, w, h, k in (('bg.png', 840, 500, 3), ('startup.png', 280, 158, 5), ('pic0.png', 960, 544, 2), ('icon0.png', 128, 128, 6)):
        icon = w == h; o = draw(w * k, h * k, icon); H = h * k; cx, y = (.5, .62) if icon else low if file == 'bg.png' else mid # (the start button covers the background's middle)
        title(o, short if icon else name, cx, H * y, H * (.19 if icon else .125 if file != 'startup.png' else .15), dark); o = o.resize((w, h), Image.LANCZOS); o.quantize(palette=o.quantize(255), dither=Image.Dither.FLOYDSTEINBERG).save(os.path.join(folder, file), optimize=True)
if __name__ == '__main__': make(sys.argv[1], sys.argv[2])
