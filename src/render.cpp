#include <algorithm>
#include "render.h"
#include <cstring>
#include <cstdlib>
#include <map>
#include <unordered_map>
#include <vector>
static u64 hash(const void* p, size_t n, u64 h) { const u32* w = (const u32*)p; for (n /= 4; n--;) { h = (h ^ *w++) * 0x9E3779B97F4A7C15ull; h ^= h >> 29; } return h; }

// ---- textures
struct Big { int id; u32 seen, refs, bytes; }; static std::unordered_map<u64, Big> gBig; // the large ones, by what is in them: the program has the same font at two places, and again each time it opens a menu
struct Texture { u32 at, size, w, h, format, levels; int id; u64 hash; u32 seen, checked; Big* big; u64 bigKey; u32 changed; };
static std::unordered_map<u64, Texture> gTextures; static u32 gFrame = 1, gTouch = 1;
struct Touched { u32 at, end, when; }; static std::vector<Touched> gTouched;
void renderTouched(u32 pa, u32 size) { gTouch++; if (gTouched.size() > 256) gTouched.erase(gTouched.begin(), gTouched.begin() + 128), gTouched[0] = {0, ~0u, gTouch}; if (!gTouched.empty() && gTouched.back().at <= pa && gTouched.back().end >= pa + size) { gTouched.back().when = gTouch; return; } gTouched.push_back({pa, pa + size, gTouch}); }
static bool touchedSince(u32 at, u32 size, u32 when) { for (size_t i = gTouched.size(); i-- && gTouched[i].when > when;) if (gTouched[i].at < at + size && at < gTouched[i].end) return true; return false; }
static const u8 kBits[16] = {32, 24, 16, 16, 16, 16, 16, 8, 8, 8, 4, 4, 4, 8, 0, 0};
static inline u32 rgba(u32 r, u32 g, u32 b, u32 a) { return r | g << 8 | b << 16 | a << 24; }
static void etc1(u64 v, const u8* alpha, u32* out, u32 pitch) {
    static const int kT[8][2] = {{2, 8}, {5, 17}, {9, 29}, {13, 42}, {18, 60}, {24, 80}, {33, 106}, {47, 183}};
    bool flip = v >> 32 & 1, diff = v >> 33 & 1; u32 t2 = v >> 34 & 7, t1 = v >> 37 & 7; int c[2][3];
    for (int i = 0; i < 3; i++) { // blue is lowest
        u32 k = (u32)(v >> (40 + 8 * i)) & 255; int ch = 2 - i;
        if (diff) { int a = k >> 3, d = k & 7; if (d > 3) d -= 8; int b = (a + d) & 31; c[0][ch] = a << 3 | a >> 2; c[1][ch] = b << 3 | b >> 2; } else { c[0][ch] = (k >> 4) * 17; c[1][ch] = (k & 15) * 17; }
    }
    u32 pal[2][4]; for (int s = 0; s < 2; s++) for (int k = 0; k < 4; k++) { int m = kT[s ? t2 : t1][k & 1]; if (k & 2) m = -m; int q[3]; for (int i = 0; i < 3; i++) { int x = c[s][i] + m; q[i] = x < 0 ? 0 : x > 255 ? 255 : x; } pal[s][k] = rgba(q[0], q[1], q[2], 0); }
    u64 a = ~0ull; if (alpha) memcpy(&a, alpha, 8);
    for (int x = 0; x < 4; x++) for (int y = 0; y < 4; y++) { int i = x * 4 + y; u32 k = (u32)(v >> i & 1) | (u32)(v >> (i + 16) & 1) << 1; out[y * pitch + x] = pal[(flip ? y : x) >= 2][k] | ((u32)(a >> (4 * i) & 15) * 17) << 24; }
}
void decodeTexture(const u8* p, u32 format, u32 w, u32 h, u32* out) {
    static u8 kMx[64], kMy[64]; static bool made; if (!made) { for (int i = 0; i < 64; i++) { kMx[i] = (i & 1) | (i >> 1 & 2) | (i >> 2 & 4); kMy[i] = (i >> 1 & 1) | (i >> 2 & 2) | (i >> 3 & 4); } made = true; }
    for (u32 ty = 0; ty < h; ty += 8) for (u32 tx = 0; tx < w; tx += 8) {
        u32* o = out + ty * w + tx;
        if (format >= 12) { for (int k = 0; k < 4; k++) { const u8* a = nullptr; if (format == 13) { a = p; p += 8; } u64 v; memcpy(&v, p, 8); p += 8; etc1(v, a, o + (k >> 1) * 4 * w + (k & 1) * 4, w); } continue; }
        for (int i = 0; i < 64; i++) {
            u32 c = 0, v; const u8* q = p + (i * kBits[format] >> 3);
            switch (format) {
            case 0: c = rgba(q[3], q[2], q[1], q[0]); break;
            case 1: c = rgba(q[2], q[1], q[0], 255); break;
            case 2: v = q[0] | q[1] << 8; { u32 r = v >> 11, g = v >> 6 & 31, b = v >> 1 & 31; c = rgba(r << 3 | r >> 2, g << 3 | g >> 2, b << 3 | b >> 2, v & 1 ? 255 : 0); } break;
            case 3: v = q[0] | q[1] << 8; { u32 r = v >> 11, g = v >> 5 & 63, b = v & 31; c = rgba(r << 3 | r >> 2, g << 2 | g >> 4, b << 3 | b >> 2, 255); } break;
            case 4: v = q[0] | q[1] << 8; c = rgba((v >> 12) * 17, (v >> 8 & 15) * 17, (v >> 4 & 15) * 17, (v & 15) * 17); break;
            case 5: c = rgba(q[1], q[1], q[1], q[0]); break;
            case 6: c = rgba(q[1], q[0], 0, 255); break;
            case 7: c = rgba(q[0], q[0], q[0], 255); break;
            case 8: c = rgba(0, 0, 0, q[0]); break;
            case 9: v = (q[0] >> 4) * 17; c = rgba(v, v, v, (q[0] & 15) * 17); break;
            case 10: v = (i & 1 ? q[0] >> 4 : q[0] & 15) * 17; c = rgba(v, v, v, 255); break;
            case 11: v = (i & 1 ? q[0] >> 4 : q[0] & 15) * 17; c = rgba(0, 0, 0, v); break;
            }
            o[kMy[i] * w + kMx[i]] = c;
        }
        p += kBits[format] * 8;
    }
}
static int texture(u32 at, u32 w, u32 h, u32 format, u32 levels) {
    if (format > 13 || w < 8 || h < 8) return -1;
    while (levels > 1 && ((w >> (levels - 1)) < 8 || (h >> (levels - 1)) < 8)) levels--;
    u32 size = 0; for (u32 l = 0; l < levels; l++) size += (w >> l) * (h >> l) * kBits[format] / 8;
    const u8* p = physical(at); if (!p || !physical(at + size - 1)) return -1;
    u64 key = (u64)at << 32 | (u64)(w / 8) << 20 | (h / 8) << 8 | format << 4 | levels; auto it = gTextures.find(key);
    if (it != gTextures.end()) {
        Texture& t = it->second; t.seen = gFrame; if (t.big) t.big->seen = gFrame; if (t.checked == gTouch || !touchedSince(at, size, t.checked)) { t.checked = gTouch; return t.id; }
        t.checked = gTouch; u64 x = hash(p, size, 1); if (x == t.hash) return t.id; t.hash = x;
    } else { Texture t = {at, size, w, h, format, levels, -1, hash(p, size, 1), gFrame, gTouch, nullptr, 0, 0}; it = gTextures.emplace(key, t).first; }
    Texture& t = it->second; const bool big = w * h >= 65536; u64 bk = 0;
    if (big) {
        u32 k[5] = {w, h, format, levels, 0}; bk = hash(k, sizeof k, t.hash); bool often = t.big && t.changed && gFrame - t.changed < 120; t.changed = gFrame;
        if (t.big) { if (!--t.big->refs && often) gBig.erase(t.bigKey); else t.id = -1; t.big = nullptr; } // (one that changes all the time keeps its place)
        auto b = gBig.find(bk); if (b != gBig.end()) { if (t.id >= 0) devDrop(t.id); t.big = &b->second; t.bigKey = bk; t.big->refs++; t.big->seen = gFrame; return t.id = t.big->id; }
    }
    if (format == 8 || format == 11) t.id = devAlpha(t.id, w, h, levels, p, format == 11);
    else {
        static std::vector<u32> px[8]; const u32* q[8];
        for (u32 l = 0; l < levels; l++) { px[l].resize((w >> l) * (h >> l)); decodeTexture(p, format, w >> l, h >> l, px[l].data()); p += (w >> l) * (h >> l) * kBits[format] / 8; q[l] = px[l].data(); }
        t.id = devTexture(t.id, w, h, levels, q);
    }
    if (big) { u32 bytes = 0; for (u32 l = 0; l < levels; l++) bytes += (w >> l) * (h >> l) * (format == 8 || format == 11 ? 1 : 4); t.big = &(gBig[bk] = {t.id, gFrame, 1, bytes}); t.bigKey = bk; }
    return t.id;
}
void renderFree(u32 age, u32 bytes) {
    struct Old { u32 seen; u64 key; bool big; }; std::vector<Old> old; u64 done = 0;
    for (auto& t : gTextures) if (!t.second.big && t.second.id >= 0 && t.second.seen + age <= gFrame) old.push_back({t.second.seen, t.first, false});
    for (auto& b : gBig) if (b.second.seen + age <= gFrame) old.push_back({b.second.seen, b.first, true});
    std::sort(old.begin(), old.end(), [](const Old& a, const Old& b) { return a.seen < b.seen; });
    for (auto& o : old) {
        if (done >= bytes) break;
        if (!o.big) { Texture& t = gTextures[o.key]; for (u32 l = 0; l < t.levels; l++) done += (t.w >> l) * (t.h >> l) * (t.format == 8 || t.format == 11 ? 1 : 4); devDrop(t.id); gTextures.erase(o.key); continue; }
        Big& b = gBig[o.key]; done += b.bytes; devDrop(b.id); for (auto i = gTextures.begin(); i != gTextures.end();) if (i->second.big == &b) i = gTextures.erase(i); else ++i;
        gBig.erase(o.key);
    }
}
void renderFrame() { gFrame++; }

// ---- which programs
static const u16 kVs[] = {0x2B0, 0x2B1, 0x2B2, 0x2B3, 0x2B4, 0x2BA, 0x2BB, 0x2BC, 0x2BD, 0x242, 0x50, 0x51, 0x52, 0x53, 0x54, 0x55, 0x56, 0x4F};
static const u16 kFs[] = {0xC0, 0xC1, 0xC2, 0xC4, 0xC8, 0xC9, 0xCA, 0xCC, 0xD0, 0xD1, 0xD2, 0xD4, 0xD8, 0xD9, 0xDA, 0xDC, 0xF0, 0xF1, 0xF2, 0xF4, 0xF8, 0xF9, 0xFA, 0xFC, 0xE0, 0x104};
static Recipe gVertex = {true}, gFragment = {false};
const Recipe& recipeNow(bool v) { return v ? gVertex : gFragment; }
void vertexKey(Recipe& q) {
    PicaShader& s = gPica.vs; static u64 code; if (s.dirty || !code) { code = hash(s.code, sizeof s.code, 7); code = hash(s.swizzle, sizeof s.swizzle, code); s.dirty = false; }
    u32 k[24]; int n = 0; for (u16 i : kVs) k[n++] = i == 0x2B0 ? q.r[i] & 0xFFFF : i == 0x242 ? q.r[i] & 15 : q.r[i];
    q.key = hash(k, n * 4, code); for (int i = 0; i < q.attributes; i++) { u32 a = q.attribute[i].reg << 8 | q.attribute[i].count; q.key = hash(&a, 4, q.key); }
}
void fragmentKey(Recipe& q) {
    u32 k[24]; int n = 0; for (int i = 0; i < 24; i += 4) { const u32* r = q.r; k[n++] = r[kFs[i]]; k[n++] = r[kFs[i + 1]]; u32 e = r[kFs[i + 3]]; k[n++] = r[kFs[i + 2]] | (e << 8 & 0x300) | (e << 8 & 0x3000000); } k[n++] = q.r[0xE0] & 0xFF07; k[n++] = q.r[0x104] & 0x71;
    k[n++] = q.flags; q.key = hash(k, n * 4, 3);
}
std::string recipeLine(const Recipe& q) {
    std::string s = q.vertex ? "v" : "f"; char b[16]; auto put = [&](u32 v) { snprintf(b, sizeof b, " %x", v); s += b; };
    if (q.vertex) { for (u16 i : kVs) put(i == 0x2B0 ? q.r[i] & 0xFFFF : i == 0x242 ? q.r[i] & 15 : q.r[i]); put(q.attributes); for (int i = 0; i < q.attributes; i++) put(q.attribute[i].reg << 8 | q.attribute[i].count); }
    else { for (u16 i : kFs) put(i == 0xE0 ? q.r[i] & 0xFF07 : i == 0x104 ? q.r[i] & 0x71 : q.r[i]); put(q.flags); }
    return s;
}
bool recipeRead(const char* p, Recipe& q) {
    if (*p != 'v' && *p != 'f') return false; memset(&q, 0, sizeof q); q.vertex = *p++ == 'v'; char* e; auto get = [&](u32& v) { v = strtoul(p, &e, 16); bool ok = e != p; p = e; return ok; };
    if (q.vertex) { for (u16 i : kVs) if (!get(q.r[i])) return false; u32 n, a; if (!get(n) || n > 12) return false; q.attributes = n; for (u32 i = 0; i < n; i++) { if (!get(a)) return false; q.attribute[i].reg = a >> 8 & 15; q.attribute[i].count = a & 7; } vertexKey(q); }
    else { for (u16 i : kFs) if (!get(q.r[i])) return false; if (!get(q.flags)) return false; fragmentKey(q); }
    return true;
}
std::string recipeText(const Recipe& q) { return q.vertex ? vertexText(q.r, q.attribute, q.attributes) : fragmentText(q.r, q.flags); }

// ---- draws
static int gFog = -1;
void rDraw(bool indexed) {
    Pica& p = gPica; u32* r = p.r; static Draw d; d = Draw(); d.count = r[0x228]; if (!d.count) return;
    if (r[0x229] & 3) { static bool said; if (!said) printf("a geometry program: not made\n"); said = true; return; }
    u32 base = r[0x200] << 3; int prim = r[0x25E] >> 8 & 3; d.prim = prim == 3 ? 0 : prim;
    u32 lo = 0, hi = 0;
    if (indexed) {
        d.indices = physical(base + (r[0x227] & 0x0FFFFFFF)); d.wide = r[0x227] >> 31; if (!d.indices) return; lo = ~0u;
        if (d.wide) { const u16* x = (const u16*)d.indices; for (u32 i = 0; i < d.count; i++) { u32 v = x[i]; if (v < lo) lo = v; if (v > hi) hi = v; } } else { const u8* x = (const u8*)d.indices; for (u32 i = 0; i < d.count; i++) { u32 v = x[i]; if (v < lo) lo = v; if (v > hi) hi = v; } }
        lo = 0; // (the indices stay as they are)
    } else { lo = r[0x22A]; hi = lo + d.count - 1; }
    d.vertices = hi - lo + 1;
    // where the attributes are
    u32 formats = r[0x201], more = r[0x202];
    for (int l = 0; l < 12; l++) {
        u32 c1 = r[0x204 + 3 * l], c2 = r[0x205 + 3 * l], n = c2 >> 28, stride = c2 >> 16 & 0xFF, off = 0; if (!n) continue;
        const u8* at = physical(base + (r[0x203 + 3 * l] & 0x0FFFFFFF) + lo * stride); if (!at) return;
        bool any = false;
        for (u32 k = 0; k < n && k < 12; k++) {
            u32 a = (k < 8 ? c1 >> (4 * k) : c2 >> (4 * (k - 8))) & 15; if (a >= 12) { off = (off + 3) & ~3u; off += (a - 11) * 4; continue; }
            u32 f = (a < 8 ? formats >> (4 * a) : more >> (4 * (a - 8))) & 15, type = f & 3, count = (f >> 2) + 1, one = type == 3 ? 4 : type == 2 ? 2 : 1;
            off = (off + one - 1) & ~(one - 1); u32 reg = (a < 8 ? r[0x2BB] >> (4 * a) : r[0x2BC] >> (4 * (a - 8))) & 15;
            if (d.attributes < 12) d.attribute[d.attributes++] = {(u8)d.streams, (u8)type, (u8)count, (u8)reg, (u16)off}; off += one * count; any = true;
        }
        if (any) d.stream[d.streams++] = {at, d.vertices * stride, stride};
    }
    // textures
    static const u32 kUnit[3] = {0x81, 0x91, 0x99};
    for (int u = 0; u < 3; u++) {
        const u32* t = r + kUnit[u]; Sampler& s = d.sampler[u]; s.texture = -1; if (!(r[0x80] >> u & 1)) continue; u32 format = r[u == 0 ? 0x8E : u == 1 ? 0x96 : 0x9E] & 15;
        u32 lod = t[3], levels = (lod >> 16 & 15) + 1; if (levels > 7) levels = 7;
        s.texture = texture(t[4] << 3, t[1] >> 16 & 0x7FF, t[1] & 0x7FF, format, levels);
        s.magLinear = t[2] >> 1 & 1; s.minLinear = t[2] >> 2 & 1; s.mip = levels > 1; s.maxLevel = levels - 1; s.wrapT = t[2] >> 8 & 7; s.wrapS = t[2] >> 12 & 7; s.bias = (float)((s32)(lod << 19) >> 19) / 256;
    }
    // the rest
    static const int at[6] = {0xC0, 0xC8, 0xD0, 0xD8, 0xF0, 0xF8}; auto color = [](u32 c, float* o) { for (int i = 0; i < 4; i++) o[i] = (c >> (8 * i) & 255) / 255.f; };
    for (int i = 0; i < 6; i++) color(r[at[i] + 3], d.tev[i]); color(r[0xFD], d.tev[6]); color(r[0xE1], d.tev[7]); color(r[0x103], d.blendColor);
    d.alphaRef = (r[0x104] >> 8 & 255) / 255.f; d.depth[0] = picaF24(r[0x4D]); d.depth[1] = picaF24(r[0x4E]);
    d.fogTexture = -1;
    if ((r[0xE0] & 7) == 5) { if (p.fogDirty || gFog < 0) { float v[129]; for (int i = 0; i < 128; i++) { v[i] = (p.fog[i] >> 13 & 0x7FF) / 2047.f; s32 k = (s32)(p.fog[i] << 19) >> 19; v[i + 1] = v[i] + k / 2047.f; } gFog = devFog(gFog, v); p.fogDirty = false; } d.fogTexture = gFog; }
    d.cull = r[0x40] & 3; u32 z = r[0x107]; d.depthTest = z & 1 ? z >> 4 & 7 : 1; d.depthWrite = (z & 1) && (z >> 12 & 1) && r[0x115]; d.colorMask = z >> 8 & 15; if (!r[0x113]) d.colorMask = 0;
    d.blend = r[0x100] >> 8 & 1; d.blendFunc = r[0x101];
    // a blend by a constant alpha: neither GXM nor GLES 2 has it, but the alpha of the colour can be that constant if nothing else needs it
    u32 constant = 0; d.alphaOut = d.blendColor[3]; if (d.blend) { u32 b = d.blendFunc; bool some = false, own = false; for (int i = 16; i < 24; i += 4) { u32 k = b >> i & 15; if (k == 12 || k == 13) some = true; if (k == 6 || k == 7 || k == 14) own = true; }
        if (some && !own) { constant = 0x200; for (int i = 16; i < 24; i += 4) { u32 k = b >> i & 15; if (k == 12 || k == 13) b = (b & ~(15u << i)) | (k - 6) << i; } d.blendFunc = b; } }
    u32 w = (r[0x11E] & 0x7FF), h = (r[0x11E] >> 12 & 0x3FF) + 1; d.target = h == 320 ? 1 : 0;
    float vw = picaF24(r[0x41]) * 2, vh = picaF24(r[0x43]) * 2; d.view[0] = (float)(r[0x68] & 0x3FF) / w; d.view[1] = (float)(r[0x68] >> 16 & 0x3FF) / h; d.view[2] = vw / w; d.view[3] = vh / h;
    d.c = p.vs.f; d.fixed = p.fixed;
    // which programs
    gVertex.attributes = d.attributes; memcpy(gVertex.attribute, d.attribute, sizeof d.attribute); for (u16 i : kVs) gVertex.r[i] = r[i]; vertexKey(gVertex); d.vsKey = gVertex.key;
    for (u16 i : kFs) gFragment.r[i] = r[i]; gFragment.flags = (d.sampler[0].texture >= 0) | (d.sampler[1].texture >= 0) << 1 | (d.sampler[2].texture >= 0) << 2 | (r[0x80] & 0x2000) | (d.fogTexture >= 0) << 3 | constant; fragmentKey(gFragment); d.fsKey = gFragment.key;
    devDraw(d);
}
void rFill(const u32*) {}
void rTransfer(const u32*) {}
void rCopy(const u32*) {}
