// The 3DS's sound chip, with the program that games load into it: 24 voices into three mixes of four channels, 160
// samples at a time (32728 Hz), told and asked through two copies of a shared memory that take turns.
#include "ctr.h"
#include "dsp.h"
#include <arm_neon.h>
#include <cmath>
#include <algorithm>
static inline u32 mid(u32 v) { return v << 16 | v >> 16; } // the chip's order of halves
struct Buffer { u32 pa, length; u8 ps, pad; u16 yn[2]; u8 adpcmDirty, looping; u16 id; };
struct Config {
    u32 dirty; float gain[3][4]; float rate; u8 interpolation, pad0; u16 filters; s16 simpleB0, simpleA1; s16 a2, a1, b2, b1, b0; u16 buffersDirty;
    Buffer buffer[4]; u32 loop; u8 enable, pad1; u16 sync; u32 position; u16 pad2[2]; u32 pa, length; u16 flags; u8 ps, pad3; u16 yn[2]; u16 flags2; u16 id;
};
static_assert(sizeof(Buffer) == 20 && sizeof(Config) == 192 && offsetof(Config, buffer) == 0x4C && offsetof(Config, pa) == 0xAC, "");
struct Status { u8 enabled, idDirty; u16 sync; u32 position; u16 id, last; };
static_assert(sizeof(Status) == 12, "");
struct Mix { u32 dirty; float master, aux[2]; }; // (the rest by its place)

struct Queued { u32 pa, length, position; u16 yn[2]; u8 ps; bool adpcm, looping, fromQueue, played; u16 id; u8 format; bool stereo; };
struct Voice {
    bool enabled; u16 sync, id, last; bool update; Queued queue[8]; int queued; float gain[3][4], from[3][4], rate; bool ramp[3]; int interpolation; u16 filters; s32 sb0, sa1, a1, a2, b0, b1, b2; s16 coef[16];
    u8 format; bool stereo; u32 position;
    bool playing; Queued now; u32 at;       // the next sample to be taken from the buffer
    s32 y1, y2; s16 block[14]; int blockAt; // the last ADPCM frame, open
    s16 h[3][2]; float phase;               // two samples behind and the next
    s32 f1[2], x1[2], x2[2], g1[2], g2[2];
};
static Voice gVoice[24]; static bool gBus[2]; static float gVolume[3] = {1, 1, 1}; static u16 gFormat = 1;
u32 gDspVoices;
static u8* region(int i) { return gDsp.at + 0x40000 + (i ? 0x20000 : 0); }
static const u32 kCounter = 0xBFFF * 2, kConfigs = 0x9E92 * 2, kStatuses = 0x8680 * 2, kCoefs = 0xA792 * 2, kMix = 0x9430 * 2, kFinal = 0x8540 * 2, kBuses = 0x9492 * 2;
void dspReset() { memset(gVoice, 0, sizeof gVoice); for (Voice& v : gVoice) { v.rate = 1; v.blockAt = -1; } gVolume[0] = gVolume[1] = gVolume[2] = 1; gBus[0] = gBus[1] = false; }

static void push(Voice& v, const Queued& q) { if (v.queued < 8) v.queue[v.queued++] = q; }
static bool next(Voice& v) { // the lowest number is first
    if (!v.queued) return v.playing = false; int b = 0; for (int i = 1; i < v.queued; i++) if (v.queue[i].id < v.queue[b].id) b = i;
    Queued q = v.queue[b]; for (int i = b; i + 1 < v.queued; i++) v.queue[i] = v.queue[i + 1]; v.queued--;
    if (q.adpcm) { v.y1 = (s16)q.yn[0]; v.y2 = (s16)q.yn[1]; }
    if (q.looping) { Queued again = q; again.played = true; push(v, again); }
    v.now = q; v.at = q.played ? 0 : q.position; v.playing = true; v.blockAt = -1; v.id = q.id; v.last = 0; v.update = q.fromQueue && !q.played;
    if (q.format == 2 && v.at % 14) v.blockAt = -2; // (begins inside a frame: that one is opened below)
    return true;
}
static void openBlock(Voice& v, const u8* p) {
    s32 scale = 1 << (p[0] & 15), c1 = v.coef[(p[0] >> 4 & 7) * 2], c2 = v.coef[(p[0] >> 4 & 7) * 2 + 1], y1 = v.y1, y2 = v.y2;
    for (int i = 0; i < 14; i++) { s32 n = p[1 + i / 2]; n = i & 1 ? (s32)(n << 28) >> 28 : (s32)(n << 24) >> 28; s32 x = (n * scale) << 11; x = (x + 0x400 + c1 * y1 + c2 * y2) >> 11; x = x > 32767 ? 32767 : x < -32768 ? -32768 : x; v.block[i] = (s16)x; y2 = y1; y1 = x; }
    v.y1 = y1; v.y2 = y2;
}
static bool sample(Voice& v, s16* o) {
    while (!v.playing || v.at >= v.now.length) if (!next(v)) { o[0] = o[1] = 0; return false; }
    const Queued& q = v.now; const u8* p = physical(q.pa); u32 i = v.at++; if (!p) { o[0] = o[1] = 0; return true; }
    if (q.format == 2) { int b = (int)(i / 14); if (b != v.blockAt) { openBlock(v, p + b * 8); v.blockAt = b; } o[0] = o[1] = v.block[i % 14]; }
    else if (q.format == 1) { const s16* s = (const s16*)p; if (q.stereo) { o[0] = s[2 * i]; o[1] = s[2 * i + 1]; } else o[0] = o[1] = s[i]; }
    else { const signed char* s = (const signed char*)p; if (q.stereo) { o[0] = (s16)(s[2 * i] << 8); o[1] = (s16)(s[2 * i + 1] << 8); } else o[0] = o[1] = (s16)(s[i] << 8); }
    return true;
}
static void configure(Voice& v, Config& c, const s16* coefs) {
    u32 d = c.dirty; if (!d) return; auto bit = [&](int b) { return d >> b & 1; };
    if (bit(29)) { v = Voice(); v.rate = 1; v.blockAt = -1; }
    if (bit(4)) v.queued = 0;
    if (bit(16)) v.enabled = c.enable; if (bit(28)) v.sync = c.sync; if (bit(18)) { v.rate = c.rate; if (!(v.rate > 0)) v.rate = 1; if (v.rate > 64) v.rate = 64; }
    if (bit(2)) memcpy(v.coef, coefs, 32);
    for (int i = 0; i < 3; i++) if (bit(25 + i)) { memcpy(v.from[i], v.gain[i], 16); v.ramp[i] = true; for (int k = 0; k < 4; k++) { float g = c.gain[i][k]; v.gain[i][k] = g == g && fabsf(g) < 64 ? g : 0; } }
    if (bit(22)) { v.filters = c.filters; memset(v.f1, 0, (char*)(v.g2 + 2) - (char*)v.f1); }
    if (bit(23)) { v.sb0 = c.simpleB0; v.sa1 = c.simpleA1; } if (bit(24)) { v.a1 = c.a1; v.a2 = c.a2; v.b0 = c.b0; v.b1 = c.b1; v.b2 = c.b2; }
    if (bit(17)) v.interpolation = c.interpolation;
    if (bit(0) || bit(30)) v.format = c.flags >> 2 & 3; if (bit(1) || bit(30)) v.stereo = (c.flags & 3) == 2;
    v.position = bit(21) ? mid(c.position) : 0;
    if (bit(30)) push(v, {mid(c.pa), mid(c.length), v.position, {c.yn[0], c.yn[1]}, c.ps, (c.flags2 & 1) != 0, (c.flags2 >> 1 & 1) != 0, false, false, c.id, v.format, v.stereo});
    if (bit(3) && !bit(30)) { // the one that plays goes on, with another length or without its loop
        u32 n = mid(c.length); bool loop = c.flags2 >> 1 & 1; if (v.playing) { v.now.length = n; v.now.looping = loop; }
        for (int i = 0; i < v.queued; i++) if (v.queue[i].id == c.id) { v.queue[i].length = n; if (!loop && v.queue[i].played) { for (int k = i; k + 1 < v.queued; k++) v.queue[k] = v.queue[k + 1]; v.queued--; break; } }
    }
    if (bit(19)) { for (int i = 0; i < 4; i++) if (c.buffersDirty >> i & 1) { const Buffer& b = c.buffer[i]; push(v, {mid(b.pa), mid(b.length), 0, {b.yn[0], b.yn[1]}, b.ps, b.adpcmDirty != 0, b.looping != 0, true, false, b.id, v.format, v.stereo}); } c.buffersDirty = 0; }
    c.dirty = 0;
}
static float gMixes[3][160][4] __attribute__((aligned(16)));
bool gDspQuick; // (only where each one is: for going through the game with a PC)
static bool play(Voice& v) { // 160 samples of one
    if (!v.playing && !v.queued) { v.enabled = false; v.update = true; v.last = v.id; v.id = 0; return false; }
    if (gDspQuick) { v.phase += 160 * v.rate; u32 k = (u32)v.phase; v.phase -= k; while (k) { if (!v.playing || v.at >= v.now.length) { if (!next(v)) break; if (!v.now.length) break; } u32 q = std::min(k, v.now.length - v.at); v.at += q; k -= q; v.blockAt = -1; } return true; }
    static s16 out[160][2]; int n = 0; float ph = v.phase, step = v.rate; bool more = true;
    for (; n < 160; n++) {
        while (ph >= 1.f && more) { v.h[0][0] = v.h[1][0]; v.h[0][1] = v.h[1][1]; v.h[1][0] = v.h[2][0]; v.h[1][1] = v.h[2][1]; more = sample(v, v.h[2]); ph -= 1.f; }
        if (!more) break;
        if (v.interpolation == 2) { out[n][0] = v.h[1][0]; out[n][1] = v.h[1][1]; } else { s32 f = (s32)(ph * 32768.f); out[n][0] = (s16)(v.h[1][0] + ((v.h[2][0] - v.h[1][0]) * f >> 15)); out[n][1] = (s16)(v.h[1][1] + ((v.h[2][1] - v.h[1][1]) * f >> 15)); }
        ph += step;
    }
    v.phase = ph; for (; n < 160; n++) out[n][0] = out[n][1] = 0;
    auto cut = [](s32 x) { return x > 32767 ? 32767 : x < -32768 ? -32768 : x; };
    if (v.filters & 1) for (int c = 0; c < 2; c++) { s32 y = v.f1[c]; for (int i = 0; i < 160; i++) { y = cut((s32)(((s64)v.sb0 * out[i][c] + (s64)v.sa1 * y) >> 15)); out[i][c] = (s16)y; } v.f1[c] = y; }
    if (v.filters & 2) for (int c = 0; c < 2; c++) { s32 x1 = v.x1[c], x2 = v.x2[c], y1 = v.g1[c], y2 = v.g2[c]; for (int i = 0; i < 160; i++) { s32 x = out[i][c], y = cut((s32)(((s64)v.b0 * x + (s64)v.b1 * x1 + (s64)v.b2 * x2 + (s64)v.a1 * y1 + (s64)v.a2 * y2) >> 14)); x2 = x1; x1 = x; y2 = y1; y1 = y; out[i][c] = (s16)y; } v.x1[c] = x1; v.x2[c] = x2; v.g1[c] = y1; v.g2[c] = y2; }
    for (int m = 0; m < 3; m++) {
        const float* g = v.gain[m]; bool ramp = v.ramp[m]; v.ramp[m] = false; // (a change goes over the frame, without a click)
        const float* f0 = v.from[m]; if (g[0] == 0 && g[1] == 0 && g[2] == 0 && g[3] == 0 && (!ramp || (f0[0] == 0 && f0[1] == 0 && f0[2] == 0 && f0[3] == 0))) continue;
        float32x4_t G = vld1q_f32(ramp ? f0 : g), D = ramp ? vmulq_n_f32(vsubq_f32(vld1q_f32(g), G), 1.f / 160) : vdupq_n_f32(0);
        for (int i = 0; i < 160; i++) { int32x2_t s = vset_lane_s32(out[i][1], vdup_n_s32(out[i][0]), 1); float32x2_t f = vcvt_f32_s32(s); G = vaddq_f32(G, D); vst1q_f32(gMixes[m][i], vmlaq_f32(vld1q_f32(gMixes[m][i]), G, vcombine_f32(f, f))); }
    }
    return true;
}
void dspFrame(s16* o) { // 160 pairs
    u16 c0 = *(u16*)(region(0) + kCounter), c1 = *(u16*)(region(1) + kCounter); int now = c0 == 0xFFFF && c1 != 0xFFFE ? 1 : c1 == 0xFFFF && c0 != 0xFFFE ? 0 : c0 > c1 ? 0 : 1;
    u8 *r = region(now), *w = region(now ^ 1); memset(gMixes, 0, sizeof gMixes); gDspVoices = 0;
    Config* cf = (Config*)(r + kConfigs); Status* st = (Status*)(w + kStatuses); const s16* co = (const s16*)(r + kCoefs);
    for (int i = 0; i < 24; i++) {
        Voice& v = gVoice[i]; configure(v, cf[i], co + 16 * i); if (v.enabled && play(v)) gDspVoices++;
        Status s = {(u8)v.enabled, (u8)v.update, v.sync, mid(v.at), v.id, v.last}; v.update = false; st[i] = s;
    }
    Mix& m = *(Mix*)(r + kMix);
    if (m.dirty) {
        if (m.dirty >> 16 & 1) gVolume[0] = m.master; if (m.dirty >> 24 & 1) gVolume[1] = m.aux[0]; if (m.dirty >> 25 & 1) gVolume[2] = m.aux[1];
        const u8* b = (const u8*)&m; if (m.dirty >> 26 & 1) gFormat = *(const u16*)(b + 0x16); if (m.dirty >> 8 & 1) gBus[0] = *(const u16*)(b + 0x28); if (m.dirty >> 9 & 1) gBus[1] = *(const u16*)(b + 0x2A); m.dirty = 0;
    }
    // the program makes its own echo: it is given the second and third mix, and its answer comes with the next frame
    for (int k = 0; k < 2; k++) if (gBus[k]) {
        s32* in = (s32*)(r + kBuses + k * 2560); s32* to = (s32*)(w + kBuses + k * 2560);
        for (int c = 0; c < 4; c++) for (int i = 0; i < 160; i++) { s32 x = (s32)gMixes[1 + k][i][c]; gMixes[1 + k][i][c] = (float)in[c * 160 + i]; to[c * 160 + i] = x; }
    }
    s16* fin = (s16*)(w + kFinal);
    for (int i = 0; i < 160; i++) {
        float l = 0, q = 0; for (int k = 0; k < 3; k++) { l += (gMixes[k][i][0] + gMixes[k][i][2]) * gVolume[k]; q += (gMixes[k][i][1] + gMixes[k][i][3]) * gVolume[k]; }
        if (gFormat == 0) l = q = (l + q) * 0.5f; l = l > 32767 ? 32767 : l < -32768 ? -32768 : l; q = q > 32767 ? 32767 : q < -32768 ? -32768 : q; o[2 * i] = fin[2 * i] = (s16)l; o[2 * i + 1] = fin[2 * i + 1] = (s16)q;
    }
}
