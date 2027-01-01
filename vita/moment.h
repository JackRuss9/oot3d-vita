// The last pictures, kept while playing: L and R together save them, small, with what was drawn for each of them (for finding
// what is seen for an instant), and the present one as a picture of its own.
#pragma once
#include "../src/render.h"
void momentInit(u8* pictures, u32 count);    // memory that the GPU can write: 480x272, two bytes a point
bool momentOn(); void momentSet(bool on);
int momentPicture();                         // where this frame's goes, or -1
void momentFrame(u32 number);                // all of it was given to the GPU
void momentDone(u32 number);                 // and is made: a flash of light is looked for in it
u8* momentVertices(u32 bytes);               // room for a draw's vertices, or nullptr; then what the draw is
void momentDraw(const Draw& d, u32 stride, const u32* off, u32 lo, u32 n, u8* vertices, bool kept);
void momentAsk(const void* picture); const char* momentSays();
