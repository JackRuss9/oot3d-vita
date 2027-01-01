#include "vs.h"
#include <cstring>
#include <cmath>
typedef float V[4];
static const PicaShader* P; static const u32* R; static int gPlaceOf[4], gPlacePart[4];
void vsBegin(const PicaShader& p, const u32* r) {
    P = &p; R = r; for (int i = 0; i < 4; i++) gPlaceOf[i] = -1, gPlacePart[i] = 0; int o = 0, m = r[0x4F] & 7;
    for (int i = 0; i < 16 && o < m; i++) if (r[0x2BD] >> i & 1) { for (int k = 0; k < 4; k++) { const u32 q = r[0x50 + o] >> (8 * k) & 31; if (q < 4) gPlaceOf[q] = i, gPlacePart[q] = k; } o++; }
}
u32 gVsRead[3]; // which constants it has looked at
struct Run {
    V v[16], t[16], o[16]; const float (*c)[4]; int a[3] = {}; bool cc[2] = {}; int left = 4000; bool ended = false;
    void src(float* q, u32 reg, u32 idx, u32 desc, int which) {
        static const int neg[3] = {4, 13, 22}, sel[3] = {5, 14, 23}; const float* s; if (reg < 16) s = v[reg]; else if (reg < 32) s = t[reg - 16]; else { int k = (int)reg - 32 + (idx ? a[idx - 1] : 0); static const V none = {}; if (k >= 0 && k < 96) { s = c[k]; gVsRead[k >> 5] |= 1u << (k & 31); } else s = none; }
        const bool n = desc >> neg[which] & 1; for (int i = 0; i < 4; i++) { const float x = s[desc >> (sel[which] + 6 - 2 * i) & 3]; q[i] = n ? -x : x; }
    }
    void set(u32 dest, u32 desc, const float* q) { float* w = dest < 16 ? o[dest] : t[dest - 16]; for (int i = 0; i < 4; i++) if (desc >> (3 - i) & 1) w[i] = q[i]; }
    bool cond(u32 w) const { const bool x = cc[0] == bool(w >> 25 & 1), y = cc[1] == bool(w >> 24 & 1); switch (w >> 22 & 3) { case 0: return x || y; case 1: return x && y; case 2: return x; default: return y; } }
    static bool than(u32 k, float x, float y) { switch (k) { case 0: return x == y; case 1: return x != y; case 2: return x < y; case 3: return x <= y; case 4: return x > y; case 5: return x >= y; } return true; }
    void block(u32 pc, u32 end, int depth) {
        while (pc < end && pc < 512 && !ended) {
            if (--left < 0 || depth > 30) { ended = true; return; } const u32 w = P->code[pc], op = w >> 26, dest = w >> 21 & 31, idx = w >> 19 & 3, d = P->swizzle[w & 127], num = w & 255, to = w >> 10 & 0xFFF; const bool flag = R[0x2B0] >> (w >> 22 & 15) & 1; V x, y, q;
            if (op < 0x20 || (op & 0x3E) == 0x2E) { const bool inv = op >= 0x18 && op <= 0x1B; src(x, inv ? w >> 14 & 31 : w >> 12 & 127, inv ? 0 : idx, d, 0); src(y, inv ? w >> 7 & 127 : w >> 7 & 31, inv ? idx : 0, d, 1); }
            auto all = [&](float s) { q[0] = q[1] = q[2] = q[3] = s; set(dest, d, q); };
            switch (op) {
            case 0x00: for (int i = 0; i < 4; i++) q[i] = x[i] + y[i]; set(dest, d, q); break;
            case 0x01: all(x[0] * y[0] + x[1] * y[1] + x[2] * y[2]); break;
            case 0x02: all(x[0] * y[0] + x[1] * y[1] + x[2] * y[2] + x[3] * y[3]); break;
            case 0x03: case 0x18: all(x[0] * y[0] + x[1] * y[1] + x[2] * y[2] + y[3]); break;
            case 0x04: case 0x19: q[0] = 1; q[1] = x[1] * y[1]; q[2] = x[2]; q[3] = y[3]; set(dest, d, q); break;
            case 0x05: all(exp2f(x[0])); break; case 0x06: all(log2f(x[0])); break;
            case 0x07: q[0] = fmaxf(x[0], 0); q[1] = fminf(fmaxf(x[1], -127.9961f), 127.9961f); q[2] = 0; q[3] = fmaxf(x[3], 0); set(dest, d, q); cc[0] = x[0] > 0; cc[1] = x[3] > 0; break;
            case 0x08: for (int i = 0; i < 4; i++) q[i] = x[i] * y[i]; set(dest, d, q); break;
            case 0x09: case 0x1A: for (int i = 0; i < 4; i++) q[i] = x[i] >= y[i]; set(dest, d, q); break;
            case 0x0A: case 0x1B: for (int i = 0; i < 4; i++) q[i] = x[i] < y[i]; set(dest, d, q); break;
            case 0x0B: for (int i = 0; i < 4; i++) q[i] = floorf(x[i]); set(dest, d, q); break;
            case 0x0C: for (int i = 0; i < 4; i++) q[i] = fmaxf(x[i], y[i]); set(dest, d, q); break;
            case 0x0D: for (int i = 0; i < 4; i++) q[i] = fminf(x[i], y[i]); set(dest, d, q); break;
            case 0x0E: all(fabsf(x[0]) > 1e-18f ? 1 / x[0] : 1e18f); break; case 0x0F: all(1 / sqrtf(fmaxf(x[0], 1e-30f))); break;
            case 0x12: if (d & 8) a[0] = (int)x[0]; if (d & 4) a[1] = (int)x[1]; break;
            case 0x13: set(dest, d, x); break; case 0x21: break; case 0x22: ended = true; return;
            case 0x24: block(to, to + num, depth + 1); break;
            case 0x26: if (flag) block(to, to + num, depth + 1); break;
            case 0x25: if (cond(w)) block(to, to + num, depth + 1); break;
            case 0x27: if (flag) block(pc + 1, to, depth + 1); else block(to, to + num, depth + 1); pc = to + num; continue;
            case 0x28: if (cond(w)) block(pc + 1, to, depth + 1); else block(to, to + num, depth + 1); pc = to + num; continue;
            case 0x29: { const u32 k = R[0x2B1 + (w >> 22 & 3)]; a[2] = k >> 8 & 255; for (u32 i = 0; i <= (k & 255) && !ended; i++) { block(pc + 1, to + 1, depth + 1); a[2] += k >> 16 & 255; } pc = to + 1; continue; }
            case 0x2C: if (cond(w)) { pc = to; continue; } break;
            case 0x2D: if (flag == !(num & 1)) { pc = to; continue; } break;
            case 0x2E: case 0x2F: cc[0] = than(w >> 24 & 7, x[0], y[0]); cc[1] = than(w >> 21 & 7, x[1], y[1]); break;
            default: if (op >= 0x30) { const bool i3 = op < 0x38; const u32 dd = P->swizzle[w & 31], ix = w >> 22 & 3; V z; src(x, w >> 17 & 31, 0, dd, 0); src(y, i3 ? w >> 12 & 31 : w >> 10 & 127, i3 ? 0 : ix, dd, 1); src(z, i3 ? w >> 5 & 127 : w >> 5 & 31, i3 ? ix : 0, dd, 2); for (int i = 0; i < 4; i++) q[i] = x[i] * y[i] + z[i]; set(w >> 24 & 31, dd, q); }
            }
            pc++;
        }
    }
};
bool vsCorner(const Draw& d, u32 index, float* xyzw) {
    static Run r; r = Run(); memset(r.v, 0, sizeof r.v); memset(r.t, 0, sizeof r.t); memset(r.o, 0, sizeof r.o); for (int i = 0; i < 16; i++) r.v[i][3] = r.t[i][3] = r.o[i][3] = 1; r.c = d.c; u32 have = 0;
    for (int i = 0; i < d.attributes; i++) { const Attribute& a = d.attribute[i]; const Stream& s = d.stream[a.stream]; const u8* p = s.at + index * s.stride + a.offset; have |= 1u << a.reg; for (int k = 0; k < a.count; k++) { float x; if (a.type == 3) memcpy(&x, p + k * 4, 4); else if (a.type == 2) { s16 z; memcpy(&z, p + k * 2, 2); x = z; } else x = a.type ? (float)p[k] : (float)(signed char)p[k]; r.v[a.reg][k] = x; } }
    const u32 n = (R[0x242] & 15) + 1; for (u32 a = 0; a < n && a < 12; a++) { const u32 reg = (a < 8 ? R[0x2BB] >> (4 * a) : R[0x2BC] >> (4 * (a - 8))) & 15; if (!(have >> reg & 1)) { memcpy(r.v[reg], d.fixed[a], 16); have |= 1u << reg; } }
    r.block(R[0x2BA] & 0x1FF, 512, 0); for (int i = 0; i < 4; i++) xyzw[i] = gPlaceOf[i] < 0 ? (i == 3 ? 1.f : 0.f) : r.o[gPlaceOf[i]][gPlacePart[i]]; return xyzw[3] > 1e-6f;
}
