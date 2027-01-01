// A frame kept by the PC's program (-d): the memory it begins with and the GPU's work.
#pragma once
#include "../src/pica.h"
#include <cstdio>
#include <cstdlib>
#include <cstdarg>
#include <cstring>
#include <vector>
static u8* gL = (u8*)malloc(0x2000000 + 64); static u8* gV = (u8*)malloc(0x600000 + 64);
u8* physical(u32 a) { if (a >= 0x18000000 && a < 0x18600000) return gV + (a - 0x18000000); if (a >= 0x20000000 && a < 0x22000000) return gL + (a - 0x20000000); return nullptr; }
void rScreenDone(int) __attribute__((weak));
static bool replay(const char* path) {
    FILE* f = fopen(path, "rb"); if (!f) return false;
    if (fread(gL, 1, 0x2000000, f) != 0x2000000 || fread(gV, 1, 0x600000, f) != 0x600000 || fread(&gPica, 1, sizeof gPica, f) != sizeof gPica) return false;
    gPica.lutDirty = ~0u; gPica.fogDirty = true; gPica.vs.dirty = gPica.gs.dirty = true;
    u32 c[11];
    while (fread(c, 4, 11, f) == 11) {
        u32 k = c[0] & 0xFF, a = c[8], b = c[9];
        if (k == 1) { std::vector<u32> w(c[2] / 4); if (fread(w.data(), 4, w.size(), f) != w.size()) break; picaRun(w.data(), (u32)w.size()); }
        else if (k == 0) { u8 *x = physical(a), *y = physical(b); if (x && y) memmove(y, x, c[3]); }
        else if (k == 2) { u32 q[8]; memcpy(q, c, 32); q[1] = a; rFill(q); }
        else if (k == 3 && !(c[5] & 0x20) && rScreenDone) rScreenDone((c[4] >> 16) == 320 ? 1 : 0);
        else if (k == 3 || k == 4) { u32 q[8]; memcpy(q, c, 32); q[1] = a; q[2] = b; (k == 3 ? rTransfer : rCopy)(q); }
    }
    fclose(f); return true;
}
