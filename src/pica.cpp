#include "pica.h"
#include <cstring>
#include <cstdio>
Pica gPica;
static float bits(u32 v) { float f; memcpy(&f, &v, 4); return f; }
static float small(u32 v, int e, int m) {
    u32 s = v >> (e + m) & 1, x = v >> m & ((1u << e) - 1), f = v & ((1u << m) - 1), bias = (1u << (e - 1)) - 1;
    if (!x && !f) return bits(s << 31);
    if (x == (1u << e) - 1) return bits(s << 31 | 0x7F000000);
    return bits(s << 31 | (x + 127 - bias) << 23 | f << (23 - m));
}
float picaF24(u32 v) { return small(v, 7, 16); }
float picaF20(u32 v) { return small(v, 7, 12); }
float picaF16(u32 v) { return small(v, 5, 10); }
static void vec24(const u32* w, float* o) { o[3] = picaF24(w[0] >> 8); o[2] = picaF24((w[0] & 0xFF) << 16 | w[1] >> 16); o[1] = picaF24((w[1] & 0xFFFF) << 8 | w[2] >> 24); o[0] = picaF24(w[2] & 0xFFFFFF); }
static void shader(PicaShader& s, u32 reg, u32 v) { // reg from 0x280 or 0x2B0
    if (reg == 0x10) { s.floatAt = v; s.floatHave = 0; }
    else if (reg >= 0x11 && reg <= 0x18) {
        s.floatWords[s.floatHave++] = v; bool full = s.floatAt >> 31;
        if (s.floatHave == (full ? 4u : 3u)) {
            u32 i = s.floatAt & 0xFF; float o[4];
            if (full) for (int k = 0; k < 4; k++) o[3 - k] = bits(s.floatWords[k]); else vec24(s.floatWords, o);
            if (i < 96) memcpy(s.f[i], o, 16);
            s.floatAt++; s.floatHave = 0;
        }
    } else if (reg == 0x1B) s.codeAt = v & 0xFFF;
    else if (reg >= 0x1C && reg <= 0x23) { u32 i = s.codeAt++ & 511; if (s.code[i] != v) { s.code[i] = v; s.dirty = true; } }
    else if (reg == 0x25) s.swizzleAt = v & 0xFFF;
    else if (reg >= 0x26 && reg <= 0x2D) { u32 i = s.swizzleAt++ & 127; if (s.swizzle[i] != v) { s.swizzle[i] = v; s.dirty = true; } }
}
static u32 gLutAt;
static float gLoose[4096 * 4]; static u32 gLooseN; // (vertices that are in the list itself: drawn when something else comes)
static void loose() { const u32 each = ((gPica.r[0x242] & 15) + 1) * 4, n = gLooseN / each; gLooseN = 0; if (n >= 3) rDraw(false, gLoose, n); }
static void write(u32 reg, u32 v, u32 mask) {
    Pica& p = gPica; if (reg >= 0x300) return; if (gLooseN && (reg < 0x232 || reg > 0x235)) loose();
    static const u32 kMask[16] = {0, 0xFF, 0xFF00, 0xFFFF, 0xFF0000, 0xFF00FF, 0xFFFF00, 0xFFFFFF, 0xFF000000, 0xFF0000FF, 0xFF00FF00, 0xFF00FFFF, 0xFFFF0000, 0xFFFF00FF, 0xFFFFFF00, 0xFFFFFFFF};
    u32 m = kMask[mask]; v = p.r[reg] = (p.r[reg] & ~m) | (v & m);
    if (reg >= 0x2B0) { shader(p.vs, reg - 0x2B0, v); return; }
    if (reg >= 0x280) return; // (geometry programs are not made)
    if (reg >= 0x1C8 && reg <= 0x1CF) { u32 t = p.r[0x1C5] >> 8 & 31; if (t < 24) { if (p.lut[t][gLutAt] != v) { p.lut[t][gLutAt] = v; p.lutDirty |= 1u << t; } } gLutAt = (gLutAt + 1) & 255; return; }
    if (reg >= 0xE8 && reg <= 0xEF) { u32 i = p.r[0xE6]++ & 127; if (p.fog[i] != v) { p.fog[i] = v; p.fogDirty = true; } return; }
    switch (reg) {
    case 0x1C5: gLutAt = v & 255; break;
    case 0x22E: rDraw(false, nullptr, 0); break;
    case 0x22F: rDraw(true, nullptr, 0); break;
    case 0x232: p.fixedAt = v; p.fixedHave = 0; break;
    case 0x233: case 0x234: case 0x235:
        p.fixedWords[p.fixedHave++] = v;
        if (p.fixedHave == 3) { p.fixedHave = 0; u32 i = p.fixedAt & 15; if (i < 12) { vec24(p.fixedWords, p.fixed[i]); p.fixedAt++; } else if (i == 15) { // the vertices themselves, one attribute after another
            static float v[16]; vec24(p.fixedWords, v); if (gLooseN + 4 <= sizeof gLoose / 4) { memcpy(gLoose + gLooseN, v, 16); gLooseN += 4; } } }
        break;
    }
}
// many words for one register, as most of a list is: true, they are done
static bool burst(u32 reg, const u32* w, u32 n) { // w[0] is the first, the others follow after the header's place
    Pica& p = gPica;
    if (reg >= 0x2C1 && reg <= 0x2C8) { PicaShader& s = p.vs; if (s.floatHave) return false; const bool full = s.floatAt >> 31; const u32 k = full ? 4 : 3; if (n % k) return false;
        for (u32 j = 0; j < n; j += k, w += k) { const u32 i = s.floatAt++ & 0xFF; if (i >= 96) continue; if (full) { u32* o = (u32*)s.f[i]; o[3] = w[0]; o[2] = w[1]; o[1] = w[2]; o[0] = w[3]; } else vec24(w, s.f[i]); }
        p.r[reg] = w[-1]; return true; }
    if (reg >= 0x1C8 && reg <= 0x1CF) { const u32 t = p.r[0x1C5] >> 8 & 31; if (t < 24) { u32 at = gLutAt; u32* o = p.lut[t]; bool diff = false; for (u32 j = 0; j < n;) { const u32 k = n - j < 256 - at ? n - j : 256 - at; if (memcmp(o + at, w + j, k * 4)) { diff = true; memcpy(o + at, w + j, k * 4); } j += k; at = (at + k) & 255; } if (diff) p.lutDirty |= 1u << t; } gLutAt = (gLutAt + n) & 255; p.r[reg] = w[n - 1]; return true; }
    if (reg >= 0x2CC && reg <= 0x2D3) { PicaShader& s = p.vs; u32 diff = 0; for (u32 j = 0; j < n; j++) { u32& c = s.code[s.codeAt++ & 511]; diff |= c ^ w[j]; c = w[j]; } if (diff) s.dirty = true; p.r[reg] = w[n - 1]; return true; }
    if (reg >= 0x2D6 && reg <= 0x2DD) { PicaShader& s = p.vs; u32 diff = 0; for (u32 j = 0; j < n; j++) { u32& c = s.swizzle[s.swizzleAt++ & 127]; diff |= c ^ w[j]; c = w[j]; } if (diff) s.dirty = true; p.r[reg] = w[n - 1]; return true; }
    return false;
}
// what most of a list is: registers that only wait to be read until a draw comes
struct Plain { bool is[0x300]; u16 to[0x300]; Plain() { for (u32 i = 0; i < 0x300; i++) is[i] = !((i >= 0x280) || (i >= 0x1C5 && i <= 0x1CF) || (i >= 0xE8 && i <= 0xEF) || i == 0x22E || i == 0x22F || (i >= 0x232 && i <= 0x235) || (i >= 0x23A && i <= 0x23D)); for (u32 i = 0x300, e = 0x300; i--;) { if (!is[i]) e = i; to[i] = (u16)e; } } }; static const Plain kPlain; // (to: the first after it that is not)
static const u32 kMasks[16] = {0, 0xFF, 0xFF00, 0xFFFF, 0xFF0000, 0xFF00FF, 0xFFFF00, 0xFFFFFF, 0xFF000000, 0xFF0000FF, 0xFF00FF00, 0xFF00FFFF, 0xFFFF0000, 0xFFFF00FF, 0xFFFFFF00, 0xFFFFFFFF};
void picaRun(const u32* w, u32 n) { struct End { ~End() { if (gLooseN) loose(); } } end;
    Pica& p = gPica;
    for (u32 i = 0; i + 1 < n;) {
        u32 v = w[i], h = w[i + 1], reg = h & 0xFFFF, mask = h >> 16 & 15, more = h >> 20 & 0xFF; bool each = h >> 31;
        if (i + 2 + more > n) return;
        if (!gLooseN && reg < 0x300) { // (the quick ways)
            if (!more) { if (kPlain.is[reg]) { if (mask == 15) p.r[reg] = v; else { const u32 m = kMasks[mask]; p.r[reg] = (p.r[reg] & ~m) | (v & m); } i += 2; continue; } }
            else if (!each && mask == 15 && reg == 0x1C8 && gLutAt + more < 256) { const u32 t = gPica.r[0x1C5] >> 8 & 31; if (t < 24) { u32* o = gPica.lut[t] + gLutAt; if (o[0] != v || memcmp(o + 1, w + i + 2, more * 4)) { o[0] = v; memcpy(o + 1, w + i + 2, more * 4); gPica.lutDirty |= 1u << t; } } gLutAt = (gLutAt + more + 1) & 255; i += 2 + more; i = (i + 1) & ~1u; continue; }
            else if (each && mask == 15) {
                if (reg == 0x2C0) { PicaShader& s = p.vs; const u32 k = v >> 31 ? 4 : 3; if (more <= 8 && more % k == 0) { s.floatAt = v; s.floatHave = 0; p.r[reg] = v; if (burst(0x2C1, w + i + 2, more)) { i += 2 + more; i = (i + 1) & ~1u; continue; } } }
                else if (reg == 0x232 && more == 3 && v < 12) { vec24(w + i + 2, p.fixed[v]); p.fixedAt = v + 1; p.fixedHave = 0; p.r[0x232] = v; i += 6; i = (i + 1) & ~1u; continue; }
                else if (reg + more < kPlain.to[reg]) { { p.r[reg] = v; for (u32 k = 0; k < more; k++) p.r[reg + 1 + k] = w[i + 2 + k]; i += 2 + more; i = (i + 1) & ~1u; continue; } }
            }
        }
        if (more >= 2 && !each && mask == 15) { static u32 q[260]; q[0] = v; memcpy(q + 1, w + i + 2, more * 4); if (burst(reg, q, more + 1)) { i += 2 + more; i = (i + 1) & ~1u; continue; } }
        if (each && mask == 15 && reg >= 0x200 && reg + more < 0x228) { p.r[reg] = v; memcpy(p.r + reg + 1, w + i + 2, more * 4); i += 2 + more; i = (i + 1) & ~1u; continue; } // (they only wait to be read)
        write(reg, v, mask); u32 jump = reg;
        for (u32 k = 0; k < more; k++) { if (each) reg++; write(reg, w[i + 2 + k], mask); if ((reg & ~1u) == 0x23C) jump = reg; }
        if ((jump & ~1u) == 0x23C) { // on to another list: its place and size may come in the same writes
            u32 k = jump - 0x23C; const u32* to = (const u32*)physical(gPica.r[0x23A + k] << 3); if (!to) return; w = to; n = gPica.r[0x238 + k] * 2; i = 0; continue;
        }
        i += 2 + more; i = (i + 1) & ~1u;
    }
}
