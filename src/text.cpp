#include "text.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cmath>
#include <algorithm>
bool gTextHd;
struct Letter { s16 x, y; u16 w, h, advance, none; u32 at; }; static u8* gFont; static u32 gLetters;
bool textLoad(const char* file) {
    FILE* f = fopen(file, "rb"); if (!f) return false; fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET); gFont = (u8*)malloc(n); bool ok = n > 8 && fread(gFont, 1, n, f) == (size_t)n && !memcmp(gFont, "TXT1", 4); fclose(f);
    if (ok) { memcpy(&gLetters, gFont + 4, 4); ok = gLetters == 224 && 8 + gLetters * sizeof(Letter) < (size_t)n; } if (!ok) { free(gFont); gFont = nullptr; } return ok;
}
static const u32 CW = 16, CH = 18, K = 4, S = 256 * K; static const float kCap = 60; // a cell; how much larger; the font's capitals
struct Edge { float x0, y0, x1, y1; bool any, full; };
static Edge edge(const u8* a, u32 cell) { // where a letter begins and ends, by how much of its outer pixels is covered
    const u8* p = a + cell / 16 * CH * 256 + cell % 16 * CW; u8 c[CW] = {}, r[CH] = {}; int n = 0; for (u32 y = 0; y < CH; y++) for (u32 x = 0; x < CW; x++) { u8 v = p[y * 256 + x]; c[x] = std::max(c[x], v); r[y] = std::max(r[y], v); n += v > 0; }
    Edge e = {0, 0, 0, 0, false, n > 250}; auto ends = [](const u8* v, int m, float& lo, float& hi) { int i = 0, j = m - 1; while (i < m && v[i] < 2) i++; if (i == m) return false; while (v[j] < 2) j--; lo = i + 1 - v[i] / 15.f; hi = j + v[j] / 15.f; return true; }; e.any = ends(c, CW, e.x0, e.x1) && ends(r, CH, e.y0, e.y1); return e;
}
const u8* textAtlas(const u8* t, u32 w, u32 h, u32 format) {
    if (!gFont || format != 11 || w != 256 || h != 256) return nullptr; static u8 mx[64], my[64]; for (int i = 0; i < 64; i++) { mx[i] = (i & 1) | (i >> 1 & 2) | (i >> 2 & 4); my[i] = (i >> 1 & 1) | (i >> 2 & 2) | (i >> 3 & 4); }
    static u8 a[256 * 256]; const u8* p = t; for (u32 ty = 0; ty < 256; ty += 8) for (u32 tx = 0; tx < 256; tx += 8, p += 32) for (int i = 0; i < 64; i++) a[(ty + my[i]) * 256 + tx + mx[i]] = i & 1 ? p[i >> 1] >> 4 : p[i >> 1] & 15;
    const Edge H = edge(a, 'H' - 32), I = edge(a, 'I' - 32), dot = edge(a, '.' - 32); // is it the one: a space, a box for what is missing, and three letters
    if (edge(a, 0).any || !edge(a, 0x7F - 32).full || !H.any || !I.any || !dot.any || H.y1 - H.y0 < 7 || fabsf(H.y1 - I.y1) > .5f || fabsf(H.y1 - dot.y1) > 1 || I.x1 - I.x0 > 4) return nullptr;
    static u8* o; if (!o) o = (u8*)malloc(S * S); if (!o) return nullptr; static u8 cell[CH * K][CW * K]; memset(o, 0, S * S); const float down = H.y1 * K, size = (H.y1 - H.y0) * K / kCap; const Letter* L = (const Letter*)(gFont + 8); const u8* data = gFont + 8 + gLetters * sizeof(Letter);
    for (u32 c = 0; c < 192; c++) { // (Latin-1 without its second row of controls)
        const Letter& l = L[c < 96 ? c : c + 32]; const Edge e = edge(a, c); if (!e.any) continue; memset(cell, 0, sizeof cell); const bool own = l.w && !e.full;
        if (own) {
            const float wide = l.w * size, wish = (e.x1 - e.x0) * K, sx = size * std::min(1.35f, std::max(.87f, wish / wide)), x0 = (e.x0 + e.x1) * K / 2 - l.w * sx / 2, y0 = down + l.y * size; const u8* g = data + l.at;
            for (int y = std::max(0, (int)y0); y < (int)(CH * K) && y < y0 + l.h * size; y++) for (int x = std::max(0, (int)x0); x < (int)(CW * K) && x < x0 + l.w * sx; x++) {
                u32 sum = 0; for (int k = 0; k < 16; k++) { int u = (int)floorf((x + (k & 3) * .25f + .125f - x0) / sx), v = (int)floorf((y + (k >> 2) * .25f + .125f - y0) / size); if (u >= 0 && v >= 0 && u < l.w && v < l.h) sum += g[v * l.w + u]; } cell[y][x] = (u8)(sum / 16); }
        } else { const u8* q = a + c / 16 * CH * 256 + c % 16 * CW; for (u32 y = 0; y < CH * K; y++) for (u32 x = 0; x < CW * K; x++) cell[y][x] = q[y / K * 256 + x / K] * 17; } // (one that the font has not)
        const u32 X = c % 16 * CW * K, Y = c / 16 * CH * K; for (u32 y = 0; y < CH * K; y++) for (u32 x = 0; x < CW * K; x++) if (u8 v = cell[y][x]) { u32 i = X + x, j = Y + y, b = (i & 1) | (j & 1) << 1 | (i & 2) << 1 | (j & 2) << 2 | (i & 4) << 2 | (j & 4) << 3; o[((j >> 3) * (S / 8) + (i >> 3)) * 64 + b] = v; }
    }
    return o;
}
void textPut(u32* o, int w, int h, const char* s, float x, float line, float size, u32 color, int edge) {
    if (!gFont) return; const Letter* L = (const Letter*)(gFont + 8); const u8* data = gFont + 8 + gLetters * sizeof(Letter); const float k = size / kCap; float all = 0; for (const char* c = s; *c; c++) all += L[(u8)*c - 32].advance * k; x -= all / 2;
    u8* a = (u8*)calloc(w * h, 1); if (!a) return;
    for (const char* c = s; *c; c++) { const Letter& l = L[(u8)*c - 32]; const float x0 = x + l.x * k, y0 = line + l.y * k; for (int j = std::max(0, (int)y0); j < h && j < y0 + l.h * k; j++) for (int i = std::max(0, (int)x0); i < w && i < x0 + l.w * k; i++) { u32 sum = 0; for (int q = 0; q < 16; q++) { int u = (int)floorf((i + (q & 3) * .25f + .125f - x0) / k), v = (int)floorf((j + (q >> 2) * .25f + .125f - y0) / k); if (u >= 0 && v >= 0 && u < l.w && v < l.h) sum += data[l.at + v * l.w + u]; } a[j * w + i] = std::max(a[j * w + i], (u8)(sum / 16)); } x += l.advance * k; }
    for (int j = 0; j < h; j++) for (int i = 0; i < w; i++) {
        u32 dark = 0; for (int v = -edge; v <= edge; v++) for (int u = -edge; u <= edge; u++) if (u * u + v * v <= edge * edge + 1 && i + u >= 0 && i + u < w && j + v >= 0 && j + v < h) dark = std::max<u32>(dark, a[(j + v) * w + i + u]);
        const u32 t = a[j * w + i], was = o[j * w + i], under = was >> 24, cover = std::max(dark, under); if (!cover) continue; u32 r = 0; for (int c = 0; c < 24; c += 8) { u32 b = (was >> c & 255) * (255 - dark) / 255; b = (b * (255 - t) + (color >> c & 255) * t) / 255; r |= b << c; } o[j * w + i] = r | cover << 24; }
    free(a);
}
