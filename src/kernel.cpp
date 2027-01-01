// The 3DS's kernel calls. The program's threads are stacks of ours, all on one thread of the system below: one runs at
// a time, as on the console's one core for programs, and the one in front changes only inside a call.
#include "ctr.h"
#include <cstdlib>
#include <alloca.h>
#include <string>
#include <vector>
#include <algorithm>
#include <atomic>

enum Kind { THREAD, MUTEX, SEMAPHORE, EVENT, TIMER, MEMORY, ARBITER, SESSION, PROCESS, LIMIT };
struct Thread;
struct Obj {
    Kind kind; int refs = 1; std::string name;
    bool sticky = false; int count = 0; Thread* owner = nullptr; int depth = 0;  // events, mutexes, semaphores
    u64 at = 0, every = 0;                                                       // timers
    u8* mem = nullptr; u32 size = 0; int which = -1;                             // memory
    int service = -1; void* data = nullptr;                                      // sessions
};
struct Thread : Obj {
    u32 entry, arg, stack; int prio; u32* sp; u8* host; u32 hostTop; int place;
    bool ready = false, done = false; u64 order = 0;
    std::vector<Obj*> wait; bool all = false; u64 until = 0; bool timed = false; bool sleeping = false; u32 arbiter = 0;
    int index = -1; u32 result = 0; u8* tls;
};
static std::vector<Thread*> gThreads;
static Thread* gCurrent;
extern "C" { u8* ctrTls; u32 ctrStack; void ctrSwitch(u32** from, u32* to); } // (of the one in front)
static u64 gOrder, gTicks, gNextVblank = VBLANK, gNextDsp = DSP_FRAME, gNextHid = TICKS / 250;
static std::vector<Obj*> gHandles(1, nullptr);
int gTrace; u32 gCalls[64], gSwitches;
static int gNextTls;

u64 kernelTicks() { return gTicks; }
u8* kernelTls() { return ctrTls; }
u32 kernelHandle(Obj* o) {
    o->refs++;
    for (size_t i = 1; i < gHandles.size(); i++) if (!gHandles[i]) { gHandles[i] = o; return 0x20000 | (u32)i; }
    gHandles.push_back(o); return 0x20000 | (u32)(gHandles.size() - 1);
}
Obj* kernelObject(u32 h) {
    if (h == 0xFFFF8000u) return gCurrent;
    u32 i = h & 0xFFFF; return (h >> 16) == 2 && i < gHandles.size() ? gHandles[i] : nullptr;
}
Obj* kernelEvent(const char* name, bool sticky) { Obj* o = new Obj{EVENT}; o->name = name; o->sticky = sticky; return o; }

static bool available(Obj* o, Thread* t) {
    switch (o->kind) {
    case THREAD: return static_cast<Thread*>(o)->done;
    case MUTEX: return o->owner == nullptr || o->owner == t;
    case SEMAPHORE: case EVENT: case TIMER: return o->count > 0;
    default: return true;
    }
}
static void take(Obj* o, Thread* t) {
    if (o->kind == MUTEX) { o->owner = t; o->depth++; }
    else if (o->kind == SEMAPHORE) o->count--;
    else if ((o->kind == EVENT || o->kind == TIMER) && !o->sticky) o->count = 0;
}
static void makeReady(Thread* t) { t->ready = true; t->order = ++gOrder; t->wait.clear(); t->sleeping = false; t->arbiter = 0; t->timed = false; }
static bool tryWait(Thread* t) {
    if (t->all) {
        for (Obj* o : t->wait) if (!available(o, t)) return false;
        for (Obj* o : t->wait) take(o, t);
        t->index = 0; return true;
    }
    for (size_t i = 0; i < t->wait.size(); i++) if (available(t->wait[i], t)) { take(t->wait[i], t); t->index = (int)i; return true; }
    return false;
}
static void wake() { // in the order of their priorities
    std::vector<Thread*> w;
    for (Thread* t : gThreads) if (!t->ready && !t->done && !t->wait.empty()) w.push_back(t);
    std::stable_sort(w.begin(), w.end(), [](Thread* a, Thread* b) { return a->prio != b->prio ? a->prio < b->prio : a->order < b->order; });
    for (Thread* t : w) if (tryWait(t)) { t->result = 0; makeReady(t); }
}
void kernelSignal(Obj* e) { if (e) { e->count = 1; wake(); } }

// What the chips' own threads have to say: heard by the program at its next call.
static std::atomic<int> gPosted[16];
void kernelPost(int what) { gPosted[what].fetch_add(1); hostWake(); }
static void hear() { for (int i = 0; i < 16; i++) if (gPosted[i].load(std::memory_order_relaxed)) for (int n = gPosted[i].exchange(0); n-- > 0;) if (i < 7) gspInterrupt(i); else if (i == 7) servicesDspDone(); else hostHeard(i); }
static Thread* best() {
    Thread* b = nullptr;
    for (Thread* t : gThreads) if (t->ready && !t->done && (!b || t->prio < b->prio || (t->prio == b->prio && t->order < b->order))) b = t;
    return b;
}
static void timeTo(u64 now) {
    gTicks = std::max(gTicks, now);
    for (Thread* t : gThreads) if (!t->ready && !t->done && t->timed && t->until <= gTicks) {
        t->result = t->sleeping ? 0 : 0x09401BFE; t->index = -1; makeReady(t);
    }
    if (gTicks > gNextVblank + TICKS / 2) { gNextVblank = gNextDsp = gNextHid = gTicks; } // (after a long halt: not all that was missed)
    while (gNextHid <= gTicks) { gNextHid += TICKS / 250; servicesHid(); }
    while (gNextDsp <= gTicks) { gNextDsp += DSP_FRAME; servicesDspFrame(); }
    while (gNextVblank <= gTicks) { gNextVblank += VBLANK; servicesVblank(); }
    wake();
}
static u64 nextTime() {
    u64 n = std::min(gNextVblank, std::min(gNextDsp, gNextHid));
    for (Thread* t : gThreads) if (!t->ready && !t->done && t->timed) n = std::min(n, t->until);
    return n;
}
static void enter(Thread* b) { ctrTls = b->tls; ctrStack = b->hostTop; }
static void schedule(Thread* self) {
    Thread* b;
    while (!(b = best())) { hostIdle(nextTime()); hear(); timeTo(hostTicks(nextTime())); }
    if (b != gCurrent) { gCurrent = b; enter(b); gSwitches++; ctrSwitch(&self->sp, b->sp); }
}
static void block(Thread* t, s64 ns) {
    t->ready = false;
    if (ns >= 0) { t->timed = true; t->until = gTicks + (u64)(ns / 1000 * 268) + (u64)(ns % 1000 * 268 / 1000) + 1; }
    schedule(t);
}
extern "C" void ctrBegin(); // asm: a new thread comes here with entry, arg and stack in r4-r6
// The Vita ends a program whose stack pointer is not in its thread's stack when it looks (in calls, and now and then): so
// every thread's two stacks are inside of ours, below the calls' and above the program's own. The place the program
// has for one is left empty; what it puts there for the thread to read is found by the argument.
extern const int kStacks = 24; extern const u32 kStackSize = 128 * 1024; u8* gStacks; static std::vector<int> gFree;
static Thread* newThread(u32 entry, u32 arg, u32 stack, int prio) {
    Thread* t = new Thread; t->kind = THREAD; t->entry = entry; t->arg = arg; t->stack = stack; t->prio = prio;
    int place = -1; // (one of a thread that is gone, or a new one)
    if (!gFree.empty()) { place = gFree.back(); gFree.pop_back(); } else place = gNextTls++;
    if (place >= kStacks) { printf("too many threads\n"); hostEnd(6); }
    t->place = place; t->tls = gTls.at + 0x200 * place; memset(t->tls, 0, 0x200);
    gThreads.push_back(t); makeReady(t);
    const u32 size = kStackSize; t->host = gStacks + size * place; t->hostTop = ((u32)(uintptr_t)t->host + size / 2 - 64) & ~15u;
    u32* sp = (u32*)(uintptr_t)t->hostTop - 26; memset(sp, 0, 26 * 4); // d8-d15, r3-r11, lr
    sp[17] = entry; sp[18] = arg; sp[19] = ((u32)(uintptr_t)t->host + size - 64) & ~15u; sp[25] = (u32)(uintptr_t)&ctrBegin; t->sp = sp;
    return t;
}
extern "C" void ctrDead(u32 pc, u32 lr) { printf("stopped: pc %08x lr %08x\n", pc, lr); hostEnd(3); }

static u32 site(u32* r) { const u32* b = (const u32*)(uintptr_t)r[9] + 1; return (u32)(uintptr_t)(b + 2 + ((s32)(*b << 8) >> 8) - 1) - (u32)(uintptr_t)gProgram.at + 0x100000; }
extern const int kStacks; extern const u32 kStackSize; extern u8* gStacks;
void backtrace(u32* r) { u32* sp = (u32*)(uintptr_t)r[10]; printf("  from"); int k = 0; // (what looks like a way back)
    for (int i = 0; i < 400 && k < 14 && sp + i < (u32*)(gStacks + kStacks * kStackSize); i++) { u32 v = sp[i] - (u32)(uintptr_t)gProgram.at; if (v > 4 && v < 0x3f9000 && !(v & 3) && (*(u32*)(gProgram.at + v - 4) >> 24 & 15) == 11) { printf(" %06x", v + 0x100000); k++; } }
    printf("\n"); }
volatile u32 gLastCall, gLastSite; // for who looks whether the program goes on
u32 ctrSvc(u32 n, u32* r) {
    if (n >= 0x100) { gHooks[n - 0x100].run(r); return 0; }
    Thread* t = gCurrent; gTicks = hostTicks(gTicks + 300); gCalls[n & 63]++;
    hear(); if (nextTime() <= gTicks) timeTo(gTicks);
    if (n < 0x100) { gLastCall = n; gLastSite = site(r); }
    if (gTrace > 1) printf("%06x [%2d] svc %02x %08x %08x %08x %08x %08x\n", site(r), (int)(std::find(gThreads.begin(), gThreads.end(), t) - gThreads.begin()), n, r[0], r[1], r[2], r[3], r[4]);
#ifndef __vita__
    { static int at = -2, k; if (at == -2) at = getenv("CTR_AT") ? atoi(getenv("CTR_AT")) : -1;
      if (at >= 0 && n != 0x28 && t == gThreads[0] && k++ == at) { void keepState(); keepState(); hostEnd(0); } }
#endif
    if (r[10] - (u32)(uintptr_t)gStacks > kStacks * kStackSize) { printf("%06x: a stack elsewhere, %08x\n", site(r), r[10]); hostEnd(7); }
    if (gTrace > 2) backtrace(r);
    switch (n) {
    case 0x01: { // ControlMemory
        static u32 heap, linear; u32 op = r[0], size = r[3], at = r[1];
        TRACE("memory: %x at %08x size %x\n", op, at, size);
        if ((op & 0xFF) == 3) {
            if (op & 0x10000) { at = (u32)(uintptr_t)gLinear.at + linear; linear += size; if (linear > gLinear.size) ctrDead(1, size); }
            else { if (size + (at - (u32)(uintptr_t)gHeap.at) > gHeap.size) ctrDead(2, size); heap += size; }
            r[1] = at; r[0] = 0;
        } else { r[0] = 0; r[1] = at; }
        break; }
    case 0x02: { u32 S = (u32)(uintptr_t)gShared.at, a = r[2]; bool used = a - S < 0x8000; r[0] = 0; // QueryMemory: asked by the mod, for a free place in the shared part
        if (a - S < 0x10000) { r[1] = used ? S : S + 0x8000; r[2] = 0x8000; } else { r[1] = a & ~0xFFFu; r[2] = 0x40000000 - (a & 0x3FFFFFFF & ~0xFFFu); } r[3] = used ? 3 : 0; r[4] = used ? 4 : 0; r[5] = 0; break; }
    case 0x2A: r[0] = 0; r[1] = r[2] = 0; break; // GetSystemInfo
    case 0x03: printf("the program ends\n"); hostEnd(0);
    case 0x08: { Thread* x = newThread(r[1], r[2], r[3], (int)r[0]); r[1] = kernelHandle(x); TRACE("thread: entry %08x arg %08x stack %08x priority %d\n", x->entry, x->arg, x->stack, x->prio); r[0] = 0; schedule(t); break; }
    case 0x09: t->done = true; t->ready = false;
        for (Obj* o : gHandles) if (o && o->kind == MUTEX && o->owner == t) { o->owner = nullptr; o->depth = 0; }
        gFree.push_back(t->place); gThreads.erase(std::find(gThreads.begin(), gThreads.end(), t)); wake(); schedule(t); break;
    case 0x0A: { s64 ns = (s64)((u64)r[1] << 32 | r[0]);
        if (ns == 0) { t->order = ++gOrder; schedule(t); } else { t->sleeping = true; block(t, ns); } r[0] = 0; break; }
    case 0x0B: { Obj* o = kernelObject(r[1]); r[0] = 0; r[1] = o && o->kind == THREAD ? ((Thread*)o)->prio : 0; break; }
    case 0x0C: { Obj* o = kernelObject(r[0]); if (o && o->kind == THREAD) ((Thread*)o)->prio = (int)r[1]; r[0] = 0; schedule(t); break; }
    case 0x13: { Obj* o = new Obj{MUTEX}; if (r[1]) { o->owner = t; o->depth = 1; } r[1] = kernelHandle(o); r[0] = 0; break; }
    case 0x14: { Obj* o = kernelObject(r[0]); r[0] = 0; if (o && o->kind == MUTEX && o->owner == t && --o->depth <= 0) { o->owner = nullptr; o->depth = 0; wake(); schedule(t); } break; }
    case 0x15: { Obj* o = new Obj{SEMAPHORE}; o->count = (int)r[1]; r[1] = kernelHandle(o); r[0] = 0; break; }
    case 0x16: { Obj* o = kernelObject(r[1]); int c = o ? o->count : 0; if (o) o->count += (int)r[2]; r[1] = c; r[0] = 0; wake(); schedule(t); break; }
    case 0x17: { Obj* o = kernelEvent("event", r[1] == 1); r[1] = kernelHandle(o); r[0] = 0; break; }
    case 0x18: { Obj* o = kernelObject(r[0]); r[0] = 0; kernelSignal(o); schedule(t); break; }
    case 0x19: { Obj* o = kernelObject(r[0]); r[0] = 0; if (o) o->count = 0; break; }
    case 0x1E: { Obj* o = new Obj{MEMORY}; o->mem = (u8*)(uintptr_t)r[1]; o->size = r[2]; r[1] = kernelHandle(o); r[0] = 0; break; }
    case 0x1F: { Obj* o = kernelObject(r[0]); TRACE("map: %08x at %08x (%s)\n", r[0], r[1], o ? o->name.c_str() : "?"); if (o && !o->mem) o->mem = (u8*)(uintptr_t)r[1]; r[0] = 0; break; }
    case 0x20: r[0] = 0; break;
    case 0x21: { Obj* o = new Obj{ARBITER}; r[1] = kernelHandle(o); r[0] = 0; break; }
    case 0x22: { // ArbitrateAddress
        u32 at = r[1], type = r[2]; s32 value = (s32)r[3]; s64 ns = (s64)((u64)r[5] << 32 | r[4]); s32* p = (s32*)(uintptr_t)at;
        r[0] = 0;
        if (type == 0) { s32 left = value;
            while (left != 0) { Thread* w = nullptr;
                for (Thread* x : gThreads) if (!x->ready && !x->done && x->arbiter == at && (!w || x->prio < w->prio || (x->prio == w->prio && x->order < w->order))) w = x;
                if (!w) break; w->result = 0; makeReady(w); if (left > 0) left--; }
            schedule(t);
        } else if (*p < value) {
            if (type == 2 || type == 4) *p -= 1;
            t->arbiter = at; block(t, type >= 3 ? ns : -1); r[0] = t->result;
        }
        break; }
    case 0x23: { u32 i = r[0] & 0xFFFF; Obj* o = kernelObject(r[0]); if (o && i < gHandles.size() && (r[0] >> 16) == 2) { gHandles[i] = nullptr; if (--o->refs <= 1 && o->kind != THREAD && o->kind != SESSION && o->name == "event") delete o; } r[0] = 0; break; }
    case 0x24: case 0x25: {
        s64 ns; bool all = false; std::vector<Obj*> w;
        if (n == 0x24) { ns = (s64)((u64)r[3] << 32 | r[2]); w.push_back(kernelObject(r[0])); }
        else { ns = (s64)((u64)r[4] << 32 | r[0]); const u32* h = (const u32*)(uintptr_t)r[1]; for (u32 i = 0; i < r[2]; i++) w.push_back(kernelObject(h[i])); all = r[3] != 0; }
        for (Obj* o : w) if (!o) { printf("wait: a handle that is none\n"); r[0] = 0xD8E007F7; goto end; }
        t->wait = w; t->all = all; t->result = 0;
        if (tryWait(t)) { t->wait.clear(); r[0] = 0; schedule(t); }
        else if (ns == 0) { t->wait.clear(); t->index = -1; r[0] = 0x09401BFE; schedule(t); }
        else { block(t, ns); r[0] = t->result; }
        if (n == 0x25) r[1] = (u32)t->index;
        break; }
    case 0x27: { Obj* o = kernelObject(r[1]); if (r[1] == 0xFFFF8001u) o = new Obj{PROCESS}; r[1] = o ? kernelHandle(o) : 0; r[0] = o ? 0 : 0xD8E007F7; break; }
    case 0x28: r[0] = (u32)gTicks; r[1] = (u32)(gTicks >> 32); break;
    case 0x2D: { const char* name = (const char*)(uintptr_t)r[1]; Obj* o = serviceOpen(name); TRACE("port %s\n", name); r[1] = o ? kernelHandle(o) : 0; r[0] = o ? 0 : 0xD88007FA; break; }
    case 0x32: { Obj* o = kernelObject(r[0]);
        if (!o || o->kind != SESSION) { printf("request on %08x\n", r[0]); r[0] = 0xD8E007F7; break; }
        Obj* w = serviceCall(o->service, o, (u32*)(t->tls + 0x80), t->tls);
        if (w && !available(w, t)) { t->wait = {w}; t->all = false; block(t, -1); } else if (w) take(w, t);
        r[0] = 0; if (!w) schedule(t); break; }
    case 0x35: r[0] = 0; r[1] = 0x20; break;
    case 0x37: r[0] = 0; r[1] = (u32)(std::find(gThreads.begin(), gThreads.end(), t) - gThreads.begin()) + 1; break;
    case 0x38: { Obj* o = new Obj{LIMIT}; r[1] = kernelHandle(o); r[0] = 0; break; }
    case 0x39: case 0x3A: { s64* v = (s64*)(uintptr_t)r[0]; const u32* k = (const u32*)(uintptr_t)r[2]; // 1: memory
        for (u32 i = 0; i < r[3]; i++) v[i] = k[i] == 1 ? (n == 0x39 ? 0x04000000 : (s64)0x4CC000) : k[i] == 0 ? 0x18 : 0x20;
        r[0] = 0; break; }
    case 0x3C: printf("the program stops itself: reason %x\n", r[0]); hostEnd(4);
    case 0x3D: printf("say: %.*s\n", (int)r[1], (const char*)(uintptr_t)r[0]); r[0] = 0; break;
    default: printf("svc %02x is not made\n", n); hostEnd(4);
    }
end:
    return 0;
}
Obj* newSession(int service, void* data) { Obj* o = new Obj{SESSION}; o->service = service; o->data = data; return o; }
void* sessionData(Obj* o) { return o->data; }
Obj* newMemory(const char* name, u8* at, u32 size) { Obj* o = new Obj{MEMORY}; o->name = name; o->mem = at; o->size = size; return o; }
Obj* newMutex() { return new Obj{MUTEX}; }
u8* objectMemory(Obj* o) { return o->mem; }
void kernelClear(Obj* o) { o->count = 0; }

void kernelRun() {
    gStacks = (u8*)(((uintptr_t)alloca(kStacks * kStackSize + 64) + 63) & ~63u);
    Thread* m = newThread(gEntry, 0, (u32)(uintptr_t)gStackTop, 0x30);
    gCurrent = m; enter(m); static u32* here; ctrSwitch(&here, m->sp);
}
