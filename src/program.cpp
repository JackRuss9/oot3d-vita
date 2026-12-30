// The program out of the player's own cartridge image, made ready to run here.
#include "ctr.h"
#include <vector>
std::vector<Hook> gHooks; static u32* gStubNext;
u32 gEntry, gStackSize; u64 gRomfs, gRomfsSize; const char* gRom;
extern "C" void ctrSvcEntry();
extern "C" u8* ctrTls;
enum FixKind { LINEAR_SIZE, LINEAR_LESS, LINEAR_FROM, LINEAR_TO, LINEAR_PHYS, VRAM_LESS, VRAM_END, VRAM_PHYS, VRAM, HEAP, SHARED, VRAM_WORD, CONFIG_WORD };
struct Fix { u32 at; FixKind kind; };
#include "table_eur.inc"
static const u32 kBase = 0x100000, kData = 0x4F9000, kEnd = 0x5C6608; // (this program's)
u8* place(u32 a) { return a < kData ? gProgram.at + (a - kBase) : gData.at + (a - kData); }
static bool relocate() {
    u32 a = kBase - 4, n = 0;
    for (const u8* t = kTable; t < kTable + sizeof(kTable);) {
        u32 d = *t++; if (d == 255) { d = t[0] | t[1] << 8; t += 2; }
        a += d * 4; if (d == 65535) continue;
        u32* w = (u32*)place(a); if (*w < kBase || *w >= kEnd + 4) { printf("place %06x has %08x\n", a, *w); return false; }
        *w = (u32)(uintptr_t)place(*w); n++;
    }
    if (n != kPlaces) { printf("%u places\n", n); return false; }
    u32 L = (u32)(uintptr_t)gLinear.at, V = (u32)(uintptr_t)gVram.at, H = (u32)(uintptr_t)gHeap.at, S = (u32)(uintptr_t)gShared.at, C = (u32)(uintptr_t)gConfigPage;
    if ((L | V | H | S) & 0xFFFFFF) { printf("areas out of line\n"); return false; }
    for (const Fix& f : kFixes) {
        u32* w = (u32*)place(f.at); u32 v = 0;
        switch (f.kind) {
        case LINEAR_SIZE: v = gLinear.size; break; case LINEAR_LESS: v = 0 - L; break; case LINEAR_FROM: v = L; break; case LINEAR_TO: v = L + gLinear.size; break; case LINEAR_PHYS: v = 0x20000000 - L; break;
        case VRAM_LESS: v = 0 - V; break; case VRAM_END: v = 0x0F000000 - V; break; case VRAM_PHYS: v = 0x18000000 - V; break; case VRAM: v = V; break;
        case HEAP: v = H; break; case SHARED: v = S; break;
        case VRAM_WORD: *w += V - 0x1F000000; continue; case CONFIG_WORD: *w += C - 0x1FF80000; continue;
        }
        if ((*w & 0x0E000000) != 0x02000000) { printf("fix %06x: %08x\n", f.at, *w); return false; }
        *w = (*w & ~0xFFFu) | 0x400 | v >> 24;
    }
    return true;
}
static bool unpack(std::vector<u8>& c) { // the code's own packing: LZ from its end
    u32 n = (u32)c.size(), hdr, more; memcpy(&hdr, &c[n - 8], 4); memcpy(&more, &c[n - 4], 4);
    c.resize(n + more);
    s64 in = n - (hdr >> 24), out = n + more, end = n - (hdr & 0xFFFFFF);
    while (in > end) {
        u8 f = c[--in];
        for (int b = 0; b < 8 && in > end; b++, f <<= 1) {
            if (!(f & 0x80)) { c[--out] = c[--in]; continue; }
            in -= 2; u32 v = c[in] | c[in + 1] << 8, len = (v >> 12) + 3, d = (v & 0xFFF) + 3;
            while (len--) { if (out <= 0 || out - 1 + d >= c.size()) return false; out--; c[out] = c[out + d]; }
        }
    }
    return true;
}
static u32 branch(u32 cond, const u32* from, const u32* to) { return cond << 28 | 0x0A000000 | ((u32)(to - from - 2) & 0xFFFFFF); }
bool programLoad(const char* rom) {
    gRom = rom; FILE* f = fopen(rom, "rb"); if (!f) { printf("no %s\n", rom); return false; }
    u8 h[0x200]; u64 part = 0;
    if (fread(h, 1, 0x200, f) != 0x200) return false;
    if (!memcmp(h + 0x100, "NCSD", 4)) { part = (u64)*(u32*)(h + 0x120) * 0x200; fseeko(f, part, SEEK_SET); if (fread(h, 1, 0x200, f) != 0x200) return false; }
    if (memcmp(h + 0x100, "NCCH", 4)) { printf("not a 3DS program\n"); return false; }
    if (!(h[0x18F] & 4)) { printf("the image is encrypted\n"); return false; }
    u64 exefs = part + (u64)*(u32*)(h + 0x1A0) * 0x200; gRomfs = part + (u64)*(u32*)(h + 0x1B0) * 0x200 + 0x1000; gRomfsSize = (u64)*(u32*)(h + 0x1B4) * 0x200 - 0x1000;
    u8 x[0x400], e[0x200]; fseeko(f, part + 0x200, SEEK_SET); if (fread(x, 1, 0x400, f) != 0x400) return false;
    fseeko(f, exefs, SEEK_SET); if (fread(e, 1, 0x200, f) != 0x200) return false;
    std::vector<u8> c;
    for (int i = 0; i < 8; i++) if (!memcmp(e + i * 16, ".code", 6)) { u32 at = *(u32*)(e + i * 16 + 8), n = *(u32*)(e + i * 16 + 12); c.resize(n); fseeko(f, exefs + 0x200 + at, SEEK_SET); if (fread(c.data(), 1, n, f) != n) return false; }
    fclose(f);
    if (c.empty() || ((x[0x0D] & 1) && !unpack(c))) { printf("the code does not unpack\n"); return false; }
    u32 text = *(u32*)(x + 0x10), textSize = *(u32*)(x + 0x18), bss = *(u32*)(x + 0x3C); gStackSize = *(u32*)(x + 0x1C);
    if (text != 0x100000 || kData - kBase + *(u32*)(x + 0x38) + bss > kEnd - kBase || c.size() > kData - kBase + gData.size) { printf("the program does not fit: %x + %x\n", (u32)c.size(), bss); return false; }
    memcpy(gProgram.at, c.data(), kData - kBase); memcpy(gData.at, c.data() + (kData - kBase), c.size() - (kData - kBase));
    if (!relocate()) return false;
    u32* code = (u32*)gProgram.at; u32* stub = (u32*)gStubs; int calls = 0, tls = 0, barriers = 0;
    const u32 area = (u32)(uintptr_t)&ctrTls;
    for (u32 i = 0; i < textSize / 4; i++) {
        u32 w = code[i], cond = w >> 28; if (cond == 15) continue;
        if ((w & 0x0FFFFF00) == 0x0F000000 && (w & 0xFF) <= 0x3D && cond == 14) {
            u32* s = stub; code[i] = branch(cond, code + i, s);
            s[0] = 0xE92D5000; s[1] = 0xE300C000 | (w & 0xFF); s[2] = 0xE59FE008; s[3] = 0xE12FFF3E; s[4] = 0xE8BD5000; s[5] = branch(14, s + 5, code + i + 1); s[6] = (u32)(uintptr_t)&ctrSvcEntry;
            stub += 7; calls++;
        } else if ((w & 0x0FFF0FFF) == 0x0E1D0F70) {
            u32 r = w >> 12 & 15; u32* s = stub; code[i] = branch(cond, code + i, s);
            s[0] = 0xE3000000 | r << 12 | (area << 4 & 0xF0000) | (area & 0xFFF); s[1] = 0xE3400000 | r << 12 | (area >> 12 & 0xF0000) | (area >> 16 & 0xFFF); // movw, movt
            s[2] = 0xE5900000 | r << 16 | r << 12; s[3] = branch(14, s + 3, code + i + 1);
            stub += 4; tls++;
        } else if ((w & 0x0FFF0FFF) == 0x0E070FBA && cond == 14) { code[i] = 0xF57FF05B; barriers++; }  // dmb
        else if ((w & 0x0FFF0FFF) == 0x0E070F9A && cond == 14) { code[i] = 0xF57FF04B; barriers++; }   // dsb
        else if ((w & 0x0FFF0FFF) == 0x0E070F95 && cond == 14) { code[i] = 0xF57FF06F; barriers++; }   // isb
    }
    gStubNext = stub;
    for (size_t i = 0; i < gHooks.size(); i++) { // our own at the beginning of one of the program's functions
        u32* at = (u32*)place(gHooks[i].at); u32 w = *at; u32* s = gStubNext;
        if ((w & 0x0F000000) == 0x0A000000 || (w & 0x0F000000) == 0x0B000000 || (w & 0x000F0000) == 0x000F0000) { printf("no hook at %06x: %08x\n", gHooks[i].at, w); continue; }
        *at = branch(14, at, s); s[0] = 0xE92D5000; s[1] = 0xE300C000 | (0x100 + i); s[2] = 0xE59FE00C; s[3] = 0xE12FFF3E; s[4] = 0xE8BD5000; s[5] = w; s[6] = branch(14, s + 6, at + 1); s[7] = (u32)(uintptr_t)&ctrSvcEntry; gStubNext += 8;
    }
    hostClear(gProgram.at, gProgram.size); hostClear(gStubs, 0x7000);
    gEntry = (u32)(uintptr_t)gProgram.at;
    printf("program: %u bytes, %d calls, %d thread areas, %d barriers\n", (u32)c.size(), calls, tls, barriers);
    return true;
}
