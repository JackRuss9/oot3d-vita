// The 3DS's GPU: its registers, as the program's command lists set them. The drawing is a renderer's, below.
#pragma once
#include <cstdint>
#include <cstddef>
typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32; typedef uint64_t u64; typedef int16_t s16; typedef int32_t s32;
struct PicaShader { u32 code[512], swizzle[128]; float f[96][4]; u32 codeAt, swizzleAt, floatAt, floatHave, floatWords[4]; bool dirty; };
struct Pica {
    u32 r[0x300];
    PicaShader vs, gs;
    float fixed[16][4]; u32 fixedAt, fixedHave, fixedWords[3];
    u32 lut[24][256]; u32 fog[128];
    float vertex[64 * 4]; // (given one by one)
    u32 lutDirty; bool fogDirty;
};
extern Pica gPica;
void picaRun(const u32* words, u32 count);
float picaF24(u32 v);
float picaF20(u32 v);
float picaF16(u32 v);
u8* physical(u32 pa);
// a renderer
void rDraw(bool indexed, const float* loose, u32 vertices); // loose: that many vertices, four numbers for each attribute, or nullptr
void rFill(const u32* c); void rShown(u32 from, int screen);
void rTransfer(const u32* c);
void rCopy(const u32* c);
