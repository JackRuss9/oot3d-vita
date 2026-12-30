#include "ctr.h"
#ifdef __vita__
#include <psp2/kernel/sysmem.h>
#define CTR_MOVED 1
#else
#include <sys/mman.h>
#endif
Region gProgram, gData, gHeap, gLinear, gVram, gDsp, gShared, gTls, gMod;
u8 *gStackTop, *gConfigPage, *gStubs; u8* gSharedPage;
#ifndef __vita__
#ifdef CTR_MOVED // everything elsewhere, as on the Vita
static u8* get(u32 at, u32 size) { static u32 next = 0x81000000; u32 a = next; next += (size + (at == 0x004F9000 ? 0x300000 : 0) + 0x1FFFFFF) & ~0xFFFFFF; if (at == 0x004F9000) a += 0x123000;
    void* p = mmap((void*)(uintptr_t)a, size, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0); return p == MAP_FAILED ? nullptr : (u8*)p; }
#else
static u8* get(u32 at, u32 size) { void* p = mmap((void*)(uintptr_t)at, size, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0); return p == MAP_FAILED ? nullptr : (u8*)p; }
#endif
#endif
int gCodeBlock; static const u32 kHeap = 0x02400000; // (the program asks for 0x2034000)
bool memoryInit() {
#ifdef __vita__
    // All but the program's instructions in one block; what the program knows by its first byte begins at one of 16 MB.
    void* p = nullptr; const u32 M = 0x100000, all = 113 * M;
    gCodeBlock = sceKernelAllocMemBlockForVM("program", 6 * M);
    if (gCodeBlock < 0 || sceKernelGetMemBlockBase(gCodeBlock, &p) < 0) { printf("memory for the program: %08x\n", gCodeBlock); return false; }
    gProgram = {(u8*)p, 0x003F9000}; gStubs = gProgram.at + 0x3F9000; gMod = {gProgram.at + 0x4C7000, 0x6B000}; // (as far from the program as it has to be)
    int o = sceKernelOpenVMDomain(); if (o < 0) printf("domain: %08x\n", o);
    int b = sceKernelAllocMemBlock("console", SCE_KERNEL_MEMBLOCK_TYPE_USER_RW, all, nullptr);
    if (b < 0 || sceKernelGetMemBlockBase(b, &p) < 0) { printf("memory for the console: %08x\n", b); return false; }
    u8* q = (u8*)(((uintptr_t)p + 0xFFFFFF) & ~0xFFFFFFu); // (up to 16 MB of it are left over: heads and tails below)
    memset(p, 0, all);
    gLinear = {q, 32 * M}; gHeap = {q + 32 * M, kHeap}; gVram = {q + 80 * M, 6 * M}; gShared = {q + 96 * M, 0x10000};
    u8* r = q + 70 * M; static_assert(kHeap <= 38 * 0x100000); gData = {r, 0xCE000}; gStackTop = r + 2 * M; u8* t = r + 2 * M; const bool s = true;
#else
    #ifdef CTR_MOVED
    gProgram = {get(0x00100000, 0x00600000), 0x00400000}; gData = {get(0x004F9000, 0x000CE000), 0x000CE000}; gStubs = gProgram.at + 0x3F9000; gMod = {gProgram.at + 0x4C7000, 0x6B000};
#else
    gProgram = {get(0x00100000, 0x003F9000), 0x003F9000}; gStubs = get(0x00640000, 0x10000); gMod = {get(0x005C7000, 0x6B000), 0x6B000}; gData = {get(0x004F9000, 0x000CE000), 0x000CE000};
#endif
    gHeap = {get(0x08000000, kHeap), kHeap};
    u8* s = get(0x0FF00000, 0x00100000); gStackTop = s + 0x100000; // (more than the program asks for)
    gShared = {get(0x10000000, 0x00010000), 0x00010000};
    gLinear = {get(0x14000000, 0x02000000), 0x02000000};
    gVram = {get(0x1F000000, 0x00600000), 0x00600000};
    u8* t = get(0x1FF00000, 0x000A0000);
#endif
    gDsp = {t, 0x80000}; gConfigPage = t + 0x80000; gSharedPage = t + 0x81000; gTls = {t + 0x82000, 0x10000};
    if (!gProgram.at || !gHeap.at || !s || !gShared.at || !gLinear.at || !gVram.at || !t) { perror("memory"); return false; }
    *(u32*)(gConfigPage + 0x00) = 0x02270000;      // the kernel's version
    *(u32*)(gConfigPage + 0x10) = 1;               // (a console on sale)
    *(u8*)(gConfigPage + 0x14) = 1;
    *(u32*)(gConfigPage + 0x40) = 0x04000000;      // the application's memory
    *(u32*)(gConfigPage + 0x60) = 0x02270000; *(u32*)(gConfigPage + 0x64) = 0;
    *(u8*)(gSharedPage + 4) = 1;                   // running on hardware
    return true;
}
u8* physical(u32 a) {
    if (a >= 0x18000000 && a < 0x18600000) return gVram.at + (a - 0x18000000);
    if (a >= 0x20000000 && a < 0x20000000 + gLinear.size) return gLinear.at + (a - 0x20000000);
    if (a >= 0x1FF00000 && a < 0x1FF80000) return gDsp.at + (a - 0x1FF00000);
    return nullptr;
}
u32 toPhysical(const void* q) {
    const u8* p = (const u8*)q;
    if (p >= gVram.at && p < gVram.at + gVram.size) return 0x18000000 + (u32)(p - gVram.at);
    if (p >= gLinear.at && p < gLinear.at + gLinear.size) return 0x20000000 + (u32)(p - gLinear.at);
    return 0;
}
