#include "moment.h"
#include "vita.h"
#include "../src/ctr.h"
#include "miniz/miniz.h"
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/sysmem.h>
#include <psp2/kernel/threadmgr.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#define FOLDER "ux0:data/" GAME "/captures"
static const u32 W = 480, H = 272, kDraws = 18u << 20; static u8 *gPictures, *gDraws; static u32 gCount;
struct Shot { u32 number, at, size, picture; }; static Shot gShots[64]; static u32 gFirst, gNext; // (those kept are gFirst to gNext)
static u32 gAt, gBegin; static u8* gRoom; static volatile bool gOn, gBusy; static u32* gPng; static SceUID gGo; static char gSays[64]; static volatile u64 gSaysTo;
const char* momentSays() { return sceKernelGetProcessTimeWide() < gSaysTo ? gSays : nullptr; }
static void tell(const char* s, u32 seconds) { snprintf(gSays, sizeof gSays, "%s", s); gSaysTo = sceKernelGetProcessTimeWide() + seconds * 1000000ull; }
bool momentOn() { return gOn && !gBusy; } void momentSet(bool on) { gOn = on && gDraws && gPictures; }
static void forget(u32 from, u32 to) { while (gFirst != gNext) { const Shot& s = gShots[gFirst % 64]; if (gNext - gFirst < gCount - 1 && (s.at >= to || s.at + s.size <= from)) break; gFirst++; } } // (the oldest make place)
static u8* room(u32 bytes) { bytes = (bytes + 7) & ~7u; if (gAt + bytes > kDraws) { if (gBegin == 0) return nullptr; const u32 have = gAt - gBegin; if (have + bytes > kDraws / 4) return nullptr; forget(0, have + bytes); memmove(gDraws, gDraws + gBegin, have); gBegin = 0; gAt = have; } else forget(gAt, gAt + bytes); u8* p = gDraws + gAt; gAt += bytes; return p; }
int momentPicture() { return momentOn() ? (int)(gNext % gCount) : -1; }
void momentFrame(u32 number) {
    if (!momentOn()) return; gShots[gNext % 64] = {number, gBegin, gAt - gBegin, gNext % gCount}; gNext++; gBegin = gAt; forget(gAt, gAt);
}
static u8 gVertices[64 << 10]; u8* momentVertices(u32 bytes) { return momentOn() && bytes <= sizeof gVertices ? gVertices : nullptr; }
void momentDraw(const Draw& d, u32 stride, const u32* off, u32 lo, u32 n, u8* vertices, bool kept) {
    if (!momentOn()) return; struct Head { u32 magic, size; u64 vs, fs; u32 count, kind, blend, more, stride, n, lo, indices, attributes, attribute[12], stream[4]; s32 texture[3]; float depth[2], view[4], alpha; u32 vertexBytes, indexBytes, stencil; } h; memset(&h, 0, sizeof h);
    const u32 ib = kept || !d.indices ? 0 : d.count << d.wide, vb = vertices ? n * stride : 0; h.magic = 0x57415244; h.size = (sizeof h + 96 * 16 + 12 * 16 + 8 * 16 + ((ib + 7) & ~7u) + ((vb + 7) & ~7u)); u8* p = room(h.size); if (!p) return;
    h.vs = d.vsKey; h.fs = d.fsKey; h.count = d.count; h.kind = d.prim | d.target << 8 | d.blend << 16 | d.depthTest << 24; h.blend = d.blendFunc; h.more = d.cull | d.wide << 8 | kept << 16 | (d.off >= 0) << 17 | d.depthWrite << 18 | d.colorMask << 24; h.stride = stride; h.n = n; h.lo = lo; h.indices = d.indicesPa; h.attributes = d.attributes;
    for (int i = 0; i < d.attributes; i++) h.attribute[i] = d.attribute[i].type | d.attribute[i].count << 8 | d.attribute[i].reg << 16 | off[i] << 24; for (int i = 0; i < d.streams && i < 4; i++) h.stream[i] = d.stream[i].pa; for (int i = 0; i < 3; i++) h.texture[i] = d.sampler[i].texture;
    memcpy(h.depth, d.depth, 8); memcpy(h.view, d.view, 16); h.alpha = d.alphaRef; h.vertexBytes = vb; h.indexBytes = ib; h.stencil = d.stencil; memcpy(p, &h, sizeof h); p += sizeof h;
    memcpy(p, d.c[0], 96 * 16); p += 96 * 16; memcpy(p, d.fixed[0], 12 * 16); p += 12 * 16; memcpy(p, d.tev[0], 8 * 16); p += 8 * 16; if (ib) memcpy(p, d.indices, ib); p += (ib + 7) & ~7u; if (vb) memcpy(p, vertices, vb);
}
static volatile bool gAlone; // (there is no picture to go with it)
void momentAsk(const void* picture) { if (gBusy || !gPng) return; gBusy = true; gAlone = false; memcpy(gPng, picture, 960 * 544 * 4); tell("SAVING THE CAPTURE...", 60); sceKernelSignalSema(gGo, 1); }
static void save() {
    char n[96]; int k = 1; SceIoStat st; for (; k < 999; k++) { snprintf(n, sizeof n, FOLDER "/" GAME "_%03d.png", k); if (sceIoGetstat(n, &st) >= 0) continue; snprintf(n, sizeof n, FOLDER "/" GAME "_%03d.bin", k); if (sceIoGetstat(n, &st) < 0) break; }
    snprintf(n, sizeof n, FOLDER "/" GAME "_%03d.png", k);
    if (!gAlone) { u8* rgb = (u8*)gPng; for (u32 i = 0; i < 960 * 544; i++) { const u32 c = gPng[i]; rgb[i * 3] = (u8)c; rgb[i * 3 + 1] = (u8)(c >> 8); rgb[i * 3 + 2] = (u8)(c >> 16); }
    size_t z = 0; if (void* p = tdefl_write_image_to_png_file_in_memory(rgb, 960, 544, 3, &z)) { SceUID f = sceIoOpen(n, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0777); if (f >= 0) { sceIoWrite(f, p, z); sceIoClose(f); } mz_free(p); } }
    if (gOn && gFirst != gNext) { // everything, one after another
        snprintf(n, sizeof n, FOLDER "/" GAME "_%03d.bin", k); SceUID f = sceIoOpen(n, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0777); static u8 out[128 << 10]; mz_stream s; memset(&s, 0, sizeof s); u32 total = 0;
        if (f >= 0 && mz_deflateInit(&s, 1) == MZ_OK) {
            auto give = [&](const void* p, u32 bytes, int how) { s.next_in = (const u8*)p; s.avail_in = bytes; do { s.next_out = out; s.avail_out = sizeof out; mz_deflate(&s, how); const u32 m = sizeof out - s.avail_out; if (m) { sceIoWrite(f, out, m); total += m; } } while (s.avail_out == 0 || s.avail_in); };
            const u32 head[4] = {0x31544E4D, gNext - gFirst, W, H}; give(head, 16, MZ_NO_FLUSH); static u8 line[65536];
            for (u32 i = gFirst; i != gNext; i++) { const Shot& q = gShots[i % 64]; const u32 h[2] = {q.number, q.size}; give(h, 8, MZ_NO_FLUSH); const u8* p = gPictures + q.picture * W * H * 2; for (u32 at = 0; at < W * H * 2; at += sizeof line) { const u32 m = W * H * 2 - at < sizeof line ? W * H * 2 - at : sizeof line; memcpy(line, p + at, m); give(line, m, MZ_NO_FLUSH); } give(gDraws + q.at, q.size, MZ_NO_FLUSH); }
            give(nullptr, 0, MZ_FINISH); mz_deflateEnd(&s);
        }
        if (f >= 0) sceIoClose(f); say("capture %d: %u pictures, %u KB\n", k, gNext - gFirst, total >> 10);
    } else say("capture %d\n", k);
    snprintf(n, sizeof n, "SAVED: CAPTURES/" GAME "_%03d", k); tell(n, 3); gFirst = gNext; gAt = gBegin = 0;
}
// A flash of light, looked for in the small pictures once the GPU has made them: a part of the picture that is much lighter than it
// was before and than it is after, for one to eight pictures. It is written down, and the best ones are saved with no button.
static const int GW = 60, GH = 34, kGrids = 12; struct Grid { u32 number; u8 v[GW * GH]; }; static Grid gGrids[kGrids]; static u32 gGridN; static SceUID gLook; static volatile u32 gLookAt; static u32 gFlashes;
static bool shotOf(u32 number, Shot& s) { for (u32 i = gFirst; i != gNext; i++) if (gShots[i % 64].number == number) { s = gShots[i % 64]; return true; } return false; }
static u32 rd(const u8* p, u32 at) { u32 v; memcpy(&v, p + at, 4); return v; }
static void whatIsNew(u32 before, u32 at) { // what is drawn in one picture and not in the other
    Shot a, b; if (!shotOf(before, a) || !shotOf(at, b)) return; struct Thing { u64 vs, fs; u32 count, blend; s32 texture; }; static Thing had[600]; u32 n = 0;
    auto thing = [](const u8* p) { Thing t; memcpy(&t.vs, p + 8, 8); memcpy(&t.fs, p + 16, 8); t.count = rd(p, 24); t.blend = rd(p, 32); t.texture = (s32)rd(p, 124); return t; };
    for (u32 q = a.at; q < a.at + a.size && n < 600;) { const u8* p = gDraws + q; if (rd(p, 0) != 0x57415244) break; had[n++] = thing(p); q += rd(p, 4); } int said = 0; u32 total = 0;
    for (u32 q = b.at; q < b.at + b.size;) { const u8* p = gDraws + q; if (rd(p, 0) != 0x57415244 || rd(p, 4) < 64) break; const Thing t = thing(p); total++; q += rd(p, 4); u32 i = 0; for (; i < n; i++) if (had[i].vs == t.vs && had[i].fs == t.fs && had[i].count == t.count && had[i].texture == t.texture) { had[i].count = ~0u; break; }
        if (i == n && said++ < 10) say("         new: draw %u, programs %08x %08x, %u corners, kind %x, blend %x, texture %d\n", total - 1, (u32)(t.vs >> 32), (u32)(t.fs >> 32), t.count, rd(p, 28), t.blend, t.texture); }
    say("         %u draws, %u in the picture before it, %d are new\n", total, n, said);
}
static void look(u32 number) {
    Shot s; if (!shotOf(number, s)) return; Grid& g = gGrids[gGridN % kGrids]; g.number = number; const u8* p = gPictures + s.picture * W * H * 2; static u16 row[W];
    for (int y = 0; y < GH; y++) { memcpy(row, p + (y * 8 + 4) * W * 2, sizeof row); for (int x = 0; x < GW; x++) { u32 l = 0; for (int k = 1; k < 8; k += 3) { const u32 c = row[x * 8 + k]; l += (c & 31) * 2 + (c >> 5 & 63) * 2 + (c >> 11) * 2; } g.v[y * GW + x] = (u8)(l * 85 >> 8); } }
    gGridN++; if (gGridN < kGrids) return; static u32 quiet; if ((s32)(number - quiet) < 0) return;
    for (u32 n = 1; n <= 8; n++) { // how long it is
        const Grid &before = gGrids[(gGridN - 2 - n) % kGrids], &after = gGrids[(gGridN - 1) % kGrids]; if (after.number - before.number > n + 4) return; u32 best = 0, at = 0, cells = 0, moved = 0; int box[4] = {99, 99, 0, 0};
        for (int i = 0; i < GW * GH; i++) { const int d = (int)before.v[i] - after.v[i]; if (d > 24 || d < -24) moved++; } if (moved > GW * GH / 5) continue; // (another picture)
        for (u32 k = 1; k <= n; k++) { const Grid& m = gGrids[(gGridN - 1 - k) % kGrids]; u32 sum = 0, c = 0; for (int i = 0; i < GW * GH; i++) { const int d = m.v[i] - (before.v[i] > after.v[i] ? before.v[i] : after.v[i]); if (d > 40) sum += d, c++; } if (sum > best) best = sum, at = m.number, cells = c; }
        if (cells < GW * GH / 25) continue; for (u32 k = 1; k <= n; k++) if (const Grid& m = gGrids[(gGridN - 1 - k) % kGrids]; m.number == at) for (int i = 0; i < GW * GH; i++) if (m.v[i] - (before.v[i] > after.v[i] ? before.v[i] : after.v[i]) > 40) { const int x = i % GW, y = i / GW; if (x < box[0]) box[0] = x; if (y < box[1]) box[1] = y; if (x > box[2]) box[2] = x; if (y > box[3]) box[3] = y; }
        quiet = number + 12; if (gFlashes++ > 150) return; say("%6.0f s: a flash: picture %u, for %u; %u%% of the screen, %u lighter; from %d,%d to %d,%d\n", sceKernelGetProcessTimeWide() / 1e6, at, n, cells * 100 / (GW * GH), best / cells, box[0] * 16, box[1] * 16, box[2] * 16 + 16, box[3] * 16 + 16); if (gFlashes < 60) whatIsNew(before.number, at);
        static u32 saved, record; static u64 last; const u64 t = sceKernelGetProcessTimeWide(); if (saved < 6 && (!saved || t > last + 15000000) && (saved < 2 || best > record + record / 4) && !gBusy) { gBusy = true; gAlone = true; saved++; last = t; if (best > record) record = best; tell("A FLASH: SAVING IT...", 60); say("         saved\n"); sceKernelSignalSema(gGo, 1); } return;
    }
}
void momentDone(u32 number) { if (momentOn() && gLook > 0) { gLookAt = number; sceKernelSignalSema(gLook, 1); } }
static int looker(SceSize, void*) { for (u32 was = 0;;) { sceKernelWaitSema(gLook, 1, nullptr); const u32 to = gLookAt; if (was + 8 < to || was > to) was = to - 1; while (was != to && momentOn()) look(++was); if (!momentOn()) gGridN = 0; } return 0; }
static int saver(SceSize, void*) { for (;;) { sceKernelWaitSema(gGo, 1, nullptr); save(); gBusy = false; } return 0; }
void momentInit(u8* pictures, u32 count) {
    sceIoMkdir(FOLDER, 0777); gPictures = pictures; gCount = count; void* p = nullptr;
    if (pictures) { SceUID b = sceKernelAllocMemBlock("draws", SCE_KERNEL_MEMBLOCK_TYPE_USER_RW, kDraws, nullptr); if (b >= 0) sceKernelGetMemBlockBase(b, &p); gDraws = (u8*)p; }
    SceUID b = sceKernelAllocMemBlock("picture", SCE_KERNEL_MEMBLOCK_TYPE_USER_RW, (960 * 544 * 4 + 0xFFF) & ~0xFFF, nullptr); p = nullptr; if (b >= 0) sceKernelGetMemBlockBase(b, &p); gPng = (u32*)p;
    if (gDraws) { gLook = sceKernelCreateSema("look", 0, 0, 1, nullptr); sceKernelStartThread(sceKernelCreateThread("flashes", looker, 0x10000100 + 25, 32 << 10, 0, SCE_KERNEL_CPU_MASK_USER_2, nullptr), 0, nullptr); }
    gGo = sceKernelCreateSema("capture", 0, 0, 1, nullptr); sceKernelStartThread(sceKernelCreateThread("capture", saver, 0x10000100 + 30, 256 << 10, 0, SCE_KERNEL_CPU_MASK_USER_2, nullptr), 0, nullptr);
}
