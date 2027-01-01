// Cheats. Where the game keeps each thing is known from OoT3D_Randomizer (github.com/gamestabled/OoT3D_Randomizer, MIT); the European
// program, revision 1, has it at the same place as the American one.
#include "ctr.h"
#include "cheats.h"
extern u32 gPad; Cheats gCheats; static u8* gPlace; static int gSeen; // the place being played, as it was given to its turn, and for how long that is believed
static inline u8& b(u32 o) { return place(0x587958)[o]; } static inline u16& h(u32 o) { return *(u16*)(place(0x587958) + o); } static inline u32& w(u32 o) { return *(u32*)(place(0x587958) + o); }
void cheatsTurn(u32* r) { gPlace = (u8*)(uintptr_t)r[0]; gSeen = 20; }
void cheatsHooks() { gHooks.push_back({0x417014, cheatsTurn}); }
void cheatsApply() {
    static bool held; static u16 at; const Cheats& c = gCheats; if (gSeen) gSeen--; if (!(c.ammo | c.hearts | c.jump | c.keys | c.knife | c.magic | c.rupees | c.time) || !gSeen || !gPlace || w(0x14E4) != 0) { held = false; return; } // (only while a place is being played: not for the title, nor for the files)
    // The clock goes a few units at a time; when it goes further at once it is the game's own doing (a song, the night), and is let be
    if (c.time) { u16& now = h(0xC); const u16 step = (u16)(now - at); if (!held || (step > 0x40 && step < 0xFFC0)) at = now; held = true; if (now != at) now = at; } else held = false;
    const u32 up = w(0xB8); // (how much fits: the quiver, the bag, the wallet, the seeds, the sticks, the nuts)
    if (c.hearts) { const u16 most = h(0x42); if (most && most <= 0x140 && h(0x44) && h(0x44) < most) h(0x44) = most; }
    if (c.magic) { const u8 level = b(0x46); if (level == 1 || level == 2) b(0x47) = (u8)(level * 0x30); }
    if (c.rupees) { static const u16 k[4] = {99, 200, 500, 500}; h(0x48) = k[up >> 12 & 3]; }
    if (c.ammo) { static const u8 q[8] = {0, 30, 40, 50, 50, 50, 50, 50}, bag[8] = {0, 20, 30, 40, 40, 40, 40, 40}, st[8] = {10, 10, 20, 30, 30, 30, 30, 30}, nu[8] = {20, 20, 30, 40, 40, 40, 40, 40};
        const u8 k[7][2] = {{0, st[up >> 17 & 7]}, {1, nu[up >> 20 & 7]}, {2, bag[up >> 3 & 7]}, {3, q[up & 7]}, {6, q[up >> 14 & 7]}, {8, 50}, {14, 1}}; for (auto& x : k) if (x[1] && b(0x8C + x[0]) != 0xFF && b(0xA6 + x[0]) < x[1]) b(0xA6 + x[0]) = x[1]; }
    if (c.keys) { const int scene = *(s16*)(gPlace + 0x104); if (scene >= 0 && scene < 17 && (signed char)b(0xD4 + scene) < 1) b(0xD4 + scene) = 1; }
    if (c.knife && !b(0x52) && h(0x4A) && h(0x4A) < 8) h(0x4A) = 8;
    if (c.jump && (gPad & 0x201) == 0x201) { const u32 link = *(u32*)(gPlace + 0x208C + 0xC + 2 * 8 + 4); if (link >= 0x100000 && !(link & 3) && !(*(u32*)(uintptr_t)(link + 0x1710) & 0x20000280)) *(float*)(uintptr_t)(link + 0x64) = 8; } // (not in a scene, nor when the game holds him)
}
