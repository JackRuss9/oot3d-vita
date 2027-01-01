// ctr-vita: a 3DS program run by the console's own processor. What the program finds around it.
#pragma once
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>
typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32; typedef uint64_t u64;
typedef int16_t s16; typedef int32_t s32; typedef int64_t s64;

constexpr u64 TICKS = 268111856ull;      // a second
constexpr u64 VBLANK = 4481136ull;       // 59.83 Hz
constexpr u64 DSP_FRAME = 1310252ull;    // 160 samples at 32728 Hz

// memory.cpp: where the program's memory is. A program's pointer is a pointer here.
struct Region { u8* at; u32 size; };
extern Region gProgram, gData, gHeap, gLinear, gVram, gDsp, gShared, gTls, gMod;
extern u8 *gStackTop, *gConfigPage, *gStubs; extern u8* gSharedPage;
bool memoryInit();
u8* physical(u32 pa);                    // the chips' addresses, as in the GPU's lists; nullptr: none there
u32 toPhysical(const void* p);

// program.cpp
bool programLoad(const char* rom);
extern bool gModOn; extern const char* gModAt; // the mod for one screen: whether it is in use, and where to look for it
extern u32 gEntry, gStackSize; extern u64 gRomfs, gRomfsSize; extern const char* gRom;

struct Hook { u32 at; void (*run)(u32* r); }; // r0-r7, r12 of the program
extern std::vector<Hook> gHooks;         // to be filled before programLoad
u8* place(u32 address);                  // where an address of the program's own is here

// kernel.cpp
struct Obj;
void kernelRun();
void kernelSignal(Obj* event);
Obj* kernelEvent(const char* name, bool sticky);
u32 kernelHandle(Obj* o);
Obj* kernelObject(u32 handle);
u64 kernelTicks();
extern "C" u32 ctrSvc(u32 number, u32* r);
u8* kernelTls();
extern int gTrace;
#define TRACE(...) do { if (gTrace) { printf(__VA_ARGS__); } } while (0)

// services.cpp
Obj* serviceOpen(const char* name);
Obj* serviceCall(int service, Obj* session, u32* cmd, u8* tls);
void servicesVblank();
void servicesDspFrame();
void servicesHid();
u8* serviceShared(int which);

// gpu.cpp
void gpuCommand(const u32* c);           // one of the GSP's queue
void gpuSwap(int screen, const u32* info);
void gpuVblank();
void gspInterrupt(int id);

// main_*.cpp: what is below
bool hostMotion(float* turn, float* up);  // the sensors: x to the right, y up, z out of the screen; radians a second, and what is up (one long when still)
u64 hostClock();                         // the date and hour of the place, in thousandths of a second since 1900
u64 hostTicks(u64 atLeast);              // the time now; with a time of the program's own, what is given
void hostIdle(u64 until);                // no thread has anything to do before then
[[noreturn]] void hostEnd(int why);
void hostClear(void* p, u32 size);       // instructions were written
void hostInput();                        // gPad and the rest are to be set
void gpuTouched(const void* p, u32 size); // the program wrote there, for the GPU to read
void hostDspFrame();                     // the time of another frame of the sound chip: then servicesDspDone
bool servicesDspOn();
void servicesDspDone();
void hostWake();                         // from another thread: hostIdle is to return
void kernelPost(int what);               // from another thread: 0-6 the GPU's interrupts, 7 the sound chip's, 8 on: hostHeard
void hostHeard(int what);
void romPrograms();
