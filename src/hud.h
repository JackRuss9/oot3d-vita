// The parts that these ports have alike ask here how the two screens are put together. This game has the SingleScreen mod
// for all on one screen, which draws by itself: here there is nothing to move.
#pragma once
#include "render.h"
struct HudPart { int screen; float from[4], to[4]; };
inline int gHudOn, gHudCut[4]; inline bool gHudMap, gHudHelp, gHudPutting, gHudCutOn; extern bool gHudHold;
inline bool hudTake(const Draw&) { return false; }
inline void hudLower() {} inline void hudUpper() {} inline int hudParts(HudPart*) { return 0; } inline int hudState() { return 0; }
inline bool hudTouch(float, float, u16*, u16*) { return false; }
