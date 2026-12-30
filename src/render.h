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
    float alphaRef, alphaOut, depth[2]; int fogTexture;
    u8 cull, depthTest, depthWrite, colorMask, blend; u32 blendFunc; // the PICA's codes
    float blendColor[4];
    float view[4];                             // of the target: 0 to 1
};
// A shader's making: registers, and what is not in them. A line of text, for a list of those that a game uses.
std::string vertexText(const u32* r, const Attribute* a, int n);
std::string fragmentText(const u32* r, u32 flags); // 1, 2, 4: its textures, 8: fog, 0x2000: the third has the second's place, 0x200: the alpha that comes out is alpha.y
struct Recipe { bool vertex; u64 key; u32 r[0x300]; Attribute attribute[12]; int attributes; u32 flags; };
void vertexKey(Recipe& q); void fragmentKey(Recipe& q); // from r and the rest
std::string recipeLine(const Recipe& q); bool recipeRead(const char* line, Recipe& q);
std::string recipeText(const Recipe& q);
const Recipe& recipeNow(bool vertex);          // of the draw that is being made
void renderFree(u32 age, u32 bytes);           // textures not used for so many frames, the oldest first, until so much is free
void renderFrame();                            // a frame ends
void renderTouched(u32 pa, u32 size);          // the program wrote there
// a device
int devTexture(int old, int w, int h, int levels, const u32* const* rgba);
int devAlpha(int old, int w, int h, int levels, const u8* tiles, bool four); // the same with only an alpha (of four bits or eight), in the PICA's own order
void decodeTexture(const u8* p, u32 format, u32 w, u32 h, u32* out);
void devDrop(int texture);                     // it is not needed any more: its number may be given again
int devFog(int old, const float* v129);
void devDraw(const Draw& d);
