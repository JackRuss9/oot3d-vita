// The sound chip's time and its way out: one thread makes its frames, another hands them to the console at 48000 Hz.
#include "../src/ctr.h"
#include "../src/dsp.h"
#include "vita.h"
#include <psp2/audioout.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/kernel/processmgr.h>
#include <atomic>
AudioTimes gAudio;
static const int kFrame = 160, kRing = 16, kGrain = 256, kFull = 7; // (about 34 ms are kept ready)
static s16 gRing[kRing][kFrame * 2]; static std::atomic<unsigned> gMade, gUsed; static SceUID gRoom;
static u32 counters() { return *(volatile u16*)(gDsp.at + 0x40000 + 0x17FFE) | (u32)*(volatile u16*)(gDsp.at + 0x60000 + 0x17FFE) << 16; }
static int chip(SceSize, void*) {
    for (;;) {
        if (!servicesDspOn()) { sceKernelDelayThread(2000); continue; }
        while (gMade - gUsed >= kFull) { SceUInt t = 5000; sceKernelWaitSema(gRoom, 1, &t); }
        u64 t0 = sceKernelGetProcessTimeWide(); u32 was = counters(); dspFrame(gRing[gMade % kRing]); gMade++; gAudio.frames++; gAudio.us += (u32)(sceKernelGetProcessTimeWide() - t0); gAudio.voices = gDspVoices;
        kernelPost(7); int i = 0; for (; i < 60 && counters() == was; i++) sceKernelDelayThread(300); if (i == 60) gAudio.late++; // the program answers with what the next one is to play
    }
    return 0;
}
static int out(SceSize, void*) {
    int port = sceAudioOutOpenPort(SCE_AUDIO_OUT_PORT_TYPE_MAIN, kGrain, 48000, SCE_AUDIO_OUT_MODE_STEREO); if (port < 0) { say("sound: %08x\n", port); return 0; }
    static s16 b[2][kGrain * 2]; int k = 0; float h[4][2] = {}; u32 at = 0; double ph = 0; const double step = 32728.0 / 48000.0; bool dry = true;
    for (;; k ^= 1) {
        for (int i = 0; i < kGrain; i++) {
            while (ph >= 1) { ph -= 1; for (int c = 0; c < 2; c++) { h[0][c] = h[1][c]; h[1][c] = h[2][c]; h[2][c] = h[3][c]; }
                if (at == 0 && gMade == gUsed) { if (!dry) { gAudio.dry++; dry = true; } h[3][0] *= 0.98f; h[3][1] *= 0.98f; continue; }
                if (dry && at == 0 && gMade - gUsed < 4) { h[3][0] *= 0.98f; h[3][1] *= 0.98f; continue; } dry = false; // (some in hand before it begins again)
                const s16* s = gRing[gUsed % kRing] + at * 2; h[3][0] = s[0]; h[3][1] = s[1]; if (++at == kFrame) { at = 0; gUsed++; sceKernelSignalSema(gRoom, 1); } }
            float f = (float)ph; for (int c = 0; c < 2; c++) { float p0 = h[0][c], p1 = h[1][c], p2 = h[2][c], p3 = h[3][c]; float v = p1 + 0.5f * f * (p2 - p0 + f * (2 * p0 - 5 * p1 + 4 * p2 - p3 + f * (3 * (p1 - p2) + p3 - p0))); b[k][i * 2 + c] = (s16)(v > 32767 ? 32767 : v < -32768 ? -32768 : v); }
            ph += step;
        }
        sceAudioOutOutput(port, b[k]);
    }
    return 0;
}
void hostDspFrame() {} // (the time is that of the thread above)
void audioInit() {
    gRoom = sceKernelCreateSema("sound room", 0, 0, 1, nullptr); SceUID a = sceKernelCreateThread("sound chip", chip, 0x10000100 - 20, 128 << 10, 0, SCE_KERNEL_CPU_MASK_USER_2, nullptr), b = sceKernelCreateThread("sound out", out, 0x10000100 - 30, 64 << 10, 0, SCE_KERNEL_CPU_MASK_USER_2, nullptr);
    if (gRoom < 0 || a < 0 || b < 0) say("sound: its threads are not there: %08x %08x %08x\n", gRoom, a, b); sceKernelStartThread(a, 0, nullptr); sceKernelStartThread(b, 0, nullptr);
}
