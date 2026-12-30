#pragma once
#include <cstdint>
struct GpuTimes { uint32_t frames, draws, vertices, textures, textureUs, textureKb, compiled, compileUs, waitUs; };
extern GpuTimes gGpu; extern int gView;
void say(const char* f, ...);
[[noreturn]] void hostStop();
void gpuInit();
void gpuPresent();
void gpuTransferred(int screen);
void lowerScreen(float* xywh);
