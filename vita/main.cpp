// On the console. First of all a measure: the program with no picture, as fast as it goes, and what each frame of it takes.
#include "../src/ctr.h"
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/kernel/sysmem.h>
#include <psp2/io/dirent.h>
#include <psp2/io/stat.h>
#include <psp2/io/fcntl.h>
#include <psp2/power.h>
#include <psp2/ctrl.h>
#include <cstdarg>
#include <cstdlib>
#include <string>
#include "debugScreen.h"
extern "C" { unsigned int _newlib_heap_size_user = 24 * 1024 * 1024; unsigned int sceUserMainThreadStackSize = 4 * 1024 * 1024; }
#define DIR "ux0:data/oot3d"
extern int gCodeBlock; extern u32 gPad, gCalls[64], gSwitches; extern s16 gPadX, gPadY; extern u64 gRead, gReadTime; extern const char* gSaves; extern bool gTouch; extern u16 gTouchX, gTouchY;
static int gLog = -1;
static void say(const char* f, ...) { char b[512]; va_list a; va_start(a, f); int n = vsnprintf(b, sizeof b, f, a); va_end(a); if (n > 511) n = 511;
    if (gLog >= 0) sceIoWrite(gLog, b, n); psvDebugScreenPrintf("%s", b); }
static u64 now() { return sceKernelGetProcessTimeWide(); }
u64 hostTicks(u64 t) { return t; }       // (the program's own time: it does not wait)
void hostIdle(u64) {}
void hostEnd(int why) { fflush(stdout); say("the program ended: %d. See " DIR "/oot3d_log.txt\n", why); for (;;) sceKernelDelayThread(1000000); }
void hostClear(void* p, u32 n) { int r = sceKernelSyncVMDomain(gCodeBlock, p, n); if (r < 0) printf("sync: %08x\n", r); }

static int gFrame; static u32 gLists, gBytes; static u64 gLast;
static u32 gTimes[16384]; static int gCount;
void gpuCommand(const u32* c) {
    u32 k = c[0] & 0xFF;
    if (k == 0) { memmove((void*)(uintptr_t)c[2], (void*)(uintptr_t)c[1], c[3]); gspInterrupt(6); }
    else if (k == 1) { gLists++; gBytes += c[2]; gspInterrupt(5); }
    else if (k == 2) { bool two = c[1] && c[4]; if (c[1] && !two) gspInterrupt(0); if (c[4]) gspInterrupt(two ? 0 : 1); }
    else if (k == 3 || k == 4) gspInterrupt(4);
}
void gpuSwap(int, const u32*) {}
static void monkey() { // plays by itself, always alike
    static u32 r = 1; if (gFrame < 400) return; if (gFrame == 400) r = 7;
    if (gFrame % 12 == 0) { r = r * 1103515245 + 12345; u32 q = r >> 16 & 31; static const u32 k[32] = {1,1,1,1,1,1,1,1,1,8,8,2,0x800,0x400,0x100,0x200,0x10,0x20,0x40,0x80,1,1,0x80,0x10,0,0,0,0,1,1,1,0x80};
        gPad = k[q]; r = r * 1103515245 + 12345; int d = r >> 16 & 15; gPadX = d == 1 ? 150 : d == 2 ? -150 : 0; gPadY = d >= 3 && d < 9 ? 150 : d == 9 ? -150 : 0;
        r = r * 1103515245 + 12345; gTouch = (r >> 16 & 15) == 0; gTouchX = (r >> 20) % 320; gTouchY = (r >> 12) % 240; }
    if (gFrame % 12 == 6) { gPad = 0; gTouch = false; }
}
static int cmp(const void* a, const void* b) { return (int)*(const u32*)a - (int)*(const u32*)b; }
static u64 gStart, gPartRead, gPartTime; static int gPartFrom, gPartFrame; static u32 gPartBytes;
void gpuVblank() {
    u64 t = now(); gFrame++;
    if (gLists) { if (gLast && gCount < 16384) gTimes[gCount++] = (u32)(t - gLast); gLast = t; gPartBytes += gBytes; gLists = gBytes = 0; }
    if (gFrame - gPartFrame >= 500) {
        int n = gCount - gPartFrom; static u32 s[16384]; memcpy(s, gTimes + gPartFrom, n * 4); qsort(s, n, 4, cmp); u64 sum = 0; for (int i = 0; i < n; i++) sum += s[i];
        if (n) say("%5d: %3d frames, each %5.2f ms, half under %5.2f, 95%% under %5.2f, most %6.2f; lists %3u KB; read %4u KB in %4u ms; %u calls %u turns a frame\n", gFrame, n, sum / 1000.0 / n, s[n / 2] / 1000.0, s[n * 95 / 100] / 1000.0, s[n - 1] / 1000.0,
            gPartBytes / 1024 / n, (u32)((gRead - gPartRead) / 1024), (u32)((gReadTime - gPartTime) / 1000), [] { u32 c = 0; for (u32& x : gCalls) { c += x; x = 0; } return c; }() / n, gSwitches / n);
        gSwitches = 0; gPartFrom = gCount; gPartFrame = gFrame; gPartRead = gRead; gPartTime = gReadTime; gPartBytes = 0; gLast = now();
    }
    if (gFrame >= 12000) { u64 z = now() - gStart; say("\nDONE: %d frames of the game (400 s of it) in %.1f s: %.2f ms each.\nA frame has 33.3 ms. Send " DIR "/oot3d_log.txt\n", gCount, z / 1e6, z / 1000.0 / (gCount ? gCount : 1)); hostEnd(0); }
    if (gFrame == 100) gTrace = 0;
    monkey();
}
static std::string find() {
    SceUID d = sceIoDopen(DIR); std::string r; if (d < 0) return r; SceIoDirent e;
    for (memset(&e, 0, sizeof e); r.empty() && sceIoDread(d, &e) > 0; memset(&e, 0, sizeof e)) { std::string n = e.d_name; if (n.size() > 4) { std::string x = n.substr(n.size() - 4); for (char& c : x) c = (char)tolower(c); if (x == ".3ds" || x == ".cci" || x == ".cxi") r = std::string(DIR "/") + n; } }
    sceIoDclose(d); return r;
}
int main() {
    scePowerSetArmClockFrequency(444); scePowerSetBusClockFrequency(222); scePowerSetGpuClockFrequency(222); scePowerSetGpuXbarClockFrequency(166);
    sceIoMkdir("ux0:data", 0777); sceIoMkdir(DIR, 0777); for (const char* n : {"/log.txt", "/out.txt", "/oot3d_log.txt", "/oot3d_out.txt"}) sceIoRemove((std::string(DIR) + n).c_str());
    sceIoMkdir(DIR "/bench", 0777); sceIoRemove(DIR "/bench/system.dat"); for (int i = 0; i < 6; i++) { char n[64]; snprintf(n, sizeof n, DIR "/bench/save%02d.bin", i); sceIoRemove(n); }
    psvDebugScreenInit(); gLog = sceIoOpen(DIR "/oot3d_log.txt", SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0777); freopen(DIR "/oot3d_out.txt", "w", stdout); setvbuf(stdout, nullptr, _IONBF, 0);
    say("ctr-vita, test 2: the game's own code on the console, with no picture.\nIt plays by itself for some minutes and measures.\n\n");
    static std::string rom = find(); if (rom.empty()) { say("No game: put your own copy (.3ds or .cci, decrypted) in " DIR "\n"); hostEnd(1); }
    say("game: %s\n", rom.c_str()); gSaves = DIR "/bench";
    if (!memoryInit()) { say("no memory\n"); hostEnd(2); }
    say("memory: program %08x linear %08x\n", (u32)(uintptr_t)gProgram.at, (u32)(uintptr_t)gLinear.at);
    if (!programLoad(rom.c_str())) { say("it does not load\n"); hostEnd(3); }
    say("loaded in %.1f s\n", now() / 1e6); gStart = now(); gTrace = 1; kernelRun(); hostEnd(5);
}
