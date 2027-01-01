#include <algorithm>
#include "render.h"
#include "text.h"
#include "game.h"
#include <cstring>
#include <cmath>
#include <cstdlib>
#include <map>
#include <unordered_map>
#include <vector>
RenderCost gCost; // (how much was looked at, for the log)
static u64 hash(const void* p, size_t n, u64 h) { gCost.hashes++; gCost.bytes += n; const u32* w = (const u32*)p; for (n /= 4; n--;) { h = (h ^ *w++) * 0x9E3779B97F4A7C15ull; h ^= h >> 29; } return h; }

// ---- textures
// Whether one is still the same. The program says that all of its memory may have been written, in each picture, so they are looked
// at again and again: 1.3 MB for a menu, 15 ms of the console's time when done plainly. So: four words at once; and one that has
// not changed for a while is only looked at here and there, and one eighth of it whole, another each time.
#ifdef __ARM_NEON
#include <arm_neon.h>
static u32 quick(const u8* p, u32 n) {
    uint32x4_t a = vdupq_n_u32(0x9E3779B9), b = vdupq_n_u32(0x85EBCA77); const uint32x4_t k = vdupq_n_u32(0xCC9E2D51);
    for (; n >= 32; n -= 32, p += 32) { __builtin_prefetch(p + 192); a = vmulq_u32(veorq_u32(a, vld1q_u32((const u32*)p)), k); b = vmulq_u32(veorq_u32(b, vld1q_u32((const u32*)(p + 16))), k); a = veorq_u32(a, vshrq_n_u32(a, 15)); b = veorq_u32(b, vshrq_n_u32(b, 15)); }
    u32 v[8]; vst1q_u32(v, a); vst1q_u32(v + 4, b); u32 h = 1; for (u32 x : v) { h = (h ^ x) * 0x1B873593; h ^= h >> 15; } for (; n >= 4; n -= 4, p += 4) { h = (h ^ *(const u32*)p) * 0x1B873593; h ^= h >> 15; } return h;
}
#else
static u32 quick(const u8* p, u32 n) { u32 h = 1; for (; n >= 4; n -= 4, p += 4) { h = (h ^ *(const u32*)p) * 0x1B873593; h ^= h >> 15; } return h; }
#endif
u32 quickLook(const void* p, u32 n) { return quick((const u8*)p, n & ~3u); }
struct Look { u32 part[8], some, calm, frame, need; }; // calm: how often it was the same
static u32 lookSome(const u8* p, u32 size) { u32 h = 7; for (u32 at = 0; at + 32 <= size; at += 1024) { for (int i = 0; i < 8; i++) h = (h ^ ((const u32*)(p + at))[i]) * 0x1B873593, h ^= h >> 15; } gCost.bytes += size / 32; return h; }
static u32 lookPart(const u8* p, u32 size, u32 i) { const u32 z = (size / 8 + 31) & ~31u, at = z * i; if (at >= size) return 0; const u32 n = i == 7 || at + z > size ? size - at : z; gCost.bytes += n; return quick(p + at, n); }
static u64 lookAll(const u8* p, u32 size, Look& l) { gCost.hashes++; for (u32 i = 0; i < 8; i++) l.part[i] = lookPart(p, size, i); l.some = lookSome(p, size); return hash(l.part, 32, size); }
static bool lookSame(const u8* p, u32 size, Look& l, u32 frame) { // (false: it has to be looked at whole)
    if (size < 2048 || l.calm < l.need) return false; if (l.frame == frame) return true; l.frame = frame; const u32 i = l.calm++ & 7; if (lookSome(p, size) == l.some && lookPart(p, size, i) == l.part[i]) return true; l.calm = 0; l.need = 600; return false;
}
struct Big { int id; u32 seen, refs, bytes; }; static std::unordered_map<u64, Big> gBig; // the large ones, by what is in them: the program has the same font at two places, and again each time it opens a menu
struct Texture { u32 at, size, w, h, format, levels; int id; u64 hash; u32 seen, checked; Big* big; u64 bigKey; u32 changed; Look look; u32 name; u64 named; };
static std::unordered_map<u64, Texture> gTextures; static u32 gFrame = 1, gTouch = 1;
struct Touched { u32 at, end, when; }; static std::vector<Touched> gTouched;
static void offTouched(u32 pa, u32 size);
void renderTouched(u32 pa, u32 size) { gCost.notices++; gCost.noticed += size >> 10; gTouch++; offTouched(pa, size); if (gTouched.size() > 256) gTouched.erase(gTouched.begin(), gTouched.begin() + 128), gTouched[0] = {0, ~0u, gTouch}; if (!gTouched.empty() && gTouched.back().at <= pa && gTouched.back().end >= pa + size) { gTouched.back().when = gTouch; return; } gTouched.push_back({pa, pa + size, gTouch}); }
static bool touchedSince(u32 at, u32 size, u32 when) { for (size_t i = gTouched.size(); i-- && gTouched[i].when > when;) if (gTouched[i].at < at + size && at < gTouched[i].end) return true; return false; }
u32 renderSum(const void* p, u32 size) {
    const u32* w = (const u32*)((uintptr_t)p & ~(uintptr_t)3); const u32 n = size >> 2; u32 a = size, b = 1, c = 2, d = 3; if (n < 4) { for (u32 i = 0; i < n; i++) a = (a << 5 | a >> 27) ^ w[i]; return a; }
    const u32 step = size <= 16384 ? 4 : (size / 16384 + 1) * 4; for (u32 i = 0; i + 4 <= n; i += step) { a = (a << 5 | a >> 27) + w[i]; b = (b << 7 | b >> 25) + w[i + 1]; c = (c << 9 | c >> 23) + w[i + 2]; d = (d << 11 | d >> 21) + w[i + 3]; }
    b += w[n - 1] + w[n - 2] * 3 + w[n - 3] * 5; return a ^ (b << 3 | b >> 29) ^ (c << 13 | c >> 19) ^ (d << 21 | d >> 11);
}
bool renderStill(u32 pa, u32 size, u32& when) { const bool s = when && (when == gTouch || !touchedSince(pa, size, when)); when = gTouch; return s; }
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
    static u8 kMx[64], kMy[64], up[256][256]; static bool made; if (!made) { for (int x = 0; x < 256; x++) for (int y = 0; y < 256; y++) { const float a = x / 127.5f - 1, b = y / 127.5f - 1, z = 1 - a * a - b * b; up[x][y] = (u8)(127.5f + 127.5f * (z > 0 ? sqrtf(z) : 0) + .5f); } for (int i = 0; i < 64; i++) { kMx[i] = (i & 1) | (i >> 1 & 2) | (i >> 2 & 4); kMy[i] = (i >> 1 & 1) | (i >> 2 & 2) | (i >> 3 & 4); } made = true; }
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
            case 6: c = rgba(q[1], q[0], up[q[1]][q[0]], 255); break; // (a normal map: the PICA works out what it has towards the eye, see below)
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
// Those that the Vita's GPU reads as they are, but for the order: 4 bits a point for ETC1 and 8 or 16 for others, instead of 32. Less to
// read for the GPU and far less to do when they come. In each tile of 8x8 x and y change places; the tiles go in the same spiral
bool gTexNative = true;
u32 gNativeNot; // those that the device refused at the start
u32 nativeBits(u32 f) { static const u8 k[16] = {0, 0, 16, 16, 16, 16, 0, 8, 0, 16, 8, 0, 4, 0, 0, 0}; return gNativeNot >> (f & 15) & 1 ? 0 : k[f & 15]; }
static u32 spread(u32 v) { v = (v | v << 8) & 0xFF00FF; v = (v | v << 4) & 0xF0F0F0F; v = (v | v << 2) & 0x33333333; return (v | v << 1) & 0x55555555; }
void nativeMake(const u8* p, u32 format, u32 w, u32 h, u8* out) {
    static u8 turn[64]; if (!turn[1]) for (int i = 0; i < 64; i++) turn[i] = (u8)((i & 0x15) << 1 | (i & 0x2A) >> 1); const u32 m = w < h ? w : h; u32 bits = 0; while ((1u << bits) < m) bits++; const u32 each = nativeBits(format) * 8; u16 t[64]; u8 b[64]; u32 e[8];
    for (u32 y = 0; y < h; y += 8) { const u32 ky = spread(y & (m - 1)) | (h > w ? (y >> bits) << (2 * bits) : 0);
        for (u32 x = 0; x < w; x += 8) { u8* o = out + (ky | spread(x & (m - 1)) << 1 | (w > h ? (x >> bits) << (2 * bits) : 0)) / 64 * each;
            if (format == 12) { memcpy(e, p, 32); p += 32; const u32 q[8] = {e[1], e[0], e[5], e[4], e[3], e[2], e[7], e[6]}; memcpy(o, q, 32); } // (four blocks, each its two halves the other way)
            else if (format < 6) { for (int i = 0; i < 64; i++) t[turn[i]] = ((const u16*)p)[i]; p += 128; memcpy(o, t, 128); }
            else if (format == 9) { for (int i = 0; i < 64; i++) { const u32 v = *p++; t[turn[i]] = (u16)((v & 15) * 17 | (v >> 4) * 17 << 8); } memcpy(o, t, 128); }
            else { if (format == 7) for (int i = 0; i < 64; i++) b[turn[i]] = *p++; else for (int i = 0; i < 32; i++) { const u32 v = *p++; b[turn[i * 2]] = (u8)((v & 15) * 17); b[turn[i * 2 + 1]] = (u8)((v >> 4) * 17); } memcpy(o, b, 64); }
        } }
}
// what is drawn or copied somewhere that is no screen, for use as a texture
struct Off { u32 at, w, h, size; int id; u32 stamp; bool good; }; static std::vector<Off> gOff; static u32 gMain;
static void offTouched(u32 pa, u32 size) { for (Off& o : gOff) if (o.good && o.at < pa + size && pa < o.at + o.size) o.good = false; } // (at once: the list of what was touched forgets the oldest, and one can be made once and used for long)
static Off& off(u32 at, u32 w, u32 h) {
    u32 k = 8; while (k < h) k *= 2; h = k; for (Off& o : gOff) if (o.at == at && o.w == w && o.h == h) return o; else if (o.at < at + w * h * 4 && at < o.at + o.size) o.good = false;
    gOff.push_back({at, w, h, w * h * 4, devTarget(w, h), 0, false}); return gOff.back();
}
static Texture *gLastOne, *gFirst;
u32 renderName() {
    Texture* t = gFirst; if (!t) return 0; if (t->named == t->hash && t->name) return t->name; const u8* p = physical(t->at); u32 n = t->w * t->h * kBits[t->format] / 8; if (!p || !n) return 0; if (n > 0x10000) n = 0x10000;
    u32 k = 2166136261u ^ (t->w << 20 | t->h << 8 | t->format); for (u32 i = 0; i < n; i += 4) k = (k ^ *(const u32*)(p + i)) * 16777619u; t->named = t->hash; return t->name = k ? k : 1;
}
#ifdef __vita__
extern "C" u64 sceKernelGetProcessTimeWide(void);
static u64 micros() { return sceKernelGetProcessTimeWide(); }
#else
static u64 micros() { return 0; }
#endif
static int texture(u32 at, u32 w, u32 h, u32 format, u32 levels) {
    for (Off& o : gOff) if (o.good && o.at == at && o.w == w && o.h == h) return o.id;
    if (format > 13 || !w || !h) { static int said; if (said++ < 20) printf("DROP texture %x %d %d %d\n", at, w, h, format); return -1; }
    const u32 nw = w, nh = h; if (w < 8) w = 8; if (h < 8) h = 8; // (a narrow one is the corner of a tile: it is made as wide as the tile)
    while (levels > 1 && ((w >> (levels - 1)) < 8 || (h >> (levels - 1)) < 8)) levels--;
    u32 size = 0; for (u32 l = 0; l < levels; l++) size += (w >> l) * (h >> l) * kBits[format] / 8;
    const u8* p = physical(at); if (!p || !physical(at + size - 1)) { printf("DROP tex at %x %dx%d f%d\n", at, w, h, format); return -1; }
    u64 key = (u64)at << 32 | (u64)(nw < 8 ? 512 + nw : w / 8) << 20 | (nh < 8 ? 512 + nh : h / 8) << 8 | format << 4 | (gTextHd && format == 11) << 3 | levels; auto it = gTextures.find(key);
    if (it != gTextures.end()) { gLastOne = &it->second;
        Texture& t = it->second; t.seen = gFrame; if (t.big) t.big->seen = gFrame; if (t.checked == gTouch || !touchedSince(at, size, t.checked)) { t.checked = gTouch; return t.id; }
        t.checked = gTouch; if (lookSame(p, size, t.look, gFrame)) return t.id; const u64 x = lookAll(p, size, t.look); if (x == t.hash) { t.look.calm++; return t.id; } t.hash = x; t.look.calm = 0; if (t.look.need < 600) t.look.need += 60;
    } else { Texture t = {at, size, w, h, format, levels, -1, 0, gFrame, gTouch, nullptr, 0, 0, {}, 0, 0}; t.look.need = 30; t.hash = lookAll(p, size, t.look); it = gTextures.emplace(key, t).first; gLastOne = &it->second; }
    Texture& t = it->second; const bool big = w * h >= 65536; u64 bk = 0;
    if (big) {
        u32 k[5] = {w, h, format, levels, gTextHd && format == 11}; bk = hash(k, sizeof k, t.hash); bool often = t.big && t.changed && gFrame - t.changed < 120; t.changed = gFrame;
        if (t.big) { if (!--t.big->refs && often) gBig.erase(t.bigKey); else t.id = -1; t.big = nullptr; } // (one that changes all the time keeps its place)
        auto b = gBig.find(bk); if (b != gBig.end()) { if (t.id >= 0) devDrop(t.id); t.big = &b->second; t.bigKey = bk; t.big->refs++; t.big->seen = gFrame; return t.id = t.big->id; }
    }
    bool hd = false; if (gTextHd) if (const u8* q = textAtlas(p, w, h, format)) { t.id = devAlpha(t.id, w * 4, h * 4, 1, q, false); hd = true; }
    if (nw != w || nh != h) { static std::vector<u32> a, b; a.resize(w * h); b.resize(w * h); decodeTexture(p, format, w, h, a.data()); for (u32 y = 0; y < h; y++) for (u32 x = 0; x < w; x++) b[y * w + x] = a[(y * nh / h) * w + x * nw / w]; const u32* q[1] = {b.data()}; t.id = devTexture(t.id, w, h, 1, q); }
    else if (hd) ; else if (format == 8 || format == 11) t.id = devAlpha(t.id, w, h, levels, p, format == 11);
    else if (gTexNative && nativeBits(format)) t.id = devNative(t.id, w, h, levels, p, format);
    else {
        static std::vector<u32> px[8]; const u32* q[8];
        for (u32 l = 0; l < levels; l++) { px[l].resize((w >> l) * (h >> l)); decodeTexture(p, format, w >> l, h >> l, px[l].data()); p += (w >> l) * (h >> l) * kBits[format] / 8; q[l] = px[l].data(); }
        t.id = devTexture(t.id, w, h, levels, q);
    }
    if (big) { const u32 made = format == 8 || format == 11 ? 8 : gTexNative && nativeBits(format) ? nativeBits(format) : 32; u32 bytes = hd ? w * h * 15 : 0; for (u32 l = 0; l < levels; l++) bytes += (w >> l) * (h >> l) * made / 8; t.big = &(gBig[bk] = {t.id, gFrame, 1, bytes}); t.bigKey = bk; }
    return t.id;
}
void renderFree(u32 age, u32 bytes) {
    struct Old { u32 seen; u64 key; bool big; }; std::vector<Old> old; u64 done = 0;
    for (auto& t : gTextures) if (!t.second.big && t.second.id >= 0 && t.second.seen + age <= gFrame) old.push_back({t.second.seen, t.first, false});
    for (auto& b : gBig) if (b.second.seen + age <= gFrame) old.push_back({b.second.seen, b.first, true});
    std::sort(old.begin(), old.end(), [](const Old& a, const Old& b) { return a.seen < b.seen; });
    for (auto& o : old) {
        if (done >= bytes) break;
        if (!o.big) { Texture& t = gTextures[o.key]; for (u32 l = 0; l < t.levels; l++) done += (t.w >> l) * (t.h >> l) * (t.format == 8 || t.format == 11 ? 8 : gTexNative && nativeBits(t.format) ? nativeBits(t.format) : 32) / 8; devDrop(t.id); gTextures.erase(o.key); continue; }
        Big& b = gBig[o.key]; done += b.bytes; devDrop(b.id); for (auto i = gTextures.begin(); i != gTextures.end();) if (i->second.big == &b) i = gTextures.erase(i); else ++i;
        gBig.erase(o.key);
    }
}
void renderFrame() { gFrame++; static bool was = true; if (was != gTexNative) { was = gTexNative; for (auto& t : gTextures) if (!t.second.big && t.second.id >= 0) devDrop(t.second.id); for (auto& b : gBig) devDrop(b.second.id); gTextures.clear(); gBig.clear(); } } // (all of them again)

// ---- which programs
static const u16 kVs[] = {0x2B0, 0x2B1, 0x2B2, 0x2B3, 0x2B4, 0x2BA, 0x2BB, 0x2BC, 0x2BD, 0x242, 0x50, 0x51, 0x52, 0x53, 0x54, 0x55, 0x56, 0x4F, LIGHT};
static const u16 kFs[] = {0xC0, 0xC1, 0xC2, 0xC4, 0xC8, 0xC9, 0xCA, 0xCC, 0xD0, 0xD1, 0xD2, 0xD4, 0xD8, 0xD9, 0xDA, 0xDC, 0xF0, 0xF1, 0xF2, 0xF4, 0xF8, 0xF9, 0xFA, 0xFC, 0xE0, 0x104, LIGHT};
static Recipe gVertex = {true}, gFragment = {false}; static const PicaShader* gVertexCode = &gPica.vs;
Recipe recipeNow(bool v) { Recipe q = v ? gVertex : gFragment; if (v) q.code = gVertexCode; return q; }
void recipeSet(const Recipe& v, const Recipe& f) { gVertex = v; gFragment = f; gVertexCode = v.code; gVertex.code = nullptr; }
struct Known { PicaShader s; u32 words, swizzles, id; int ways = -1; }; // ways: whether its constants tell it which of them to go (see rDraw)
static bool hasWays(Known& k) {
    if (k.ways < 0) { bool a = false, b = false; for (u32 i = 0; i < k.words; i++) { const u32 w = k.s.code[i], op = w >> 26; const bool inv = op >= 0x18 && op <= 0x1B, compare = (op & 0x3E) == 0x2E; if (op >= 0x20 && !compare) continue; const u32 x = inv ? w >> 7 & 127 : w >> 12 & 127; if (w >> 19 & 3) continue; if (compare && x == 0x20 + 93) a = true; if (x == 0x20 + 10) b = true; } k.ways = a && b; }
    return k.ways;
}
 static std::vector<Known*> gKnown;
void renderProgram(const u8* d, u32 size) {
    if (size < 64 || memcmp(d, "DVLB", 4)) return; u32 n; memcpy(&n, d + 4, 4); u32 v[6], at = 8 + 4 * n; if (at + 40 > size || memcmp(d + at, "DVLP", 4)) return; memcpy(v, d + at + 8, 16);
    if (v[1] > 512 || v[3] > 128 || at + v[0] + v[1] * 4 > size || at + v[2] + v[3] * 8 > size) return; Known* k = new Known(); k->words = v[1]; k->swizzles = v[3];
    memcpy(k->s.code, d + at + v[0], v[1] * 4); for (u32 i = 0; i < v[3]; i++) memcpy(&k->s.swizzle[i], d + at + v[2] + i * 8, 4); k->id = (u32)hash(k->s.swizzle, v[3] * 4, hash(k->s.code, v[1] * 4, 7)) | 1; gKnown.push_back(k);
}
void renderProgramWords(const u32* code, u32 words, const u32* swizzle, u32 swizzles) {
    Known* k = new Known(); k->words = words; k->swizzles = swizzles; memcpy(k->s.code, code, words * 4); memcpy(k->s.swizzle, swizzle, swizzles * 4); k->id = (u32)hash(k->s.swizzle, swizzles * 4, hash(k->s.code, words * 4, 7)) | 1;
    for (Known* o : gKnown) if (o->id == k->id) { delete k; return; } gKnown.push_back(k);
}
// Which programs: few of them, as each takes seconds to make. One light, two or four; whether they have a reach. With up to two and
// no normal map (0x20) the vertices know where each table is looked at; 0x40 without a map: more, and the colours find it out
static u32 lightCount(u32 k) { const u32 n = k >> 1 & 7; return n > 1 ? 6 : n << 1; }
static u32 lightMany(u32 k) { return !(k & 0x20) && ((k >> 1 & 7) > 1 || ((k >> 1 & 7) && k & 0x2000000)) ? 0x40 : 0; }
u32 lightOfVertex(u32 k) { if (!(k & 1)) return 0; const u32 n = lightCount(k), many = lightMany(k); return 0x11 | n | (k & 0xF00000 || n == 6 ? 0x100000 : 0) | (k & 0x20) | many | (k & 0x20 ? k & 0x800 : many ? k & 0x20000000 : k & 0x3A000D00); }
u32 lightOfFragment(u32 k) { if (!(k & 1)) return 0; const bool each = (k & 0x810) == 0x10 || k & 0x2000000; return (k & 0x3F000FF1) | lightMany(k) | (k & 0x20 || each ? lightCount(k) : 0); }
void vertexKey(Recipe& q) {
    if (!q.code) { // the one that the GPU has: what is behind its end may be from another
        PicaShader& s = gPica.vs; static u32 id; static const PicaShader* code = &gPica.vs; if (s.dirty || !id) { s.dirty = false; id = 0; for (Known* k : gKnown) if (!memcmp(s.code, k->s.code, k->words * 4) && !memcmp(s.swizzle, k->s.swizzle, k->swizzles * 4)) { id = k->id; code = &k->s; break; }
            if (!id) { // (its length is what was put in last)
                u32 w = s.codeAt >= 1 && s.codeAt <= 512 ? s.codeAt : 512, z = s.swizzleAt >= 1 && s.swizzleAt <= 128 ? s.swizzleAt : 128; Known* k = new Known(); k->s = s; k->words = w; k->swizzles = z; k->id = id = (u32)hash(s.swizzle, z * 4, hash(s.code, w * 4, 7)) | 1; gKnown.push_back(k); code = &k->s; printf("a vertex program that is not known: %08x, %u and %u words\n", id, w, z);
#ifndef __vita__
                if (getenv("PROGS")) { char n[64]; snprintf(n, sizeof n, "%s/%08x.vs", getenv("PROGS"), id); if (FILE* f = fopen(n, "wb")) { u32 q[2] = {w, z}; fwrite(q, 4, 2, f); fwrite(s.code, 4, w, f); fwrite(s.swizzle, 4, z, f); fclose(f); } }
#endif
            } }
        q.id = id; gVertexCode = code; }
    if (q.r[0x242] >> 8) { const PicaShader* c = q.code ? q.code : gVertexCode; if (c == &gPica.vs || !hasWays(*(Known*)c)) q.r[0x242] &= 15; } // (each Known begins with its PicaShader)
    const u64 code = q.id;
    u32 k[32]; int n = 0; for (u16 i : kVs) k[n++] = i == 0x2B0 ? q.r[i] & 0xFFFF : i == 0x242 ? q.r[i] & 0x1FFF0F : q.r[i];
    q.key = hash(k, n * 4, code); for (int i = 0; i < q.attributes; i++) { u32 a = q.attribute[i].reg << 8 | q.attribute[i].count; q.key = hash(&a, 4, q.key); }
}
void fragmentKey(Recipe& q) {
    u32 k[32]; int n = 0; for (int i = 0; i < 24; i += 4) { const u32* r = q.r; k[n++] = r[kFs[i]]; k[n++] = r[kFs[i + 1]]; u32 e = r[kFs[i + 3]]; k[n++] = r[kFs[i + 2]] | (e << 8 & 0x300) | (e << 8 & 0x3000000); } k[n++] = q.r[0xE0] & 0xFF07; k[n++] = q.r[0x104] & 0x71;
    k[n++] = q.r[LIGHT]; k[n++] = q.flags; q.key = hash(k, n * 4, 3);
}
std::string recipeLine(const Recipe& q) {
    std::string s = q.vertex ? "v" : "f"; char b[16]; auto put = [&](u32 v) { snprintf(b, sizeof b, " %x", v); s += b; };
    if (q.vertex) { put(q.id); for (u16 i : kVs) put(i == 0x2B0 ? q.r[i] & 0xFFFF : i == 0x242 ? q.r[i] & 0x1FFF0F : q.r[i]); put(q.attributes); for (int i = 0; i < q.attributes; i++) put(q.attribute[i].reg << 8 | q.attribute[i].count); }
    else { for (u16 i : kFs) put(i == 0xE0 ? q.r[i] & 0xFF07 : i == 0x104 ? q.r[i] & 0x71 : q.r[i]); put(q.flags); }
    return s;
}
bool recipeRead(const char* p, Recipe& q) {
    if (*p != 'v' && *p != 'f') return false; memset(&q, 0, sizeof q); q.vertex = *p++ == 'v'; char* e; auto get = [&](u32& v) { v = strtoul(p, &e, 16); bool ok = e != p; p = e; return ok; };
    if (q.vertex) { if (!get(q.id)) return false; for (Known* k : gKnown) if (k->id == q.id) q.code = &k->s; if (!q.code) return false; for (u16 i : kVs) if (!get(q.r[i])) return false; u32 n, a; if (!get(n) || n > 12) return false; q.attributes = n; for (u32 i = 0; i < n; i++) { if (!get(a)) return false; q.attribute[i].reg = a >> 8 & 15; q.attribute[i].count = a & 7; } vertexKey(q); }
    else { for (u16 i : kFs) if (!get(q.r[i])) return false; if (!get(q.flags)) return false; fragmentKey(q); }
    return true;
}
std::string recipeText(const Recipe& q) { return q.vertex ? vertexText(q.code ? *q.code : *gVertexCode, q.r, q.attribute, q.attributes) : fragmentText(q.r, q.flags); }

// ---- draws
static int gFog = -1; bool gLowerNow; // (the lower screen is being drawn, until it is shown)
void rDraw(bool indexed, const float* loose, u32 looseN) {
    Pica& p = gPica; u32* r = p.r; static Draw d; d = Draw(); d.count = loose ? looseN : r[0x228]; if (!d.count) return;
    if (r[0x229] & 3 && !loose) { static bool said; if (!said) printf("a geometry program: not made\n"); said = true; return; }
    u32 base = r[0x200] << 3; int prim = r[0x25E] >> 8 & 3; d.prim = prim == 3 ? 0 : prim;
    u32 lo = 0, hi = 0;
    if (indexed) {
        d.indices = physical(base + (r[0x227] & 0x0FFFFFFF)); d.wide = r[0x227] >> 31; if (!d.indices) return; lo = ~0u;
        // the largest: what was found stays while the program draws it each frame and does not write there
        struct Span { u32 when, frame, hi, sum; }; static std::unordered_map<u64, Span> spans; d.indicesPa = base + (r[0x227] & 0x0FFFFFFF); if (spans.size() > 8000) spans.clear(); Span& sp = spans[(u64)d.indicesPa << 32 | d.count << 1 | d.wide];
        bool still = renderStill(d.indicesPa, d.count << d.wide, sp.when) && sp.frame + 2 >= gFrame; if (GAME_UNNOTICED) { const u32 sum = renderSum(d.indices, d.count << d.wide); still = still && sum == sp.sum; sp.sum = sum; } sp.frame = gFrame; if (still) hi = sp.hi;
        else { if (d.wide) { const u16* x = (const u16*)d.indices; for (u32 i = 0; i < d.count; i++) if (x[i] > hi) hi = x[i]; } else { const u8* x = (const u8*)d.indices; for (u32 i = 0; i < d.count; i++) if (x[i] > hi) hi = x[i]; } sp.hi = hi; }
        lo = 0; // (the indices stay as they are)
    } else { lo = loose ? 0 : r[0x22A]; hi = lo + d.count - 1; }
    d.vertices = hi - lo + 1;
    // where the attributes are
    u32 formats = r[0x201], more = r[0x202];
    if (loose) { const u32 n = (r[0x242] & 15) + 1; d.own = true; d.stream[0] = {(const u8*)loose, looseN * n * 16, n * 16, 0}; d.streams = 1; for (u32 a = 0; a < n && a < 12; a++) d.attribute[d.attributes++] = {0, 3, 4, (u8)((a < 8 ? r[0x2BB] >> (4 * a) : r[0x2BC] >> (4 * (a - 8))) & 15), (u16)(a * 16)}; }
    else for (int l = 0; l < 12; l++) {
        u32 c1 = r[0x204 + 3 * l], c2 = r[0x205 + 3 * l], n = c2 >> 28, stride = c2 >> 16 & 0xFF, off = 0; if (!n) continue;
        const u8* at = physical(base + (r[0x203 + 3 * l] & 0x0FFFFFFF) + lo * stride); if (!at) return;
        bool any = false;
        for (u32 k = 0; k < n && k < 12; k++) {
            u32 a = (k < 8 ? c1 >> (4 * k) : c2 >> (4 * (k - 8))) & 15; if (a >= 12) { off = (off + 3) & ~3u; off += (a - 11) * 4; continue; }
            u32 f = (a < 8 ? formats >> (4 * a) : more >> (4 * (a - 8))) & 15, type = f & 3, count = (f >> 2) + 1, one = type == 3 ? 4 : type == 2 ? 2 : 1;
            off = (off + one - 1) & ~(one - 1); u32 reg = (a < 8 ? r[0x2BB] >> (4 * a) : r[0x2BC] >> (4 * (a - 8))) & 15;
            if (d.attributes < 12) d.attribute[d.attributes++] = {(u8)d.streams, (u8)type, (u8)count, (u8)reg, (u16)off}; off += one * count; any = true;
        }
        if (any) d.stream[d.streams++] = {at, d.vertices * stride, stride, base + (r[0x203 + 3 * l] & 0x0FFFFFFF) + lo * stride};
    }
    // textures
    static const u32 kUnit[3] = {0x81, 0x91, 0x99};
    gFirst = nullptr; const u64 began = micros(); for (int u = 0; u < 3; u++) {
        const u32* t = r + kUnit[u]; Sampler& s = d.sampler[u]; s.texture = -1; if (!(r[0x80] >> u & 1)) continue; u32 format = r[u == 0 ? 0x8E : u == 1 ? 0x96 : 0x9E] & 15;
        u32 lod = t[3], levels = (lod >> 16 & 15) + 1; if (levels > 7) levels = 7;
        gLastOne = nullptr; s.texture = texture(t[4] << 3, t[1] >> 16 & 0x7FF, t[1] & 0x7FF, format, levels); if (!u) gFirst = gLastOne;
        s.magLinear = t[2] >> 1 & 1; s.minLinear = t[2] >> 2 & 1; s.mip = levels > 1; s.maxLevel = levels - 1; s.wrapT = t[2] >> 8 & 7; s.wrapS = t[2] >> 12 & 7; s.bias = (float)((s32)(lod << 19) >> 19) / 256;
    }
    gCost.textureUs += (u32)(micros() - began);
    // the rest
    static const int at[6] = {0xC0, 0xC8, 0xD0, 0xD8, 0xF0, 0xF8}; static float part[256]; if (!part[255]) for (int i = 0; i < 256; i++) part[i] = i / 255.f; auto color = [](u32 c, float* o) { o[0] = part[c & 255]; o[1] = part[c >> 8 & 255]; o[2] = part[c >> 16 & 255]; o[3] = part[c >> 24]; };
    for (int i = 0; i < 6; i++) color(r[at[i] + 3], d.tev[i]); color(r[0xFD], d.tev[6]); color(r[0xE1], d.tev[7]); color(r[0x103], d.blendColor);
    d.alphaRef = (r[0x104] >> 8 & 255) / 255.f; d.depth[0] = picaF24(r[0x4D]); d.depth[1] = picaF24(r[0x4E]);
    d.fogTexture = -1;
    if ((r[0xE0] & 7) == 5) { if (p.fogDirty || gFog < 0) { float v[129]; for (int i = 0; i < 128; i++) { v[i] = (p.fog[i] >> 13 & 0x7FF) / 2047.f; s32 k = (s32)(p.fog[i] << 19) >> 19; v[i + 1] = v[i] + k / 2047.f; } gFog = devFog(gFog, v); p.fogDirty = false; } d.fogTexture = gFog; }
    d.cull = r[0x40] & 3; u32 z = r[0x107]; d.depthTest = z & 1 ? z >> 4 & 7 : 1; d.depthWrite = (z & 1) && (z >> 12 & 1) && r[0x115]; d.colorMask = z >> 8 & 15; if (!r[0x113]) d.colorMask = 0;
    d.blend = r[0x100] >> 8 & 1; d.blendFunc = r[0x101]; if ((d.blendFunc & 0xFFFF0707) == 0x01010000) d.blend = 0; /* (what comes takes the place of what was: the GPU need not draw what is hidden then) */ if (!(r[0x100] >> 8 & 1) && (r[0x102] & 15) == 6) d.colorMask = 0; // (a logical operation then: the one that does nothing)
    const u32 st = r[0x105]; d.stencil = 0; if (st & 1) { d.stencil = 8 | (st >> 4 & 7); d.stencilWrite = r[0x115] ? st >> 8 & 255 : 0; d.stencilRef = st >> 16 & 255; d.stencilMask = st >> 24; for (int i = 0; i < 3; i++) d.stencilOps[i] = r[0x106] >> (4 * i) & 7; }
    // a blend by a constant alpha: neither GXM nor GLES 2 has it, but the alpha of the colour can be that constant if nothing else needs it
    u32 constant = 0; d.alphaOut = d.blendColor[3]; if (d.blend) { u32 b = d.blendFunc; bool some = false, own = false; for (int i = 16; i < 24; i += 4) { u32 k = b >> i & 15; if (k == 12 || k == 13) some = true; if (k == 6 || k == 7 || k == 14) own = true; }
        if (some && !own) { constant = 0x200; for (int i = 16; i < 24; i += 4) { u32 k = b >> i & 15; if (k == 12 || k == 13) b = (b & ~(15u << i)) | (k - 6) << i; } d.blendFunc = b; } }
    // both screens are drawn in the same memory, one after the other (the lower one at the end of it): a view of the whole screen tells which
    float vw = picaF24(r[0x41]) * 2, vh = picaF24(r[0x43]) * 2; static int target; static float w = 480, h = 400;
    if (vh == 320 && vw == 240) target = 1, w = vw, h = vh, gLowerNow = true; else if (GAME_LOWER_AS_UPPER && gLowerNow && vh == 400 && vw == 240) target = 1, w = 240, h = 320; /* (what is in stock: on the lower screen, as if it were the upper one) */ else if (vh == 400 && (vw == 240 || vw == 480)) target = 0, w = vw, h = vh; d.target = target; d.off = -1;
    if (u32 at = r[0x11D] << 3; gMain && at != gMain) { // not a screen
        u32 fw = r[0x11E] & 0x7FF, fh = (r[0x11E] >> 12 & 0x3FF) + 1; if ((r[0x117] >> 16 & 7) == 1 || (r[0x117] >> 16 & 7) > 4 || fw > 512 || fh > 512 || !fw) { static int said; if (said++ < 5) printf("drawn elsewhere: %x %ux%u %x\n", at, fw, fh, r[0x117]); return; }
        Off& o = off(at, fw, fh); o.good = true; o.stamp = gTouch; d.off = o.id; d.depthTest = 1; d.depthWrite = 0; d.view[0] = (float)(r[0x68] & 0x3FF) / o.w; d.view[1] = (float)(r[0x68] >> 16 & 0x3FF) / o.h; d.view[2] = vw / o.w; d.view[3] = vh / o.h;
        d.view[1] += 1 - (float)fh / o.h;
    } else { d.view[0] = (float)(r[0x68] & 0x3FF) / w; d.view[1] = (float)(r[0x68] >> 16 & 0x3FF) / h; d.view[2] = vw / w; d.view[3] = vh / h; }
    u32 clip = 0; if ((r[0x65] & 3) == 3) { // the scissor, when it takes something away
        const int vx = r[0x68] & 0x3FF, vy = r[0x68] >> 16 & 0x3FF, x1 = r[0x66] & 0x3FF, y1 = r[0x66] >> 16 & 0x3FF, x2 = (r[0x67] & 0x3FF) + 1, y2 = (r[0x67] >> 16 & 0x3FF) + 1; const float tw = d.off >= 0 ? vw / d.view[2] : (float)w, th = d.off >= 0 ? vh / d.view[3] : (float)h;
        if (x1 > vx || y1 > vy || x2 < vx + (int)vw || y2 < vy + (int)vh) { clip = 0x400; d.clipped = true; d.clip[0] = x1 / tw; d.clip[1] = y1 / th; d.clip[2] = (x2 - x1) / tw; d.clip[3] = (y2 - y1) / th; if (d.off >= 0) d.clip[1] += d.view[1] - vy / th; }
    }
    d.c = p.vs.f; d.fixed = p.fixed;
    // the lights: all of it is done where the vertices are, but for the table and for normal maps
    // what is there times a constant colour: that colour is what the program gives then
    const u32 bf = d.blendFunc; const bool tint = d.blend && (bf >> 16 & 15) == 0 && (bf >> 20 & 15) == 10 && (bf >> 24 & 15) < 2 && (bf >> 28) < 2 && !(r[0x104] & 1) && !(r[0x8F] & 1);
    d.lights = 0; d.reaches = 0; d.lightTexture = d.rimTexture = d.edgeTexture = -1; u32 kind = 0;
    if (r[0x8F] & 1) {
        bool used = false; for (int i = 0; i < 6; i++) { const u32* e = r + at[i]; if ((e[0] & 0xF000F) == 0xF000F && !(e[1] & 0x700F) && !(e[2] & 0xF000F)) continue; for (int s = 0; s < 28; s += 4) if (s != 12) { u32 v = e[0] >> s & 15; if (v == 1 || v == 2) used = true; } }
        if (used) {
            u32 n = (r[0x1C2] & 7) + 1; if (n > 4) n = 4; d.lights = n; kind = 1 | (n - 1) << 1; const u32 c0 = r[0x1C3], c1 = r[0x1C4]; if (!(c1 >> 16 & 1)) kind |= 0x10 | (r[0x1D0] & 2 ? 0x100 : 0) | ((r[0x1D1] & 7) == 2 ? 0x800 : 0); const bool flat = (c0 >> 28 & 3) != 1; if (!(c1 >> 17 & 1) && flat) kind |= (r[0x1D1] >> 4 & 7) == 0 ? 0x2000200 : 0x200; if (!(c1 >> 19 & 1) && flat && !(r[0x1D1] >> 12 & 5)) kind |= ((r[0x1D1] >> 12 & 7) == 0 && !(kind & 0x200) ? 0x10000000 : 0) | (c0 >> 2 & 1 ? 0x1000000 : 0) | (c0 >> 3 & 1 ? 0x4000000 : 0); if (!(c1 >> 19 & 1) && (r[0x1D1] >> 12 & 7) == 3 && n < 4) kind |= 0x20000000 | (c0 >> 2 & 1 ? 0x1000000 : 0) | (c0 >> 3 & 1 ? 0x4000000 : 0); if ((c0 >> 28 & 3) == 1) kind |= 0x20 | (c0 >> 22 & 3) << 6;
            auto rgb = [](u32 c, float k, float* o) { o[0] += (c >> 20 & 1023) / 255.f * k; o[1] += (c >> 10 & 1023) / 255.f * k; o[2] += (c & 1023) / 255.f * k; };
            auto half = [](u32 v) { v &= 0xFFFF; union { u32 u; float f; } x; x.u = v & 0x7FFF ? (v & 0x8000) << 16 | ((v >> 10 & 31) + 112) << 23 | (v & 1023) << 13 : 0; return x.f; };
            memset(d.light, 0, sizeof d.light); memset(d.tev + 8, 0, 12 * 16); rgb(r[0x1C0], 1, d.light[0]);
            for (u32 i = 0; i < n; i++) {
                const u32* q = r + 0x140 + (r[0x1D9] >> (4 * i) & 7) * 16; float* w = d.light[1 + 3 * i]; w[0] = half(q[4]); w[1] = half(q[4] >> 16); w[2] = half(q[5]);
                if (q[9] & 1) { float l = w[0] * w[0] + w[1] * w[1] + w[2] * w[2]; l = l > 0 ? 1 / sqrtf(l) : 0; for (int k = 0; k < 3; k++) w[k] *= l; } else kind |= 0x1000 << i; const u32 num = r[0x1D9] >> (4 * i) & 7;
                if (!(c1 >> (24 + num) & 1) && !(q[9] & 1)) { // the light's reach: sixteen places of its table
                    auto f20 = [](u32 v) { union { u32 u; float f; } x; x.u = v & 0x7FFFF ? (v & 0x80000) << 12 | ((v >> 12 & 127) + 64) << 23 | (v & 0xFFF) << 11 : 0; return x.f; }; kind |= 0x100000 << i; d.reaches = 16; w[3] = f20(q[11]); d.light[2 + 3 * i][3] = f20(q[10]);
                    for (int k = 0; k < 16; k++) { float at = k * 256 / 15.f; int j = at >= 255 ? 255 : (int)at; u32 e = p.lut[16 + num][j]; d.reach[k][i] = (e & 0xFFF) / 4095.f + (at - j) * ((s32)(e << 8) >> 20) / 2047.f; }
                } if (q[9] & 2) kind |= 0x10000 << i;
                rgb(q[2], 1, d.light[2 + 3 * i]); { float* how = d.light[3 + 3 * i]; how[0] = kind >> (12 + i) & 1; how[1] = kind >> (16 + i) & 1 ? -1 : 0; how[2] = kind >> (20 + i) & 1; } rgb(q[3], 1, d.light[0]); rgb(q[0], 1, kind & 0x10 ? d.tev[8 + i] : d.tev[12]); rgb(q[1], 1, kind & 0x2000000 ? d.tev[16 + i] : d.tev[12]);
                if (!(c1 >> (8 + num) & 1) && (c0 >> 4 & 15) != 1) { static bool said; if (!said) printf("a light with a cone: %08x %08x\n", c0, c1); said = true; }
            }
            if (kind & 0x20) { memcpy(d.tev[13], d.light[0], 16); memcpy(d.tev[14], d.light[2], 16); memcpy(d.tev[15], d.light[5], 16); }
            if ((c1 >> 20 & 7) != 7 || (!(c1 >> 19 & 1) && !(kind & 0x5000000)) || (!(c1 >> 17 & 1) && !(kind & 0x200)) || (r[0x1D1] >> 4 & 5) || (kind & 0x10 && (r[0x1D1] & 5))) { static bool said; if (!said) printf("light: more than is made: %08x %08x select %x, %u lights, colours %x %x\n", c0, c1, r[0x1D1], n, r[0x140 + (r[0x1D9] & 7) * 16], r[0x141 + (r[0x1D9] & 7) * 16]); said = true; }
            auto table = [&](int t, int k) { // as it is, or from -1 to 1. (Each material brings its own, again and again: those that were made are kept)
                struct Two { int id[2]; }; static std::unordered_map<u64, Two> made; static Two now[4] = {{-1, -1}, {-1, -1}, {-1, -1}, {-1, -1}}; if (!(p.lutDirty >> t & 1)) return now[k].id; p.lutDirty &= ~(1u << t);
                const u64 key = (u64)quickLook(p.lut[t], 512) << 32 | quickLook(p.lut[t] + 128, 512); auto f = made.find(key); if (f != made.end()) { now[k] = f->second; return now[k].id; }
                if (made.size() > 300) { for (auto& m : made) for (int z : m.second.id) devDrop(z); made.clear(); p.lutDirty = ~0u; p.lutDirty &= ~(1u << t); }
                for (int z = 0; z < 2; z++) { float v[257]; for (int i = 0; i < 256; i++) { u32 e = p.lut[t][z ? (i + 128) & 255 : i]; v[i] = (e & 0xFFF) / 4095.f; v[i + 1] = v[i] + ((s32)(e << 8) >> 20) / 2047.f; } now[k].id[z] = devFog(-1, v, 257); } made[key] = now[k];
                return now[k].id; };
            if (kind & 0x10) d.lightTexture = table(0, 0)[kind >> 8 & 1];
            if (kind & 0x200) { const bool s = r[0x1D0] >> 5 & 1; d.rimTexture = table(1, 1)[s]; if (s) kind |= 0x400; }
            if (kind & 0x5000000) { const bool s = r[0x1D0] >> 13 & 1; d.edgeTexture = table(3, 2)[s]; if (s) kind |= 0x8000000; }
        }
    }
    // few kinds of programs: they take seconds to make. What can be a number is one
    if ((kind & 0x830) == 0x810) { for (int i = 1; i < 4; i++) for (int k = 0; k < 3; k++) d.tev[8][k] += d.tev[8 + i][k]; } // (all of them look at the same place of the table)
    if (d.lights) { const u32 v = lightOfVertex(kind); const bool all = v & 0x100000; if (all && !d.reaches) memset(d.reach, 0, sizeof d.reach); d.lights = (v >> 1 & 7) + 1; d.reaches = all ? 16 : 0; }
    gVertex.r[LIGHT] = lightOfVertex(kind) | (d.blend && !d.target && d.off < 0 && d.depthTest != 1 ? 0x40000000 : 0); /* (sparks and the like come close to the eye: see shader.cpp) */ gFragment.r[LIGHT] = lightOfFragment(kind);
    // the program for all that is solid (al's) is told by its constants what there is and what not: a program for each case leaves out the rest
    u32 ways = 0; { const float (*c)[4] = p.vs.f; static const float k[3][4] = {{0, 1, 2, 3}, {0.125f, 0.00390625f, 0.5f, 0.25f}, {3, 4, 5, 6}}; if (!memcmp(c[93], k, sizeof k)) { ways = 1; for (int j = 0; j < 3; j++) { if (c[7][1 + j] != 0) ways |= 2 << j; const float x = c[10][j]; const u32 n = x >= 0 && x < 8 ? (u32)x : 9; if (n > 7 || (float)n != x) { ways = 0; break; } ways |= n << (4 + 3 * j); } } }
    // which programs
    gVertex.attributes = d.attributes; memcpy(gVertex.attribute, d.attribute, sizeof d.attribute); for (u16 i : kVs) if (i != LIGHT) gVertex.r[i] = r[i]; gVertex.r[0x242] = (r[0x242] & 15) | ways << 8; vertexKey(gVertex); d.vsKey = gVertex.key;
    for (u16 i : kFs) if (i != LIGHT) gFragment.r[i] = r[i];
    if (tint) { for (int i = 0; i < 6; i++) { gFragment.r[at[i]] = i ? 0xF000F : 0xE000E; gFragment.r[at[i] + 1] = gFragment.r[at[i] + 2] = gFragment.r[at[i] + 4] = 0; } gFragment.r[0xE0] = 0; memcpy(d.tev[0], d.blendColor, 16); d.blendFunc = (bf & 0xFF00FFFF) | 0x200000; for (auto& s : d.sampler) s.texture = -1; d.fogTexture = -1; }
    { const u32 b = d.blendFunc; bool looks = r[0x104] & 1; if (d.blend) for (int i = 16; i < 32; i += 4) { const u32 k = b >> i & 15; if (k == 6 || k == 7 || k == 14) looks = true; } if (!looks && !constant && !tint) constant = 0x800; } // (the alpha: is there anybody who looks at it?)
    gFragment.flags = (d.sampler[0].texture >= 0) | (d.sampler[1].texture >= 0) << 1 | (d.sampler[2].texture >= 0) << 2 | (r[0x80] & 0x2000) | (d.fogTexture >= 0) << 3 | constant | clip; fragmentKey(gFragment); d.fsKey = gFragment.key;
    d.tests = r[0x104] & 1;
#if GAME_HUD_CHANGE // (see its hud.cpp)
    extern void hudChange(Draw&); hudChange(d);
#endif
    devDraw(d);
}
#ifndef GAME_MAIN_SHOWN
#define GAME_MAIN_SHOWN 0
#endif
void rShown(u32 from, int screen) { if (GAME_MAIN_SHOWN && !screen) gMain = from >> 24 == 0x1F ? from - 0x7000000 : from; } // (a game that does not fill its picture: where the upper screen is shown from)
void rFill(const u32* q) { if (!q[1]) { if (q[4] && (q[5] & 0xFFFFFF) == 0xFFFFFF) devClearDepth(); return; } if (!GAME_MAIN_SHOWN && !gMain) gMain = q[1] >> 24 == 0x1F ? q[1] - 0x7000000 : q[1]; if (q[1] == gMain || q[1] == gMain + 0x7000000) devClear(q[2]); }
void rTransfer(const u32* q) { // (addresses are physical) 3: the size of what comes, 4: before it is made smaller, 5: bit 5 in tiles as they are, 24 and 25 half as wide, half as high
    if (!(q[5] & 0x20)) return; u32 from = q[1], to = q[2], w = q[4] & 0xFFFF, h = q[4] >> 16, k = q[5] >> 24 & 3; if (k) w /= 2; if (k == 2) h /= 2;
    if (q[5] >> 8 & 0x77) { static bool said; if (!said) printf("a copy in another format: %x\n", q[5]); said = true; }
    if (from == gMain) { Off& o = off(to, w, h); devCopy(-1, o.id, 480.f / 512 * w / o.w, (float)h / o.h); o.good = true; o.stamp = gTouch; return; }
    for (size_t i = 0; i < gOff.size(); i++) if (gOff[i].good && gOff[i].at == from) { int id = gOff[i].id; Off& o = off(to, w, h); if (o.id == id) return; devCopy(id, o.id, 1, (float)h / o.h); o.good = true; o.stamp = gTouch; return; }
}
void rCopy(const u32*) {}
