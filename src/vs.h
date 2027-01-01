// The PICA's vertex program, run by the processor for a few corners: where a flat thing is on the screen.
#pragma once
#include "render.h"
void vsBegin(const PicaShader& p, const u32* r); // the program and its registers (0x2B0 on, and which result is the place)
bool vsCorner(const Draw& d, u32 index, float* xyzw);
extern u32 gVsRead[3]; // which constants were looked at, since it was set to nothing
