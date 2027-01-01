// On the console.
#include "../src/ctr.h"
#include <psp2/motion.h>
#include <functional>
#include <cmath>
#include <psp2/rtc.h>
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
#include "../src/cheats.h"
#include "../src/hud.h"
#include "../src/text.h"
#include <psp2/touch.h>
#include <psp2/common_dialog.h>
#include <psp2/apputil.h>
#include <psp2/system_param.h>
#include <atomic>
extern "C" { unsigned int _newlib_heap_size_user = 140 * 1024 * 1024; unsigned int sceUserMainThreadStackSize = 5 * 1024 * 1024; }
#define DIR "ux0:data/oot3d"
bool gHudHold; // (see gxm.cpp: here the picture is never held)
extern int gCodeBlock; void kernelClear(Obj*); extern u32 gPad, gCalls[64], gSwitches; extern int gLanguage; extern s16 gPadX, gPadY, gPadCX, gPadCY; extern u64 gRead, gReadTime; extern const char* gSaves; extern bool gTouch; extern u16 gTouchX, gTouchY;
void menuCheats(Cheats& c); static int gLog = -1; static bool gText = false; /* (only when something is wrong) */ static char gLast[1100];
void say(const char* f, ...) { char b[512]; va_list a; va_start(a, f); int n = vsnprintf(b, sizeof b, f, a); va_end(a); if (n > 511) n = 511;
    if (gLog >= 0) sceIoWrite(gLog, b, n); { size_t k = strlen(gLast); if (k + n > 1000) { const size_t cut = k + n - 1000 < k ? k + n - 1000 : k; memmove(gLast, gLast + cut, k - cut + 1); k -= cut; } memcpy(gLast + k, b, n); gLast[k + n] = 0; } if (gText) psvDebugScreenPrintf("%s", b); }
static u64 now() { return sceKernelGetProcessTimeWide(); }
static u64 gIdleUs; static SceUID gWake;
bool hostMotion(float* g, float* a) { // the mean of the readings since the last time
    static bool on; static unsigned counter; static float turn[3], up[3] = {0, 0, 1}, sign; if (!menuGyro()) return false; if (!on) { on = true; sceMotionStartSampling(); sceMotionMagnetometerOff(); say("gyroscope: on\n"); }
    static SceMotionSensorState s[16]; if (sceMotionGetSensorState(s, 16) >= 0) {
        float t[3] = {}, u[3] = {}; int n = 0; unsigned newest = counter;
        for (auto& x : s) { if (counter && (int)(x.counter - counter) <= 0) continue; if (!n || (int)(x.counter - newest) > 0) newest = x.counter; t[0] += x.gyro.x; t[1] += x.gyro.y; t[2] += x.gyro.z; u[0] += x.accelerometer.x; u[1] += x.accelerometer.y; u[2] += x.accelerometer.z; n++; }
        if (n) { counter = newest; if (sign == 0 && fabsf(u[1] + u[2]) > 0.5f * n) sign = u[1] + u[2] < 0 ? -1.f : 1.f; /* (nobody begins with the console upside down) */ for (int i = 0; i < 3; i++) { turn[i] = t[i] / n; if (sign != 0) up[i] = u[i] / n * sign; } }
    }
    for (int i = 0; i < 3; i++) { g[i] = turn[i]; a[i] = up[i]; } return true;
}
u64 hostClock() {
    SceDateTime d; if (sceRtcGetCurrentClockLocalTime(&d) < 0) return 0; int y = d.year, m = d.month; if (m < 3) { y--; m += 12; } // (days since 1 March of the year 0, then since 1900)
    s64 days = 365ll * y + y / 4 - y / 100 + y / 400 + (153 * (m - 3) + 2) / 5 + d.day - 1 - 693901; return (u64)(((days * 24 + d.hour) * 60 + d.minute) * 60 + d.second) * 1000 + d.microsecond / 1000;
}
u64 hostTicks(u64) { return now() * 268111856ull / 1000000; }
void hostIdle(u64 until) { u64 t = now(), u = until / 268111856 * 1000000 + until % 268111856 * 1000000 / 268111856 + 1; if (u > t) { SceUInt w = (SceUInt)(u - t); sceKernelWaitSema(gWake, 1, &w); gIdleUs += now() - t; } }
void hostWake() { sceKernelSignalSema(gWake, 1); }
void hostStop() { if (!gText) { psvDebugScreenInit(); psvDebugScreenPrintf("%s\nSee " DIR "/oot3d_log.txt\n", gLast); } gText = true; for (;;) sceKernelDelayThread(1000000); }
void hostEnd(int why) { fflush(stdout); say("the program ended: %d\n", why); hostStop(); }
void hostClear(void* p, u32 n) { int r = sceKernelSyncVMDomain(gCodeBlock, p, n); if (r < 0) printf("sync: %08x\n", r); }

// the game's files, read by a thread of its own: only the program's thread that asked waits
struct Read { int rom; void* p; u32 n; u64 at; Obj* event; volatile bool done, used; std::function<void()> work; }; static Read gReads[16]; static SceUID gReadGo; static std::atomic<u32> gReadIn, gReadOut;
u32 romRead(int f, void* p, u32 n, u64 at);
static int reader(SceSize, void*) { sceKernelOpenVMDomain(); /* (the mod reads into its own memory, next to its instructions) */ for (;;) { sceKernelWaitSema(gReadGo, 1, nullptr); Read& r = gReads[gReadOut++ % 16]; if (r.work) { u64 t = now(); r.work(); r.work = nullptr; u32 ms = (u32)((now() - t) / 1000); if (ms > 15) say("saving: %u ms (the game does not wait)\n", ms); } else romRead(r.rom, r.p, r.n, r.at); r.done = true; kernelPost(8); } return 0; }
Obj* hostRead(int rom, void* p, u32 n, u64 at) {
    Read& r = gReads[gReadIn % 16]; if (r.used) { romRead(rom, p, n, at); return nullptr; } if (!r.event) r.event = kernelEvent("read", false); kernelClear(r.event);
    r.rom = rom; r.p = p; r.n = n; r.at = at; r.done = false; r.used = true; gReadIn++; sceKernelSignalSema(gReadGo, 1); return r.event;
}
Obj* hostLater(std::function<void()> work) {
    Read& r = gReads[gReadIn % 16]; if (r.used) { work(); return nullptr; } if (!r.event) r.event = kernelEvent("read", false); kernelClear(r.event);
    r.work = work; r.done = false; r.used = true; gReadIn++; sceKernelSignalSema(gReadGo, 1); return r.event;
}
void hostHeard(int) { for (Read& r : gReads) if (r.used && r.done) { r.used = false; kernelSignal(r.event); } }

// what the screens' buttons and the glass are for the program
void hostInput() {
    SceCtrlData c; if (sceCtrlPeekBufferPositive(0, &c, 1) < 0) return; static const struct { u32 v, p; } k[] = {{SCE_CTRL_CIRCLE, 1}, {SCE_CTRL_CROSS, 2}, {SCE_CTRL_SELECT, 4}, {SCE_CTRL_START, 8}, {SCE_CTRL_RIGHT, 16}, {SCE_CTRL_LEFT, 32}, {SCE_CTRL_UP, 64}, {SCE_CTRL_DOWN, 128}, {SCE_CTRL_RTRIGGER, 256}, {SCE_CTRL_LTRIGGER, 512}, {SCE_CTRL_TRIANGLE, 1024}, {SCE_CTRL_SQUARE, 2048}};
    { static u64 at[2]; static u32 before; const u32 both = SCE_CTRL_LTRIGGER | SCE_CTRL_RTRIGGER, now2 = c.buttons & both, came = now2 & ~before; before = now2; const u64 t = now(); if (came & SCE_CTRL_LTRIGGER) at[0] = t; if (came & SCE_CTRL_RTRIGGER) at[1] = t; if (came && now2 == both && menuCapture() && (at[0] > at[1] ? at[0] - at[1] : at[1] - at[0]) < 200000) gpuCapture(); }
    if (menuPad(c.buttons)) { gPad = 0; gPadX = gPadY = gPadCX = gPadCY = 0; gTouch = false; return; }
    u32 p = 0; for (auto& x : k) if (c.buttons & x.v) p |= x.p; gPad = p;
    auto stick = [](int v) { v -= 128; if (v > -24 && v < 24) return 0; v = (v > 0 ? v - 24 : v + 24) * 156 / 100; return v > 156 ? 156 : v < -156 ? -156 : v; }; gPadX = (s16)stick(c.lx); gPadY = (s16)-stick(c.ly);
    menuCheats(gCheats); cheatsApply();
    if (gModOn) { // the mod has the second stick for the camera and ZL and ZR for objects
        gPadCX = (s16)stick(c.rx); gPadCY = (s16)-stick(c.ry); gTouch = false; int m = menuTriggers(); SceTouchData t; static int said;
        for (int back = 0; back < 2; back++) if ((m >> back & 1) && sceTouchPeek(back ? SCE_TOUCH_PORT_BACK : SCE_TOUCH_PORT_FRONT, &t, 1) >= 0) for (u32 i = 0; i < t.reportNum; i++) {
            int right = t.report[i].x >= 960, bit = 1 << (back * 2 + right); gPad |= right ? 0x8000 : 0x4000; if (!(said & bit)) { said |= bit; say("%s by the %s touch\n", right ? "ZR" : "ZL", back ? "rear" : "front"); } }
        return;
    }
    static int was; int side = c.rx > 220 ? 1 : c.rx < 36 ? -1 : 0; if (side && !was) menuSetLower((menuLower() + 3 + side) % 3); was = side;
    SceTouchData t; float r[4]; lowerScreen(r); gTouch = false; if (r[2] > 0 && sceTouchPeek(SCE_TOUCH_PORT_FRONT, &t, 1) >= 0 && t.reportNum > 0) { float x = (t.report[0].x / 2.f - r[0]) / r[2], y = (t.report[0].y / 2.f - r[1]) / r[3]; if (x >= 0 && x < 1 && y >= 0 && y < 1) { gTouch = true; gTouchX = (u16)(x * 320); gTouchY = (u16)(y * 240); } }
}
// the GPU's work: a thread of its own does it, in the order it was given, while the program goes on as on the 3DS
struct Work { u32 c[8]; }; static Work gWork[256]; static std::atomic<u32> gWorkIn, gWorkOut; static SceUID gWorkGo;
static void give(const Work& w) { while (gWorkIn - gWorkOut >= 250) sceKernelDelayThread(200); gWork[gWorkIn % 256] = w; gWorkIn++; sceKernelSignalSema(gWorkGo, 1); }
void gpuTouched(const void* p, u32 n) { u32 a = toPhysical(p); if (a) give({{100, a, n}}); }
void gpuCommand(const u32* c) { Work w; memcpy(w.c, c, 32); give(w); }
static SceUID gDialog;
static int worker(SceSize, void*) {
    for (;;) {
        sceKernelWaitSema(gWorkGo, 1, nullptr); Work w = gWork[gWorkOut % 256]; const u32* c = w.c; u64 t = now(); u32 k = c[0] & 0xFF;
        if (k == 0) { memmove((void*)(uintptr_t)c[2], (void*)(uintptr_t)c[1], c[3]); u32 a = toPhysical((void*)(uintptr_t)c[2]); if (a) renderTouched(a, c[3]); kernelPost(6); }
        else if (k == 1) { picaRun((const u32*)(uintptr_t)c[1], c[2] / 4); kernelPost(5); }
        else if (k == 2) { if (c[1]) { u32 q[8]; memcpy(q, c, 32); q[1] = toPhysical((void*)(uintptr_t)c[1]); rFill(q); } bool two = c[1] && c[4]; if (c[1] && !two) kernelPost(0); if (c[4]) kernelPost(two ? 0 : 1); }
        else if (k == 3) { if (c[5] & 0x20) { u32 q[8]; memcpy(q, c, 32); q[1] = toPhysical((void*)(uintptr_t)c[1]); q[2] = toPhysical((void*)(uintptr_t)c[2]); rTransfer(q); } else { rShown(toPhysical((void*)(uintptr_t)c[1]), (c[4] >> 16) == 320); gpuTransferred((c[4] >> 16) == 320 ? 1 : 0); } kernelPost(4); }
        else if (k == 4) kernelPost(4); else if (k == 100) renderTouched(c[1], c[2]); else if (k == 101) gpuRefresh(); else if (k == 102) { gpuPresent(true); sceKernelSignalSema(gDialog, 1); }
        { const u32 us = (u32)(now() - t); gGpu.busyUs += us; if (k == 1) gGpu.listUs += us; if (k == 100) gGpu.touchUs += us; } gWorkOut++;
    }
    return 0;
}
static volatile bool gAsking;
void gpuSwap(int, const u32*) {}
static volatile u32 gBeats; extern volatile u32 gLastCall, gLastSite;
static int watch(SceSize, void*) { // the program waits for something for ever: where
    u32 was = 0, still = 0, call = 0; for (;;) { sceKernelDelayThread(2000000); if (gBeats != was || gAsking || gText || gGpu.preparing) { was = gBeats; still = 0; continue; } if (++still == 3) say("stuck: %u pictures' times so far; the last call %02x at %06x; GPU's work %u of %u\n", gBeats, gLastCall, gLastSite, (u32)gWorkOut, (u32)gWorkIn); else if (still > 3 && call != gLastSite && still < 12) say("still stuck: call %02x at %06x\n", gLastCall, gLastSite); call = gLastSite; }
    return 0;
}
void gpuVblank() {
    gBeats++;
    { extern volatile bool gMeasuring; if (!gMeasuring) give({{101}}); } static u32 n; static u64 last, idle; u64 t = now(); static u32 shown; if (++n % 60 == 0) { static u64 l; u32 f = gGpu.frames; if (f >= shown && t > l) menuSetFps((int)((f - shown) * 1000000.0 / (t - l) + 0.5)); shown = f; l = t; }
    if (n % 600 == 0) {
        GpuTimes g = gGpu; AudioTimes a = gAudio; double s = (t - last) / 1e6, f = g.frames ? g.frames : 1; memset(&gGpu, 0, sizeof gGpu); gGpu.textureKb = g.textureKb; memset(&gAudio, 0, sizeof gAudio); shown = 0;
        say("%6.0f s: %4.1f fps; a frame: game %5.2f ms, picture %5.2f (waits %5.2f); %u draws, %u vertices; textures %u in %u ms, %u KB; shaders %u in %u ms; sound %u frames of %u us, %u voices, %u late, %u gaps\n", t / 1e6, g.frames / s, ((t - last) - (gIdleUs - idle)) / 1000.0 / f, g.busyUs / 1000.0 / f, g.waitUs / 1000.0 / f,
            (u32)(g.draws / f), (u32)(g.vertices / f), g.textures, g.textureUs / 1000, g.textureKb, g.compiled, g.compileUs / 1000, a.frames, a.frames ? a.us / a.frames : 0, a.voices, a.late, a.dry);
        say("         the picture's parts: finding %.2f ms, vertices %.2f, drawing %.2f; %u draws of %u kept, %u KB, %u waited, %u written with no notice; the GPU: upper %.2f ms, lower %.2f, to be shown %.2f, others %.2f\n", g.findUs / 1000.0 / f, g.vertexUs / 1000.0 / f, g.drawUs / 1000.0 / f, (u32)(g.kept / f), (u32)(g.draws / f), g.keptKb, (u32)(g.waited / f), (u32)(g.unnoticed / f), g.sceneUs[0] / 1000.0 / f, g.sceneUs[1] / 1000.0 / f, g.sceneUs[2] / 1000.0 / f, g.sceneUs[3] / 1000.0 / f);
        const RenderCost c = gCost; memset(&gCost, 0, sizeof gCost); say("         its lists %.2f ms, looking at textures %.2f (%u KB, %u whole), notices %.2f; it waits for the screen %.2f, for the GPU %.2f; shown for 1, 2, 3, more 60ths: %u, %u, %u, %u\n", g.listUs / 1000.0 / f, c.textureUs / 1000.0 / f, (u32)(c.bytes / 1024 / f), (u32)(c.hashes / f), g.touchUs / 1000.0 / f, g.queueUs / 1000.0 / f, g.gpuWaitUs / 1000.0 / f, g.pace[0], g.pace[1], g.pace[2], g.pace[3]);
        last = t; idle = gIdleUs; sceKernelPowerTick(SCE_KERNEL_POWER_TICK_DISABLE_AUTO_SUSPEND);
    }
}
static SceUID start(const char* n, SceKernelThreadEntry e, int core, int before, int stack) { SceUID t = sceKernelCreateThread(n, e, 0x10000100 - before, stack, 0, core, nullptr); if (t < 0 || sceKernelStartThread(t, 0, nullptr) < 0) { say("thread %s: %08x\n", n, t); hostStop(); } return t; }
static int systemLanguage() { // the 3DS's number for the console's
    SceAppUtilInitParam i; SceAppUtilBootParam b; memset(&i, 0, sizeof i); memset(&b, 0, sizeof b); sceAppUtilInit(&i, &b); int l = 1; sceAppUtilSystemParamGetInt(SCE_SYSTEM_PARAM_ID_LANG, &l);
    switch (l) { case SCE_SYSTEM_PARAM_LANG_FRENCH: return 2; case SCE_SYSTEM_PARAM_LANG_GERMAN: return 3; case SCE_SYSTEM_PARAM_LANG_ITALIAN: return 4; case SCE_SYSTEM_PARAM_LANG_SPANISH: return 5; default: return 1; }
}
static void modOptions() { // the mod's own options, if it has none yet: as it makes them, but for the shape of the screen
    const char* p = DIR "/saves/modopts.dat"; SceIoStat st; if (sceIoGetstat(p, &st) >= 0) return; u8 d[448] = {'R', 'L', 'G', 2, 4, 1, 1, 2, 3, 4, 1, 2, 0, 0, 1, 1, 4, 1}; if (menuWide()) d[0x1D] = 0xA0;
    SceUID f = sceIoOpen(p, SCE_O_WRONLY | SCE_O_CREAT, 0777); if (f >= 0) { sceIoWrite(f, d, sizeof d); sceIoClose(f); }
}
extern "C" __attribute__((used)) const char kRoom[ROOM] = "room"; // vita-elf-create puts its tables between the last of the instructions and the next page: if it says there is no place, change this size
static std::string find() {
    SceUID d = sceIoDopen(DIR); std::string r; if (d < 0) return r; SceIoDirent e;
    for (memset(&e, 0, sizeof e); r.empty() && sceIoDread(d, &e) > 0; memset(&e, 0, sizeof e)) { std::string n = e.d_name; if (n.size() > 4) { std::string x = n.substr(n.size() - 4); for (char& c : x) c = (char)tolower(c); if (x == ".3ds" || x == ".cci" || x == ".cxi") r = std::string(DIR "/") + n; } }
    sceIoDclose(d); return r;
}
int main() {
    scePowerSetArmClockFrequency(444); scePowerSetBusClockFrequency(222); scePowerSetGpuClockFrequency(222); scePowerSetGpuXbarClockFrequency(166);
    sceIoMkdir("ux0:data", 0777); sceIoMkdir(DIR, 0777); for (const char* n : {"/log.txt", "/out.txt", "/oot3d_log.txt", "/oot3d_out.txt"}) sceIoRemove((std::string(DIR) + n).c_str());
    gLog = sceIoOpen(DIR "/oot3d_log.txt", SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0777); freopen(DIR "/oot3d_out.txt", "w", stdout); setvbuf(stdout, nullptr, _IONBF, 0);
    say("oot3d-vita, v0.13\n\n");
    static std::string rom = find(); if (rom.empty()) { say("No game: put your own copy (.3ds or .cci, decrypted) in " DIR "\n"); hostEnd(1); }
    say("game: %s\n", rom.c_str()); gSaves = DIR "/saves";
    if (!memoryInit()) { say("no memory\n"); hostEnd(2); }
    say("memory: program %08x linear %08x\n", (u32)(uintptr_t)gProgram.at, (u32)(uintptr_t)gLinear.at);
    menuLoad(); if (menuSingle()) gModAt = DIR; if (gModAt) say("looking for the SingleScreen mod...\n"); if (!textLoad("app0:font.bin")) say("no font for the text\n");
    cheatsHooks(); if (!programLoad(rom.c_str())) { say("it does not load\n"); hostEnd(3); } romPrograms();
    say("loaded in %.1f s\n", now() / 1e6); sceCtrlSetSamplingMode(SCE_CTRL_MODE_ANALOG); sceTouchSetSamplingState(SCE_TOUCH_PORT_FRONT, SCE_TOUCH_SAMPLING_STATE_START); sceTouchSetSamplingState(SCE_TOUCH_PORT_BACK, SCE_TOUCH_SAMPLING_STATE_START); sceIoMkdir(DIR "/saves", 0777);
    say("single screen: %s\n", gModOn ? "yes, with the mod" : menuSingle() ? "no: put the mod's zip (SingleScreen 3.3.1) in " DIR : "off"); if (gModOn) modOptions();
    gLanguage = menuLanguage() ? menuLanguage() : systemLanguage(); say("language: %d\n", gLanguage);
    gDialog = sceKernelCreateSema("dialog", 0, 0, 1, nullptr); gWake = sceKernelCreateSema("wake", 0, 0, 1, nullptr); gReadGo = sceKernelCreateSema("read", 0, 0, 64, nullptr); gWorkGo = sceKernelCreateSema("work", 0, 0, 300, nullptr);
    gpuInit(); start("files", reader, SCE_KERNEL_CPU_MASK_USER_2, 10, 64 << 10); start("picture", worker, SCE_KERNEL_CPU_MASK_USER_1, 0, 512 << 10); audioInit(); start("watch", watch, SCE_KERNEL_CPU_MASK_USER_2, 5, 16 << 10); gTexNative = menuNative(); kernelRun(); hostEnd(5);
}
