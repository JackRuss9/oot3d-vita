// From the 3DS's GPU registers to draws that another GPU can do. Shaders are text for GLSL or Cg (kShaderHead first).
#pragma once
#include "pica.h"
#include <string>
struct Attribute { u8 stream, type, count, reg; u16 offset; }; // type: 0 s8, 1 u8, 2 s16, 3 f32
struct Stream { const u8* at; u32 size, stride; };
struct Sampler { int texture; u8 wrapS, wrapT, magLinear, minLinear, mip, maxLevel; float bias; };
struct Draw {
    u64 vsKey, fsKey; int target;              // 0 the upper screen, 1 the lower
    int attributes, streams, samplers; Attribute attribute[12]; Stream stream[12]; Sampler sampler[3]; // (texture < 0: not used)
    const void* indices; bool wide; u32 count, vertices; int prim; // 0 triangles, 1 strip, 2 fan; indices nullptr: in order
    const float (*c)[4]; const float (*fixed)[4];
    float tev[8][4];                           // six constants, the buffer's, the fog's
    float alphaRef, depth[2]; int fogTexture;
    u8 cull, depthTest, depthWrite, colorMask, blend; u32 blendFunc; // the PICA's codes
    float blendColor[4];
    float view[4];                             // of the target: 0 to 1
};
std::string vertexText(const Draw& d);
std::string fragmentText(const Draw& d);
void renderFrame();                            // a frame ends
void renderTouched(u32 pa, u32 size);          // the program wrote there
// a device
int devTexture(int old, int w, int h, int levels, const u32* const* rgba);
int devFog(int old, const float* v129);
void devDraw(const Draw& d);
