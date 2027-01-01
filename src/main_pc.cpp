#include <functional>
#include <cmath>
#ifndef __vita__
// On a PC, for looking at the program with no console: no picture; the GPU's work is listed or kept in a file.
#include "ctr.h"
#include "hud.h"
#include "pica.h"
#include "dsp.h"
#include <cstdlib>
#include <unistd.h>
#include <time.h>
extern u64 gRead; extern u32 gPad;
#include "render.h"
#include <map>
static std::map<u64, std::string> gRecipes; static FILE* gList; static int gScene = -1;
int devTexture(int old, int, int, int, const u32* const*) { static int n; return old < 0 ? n++ : old; }
int devAlpha(int old, int w, int h, int l, const u8*, bool) { return devTexture(old, w, h, l, nullptr); }
int devNative(int old, int w, int h, int l, const u8*, u32) { return devTexture(old, w, h, l, nullptr); }
void devDrop(int) {}
int devTarget(int, int) { static int n = 1 << 20; return n++; }
void devCopy(int, int, float, float) {}
void devClear(u32) {}
void devClearDepth() {}
int devFog(int old, const float*, int) { return old < 0 ? 0 : old; }
static bool gTr[2]; static int gDr[2], gPresents; extern int gFrameNow;
#include <array>
#include <unordered_map>
// STILL=1: whether what is drawn from stays as it is between the program's notices of having written
static std::vector<std::array<u32, 3>> gNotices; static u32 gNotice = 1; static u32 gNoticeBytes;
void renderTouched(u32, u32); u32 toPhysical(const void*); extern int gFrameNow; int gOffSay;
void gpuTouched(const void* p, u32 n) { static const bool real = getenv("REAL"); if (real) { if (u32 a = toPhysical(p)) renderTouched(a, n); static int now; if (gFrameNow != now) { now = gFrameNow; renderFrame(); } static int last; if (gFrameNow >= last + 200) { printf("COST frame %d: a frame %.1f hashes of %.1f KB, %.1f notices of %.0f KB\n", gFrameNow, gCost.hashes / 200., gCost.bytes / 204800., gCost.notices / 200., gCost.noticed / 200.); memset(&gCost, 0, sizeof gCost); last = gFrameNow; } } if (getenv("OFFS")) { static int k; if (gFrameNow >= 2700 && k++ < 40) printf("NOTICE frame %d %08x %x\n", gFrameNow, toPhysical(p), n); if (u32 a = toPhysical(p)) renderTouched(a, n); } if (!getenv("STILL")) return; u32 a = (u32)(uintptr_t)p; gNotice++; gNoticeBytes += n; if (gNotices.size() > 4000) gNotices.erase(gNotices.begin(), gNotices.begin() + 2000); gNotices.push_back({a, a + n, gNotice}); }
static void still(const Draw& d) {
    struct Seen { u64 hash; u32 when; int frame; }; static std::unordered_map<u64, Seen> all; static u64 same, touched, changed, broken, fresh, bytes; static int last;
    for (int i = 0; i < d.streams; i++) { const Stream& s = d.stream[i]; if (!s.size) continue; u64 h = 7; const u8* b = s.at; for (u32 k = 0; k < s.size; k++) h = (h ^ b[k]) * 0x100000001b3ull; u64 key = (u64)(u32)(uintptr_t)s.at << 32 | s.size; auto it = all.find(key); if (it == all.end()) { fresh += s.size; all[key] = {h, gNotice, gFrameNow}; continue; }
        Seen& q = it->second; bool t = false; for (size_t j = gNotices.size(); j-- && gNotices[j][2] > q.when;) if (gNotices[j][0] < (u32)(uintptr_t)s.at + s.size && (u32)(uintptr_t)s.at < gNotices[j][1]) { t = true; break; }
        if (h == q.hash) (t ? touched : same) += s.size; else if (t) changed += s.size; else { broken += s.size; static int said; if (gFrameNow - q.frame <= 3 && gFrameNow >= atoi(getenv("STILL")) && said++ < 300) printf("BROKEN %p %u frame %d, seen in %d\n", s.at, s.size, gFrameNow, q.frame); } q = {h, gNotice, gFrameNow}; }
    if (gFrameNow >= last + 200) { printf("STILL frame %d: same %llu KB, noticed but the same %llu, changed %llu, changed with no notice %llu, new %llu; notices %u KB in %u\n", gFrameNow, same >> 10, touched >> 10, changed >> 10, broken >> 10, fresh >> 10, gNoticeBytes >> 10, gNotice); same = touched = changed = broken = fresh = 0; gNoticeBytes = 0; last = gFrameNow; }
}
void devDraw(const Draw& d) { static const bool st = getenv("STILL"); if (st) still(d); if (d.off < 0) { if (gTr[d.target]) { gPresents++; if (getenv("SEQ")) printf("seq %d present before a draw on %d, had %d %d draws%s%s\n", gFrameNow, d.target, gDr[0], gDr[1], gTr[0] ? " upper" : "", gTr[1] ? " lower" : ""); gTr[0] = gTr[1] = false; gDr[0] = gDr[1] = 0; } gDr[d.target]++; }
    if (gList) for (bool v : {true, false}) { const Recipe& q = recipeNow(v); if (!gRecipes.count(q.key)) { std::string l = recipeLine(q); gRecipes[q.key] = l; fprintf(gList, "%s # %d\n", l.c_str(), gScene); fflush(gList); } } }
static FILE* gWave; int gFrameNow; static int gFrame, gStop = 300, gDumpAt = -1; static FILE* gDump; static u64 gHash; static u32 gLists, gBytes, gKinds[8];
static u64 hash(u64 h, const void* p, size_t n) { const u8* b = (const u8*)p; while (n--) h = (h ^ *b++) * 0x100000001b3ull; return h; }
void keepState() {
        if (getenv("CTR_STATE")) { FILE* f = fopen(getenv("CTR_STATE"), "wb"); const Region all[] = {gProgram, gData, gMod, gHeap, gLinear, gVram, gShared, {gTls.at - 0x82000, 0xA0000}, {gStackTop - 0x100000, 0x100000}};
            for (const Region& r : all) { u32 h[2] = {(u32)(uintptr_t)r.at, r.size}; fwrite(h, 4, 2, f); fwrite(r.at, 1, r.size, f); } fclose(f); }
}
void gpuCommand(const u32* c) {
    u32 k = c[0] & 0xFF; if (k < 8) gKinds[k]++; if (getenv("KINDS")) { static u32 n[8], b[8]; static int last; if (k < 8) { n[k]++; b[k] += k == 0 ? c[3] : k == 1 ? c[2] : 0; } if (gFrame >= last + 200) { last = gFrame; printf("KINDS %d:", gFrame); for (int i = 0; i < 5; i++) printf(" %d: %.1f x, %.1f KB;", i, n[i] / 200., b[i] / 204800.); printf("\n"); memset(n, 0, sizeof n); memset(b, 0, sizeof b); } }
    if (getenv("SEQ")) { int k = c[0] & 0xFF; if (k == 3) printf("seq %d transfer %08x>%08x %x %x %x\n", gFrame, toPhysical((void*)(uintptr_t)c[1]), toPhysical((void*)(uintptr_t)c[2]), c[3], c[4], c[5]); else if (k == 2) printf("seq %d fill %08x %x, %08x %x (%x)\n", gFrame, toPhysical((void*)(uintptr_t)c[1]), c[2], toPhysical((void*)(uintptr_t)c[4]), c[5], c[7]); }
    if (gDump) fwrite(c, 4, 8, gDump);
    if (gDump) { u32 m[3] = {toPhysical((void*)(uintptr_t)c[1]), toPhysical((void*)(uintptr_t)c[2]), 0}; fwrite(m, 4, 3, gDump); }
    gFrameNow = gFrame; if (k == 2 || k == 3) { u32 q[8]; memcpy(q, c, 32); if (c[1]) q[1] = toPhysical((void*)(uintptr_t)c[1]); if (k == 3) q[2] = toPhysical((void*)(uintptr_t)c[2]); if (k == 2 && c[1]) rFill(q); else if (k == 3 && c[5] & 0x20) rTransfer(q); }
    if (k == 1) picaRun((const u32*)(uintptr_t)c[1], c[2] / 4);
    if (k == 0) { u8* to = (u8*)(uintptr_t)c[2]; memmove(to, (void*)(uintptr_t)c[1], c[3]); gspInterrupt(6); }
    else if (k == 1) { gLists++; gBytes += c[2]; gHash = hash(gHash, (void*)(uintptr_t)c[1], c[2]); if (gDump) fwrite((void*)(uintptr_t)c[1], 1, c[2], gDump); gspInterrupt(5); }
    else if (k == 2) { bool two = c[1] && c[4]; if (c[1] && !two) gspInterrupt(0); if (c[4]) gspInterrupt(two ? 0 : 1); }
    else if (k == 3 || k == 4) { if (k == 3 && !(c[5] & 0x20)) { rShown(toPhysical((void*)(uintptr_t)c[1]), (c[4] >> 16) == 320); gTr[(c[4] >> 16) == 320 ? 1 : 0] = true; } gspInterrupt(4); }
}
static int gMonkey; extern s16 gPadX, gPadY, gPadCX; extern bool gTouch; extern u16 gTouchX, gTouchY;
// From place to place, by the program's own table of entrances: -g first:last (scenes), child and grown
static int gFrom = -1, gTo = -1, gEach = 420; static u8* gPlay; static int gWarpAt;
static u32& save(u32 o) { return *(u32*)place(0x587958 + o); }
#include "cheats.h"
static void state(u32* r) { cheatsTurn(r); gPlay = (u8*)(uintptr_t)r[0]; }
static void walk() {
    if (gFrom < 0 || gFrame < 3400 || !gPlay) return; *(s16*)&save(0x44) = 0x140; *(s16*)&save(0x42) = 0x140; if (getenv("ITEMS") && gFrame == 3500) { static const u8 k[16] = {0, 1, 2, 3, 4, 5, 6, 7, 9, 10, 12, 13, 14, 15, 16, 17}; memcpy(place(0x587958) + strtoul(getenv("ITEMS"), 0, 16), k, 16); }
    if (getenv("SAVE") && gFrame % 100 == 0) { printf("save"); for (int i = 0x60; i < 0x120; i++) printf(" %02x", place(0x587958)[i]); printf("\n"); fflush(stdout); } gScene = *(s16*)(gPlay + 0x104);
    if (gFrame % 100 == 0 && getenv("STATE")) { printf("%d: play %p scene %d next %d trigger %d type %d mode %x cs %x\n", gFrame, gPlay, gScene, *(s16*)(gPlay + 0x5C32), gPlay[0x5C2D], gPlay[0x5C76], save(0x14E4), save(8)); fflush(stdout); }
    static int stuck; stuck = gFrame > gWarpAt ? stuck + 1 : 0; if (stuck > 1500) { printf("LOST\n"); hostEnd(0); }
    if (gFrame < gWarpAt || *(s16*)(gPlay + 0x5C32) >= 0 || gPlay[0x5C2D]) return; static int step = gFrom; int age = ~step & 1, scene = step++ >> 1; // (twice the scene, and one when grown)
    const u8* t = place(0x543BB8); int e = -1; for (; scene * 2 <= gTo && e < 0;) { for (int i = 0; i < 1586 && e < 0; i++) if (t[i * 4] == scene && i % 4 == 0 && t[i * 4 + 8] == scene) e = i; for (int i = 0; i < 1586 && e < 0; i++) if (t[i * 4] == scene) e = i; if (e < 0) { age = 1; step = ++scene * 2 + 1; } }
    if (e < 0 || step - 1 > gTo) { printf("walked\n"); hostEnd(0); }
    printf("STEP %d: frame %d, to scene %d by %x, %s; was in %d\n", step - 1, gFrame, scene, e, age ? "child" : "grown", gScene); fflush(stdout);
    gPlay[0x5C00] = age; save(8) = 0; *(u16*)&save(0xC) = (u16)(scene * 0x2800); *(s16*)(gPlay + 0x5C32) = e; gPlay[0x5C2D] = 20; gPlay[0x5C76] = *(u16*)(t + 4 * e + 2) & 0x7F; gWarpAt = gFrame + (getenv("EACH") ? atoi(getenv("EACH")) : gEach);
}
static void monkey() { // plays, always alike
    static u32 r = 1; if (!gMonkey || gFrame < 400) return; if (gFrame == 400) r = gMonkey;
    if (gFrame % 12 == 0) { r = r * 1103515245 + 12345; u32 q = r >> 16 & 31; static const u32 k[32] = {1,1,1,1,1,1,1,1,1,8,8,2,0x800,0x400,0x100,0x200,0x10,0x20,0x40,0x80,1,1,0x80,0x10,0,0,0,0,1,1,1,0x80};
        gPad = k[q]; r = r * 1103515245 + 12345; int d = r >> 16 & 15; gPadX = d == 1 ? 150 : d == 2 ? -150 : 0; gPadY = d >= 3 && d < 9 ? 150 : d == 9 ? -150 : 0;
        r = r * 1103515245 + 12345; gTouch = (r >> 16 & 15) == 0; gTouchX = (r >> 20) % 320; gTouchY = (r >> 12) % 240; }
    if (gFrame % 12 == 6) { gPad = 0; gTouch = false; }
    static const char* keys = getenv("KEYS"); static int from = getenv("KEYSFROM") ? atoi(getenv("KEYSFROM")) : 0; if (keys && gFrame >= from) { gPad = 0; gPadX = gPadY = 0; gTouch = false; for (const char* q = keys; *q;) { char* e; u32 f = (u32)strtoul(q, &e, 10), b = *e == ':' ? (u32)strtoul(e + 1, &e, 16) : 0; if ((u32)gFrame >= f && (u32)gFrame < f + 6) { gPad = b & 0xFFFF; gPadY = b >> 16 & 1 ? 150 : b >> 17 & 1 ? -150 : 0; gPadX = b >> 18 & 1 ? 150 : b >> 19 & 1 ? -150 : 0; } q = *e == ',' ? e + 1 : e; if (*e && *e != ',') break; } } // KEYS=frame:buttons,...
    { static const char* c = getenv("CHEATS"); static bool first = true; if (first && c) { first = false; for (int i = 0; i < 8 && c[i]; i++) ((bool*)&gCheats)[i] = c[i] == '1'; } cheatsApply(); if (c && gFrame % 200 == 0) { u8* v = place(0x587958); printf("CHEAT %d: hearts %x/%x magic %d %d rupees %d time %x items %02x %02x %02x ammo %d %d %d %d knife %d up %x\n", gFrame, *(u16*)(v + 0x44), *(u16*)(v + 0x42), v[0x46], v[0x47], *(u16*)(v + 0x48), *(u16*)(v + 0xC), v[0x8C], v[0x8E], v[0x8F], v[0xA6], v[0xA7], v[0xA8], v[0xA9], *(u16*)(v + 0x4A), *(u32*)(v + 0xB8)); } } // CHEATS=11111111: ammo, hearts, jump, keys, knife, magic, rupees, time
    static int second = -1; if (second < 0) second = getenv("CSTICK") ? atoi(getenv("CSTICK")) : 0; if (second) gPadCX = (s16)second; // (the second stick held to one side)
}
void gpuSwap(int, const u32*) {}
static void shut();
void gpuVblank() {
    shut();
    if (gLists) { printf("%4d: %u lists %u bytes %016llx read %llu\n", gFrame, gLists, gBytes, (unsigned long long)gHash, (unsigned long long)gRead); fflush(stdout); }
    gLists = gBytes = 0; gHash = 0xcbf29ce484222325ull; gFrame++; monkey(); walk();
    static int kept; static const int most = getenv("DUMPS") ? atoi(getenv("DUMPS")) : 2; if (gDump && ++kept == most) { if (getenv("LATE")) { fseek(gDump, 0, SEEK_SET); fwrite(gLinear.at, 1, gLinear.size, gDump); } fclose(gDump); gDump = nullptr; kept = 0; } // (a frame is two of these)
    static const int from = getenv("FROM") ? atoi(getenv("FROM")) : 0; if (gDumpAt > 0 && gFrame >= from && gFrame % gDumpAt == 0) { { char n[32]; snprintf(n, sizeof n, "frame%d.bin", gFrame); gDump = fopen(n, "wb"); } fwrite(gLinear.at, 1, gLinear.size, gDump); fwrite(gVram.at, 1, gVram.size, gDump); fwrite(&gPica, 1, sizeof gPica, gDump); }
    if (gFrame >= gStop) {
        if (getenv("STACKS")) {} keepState(); if (gWave) fclose(gWave); fflush(stdout); _exit(0); }
}
#include <signal.h>
#include <ucontext.h>
static bool gWords = getenv("WORDS");
void backtrace(u32* r);
static u32 old(u32 a) { if (a - (u32)(uintptr_t)gMod.at < gMod.size) return a - (u32)(uintptr_t)gMod.at + 0x5C7000; if (a - (u32)(uintptr_t)gProgram.at < 0x3F9000) return a - (u32)(uintptr_t)gProgram.at + 0x100000; if (a - (u32)(uintptr_t)gData.at < gData.size) return a - (u32)(uintptr_t)gData.at + 0x4F9000; return a; }
#include <sys/mman.h>
static u8* gOld; static u32 gOldHits;
static void learn(const char* rom) { (void)rom; gOld = (u8*)mmap((void*)0x100000, 0x4C7000, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0); if (gOld != (u8*)0x100000) { printf("no copy\n"); return; } memcpy(gOld, gProgram.at, 0x3F9000); memcpy(gOld + 0x3F9000, gData.at, 0xCE000); mprotect(gOld, 0x4C7000, PROT_NONE); }
static void shut() { if (gOldHits) { mprotect(gOld, 0x4C7000, PROT_NONE); gOldHits = 0; } }
static void fault(int, siginfo_t* i, void* c) {
    { u32 a = (u32)(uintptr_t)i->si_addr; if (gOld && a >= 0x100000 && a < 0x5C7000) { auto& m = ((ucontext_t*)c)->uc_mcontext; static std::map<u64, int> seen; u64 k = (u64)m.arm_pc << 32 | a; if (!seen[k]++) { printf("OLD: %08x by %06x lr %06x scene %d\n", a, old(m.arm_pc), old(m.arm_lr), gScene); fflush(stdout); } mprotect((void*)(a & ~0xFFFu), 0x1000, PROT_READ | PROT_WRITE); gOldHits++; return; } }
    auto& m = ((ucontext_t*)c)->uc_mcontext; u32* r = (u32*)&m.arm_r0;
    printf("fault: pc %06x lr %06x at %08x\n", old(m.arm_pc), old(m.arm_lr), (u32)(uintptr_t)i->si_addr);
    for (int k = 0; k < 14; k++) printf(" r%d %08x(%06x)", k, r[k], old(r[k])); printf("\n"); fflush(stdout);
    if (gWords) { u32* q = (u32*)(uintptr_t)m.arm_sp; for (int i = 0; i < 90; i++) { u32 v = q[i]; if (i % 10 == 0) printf("\n "); printf(" %x", v); continue; if (v >= 0x100010 && v < 0x61c000) { u32 w = *(u32*)place((v & ~3u) - 4); if ((w >> 24 & 15) == 11 || (v & 1)) printf(" %x:%06x", i * 4, v); } } printf("\n"); }
    u32 f[11] = {}; f[10] = m.arm_sp; if (m.arm_sp) backtrace(f); fflush(stdout); _exit(9);
}
u64 hostTicks(u64 t) { return t; }
bool hostMotion(float* g, float* a) { // TURN=from:to:left:up[:lean] degrees a second, and how far from lying flat the console is held
    static float v[5] = {0, 0, 0, 0, 40}, up[3]; static bool first = true; static u64 last; if (first) { first = false; if (getenv("TURN")) sscanf(getenv("TURN"), "%f:%f:%f:%f:%f", v, v + 1, v + 2, v + 3, v + 4); up[1] = sinf(v[4] / 57.29578f); up[2] = cosf(v[4] / 57.29578f); last = kernelTicks(); }
    float dt = (kernelTicks() - last) / 268111856.f; last = kernelTicks(); bool on = gFrame >= v[0] && gFrame < v[1]; float k = on ? sinf(3.14159f * (gFrame - v[0]) / (v[1] - v[0])) / 57.29578f : 0; static u32 r = 1; for (int i = 0; i < 3; i++) { r = r * 1103515245 + 12345; g[i] = up[i] * v[2] * k + ((r >> 16 & 255) - 127.5f) * 0.0001f; } g[0] += v[3] * k; // (as a hand does it: a perfectly even turn is taken for a fault of the sensor)
    float c[3] = {g[1] * up[2] - g[2] * up[1], g[2] * up[0] - g[0] * up[2], g[0] * up[1] - g[1] * up[0]}, n = 0; for (int i = 0; i < 3; i++) { up[i] -= c[i] * dt; n += up[i] * up[i]; } n = sqrtf(n); for (int i = 0; i < 3; i++) a[i] = up[i] /= n; return true;
}
Obj* hostLater(std::function<void()> work) { work(); return nullptr; }
u64 hostClock() { return 4007622840000ull + kernelTicks() / 268112; } // (always the same day: what is played is always alike)
void hostIdle(u64) {}
void hostWake() {}
void hostHeard(int) {}
u32 romRead(int f, void* p, u32 n, u64 at);
Obj* hostRead(int f, void* p, u32 n, u64 at) { romRead(f, p, n, at); return nullptr; }
void hostDspFrame() { s16 b[320]; dspFrame(b); if (gWave) fwrite(b, 4, 160, gWave); servicesDspDone(); }
void hostInput() {}

void hostEnd(int why) { if (gWave) fclose(gWave); fflush(stdout); _exit(why); }
void hostClear(void* p, u32 n) { __builtin___clear_cache((char*)p, (char*)p + n); }
int main(int n, char** v) {
    setvbuf(stdout, nullptr, _IOFBF, 65536);
    for (int i = 2; i < n; i++) { if (!strcmp(v[i], "-t")) gTrace++; else if (!strcmp(v[i], "-o")) gModAt = v[++i]; else if (!strcmp(v[i], "-n")) gStop = atoi(v[++i]); else if (!strcmp(v[i], "-l")) gList = fopen(v[++i], "a"); else if (!strcmp(v[i], "-g")) { sscanf(v[++i], "%d:%d", &gFrom, &gTo); gHooks.push_back({0x417014, state}); extern bool gDspQuick; gDspQuick = true; gStop = 1 << 30; } else if (!strcmp(v[i], "-w")) gWave = fopen(v[++i], "wb"); else if (!strcmp(v[i], "-m")) gMonkey = atoi(v[++i]); else if (!strcmp(v[i], "-d")) gDumpAt = atoi(v[++i]); }
    if (!memoryInit() || !programLoad(v[1])) return 1;
    romPrograms();
    if (getenv("LEARN")) learn(v[1]);
    struct sigaction a = {}; a.sa_sigaction = fault; a.sa_flags = SA_SIGINFO | SA_ONSTACK; sigaction(SIGSEGV, &a, nullptr); sigaction(SIGILL, &a, nullptr); sigaction(SIGBUS, &a, nullptr);
    fflush(stdout); kernelRun();
}
#endif
