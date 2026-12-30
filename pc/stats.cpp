#include "../src/pica.h"
#include "replay.h"
#include <map>
#include <set>
#include <string>
static u64 H(const void* p, size_t n, u64 h = 0xcbf29ce484222325ull) { const u8* b = (const u8*)p; while (n--) h = (h ^ *b++) * 0x100000001b3ull; return h; }
static std::map<std::string, int> S; static void add(const char* f, ...) { char b[200]; va_list a; va_start(a, f); vsnprintf(b, 200, f, a); va_end(a); S[b]++; }
void rDraw(bool ix) {
    u32* r = gPica.r;
    add("draws"); S["vertices"] += r[0x228];
    add("vs %016llx entry %x bool %x int %08x %08x", (unsigned long long)H(gPica.vs.code, 2048, H(gPica.vs.swizzle, 512)), r[0x2BA] & 0xFFFF, r[0x2B0] & 0xFFFF, r[0x2B1], r[0x2B2]);
    if (r[0x229] & 3) add("GEOMETRY");
    add("prim %x idx %d", r[0x25E] >> 8 & 3, ix); add("ixtype %d", r[0x227] >> 31);
    if (r[0x8F] & 1) add("light count %d cfg0 %08x cfg1 %08x lutin %08x abs %08x scale %08x perm %x", (r[0x1C2] & 7) + 1, r[0x1C3], r[0x1C4], r[0x1D1], r[0x1D0], r[0x1D2], r[0x1D9]);
    else add("no light");
    add("fog %x zflip %x", r[0xE0] & 7, r[0xE0] >> 16 & 1);
    add("units %x", r[0x80] & 0x1FFFF); u32 en = r[0x80]; if (en & 1) add("tex0 fmt %x type %d", r[0x8E] & 15, r[0x83] >> 28); if (en & 2) add("tex1 fmt %x", r[0x96] & 15); if (en & 4) add("tex2 fmt %x", r[0x9E] & 15);
    u32 t[24]; int k = 0; for (int b : {0xC0, 0xC8, 0xD0, 0xD8, 0xF0, 0xF8}) for (int i = 0; i < 5; i++) if (i != 3) t[k++] = r[b + i]; add("TEV %016llx", (unsigned long long)H(t, 96)); 
    add("alpha test %x", r[0x104] & 0x71); add("stencil %x", r[0x105] & 0x71); add("depth %x", r[0x107] & 0x1F71); add("color op %08x", r[0x100]); add("blend %08x", r[0x101]); add("logic %x", r[0x102]);
    add("cull %x", r[0x40] & 3); add("fb %x %x dim %x fmt %x %x", r[0x11D] * 8, r[0x11C] * 8, r[0x11E], r[0x117], r[0x116]); add("scissor %x", r[0x65] & 3); add("view %x %x at %x w %d", r[0x41], r[0x43], r[0x68], r[0x6D] & 1);
    for (int l = 0; l < 12; l++) if (r[0x205 + 3 * l] >> 28) add("stride %d", r[0x205 + 3 * l] >> 16 & 255);
    add("fmt %08x %08x", r[0x201], r[0x202]); add("w-buffer %d", r[0x6D] & 1); add("outmap n%d %x %x %x %x %x %x %x", r[0x4F] & 7, r[0x50], r[0x51], r[0x52], r[0x53], r[0x54], r[0x55], r[0x56]); add("polyoffset %x %x", r[0x4D], r[0x4E]);
}
void rFill(const u32* c) { add("fill %x-%x = %x, %x-%x = %x, %x", c[1], c[3], c[2], c[4], c[6], c[5], c[7]); }
void rTransfer(const u32* c) { add("transfer %x > %x %x %x %x", c[1], c[2], c[3], c[4], c[5]); }
void rCopy(const u32* c) { add("copy %x > %x %x %x %x %x", c[1], c[2], c[3], c[4], c[5], c[6]); }
int main(int n, char** v) { for (int i = 1; i < n; i++) replay(v[i]); std::string p; for (auto& x : S) printf("%6d %s\n", x.second, x.first.c_str()); }
