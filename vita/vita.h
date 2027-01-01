#pragma once
#include <cstdint>
struct GpuTimes { uint32_t frames, draws, vertices, textures, textureUs, textureKb, compiled, compileUs, waitUs, busyUs, findUs, vertexUs, drawUs, kept, keptKb, preparing, sceneUs[4], queueUs, gpuWaitUs, listUs, touchUs, pace[4], waited, unnoticed; }; extern GpuTimes gGpu;
struct AudioTimes { uint32_t frames, us, voices, late, dry; }; extern AudioTimes gAudio;
void say(const char* f, ...);
[[noreturn]] void hostStop();
void gpuInit();
void gpuPresent(bool dialog = false); void gpuRefresh();
void gpuTransferred(int screen);
void lowerScreen(float* xywh);
void audioInit();
// menu.cpp
void menuLoad(); bool menuPad(uint32_t buttons); void menuDraw(void* picture); void menuText(uint32_t* p, int x, int y, uint32_t c, const char* s); void menuSetFps(int f);
bool menuKeep(); bool menuOrder(); bool menuNative(); bool menuSixty(); int menuCapture(); void gpuCapture(); int menuLanguage(); int menuLower(); int menuLowerHalf(); bool menuGyro(); bool menuSingle(); int menuTriggers(); void menuSetLower(int v); bool menuFps(); bool menuWide(); bool menuText(); bool menuMap();
