// From the 3DS's GPU registers to draws that another GPU can do. Shaders are text for GLSL or Cg (kShaderHead first).
#pragma once
#include "pica.h"
#include <string>
struct Attribute { u8 stream, type, count, reg; u16 offset; }; // type: 0 s8, 1 u8, 2 s16, 3 f32
struct Stream { const u8* at; u32 size, stride, pa; }; // pa: where that is for the 3DS
struct Sampler { int texture; u8 wrapS, wrapT, magLinear, minLinear, mip, maxLevel; float bias; };
struct Draw {
    u64 vsKey, fsKey; int target, off;         // 0 the upper screen, 1 the lower; off: a texture that is drawn in instead, or -1
    int attributes, streams, samplers; Attribute attribute[12]; Stream stream[12]; Sampler sampler[3]; // (texture < 0: not used)
    const void* indices; u32 indicesPa; bool own; bool wide; u32 count, vertices; int prim; // 0 triangles, 1 strip, 2 fan; indices nullptr: in order; own: a copy of ours, not the program's memory
    const float (*c)[4]; const float (*fixed)[4];
    float tev[20][4];                          // six constants, the buffer's, the fog's; the lights': four to be seen by the table, what is seen anyway, the ambient, two more for normal maps, four by the second table
    float light[13][4]; float reach[16][4]; int lights, reaches, lightTexture, rimTexture, edgeTexture; // (reach: how much of each light arrives, by the distance)
    // the ambient, then for each a direction, a colour and what it is like; the table of what shines
    float alphaRef, alphaOut, depth[2]; int fogTexture;
    u8 cull, depthTest, depthWrite, colorMask, blend; u32 blendFunc; // the PICA's codes
    float blendColor[4];
    u8 stencil, stencilRef, stencilMask, stencilWrite, stencilOps[3]; // stencil: 0 not used, or 8 and its test; the ops when it fails, when the depth does and when both pass
    float view[4];                             // of the target: 0 to 1
    bool tests;                                // (its alpha: some points are not drawn)
    mutable u8 when; mutable bool looks;       // (see drawOrder) when: 0 nothing, or what goes to the stencil; looks: only where no more than that is there
    bool clipped; float clip[4];               // (the scissor, the same way)
};
// The order. This GPU only makes what is seen, but it can know that for what is solid alone: what comes blended, or with holes in it, makes it
// finish all that is under it, and what solid things cover later was made for nothing. So solid ones go at once; those with holes after them;
// the blended ones last, as they came. All of them look at the depth, so the picture is the same but where something solid came later, and behind, over
// what is blended: that was lost then, and is now too. For it the stencil has when each solid thing came, until the program wants it for itself.
struct Order { u8 now = 1; bool off = false, used = false; }; // used: our numbers are in the stencil
inline int drawOrder(const Draw& d, Order& o) { // 0 at once, 1 holes, 2 blended, 3 all that waits goes before
    d.when = 0; int k = 3; if (!o.off && d.off < 0 && !d.target && !d.stencil && d.colorMask == 15 && d.cull <= 2 && (d.depthTest == 4 || d.depthTest == 5)) k = d.blend ? d.depthWrite ? 3 : 2 : !d.depthWrite ? 3 : d.tests ? 1 : 0;
    if (k == 3) return 3; d.when = o.now; o.used = true; d.looks = k == 2; if (k == 2 && ++o.now == 255) o.off = true; return k;
}
// A shader's making: registers, and what is not in them. A line of text, for a list of those that a game uses.
std::string vertexText(const PicaShader& p, const u32* r, const Attribute* a, int n);
u32 lightOfVertex(u32 kind); u32 lightOfFragment(u32 kind); // what each of the two has to know of it
void renderProgram(const u8* dvlb, u32 size); // the program's own vertex programs, for knowing them again: a list of shaders names them by what is in them
std::string fragmentText(const u32* r, u32 flags); // 1, 2, 4: its textures, 8: fog, 0x2000: the third has the second's place, 0x200: the alpha that comes out is alpha.y
enum { LIGHT = 0x2FF }; // a register that the PICA has not: 1 lit, 2-6 the number of lights, 0x10 what shines comes from a table, 0x20 a normal map, 0xC0 its unit, 0x100 the table is signed, 0x1000 << i a light at a place, 0x10000 << i one on both sides, 0x100000 << i one with a reach, 0x200 a second table by the angle to the eye (0x2000000: by the half way), 0x800 the first by the eye, 0x1000000 and 0x4000000 the alpha of what is lit and of what shines from a third by the eye (0x10000000: by the half way of the first light)
u32 quickLook(const void* p, u32 bytes); // a number for what is there
struct RenderCost { u32 hashes, notices, noticed, textureUs; u64 bytes; }; extern RenderCost gCost;
struct Recipe { bool vertex; u64 key; u32 r[0x300]; Attribute attribute[12]; int attributes; u32 flags; u32 id; const PicaShader* code; };
void vertexKey(Recipe& q); void fragmentKey(Recipe& q); // from r and the rest
std::string recipeLine(const Recipe& q); bool recipeRead(const char* line, Recipe& q);
std::string recipeText(const Recipe& q);
extern bool gLowerNow;                  // set by the first draw on the lower screen, to be taken back when it is complete
u32 renderName();                       // what is in the first texture of the draw that is being made: a number that is the same for every player (3DNewLand's)
Recipe recipeNow(bool vertex);          // of the draw that is being made
void recipeSet(const Recipe& v, const Recipe& f); // (one that was kept is made now)
void renderFree(u32 age, u32 bytes);           // textures not used for so many frames, the oldest first, until so much is free
void renderFrame();                            // a frame ends
void renderTouched(u32 pa, u32 size);          // the program wrote there
#include "game.h"
#ifndef GAME_UNNOTICED
#define GAME_UNNOTICED 0 // the program writes some of its vertices with no notice: what is kept of them is looked at each time
#endif
u32 renderSum(const void* p, u32 size); // of what is there: all of it when it is small (that is what moves), and a part of it when not
bool renderStill(u32 pa, u32 size, u32& when);  // not since then (0: never looked); when becomes now
// a device
int devTexture(int old, int w, int h, int levels, const u32* const* rgba);
int devAlpha(int old, int w, int h, int levels, const u8* tiles, bool four); // the same with only an alpha (of four bits or eight), in the PICA's own order
void decodeTexture(const u8* p, u32 format, u32 w, u32 h, u32* out);
int devNative(int old, int w, int h, int levels, const u8* tiles, u32 format); // as the GPU can read it: see nativeMake
extern bool gTexNative; extern u32 gNativeNot; u32 nativeBits(u32 format); void nativeMake(const u8* tiles, u32 format, u32 w, u32 h, u8* out); // (0: it has to be made of 32 bits)
void devDrop(int texture);                     // it is not needed any more: its number may be given again
int devFog(int old, const float* v, int n = 129);
int devTarget(int w, int h);                   // a texture that can be drawn in (its first row is y = 1, and nothing is on its side)
void devCopy(int from, int to, float w, float h); // a texture, or the upper screen (-1) put on its side, into this part of another
void devClear(u32 color);                      // the next screen that is drawn begins with this (0xRRGGBBAA)
void devClearDepth();                          // of the upper screen, between the two
void devDraw(const Draw& d);
