#include "render.h"
#include <functional>
// The console's services the program talks to.
#include "ctr.h"
#include "dsp.h"
#include "mod.h"
#include <string>
#include <vector>
#include <map>
#include <sys/stat.h>
#include <unistd.h>
Obj* newSession(int service, void* data); void* sessionData(Obj*); Obj* newMemory(const char*, u8*, u32); Obj* newMutex(); void kernelClear(Obj*);
enum { SRV, APT, GSP, LCD, HID, FS, FILE_, DSP, CFG, NDM, Y2R, PTM, ERR, IR, IRRST, COUNT };
static const struct { const char* name; int id; } kNames[] = {
    {"srv:", SRV}, {"APT:U", APT}, {"APT:A", APT}, {"gsp::Gpu", GSP}, {"gsp::Lcd", LCD}, {"hid:USER", HID}, {"hid:SPVR", HID}, {"fs:USER", FS},
    {"dsp::DSP", DSP}, {"cfg:u", CFG}, {"cfg:i", CFG}, {"cfg:s", CFG}, {"ndm:u", NDM}, {"y2r:u", Y2R}, {"ptm:u", PTM}, {"err:f", ERR}, {"ir:USER", IR}, {"ir:rst", IRRST}};
static const char* kShort[] = {"srv", "apt", "gsp", "lcd", "hid", "fs", "file", "dsp", "cfg", "ndm", "y2r", "ptm", "err", "ir", "irrst"};
static Obj *gGspMemory, *gGspEvent, *gHidMemory, *gHidEvents[5], *gDspEvents[3][4], *gDspSemaphore, *gAptLock, *gAptNotify, *gAptParameter, *gY2rEvent;
static bool gWakeup, gDspOn; static std::vector<u8> gPipe[8];
extern u8* objectMemory(Obj*);
u32 gPad; s16 gPadX, gPadY, gPadCX, gPadCY; static std::vector<Obj*> gIrMemory; bool gTouch; u16 gTouchX, gTouchY; int gLanguage = 5;
const char* gSaves = "saves";

static Obj* gPending; // what the caller has to wait for, when its answer is made elsewhere
Obj* hostRead(int rom, void* p, u32 n, u64 at); // nullptr: done; or an event
Obj* hostLater(std::function<void()> work);       // the same for anything slow
struct File { FILE* f; u64 base, size; bool write; int rom = -1; };
#ifdef __vita__
#include <psp2/io/fcntl.h>
static int romOpen() { return sceIoOpen(gRom, SCE_O_RDONLY, 0); }
u32 romRead(int f, void* p, u32 n, u64 at) { u32 got; if (modOverlay(f, p, n, at, got)) return got; int r = sceIoPread(f, p, n, at); return r < 0 ? 0 : (u32)r; }
static void romClose(int f) { sceIoClose(f); }
#else
#include <fcntl.h>
static int romOpen() { return open(gRom, O_RDONLY); }
u32 romRead(int f, void* p, u32 n, u64 at) { u32 got; if (modOverlay(f, p, n, at, got)) return got; ssize_t r = pread64(f, p, n, (off64_t)at); return r < 0 ? 0 : (u32)r; }
static void romClose(int f) { close(f); }
#endif
void romPrograms() { // the vertex programs are files of the game (*.shbin)
    int f = romOpen(); if (f < 0) return; u32 h[10]; if (romRead(f, h, 40, gRomfs) != 40 || h[0] != 0x28 || h[8] > 4 << 20) { printf("romfs: not as thought\n"); return; }
    std::vector<u8> t(h[8]), d; romRead(f, t.data(), h[8], gRomfs + h[7]); int n = 0;
    for (u32 o = 0; o + 32 <= t.size();) { u32 e[8]; memcpy(e, &t[o], 32); if (o + 32 + e[7] > t.size()) break; const u8* w = &t[o + 32]; bool is = e[7] > 12; static const char x[] = ".shbin"; for (u32 i = 0; is && i < 6; i++) is = w[e[7] - 12 + i * 2] == (u8)x[i]; if (is && e[4] < 1 << 16) { d.resize(e[4]); romRead(f, d.data(), e[4], gRomfs + h[9] + (((u64)e[3]) << 32 | e[2])); renderProgram(d.data(), (u32)d.size()); n++; } o += 32 + ((e[7] + 3) & ~3u); }
    printf("vertex programs: %d files\n", n);
}
static std::string path(const u32 type, u32 size, u32 at) {
    std::string s; if (type == 3) s.assign((const char*)(uintptr_t)at, size); else if (type == 4) for (u32 i = 0; i + 1 < size; i += 2) { u16 c = *(u16*)(uintptr_t)(at + i); if (c) s += (char)c; }
    s = s.c_str(); if (s.find("..") != std::string::npos) return "";
    while (!s.empty() && s[0] == '/') s.erase(0, 1);
    for (char& c : s) if (c == '/') c = '_';
    return s;
}
Obj* serviceOpen(const char* n) { for (auto& k : kNames) if (!strcmp(k.name, n)) return newSession(k.id, nullptr); return nullptr; }
static void done(u32* c, u32 words, u32 result = 0) { c[0] = (c[0] & 0xFFFF0000) | words; c[1] = result; }
static void unknown(int s, u32* c) { printf("service %s: %08x (%x %x %x %x) is not made\n", kShort[s], c[0], c[1], c[2], c[3], c[4]); done(c, 0x40); }

void gspInterrupt(int id) {
    u8* m = gGspMemory ? objectMemory(gGspMemory) : nullptr; if (!m || !gGspEvent) return;
    bool pdc = id == 2 || id == 3;
    if (pdc) { if (m[3] & 1) return; if (m[1] >= 0x20) { ++*(u32*)(m + (id == 2 ? 4 : 8)); return; } }
    if (m[1] >= 0x34) { m[2] = 1; return; }
    m[0x0C + (m[0] + m[1]) % 0x34] = (u8)id; m[1]++;
    kernelSignal(gGspEvent);
}
void servicesVblank() {
    u8* m = gGspMemory ? objectMemory(gGspMemory) : nullptr;
    if (m) for (int s = 0; s < 2; s++) { u8* u = m + 0x200 + s * 0x40; if (u[1] & 1) { gpuSwap(s, (u32*)(u + 4 + (u[0] & 1) * 0x1C)); u[1] &= ~1; } }
    gpuVblank(); gspInterrupt(2); gspInterrupt(3);
}
bool servicesDspOn() { return gDspOn; }
void servicesDspDone() { if (gDspOn) kernelSignal(gDspEvents[2][2]); } // the program may give the next frame
void servicesDspFrame() { if (gDspOn) hostDspFrame(); }
static void sharedClock() { // the shared page: the hour, and when it was that hour (twice: the program takes one or the other by the count)
    u64 t[4] = {hostClock(), kernelTicks(), 268111856, 0}; memcpy(gSharedPage + 0x20, t, 32); memcpy(gSharedPage + 0x40, t, 32); ++*(u32*)gSharedPage;
}
static bool gTilt, gTurn; // the accelerometer and the gyroscope: whether the program wants them
static void motion(u8* m) { // a hundred times a second. The 3DS has x to the left, y out of the lower screen, z up
    static u64 next; if (!gTilt && !gTurn) return; u64 now = kernelTicks(); if (now < next) return; next = now > next + 268111856 / 10 ? now + 268111856 / 101 : next + 268111856 / 101;
    float g[3] = {}, a[3] = {0, 0, 1}; if (!hostMotion(g, a)) { g[0] = g[1] = g[2] = 0; a[0] = a[1] = 0; a[2] = 1; }
    auto whole = [](float v) { return (s16)(v < -32767 ? -32767 : v > 32767 ? 32767 : v); }; const float d = 57.29578f * 14.375f; static u32 nt, ng;
    s16 t[3] = {whole(a[0] * 512), whole(-a[2] * 512), whole(-a[1] * 512)}, r[3] = {whole(-g[0] * d), whole(g[2] * d), whole(g[1] * d)};
    if (gTilt) { u8* p = m + 0x108; u32 i = nt++ & 7; memcpy(p + 0x20 + i * 6, t, 6); s16 raw[3] = {(s16)(-2 * t[0]), (s16)(-2 * t[2]), (s16)(2 * t[1])}; memcpy(p + 0x18, raw, 6); *(u32*)(p + 0x10) = i; if (!i) { *(u64*)(p + 8) = *(u64*)p; *(u64*)p = now; } kernelSignal(gHidEvents[2]); }
    if (gTurn) { u8* p = m + 0x158; u32 i = ng++ & 31; memcpy(p + 0x20 + i * 6, r, 6); s16 raw[3] = {r[0], r[2], (s16)-r[1]}; memcpy(p + 0x18, raw, 6); *(u32*)(p + 0x10) = i; if (!i) { *(u64*)(p + 8) = *(u64*)p; *(u64*)p = now; } kernelSignal(gHidEvents[3]); }
}
void servicesHid() {
    static u32 often; if (often++ % 250 == 0) sharedClock();
    hostInput();
    u8* m = gHidMemory ? objectMemory(gHidMemory) : nullptr; if (!m) return;
    static u32 n; u32 i = n++ & 7; u32* e = (u32*)(m + 0x28 + i * 16); u32* p = (u32*)(m + 0x28 + ((i + 7) & 7) * 16);
    u32 b = gPad; if (gPadX > 40) b |= 1u << 28; if (gPadX < -40) b |= 1u << 29; if (gPadY > 40) b |= 1u << 30; if (gPadY < -40) b |= 1u << 31;
    e[0] = b; e[1] = b & ~p[0]; e[2] = p[0] & ~b; *(s16*)(e + 3) = gPadX; *(s16*)((u8*)e + 14) = gPadY;
    *(u32*)(m + 0x1C) = b; *(u32*)(m + 0x10) = i; if (i == 0) { *(u64*)(m + 8) = *(u64*)m; *(u64*)m = kernelTicks(); }
    u8* t = m + 0xC8 + i * 8; *(u16*)t = gTouchX; *(u16*)(t + 2) = gTouchY; *(u32*)(t + 4) = gTouch; *(u32*)(m + 0xB8) = i;
    if (i == 0) { *(u64*)(m + 0xB0) = *(u64*)(m + 0xA8); *(u64*)(m + 0xA8) = kernelTicks(); }
    kernelSignal(gHidEvents[0]); kernelSignal(gHidEvents[1]); motion(m);
    b = gPad & 0xC000; if (gPadCX > 40) b |= 1u << 24; if (gPadCX < -40) b |= 1u << 25; if (gPadCY > 40) b |= 1u << 26; if (gPadCY < -40) b |= 1u << 27; // the New 3DS's own: the second stick, ZL and ZR
    for (Obj* o : gIrMemory) if (u8* q = objectMemory(o)) { u32* c = (u32*)(q + 0x18 + i * 16); u32 was = *(u32*)(q + 0x18 + ((i + 7) & 7) * 16); c[0] = b; c[1] = b & ~was; c[2] = was & ~b; *(s16*)(c + 3) = gPadCX; *(s16*)((u8*)c + 14) = gPadCY; *(u32*)(q + 0x10) = i; if (i == 0) { *(u64*)(q + 8) = *(u64*)q; *(u64*)q = kernelTicks(); } }
}
static void gsp(u32* c) {
    switch (c[0] >> 16) {
    case 0x05: gpuSwap((int)c[1], c + 2); done(c, 0x40); break;
    case 0x0C: { u8* q = objectMemory(gGspMemory) + 0x800;
        while (q[1]) { u32 w[8]; memcpy(w, q + 0x20 + q[0] * 0x20, 32); q[0] = (q[0] + 1) % 15; q[1]--; gpuCommand(w); }
        done(c, 0x40); break; }
    case 0x13: gGspEvent = kernelObject(c[3]); if (!gGspMemory) gGspMemory = newMemory("gsp", nullptr, 0x1000);
        done(c, 0x82, 0x2A07); c[2] = 0; c[3] = 0; c[4] = kernelHandle(gGspMemory); break;
    case 0x18: done(c, 0x240); memset(c + 2, 0, 32); break;
    case 0x08: gpuTouched((const void*)(uintptr_t)c[1], c[2]); done(c, 0x40); break;
    case 0x01: case 0x02: case 0x04: case 0x09: case 0x0B: case 0x16: case 0x17: case 0x19: case 0x1A: case 0x1E: done(c, 0x40); break;
    default: unknown(GSP, c);
    }
}
static void apt(u32* c, u8* tls) {
    u32* st = (u32*)(tls + 0x180);
    switch (c[0] >> 16) {
    case 0x01: if (!gAptLock) gAptLock = newMutex(); { u32 a = c[1]; done(c, 0xC2); c[2] = a; c[3] = 0; c[4] = 0; c[5] = kernelHandle(gAptLock); } break;
    case 0x02: gAptNotify = kernelEvent("apt", false); gAptParameter = kernelEvent("apt", false); kernelSignal(gAptParameter); gWakeup = true;
        done(c, 0x43); c[2] = 0x04000000; c[3] = kernelHandle(gAptNotify); c[4] = kernelHandle(gAptParameter); break;
    case 0x0D: case 0x0E: { bool take = c[0] >> 16 == 0x0D; u32 n = c[2];
        if (!gWakeup) { done(c, 0x40, 0xC8A0CFEF); break; }
        done(c, 0x104); c[2] = 0; c[3] = 1; c[4] = 0; c[5] = 0x10; c[6] = 0; c[7] = n << 14 | 2; c[8] = st[1]; if (take) gWakeup = false; break; }
    case 0x4B: { u32 n = c[3]; if (n) memset((void*)(uintptr_t)st[1], 0, n); done(c, 0x82); c[2] = 0; c[3] = n << 14 | 2; c[4] = st[1]; break; }
    case 0x56: done(c, 0x80); c[2] = 0; break;
    case 0x09: done(c, 0x80); c[2] = 1; break;
    case 0x05: done(c, 0x140); memset(c + 2, 0, 16); break;
    case 0x03: case 0x43: case 0x55: case 0x3E: case 0x3F: case 0x4F: case 0x50: case 0x51: case 0x0B: done(c, 0x40); break;
    default: unknown(APT, c);
    }
}
static Obj* openFile(File* x) { return newSession(FILE_, x); }
static void fs(u32* c) {
    switch (c[0] >> 16) {
    case 0x801: case 0x861: case 0x862: case 0x80D: case 0x80E: done(c, 0x40); break;
    case 0x863: done(c, 0x80); c[2] = 0; break;
    case 0x803: { TRACE("fs: open directly, archive %x\n", c[2]); done(c, 0x42); c[2] = 0x10; c[3] = kernelHandle(openFile(new File{nullptr, gRomfs, gRomfsSize, false, romOpen()})); break; }
    case 0x80C: { u32 id = c[1]; TRACE("fs: archive %x\n", id); done(c, 0xC0, id == 4 ? 0 : 0xC8804478); c[2] = id; c[3] = 1; break; }
    case 0x802: { std::string p = path(c[4], c[5], c[9]); u32 fl = c[6]; std::string full = std::string(gSaves) + "/" + p;
        FILE* f = fopen(full.c_str(), "r+b"); if (!f && (fl & 4)) f = fopen(full.c_str(), "w+b"); TRACE("fs: open %s %x: %d\n", p.c_str(), fl, f != nullptr);
        done(c, 0x42, f ? 0 : 0xC8804478); c[2] = 0x10; c[3] = f ? kernelHandle(openFile(new File{f, 0, 0, true})) : 0; break; }
    case 0x804: { std::string p = path(c[4], c[5], c[7]); std::string full = std::string(gSaves) + "/" + p; done(c, 0x40); gPending = hostLater([=] { if (remove(full.c_str())) c[1] = 0xC8804478; }); break; }
    case 0x808: { std::string p = path(c[4], c[5], c[10]); u64 n = (u64)c[8] << 32 | c[7]; std::string full = std::string(gSaves) + "/" + p; struct stat s;
        if (!stat(full.c_str(), &s)) { done(c, 0x40, 0xC82044B4); break; }
        TRACE("fs: create %s %u\n", p.c_str(), (u32)n); done(c, 0x40);
        gPending = hostLater([=] { FILE* f = fopen(full.c_str(), "wb"); if (f) { std::vector<u8> z(4096); for (u64 i = 0; i < n; i += 4096) fwrite(z.data(), 1, n - i < 4096 ? n - i : 4096, f); fclose(f); } else c[1] = 0xD9604400; }); break; }
    case 0x845: done(c, 0x140); c[2] = 0x80000; c[3] = 16; c[4] = 16; c[5] = 1; break; // GetFormatInfo
    case 0x84C: case 0x80F: done(c, 0x40); break;
    case 0x817: case 0x818: case 0x821: done(c, 0x80); c[2] = 1; break;
    default: unknown(FS, c);
    }
}
u64 gRead, gReadTime;
#ifdef __vita__
#include <psp2/kernel/processmgr.h>
static u64 clockNow() { return sceKernelGetProcessTimeWide(); }
#else
static u64 clockNow() { return 0; }
#endif
static void file(Obj* s, u32* c) {
    File* x = (File*)sessionData(s);
    auto size = [&]() -> u64 { if (!x->write) return x->size; fseeko(x->f, 0, SEEK_END); return (u64)ftello(x->f); };
    switch (c[0] >> 16) {
    case 0x802: { u64 at = (u64)c[2] << 32 | c[1]; u32 n = c[3], d = c[4], p = c[5]; u64 z = size(); if (at >= z) n = 0; else if (at + n > z) n = (u32)(z - at);
        u64 t0 = clockNow(); if (n && !x->write) gPending = hostRead(x->rom, (void*)(uintptr_t)p, n, x->base + at); else if (n) { fseeko(x->f, x->base + at, SEEK_SET); n = (u32)fread((void*)(uintptr_t)p, 1, n, x->f); } gRead += n; gReadTime += clockNow() - t0; TRACE("file: read %x %x\n", (u32)at, n);
        done(c, 0x82); c[2] = n; c[3] = d; c[4] = p; break; }
    case 0x803: { u64 at = (u64)c[2] << 32 | c[1]; u32 n = c[3], d = c[5], p = c[6]; done(c, 0x82); c[2] = n; c[3] = d; c[4] = p; FILE* f = x->f; gPending = hostLater([=] { fseeko(f, at, SEEK_SET); c[2] = (u32)fwrite((void*)(uintptr_t)p, 1, n, f); fflush(f); }); break; }
    case 0x804: { u64 z = size(); done(c, 0xC0); c[2] = (u32)z; c[3] = (u32)(z >> 32); break; }
    case 0x808: if (x->rom >= 0) { romClose(x->rom); x->rom = -1; } done(c, 0x40); if (x->f) { FILE* f = x->f; x->f = nullptr; gPending = hostLater([=] { fclose(f); }); } break;
    case 0x80B: done(c, 0x80); c[2] = 0; break;
    case 0x80C: { done(c, 0x42); c[2] = 0x10; c[3] = kernelHandle(openFile(new File{nullptr, x->base, x->size, false, romOpen()})); break; }
    case 0x805: { u64 z = (u64)c[2] << 32 | c[1]; fflush(x->f); if (ftruncate(fileno(x->f), z)) {} done(c, 0x40); break; }
    case 0x809: case 0x80A: done(c, 0x40); break;
    default: unknown(FILE_, c);
    }
}
static void dsp(u32* c, u8* tls) {
    static const u16 areas[15] = {0xBFFF, 0x9E92, 0x8680, 0xA792, 0x9430, 0x8400, 0x8540, 0x9492, 0x8710, 0x8410, 0xA912, 0xAA12, 0xAAD2, 0xAC52, 0xAC5C};
    u32* st = (u32*)(tls + 0x180);
    switch (c[0] >> 16) {
    case 0x11: { u32 d = c[4], p = c[5]; done(c, 0x82); c[2] = 1; c[3] = d; c[4] = p; break; }
    case 0x15: if (c[1] < 3 && c[2] < 4) gDspEvents[c[1]][c[2]] = c[4] ? kernelObject(c[4]) : nullptr; done(c, 0x40); break;
    case 0x16: if (!gDspSemaphore) gDspSemaphore = kernelEvent("dsp", true); done(c, 0x42); c[2] = 0; c[3] = kernelHandle(gDspSemaphore); break;
    case 0x0D: { u32 ch = c[1]; const u8* p = (const u8*)(uintptr_t)c[4];
        if (ch == 2) { TRACE("dsp: state %d\n", p[0]); if (p[0] == 0 || p[0] == 2) { gPipe[2].clear(); gPipe[2].push_back(15); gPipe[2].push_back(0); for (u16 a : areas) { gPipe[2].push_back(a & 255); gPipe[2].push_back(a >> 8); } dspReset(); gDspOn = true; kernelSignal(gDspEvents[2][2]); } else gDspOn = false; }
        done(c, 0x40); break; }
    case 0x10: { u32 ch = c[1] & 7, n = c[3] & 0xFFFF; auto& q = gPipe[ch]; if (q.size() < n) n = 0; memcpy((void*)(uintptr_t)st[1], q.data(), n); q.erase(q.begin(), q.begin() + n); done(c, 0x82); c[2] = n; c[3] = n << 14 | 2; c[4] = st[1]; break; }
    case 0x0C: { u32 a = c[1]; done(c, 0x80); c[2] = (u32)(uintptr_t)gDsp.at + 0x40000 + (a << 1); break; }
    case 0x1F: done(c, 0x80); c[2] = 0; break;
    case 0x07: case 0x12: case 0x13: case 0x14: case 0x17: done(c, 0x40); break;
    default: unknown(DSP, c);
    }
}
static void cfg(u32* c) {
    switch (c[0] >> 16) {
    case 0x01: { u32 n = c[1], id = c[2], d = c[3]; u8* p = (u8*)(uintptr_t)c[4]; memset(p, 0, n);
        if (id == 0x70001) p[0] = 1; else if (id == 0xA0002) p[0] = (u8)gLanguage;
        else if (id == 0x50005) { static const float v[8] = {62.f, 289.f, 76.8f, 46.08f, 10.f, 5.f, 55.58f, 21.57f}; memcpy(p, v, n < 32 ? n : 32); } else printf("cfg: block %x\n", id);
        done(c, 0x42); c[2] = d; c[3] = (u32)(uintptr_t)p; break; }
    case 0x02: done(c, 0x80); c[2] = 2; break;
    default: unknown(CFG, c);
    }
}
Obj* serviceCall(int s, Obj* o, u32* c, u8* tls) {
    gPending = nullptr;
    if (gTrace && !(s == GSP && (c[0] >> 16 == 8 || c[0] >> 16 == 0xC)) && !(s == DSP && (c[0] >> 16 == 0x13 || c[0] >> 16 == 0x14)) && s != FILE_) printf("%s %08x %x %x %x %x\n", kShort[s], c[0], c[1], c[2], c[3], c[4]);
    switch (s) {
    case SRV: switch (c[0] >> 16) {
        case 1: done(c, 0x40); break;
        case 2: done(c, 0x42); c[2] = 0; c[3] = kernelHandle(kernelEvent("srv", false)); break;
        case 5: { char n[9] = {}; memcpy(n, c + 1, 8); Obj* p = serviceOpen(n); TRACE("service %s: %d\n", n, p != nullptr); done(c, 0x42, p ? 0 : 0xD8E06406); c[2] = 0x10; c[3] = p ? kernelHandle(p) : 0; break; }
        case 9: case 10: case 12: done(c, 0x40); break;
        default: unknown(s, c); } break;
    case GSP: gsp(c); break;
    case APT: apt(c, tls); break;
    case HID: switch (c[0] >> 16) {
        case 0x0A: if (!gHidMemory) { gHidMemory = newMemory("hid", nullptr, 0x1000); for (auto& e : gHidEvents) e = kernelEvent("hid", false); }
            done(c, 0x47); c[2] = 0x14000000; c[3] = kernelHandle(gHidMemory); for (int i = 0; i < 5; i++) c[4 + i] = kernelHandle(gHidEvents[i]); break;
        case 0x11: case 0x12: gTilt = c[0] >> 16 == 0x11; if (gTrace) printf("accelerometer %d\n", gTilt); done(c, 0x40); break;
        case 0x13: case 0x14: gTurn = c[0] >> 16 == 0x13; if (gTrace) printf("gyroscope %d\n", gTurn); done(c, 0x40); break;
        case 0x15: { done(c, 0x80); float v = 14.375f; memcpy(c + 2, &v, 4); break; }
        case 0x16: { done(c, 0x180); static const s16 v[9] = {0, 6700, -6700, 0, 6700, -6700, 0, 6700, -6700}; memcpy(c + 2, v, 18); break; }
        default: unknown(s, c); } break;
    case FS: fs(c); break;
    case FILE_: file(o, c); break;
    case DSP: dsp(c, tls); break;
    case CFG: cfg(c); break;
    case NDM: case LCD: done(c, 0x40); break;
    case PTM: { u32 n = c[0] >> 16; done(c, 0x80); c[2] = n == 5 || n == 6 ? 1 : n == 7 ? 5 : 0; break; }
    case ERR: printf("the program reports an error: %08x %08x %08x\n", c[1], c[2], c[3]); done(c, 0x40); break;
    case IRRST: if (c[0] >> 16 == 1) { done(c, 0x43); c[2] = 0x04000000; gIrMemory.push_back(newMemory("irrst", nullptr, 0x1000)); c[3] = kernelHandle(gIrMemory.back()); c[4] = kernelHandle(kernelEvent("irrst", false)); } else done(c, 0x40); break;
    default: unknown(s, c);
    }
    return gPending;
}
