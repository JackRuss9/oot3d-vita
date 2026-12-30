// On the console.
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
#include "vita.h"
#include "../src/pica.h"
#include "../src/render.h"
#include <psp2/touch.h>
extern "C" { unsigned int _newlib_heap_size_user = 140 * 1024 * 1024; unsigned int sceUserMainThreadStackSize = 4 * 1024 * 1024; }
#define DIR "ux0:data/oot3d"
extern int gCodeBlock; extern u32 gPad, gCalls[64], gSwitches; extern s16 gPadX, gPadY; extern u64 gRead, gReadTime; extern const char* gSaves; extern bool gTouch; extern u16 gTouchX, gTouchY;
static int gLog = -1; static bool gText = true; static char gLast[512];
void say(const char* f, ...) { char b[512]; va_list a; va_start(a, f); int n = vsnprintf(b, sizeof b, f, a); va_end(a); if (n > 511) n = 511;
    if (gLog >= 0) sceIoWrite(gLog, b, n); memcpy(gLast, b, sizeof b); if (gText) psvDebugScreenPrintf("%s", b); }
static u64 now() { return sceKernelGetProcessTimeWide(); }
static u64 gIdleUs, gGpuUs;
u64 hostTicks(u64) { return now() * 268111856ull / 1000000; }
void hostIdle(u64 until) { u64 t = now(), u = until / 268111856 * 1000000 + until % 268111856 * 1000000 / 268111856 + 1; if (u > t) { sceKernelDelayThread((u32)(u - t)); gIdleUs += now() - t; } }
void hostStop() { if (!gText) { psvDebugScreenInit(); psvDebugScreenPrintf("%s\nSee " DIR "/oot3d_log.txt\n", gLast); } gText = true; for (;;) sceKernelDelayThread(1000000); }
void hostEnd(int why) { fflush(stdout); say("the program ended: %d\n", why); hostStop(); }
void hostClear(void* p, u32 n) { int r = sceKernelSyncVMDomain(gCodeBlock, p, n); if (r < 0) printf("sync: %08x\n", r); }

// what the screens' buttons and the glass are for the program
void hostInput() {
    SceCtrlData c; if (sceCtrlPeekBufferPositive(0, &c, 1) < 0) return; static const struct { u32 v, p; } k[] = {{SCE_CTRL_CIRCLE, 1}, {SCE_CTRL_CROSS, 2}, {SCE_CTRL_SELECT, 4}, {SCE_CTRL_START, 8}, {SCE_CTRL_RIGHT, 16}, {SCE_CTRL_LEFT, 32}, {SCE_CTRL_UP, 64}, {SCE_CTRL_DOWN, 128}, {SCE_CTRL_RTRIGGER, 256}, {SCE_CTRL_LTRIGGER, 512}, {SCE_CTRL_TRIANGLE, 1024}, {SCE_CTRL_SQUARE, 2048}};
    u32 p = 0; for (auto& x : k) if (c.buttons & x.v) p |= x.p; gPad = p;
    auto stick = [](int v) { v -= 128; if (v > -24 && v < 24) return 0; v = (v > 0 ? v - 24 : v + 24) * 156 / 100; return v > 156 ? 156 : v < -156 ? -156 : v; }; gPadX = (s16)stick(c.lx); gPadY = (s16)-stick(c.ly);
    static int was; int side = c.rx > 220 ? 1 : c.rx < 36 ? -1 : 0; if (side && !was) gView = (gView + 3 + side) % 3; was = side;
    SceTouchData t; float r[4]; lowerScreen(r); gTouch = false; if (r[2] > 0 && sceTouchPeek(SCE_TOUCH_PORT_FRONT, &t, 1) >= 0 && t.reportNum > 0) { float x = (t.report[0].x / 2.f - r[0]) / r[2], y = (t.report[0].y / 2.f - r[1]) / r[3]; if (x >= 0 && x < 1 && y >= 0 && y < 1) { gTouch = true; gTouchX = (u16)(x * 320); gTouchY = (u16)(y * 240); } }
}
// the GPU's work
void gpuTouched(const void* p, u32 n) { u32 a = toPhysical(p); if (a) renderTouched(a, n); }
void gpuCommand(const u32* c) {
    u64 t = now(); u32 k = c[0] & 0xFF;
    if (k == 0) { memmove((void*)(uintptr_t)c[2], (void*)(uintptr_t)c[1], c[3]); gpuTouched((void*)(uintptr_t)c[2], c[3]); gspInterrupt(6); }
    else if (k == 1) { picaRun((const u32*)(uintptr_t)c[1], c[2] / 4); gspInterrupt(5); }
    else if (k == 2) { bool two = c[1] && c[4]; if (c[1] && !two) gspInterrupt(0); if (c[4]) gspInterrupt(two ? 0 : 1); }
    else if (k == 3) { gpuTransferred((c[3] >> 16) == 320 ? 1 : 0); gspInterrupt(4); }
    else if (k == 4) gspInterrupt(4);
    gGpuUs += now() - t;
}
void gpuSwap(int, const u32*) {}
void gpuVblank() {
    u64 t = now(); gpuPresent(); gGpuUs += now() - t; static u32 n; static u64 last, idle, gpu; if (++n % 600 == 0) {
        double s = (t - last) / 1e6, f = gGpu.frames ? gGpu.frames : 1;
        say("%6.0f s: %4.1f fps; a frame: game %5.2f ms, picture %5.2f (waits %5.2f); %u draws, %u vertices; textures %u in %u ms, %u KB; shaders %u in %u ms\n", t / 1e6, gGpu.frames / s, ((t - last) - (gIdleUs - idle) - (gGpuUs - gpu)) / 1000.0 / f, (gGpuUs - gpu) / 1000.0 / f, gGpu.waitUs / 1000.0 / f,
            (u32)(gGpu.draws / f), (u32)(gGpu.vertices / f), gGpu.textures, gGpu.textureUs / 1000, gGpu.textureKb, gGpu.compiled, gGpu.compileUs / 1000);
        u32 kb = gGpu.textureKb; memset(&gGpu, 0, sizeof gGpu); gGpu.textureKb = kb; last = t; idle = gIdleUs; gpu = gGpuUs; sceKernelPowerTick(SCE_KERNEL_POWER_TICK_DISABLE_AUTO_SUSPEND);
    }
}
static std::string find() {
    SceUID d = sceIoDopen(DIR); std::string r; if (d < 0) return r; SceIoDirent e;
    for (memset(&e, 0, sizeof e); r.empty() && sceIoDread(d, &e) > 0; memset(&e, 0, sizeof e)) { std::string n = e.d_name; if (n.size() > 4) { std::string x = n.substr(n.size() - 4); for (char& c : x) c = (char)tolower(c); if (x == ".3ds" || x == ".cci" || x == ".cxi") r = std::string(DIR "/") + n; } }
    sceIoDclose(d); return r;
}
int main() {
    scePowerSetArmClockFrequency(444); scePowerSetBusClockFrequency(222); scePowerSetGpuClockFrequency(222); scePowerSetGpuXbarClockFrequency(166);
    sceIoMkdir("ux0:data", 0777); sceIoMkdir(DIR, 0777); for (const char* n : {"/log.txt", "/out.txt", "/oot3d_log.txt", "/oot3d_out.txt"}) sceIoRemove((std::string(DIR) + n).c_str());
    psvDebugScreenInit(); gLog = sceIoOpen(DIR "/oot3d_log.txt", SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0777); freopen(DIR "/oot3d_out.txt", "w", stdout); setvbuf(stdout, nullptr, _IONBF, 0);
    say("ctr-vita, test 6: with picture, no sound.\n\n");
    static std::string rom = find(); if (rom.empty()) { say("No game: put your own copy (.3ds or .cci, decrypted) in " DIR "\n"); hostEnd(1); }
    say("game: %s\n", rom.c_str()); gSaves = DIR "/saves";
    if (!memoryInit()) { say("no memory\n"); hostEnd(2); }
    say("memory: program %08x linear %08x\n", (u32)(uintptr_t)gProgram.at, (u32)(uintptr_t)gLinear.at);
    if (!programLoad(rom.c_str())) { say("it does not load\n"); hostEnd(3); }
    say("loaded in %.1f s\n", now() / 1e6); sceCtrlSetSamplingMode(SCE_CTRL_MODE_ANALOG); sceTouchSetSamplingState(SCE_TOUCH_PORT_FRONT, SCE_TOUCH_SAMPLING_STATE_START); sceIoMkdir(DIR "/saves", 0777);
    gpuInit(); gText = false; kernelRun(); hostEnd(5);
}
