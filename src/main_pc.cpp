#ifndef __vita__
// On a PC, for looking at the program with no console: no picture; the GPU's work is listed or kept in a file.
#include "ctr.h"
#include "pica.h"
#include <cstdlib>
#include <unistd.h>
#include <time.h>
extern u64 gRead; extern u32 gPad;
void rDraw(bool) {} void rFill(const u32*) {} void rTransfer(const u32*) {} void rCopy(const u32*) {}
static int gFrame, gStop = 300, gDumpAt = -1; static FILE* gDump; static u64 gHash; static u32 gLists, gBytes, gKinds[8];
static u64 hash(u64 h, const void* p, size_t n) { const u8* b = (const u8*)p; while (n--) h = (h ^ *b++) * 0x100000001b3ull; return h; }
void keepState() {
        if (getenv("CTR_STATE")) { FILE* f = fopen(getenv("CTR_STATE"), "wb"); const Region all[] = {gProgram, gData, gHeap, gLinear, gVram, gShared, {gTls.at - 0x82000, 0xA0000}, {gStackTop - 0x100000, 0x100000}};
            for (const Region& r : all) { u32 h[2] = {(u32)(uintptr_t)r.at, r.size}; fwrite(h, 4, 2, f); fwrite(r.at, 1, r.size, f); } fclose(f); }
}
void gpuCommand(const u32* c) {
    u32 k = c[0] & 0xFF; if (k < 8) gKinds[k]++;
    if (gDump) fwrite(c, 4, 8, gDump);
    if (gDump) { u32 m[3] = {toPhysical((void*)(uintptr_t)c[1]), toPhysical((void*)(uintptr_t)c[2]), 0}; fwrite(m, 4, 3, gDump); }
    if (k == 1) picaRun((const u32*)(uintptr_t)c[1], c[2] / 4);
    if (k == 0) { u8* to = (u8*)(uintptr_t)c[2]; memmove(to, (void*)(uintptr_t)c[1], c[3]); gspInterrupt(6); }
    else if (k == 1) { gLists++; gBytes += c[2]; gHash = hash(gHash, (void*)(uintptr_t)c[1], c[2]); if (gDump) fwrite((void*)(uintptr_t)c[1], 1, c[2], gDump); gspInterrupt(5); }
    else if (k == 2) { bool two = c[1] && c[4]; if (c[1] && !two) gspInterrupt(0); if (c[4]) gspInterrupt(two ? 0 : 1); }
    else if (k == 3 || k == 4) gspInterrupt(4);
}
static int gMonkey; extern s16 gPadX, gPadY; extern bool gTouch; extern u16 gTouchX, gTouchY;
static void monkey() { // plays, always alike
    static u32 r = 1; if (!gMonkey || gFrame < 400) return; if (gFrame == 400) r = gMonkey;
    if (gFrame % 12 == 0) { r = r * 1103515245 + 12345; u32 q = r >> 16 & 31; static const u32 k[32] = {1,1,1,1,1,1,1,1,1,8,8,2,0x800,0x400,0x100,0x200,0x10,0x20,0x40,0x80,1,1,0x80,0x10,0,0,0,0,1,1,1,0x80};
        gPad = k[q]; r = r * 1103515245 + 12345; int d = r >> 16 & 15; gPadX = d == 1 ? 150 : d == 2 ? -150 : 0; gPadY = d >= 3 && d < 9 ? 150 : d == 9 ? -150 : 0;
        r = r * 1103515245 + 12345; gTouch = (r >> 16 & 15) == 0; gTouchX = (r >> 20) % 320; gTouchY = (r >> 12) % 240; }
    if (gFrame % 12 == 6) { gPad = 0; gTouch = false; }
}
void gpuSwap(int, const u32*) {}
void gpuVblank() {
    if (gLists) { printf("%4d: %u lists %u bytes %016llx read %llu\n", gFrame, gLists, gBytes, (unsigned long long)gHash, (unsigned long long)gRead); fflush(stdout); }
    gLists = gBytes = 0; gHash = 0xcbf29ce484222325ull; gFrame++; monkey();
    static int kept; if (gDump && ++kept == 2) { fclose(gDump); gDump = nullptr; kept = 0; } // (a frame is two of these)
    if (gDumpAt > 0 && gFrame % gDumpAt == 0) { { char n[32]; snprintf(n, sizeof n, "frame%d.bin", gFrame); gDump = fopen(n, "wb"); } fwrite(gLinear.at, 1, gLinear.size, gDump); fwrite(gVram.at, 1, gVram.size, gDump); fwrite(&gPica, 1, sizeof gPica, gDump); }
    if (gFrame >= gStop) {
        keepState(); fflush(stdout); _exit(0); }
}
#include <signal.h>
#include <ucontext.h>
void backtrace(u32* r);
static u32 old(u32 a) { if (a - (u32)(uintptr_t)gProgram.at < 0x3F9000) return a - (u32)(uintptr_t)gProgram.at + 0x100000; if (a - (u32)(uintptr_t)gData.at < gData.size) return a - (u32)(uintptr_t)gData.at + 0x4F9000; return a; }
static void fault(int, siginfo_t* i, void* c) {
    auto& m = ((ucontext_t*)c)->uc_mcontext; u32* r = (u32*)&m.arm_r0;
    printf("fault: pc %06x lr %06x at %08x\n", old(m.arm_pc), old(m.arm_lr), (u32)(uintptr_t)i->si_addr);
    for (int k = 0; k < 14; k++) printf(" r%d %08x(%06x)", k, r[k], old(r[k])); printf("\n"); fflush(stdout);
    u32 f[11] = {}; f[10] = m.arm_sp; if (m.arm_sp) backtrace(f); fflush(stdout); _exit(9);
}
u64 hostTicks(u64 t) { return t; }
void hostIdle(u64) {}
void hostInput() {}
void gpuTouched(const void*, u32) {}
void hostEnd(int why) { fflush(stdout); _exit(why); }
void hostClear(void* p, u32 n) { __builtin___clear_cache((char*)p, (char*)p + n); }
int main(int n, char** v) {
    setvbuf(stdout, nullptr, _IOFBF, 65536);
    for (int i = 2; i < n; i++) { if (!strcmp(v[i], "-t")) gTrace++; else if (!strcmp(v[i], "-n")) gStop = atoi(v[++i]); else if (!strcmp(v[i], "-m")) gMonkey = atoi(v[++i]); else if (!strcmp(v[i], "-d")) gDumpAt = atoi(v[++i]); }
    if (!memoryInit() || !programLoad(v[1])) return 1;
    struct sigaction a = {}; a.sa_sigaction = fault; a.sa_flags = SA_SIGINFO | SA_ONSTACK; sigaction(SIGSEGV, &a, nullptr); sigaction(SIGILL, &a, nullptr); sigaction(SIGBUS, &a, nullptr);
    fflush(stdout); kernelRun();
}
#endif
