// The renderer's draws on the Vita's GPU.
#include "../src/render.h"
#include "../src/hud.h"
#include "../src/text.h"
#include "vita.h"
#include "moment.h"
#include "../src/game.h"
#include <psp2/gxm.h>
#include <psp2/display.h>
#include <psp2/kernel/sysmem.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/kernel/clib.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <psp2/io/dirent.h>
#include <vitashark.h>
#include <psp2/common_dialog.h>
#include <cstdio>
#include <cstdlib>
#include <malloc.h>
#include <cstring>
#include <algorithm>
#include <unordered_map>
#include <vector>
#define CHECK(x) do { int e_ = (x); if (e_ < 0) { say("gxm: %s: %08x\n", #x, e_); hostStop(); } } while (0)
GpuTimes gGpu;
static const int kW[2] = {960, 640}, kH[2] = {544, 480};
static SceGxmContext* gCtx; static SceGxmShaderPatcher* gPatcher; static SceGxmRenderTarget *gRt[2], *gShowRt;
struct Surface { void* data; SceGxmColorSurface color; SceGxmDepthStencilSurface depth; SceGxmTexture tex; };
static Surface gT[2]; static struct { void* data; SceGxmColorSurface color; SceGxmSyncObject* sync; } gShow[3]; static int gBack, gFront = 2;
static SceGxmColorSurface gOwn; static int gUpper = -1; static int gScene = -1; static bool gDrawn[2], gTransferred[2], gDirect; static u32 gAgain; /* gDirect: the upper screen is drawn where it will be shown; gAgain: when it was last gone on with after another scene */ static volatile u32* gNotes; static u32 gFrameNo = 1;

static u8* gSmall; static const u32 kSmalls = 44; static SceGxmTexture gShownTex[3];
static SceUID gTimedGo; static int timer(SceSize, void*);
static void* block(const char* name, u32 type, u32 size, u32 attr = SCE_GXM_MEMORY_ATTRIB_RW) {
    size = (size + (type == SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW ? 0x3FFFF : 0xFFF)) & ~(type == SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW ? 0x3FFFFu : 0xFFFu);
    SceUID b = sceKernelAllocMemBlock(name, (SceKernelMemBlockType)type, size, nullptr); void* p = nullptr; if (b < 0) { say("memory for %s (%u KB): %08x\n", name, size >> 10, b); hostStop(); }
    sceKernelGetMemBlockBase(b, &p); if (attr) CHECK(sceGxmMapMemory(p, size, (SceGxmMemoryAttribFlags)attr)); return p;
}
#define CDRAM SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW
#define PLAIN SCE_KERNEL_MEMBLOCK_TYPE_USER_RW_UNCACHE
static void* gArena; static u32 gArenaSize;                // textures
static void* gKeptAll; static u32 gKeptBytes; static const u32 kKept = 24 << 20;           // vertices that stay
struct Gone { void* p; u32 frame; }; static std::vector<Gone> gGone, gKeptGone;
static u8* gRing; static const u32 kRing = 5 << 20; static u32 gRingAt; static int gSlot; static u32 gSlotFrame[3]; // vertices of a frame
static void* ring(u32 n, u32 align = 16) { gRingAt = (gRingAt + align - 1) & ~(align - 1); if (gRingAt + n > kRing) return nullptr; void* p = gRing + gSlot * kRing + gRingAt; gRingAt += n; return p; }

static void black(u32* p, int x, int y, int w, int h) { if (w > 0) for (int j = y; j < y + h; j++) memset(p + j * 960 + x, 0, w * 4); }
static void showCallback(const void* d) {
    { static u32 last; const u32 v = sceDisplayGetVcount(), n = v - last; last = v; gGpu.pace[n < 1 ? 0 : n > 4 ? 3 : n - 1]++; } // (how many of the screen's 60ths the last one stayed)
    u32* px = (u32*)*(void* const*)d; if (menuLower() == 3) ; else if (menuLower() == 1) black(px, 725, 141, 235, 403); else if (!menuWide()) { black(px, 0, 0, 27, 544); black(px, 933, 0, 27, menuLower() == 0 ? 352 : 544); } // (what the two screens leave)
    menuDraw(*(void* const*)d);
    SceDisplayFrameBuf f; memset(&f, 0, sizeof f); f.size = sizeof f; f.base = *(void* const*)d; f.pitch = 960; f.pixelformat = SCE_DISPLAY_PIXELFORMAT_A8B8G8R8; f.width = 960; f.height = 544;
    sceDisplaySetFrameBuf(&f, SCE_DISPLAY_SETBUF_NEXTFRAME); sceDisplayWaitSetFrameBuf();
}
static void* hostAlloc(void*, unsigned int n) { return malloc(n); }
static void hostFree(void*, void* p) { free(p); }

// ---- programs. The compiler wants a large stack, so it has a thread of its own; what it makes is kept in files.
static const char* kHead = "#define low half\n#define low3 half3\n#define low4 half4\n#define FULL3(x) low3(x, x, x)\n#define TEXTURE(s, c) tex2D(s, c)\n#define TEXTUREP(s, c) tex2Dproj(s, c)\n#define inversesqrt rsqrt\n#define SAMPLER(i, n) uniform sampler2D n : TEXUNIT##i;\n#define UNIFORM_ARRAY(n, k) uniform float4 n[k];\n#define UNIFORM4(n) uniform float4 n;\n#define VERTEX_IN(i, n)\n"
    "#define POSITION_OUT(p, Z) O_POS = float4(p.x * depth.w - p.y * (1.0 - depth.w), p.x * (1.0 - depth.w) + p.y * depth.z, (Z) * 2.0 - p.w, p.w);\n#define VERTEX_END }\n#define FRAGMENT_END return O_FRAGMENT; }\n";
static struct { std::string text; bool vertex; SceGxmProgram* out; SceUID go, done; bool ready; } gJob;
static std::vector<Recipe> gLater; static SceUID gLaterLock; static volatile u32 gMade; static volatile bool gUrgent, gLaterGo; static SceUID gCompiler; // (made while nothing else is asked for)
static void compilerSays(const char* m, shark_log_level l, int line) { if (l == SHARK_LOG_ERROR) say("shader, line %d: %s\n", line, m); }
// What was made is in one file, read whole at the start: a place that is new does not wait for the card then. Each: 8 bytes that say what it is
// made from, its size, and itself at a multiple of 16
#define PACK "ux0:data/" GAME "/shaders.bin"
struct Made { const u8* p; u32 size; }; static std::unordered_map<u64, Made> gPack; static SceUID gPackLock, gPackFile = -1; static u32 gPackBytes;
static u64 keyOf(const std::string& text, bool vertex) { u64 k = vertex ? 0xcbf29ce484222325ull : 0x84222325cbf29ce4ull; for (char x : text) k = (k ^ (u8)x) * 0x100000001b3ull; return k; }
static bool packHas(u64 k) { sceKernelWaitSema(gPackLock, 1, nullptr); const bool is = gPack.count(k); sceKernelSignalSema(gPackLock, 1); return is; }
static const SceGxmProgram* packGet(u64 k) { sceKernelWaitSema(gPackLock, 1, nullptr); auto i = gPack.find(k); const Made m = i == gPack.end() ? Made{nullptr, 0} : i->second; sceKernelSignalSema(gPackLock, 1); return m.p && m.size > 64 && sceGxmProgramCheck((const SceGxmProgram*)m.p) >= 0 ? (const SceGxmProgram*)m.p : nullptr; }
static void packPut(u64 k, const void* p, u32 size) { // (size 64 of nothing: it does not compile)
    const u32 z = (size + 15) & ~15u; u8* m = (u8*)memalign(16, 16 + z); if (!m) return; memset(m, 0, 16 + z); memcpy(m, &k, 8); memcpy(m + 8, &size, 4); memcpy(m + 16, p, size); sceKernelWaitSema(gPackLock, 1, nullptr); gPack[k] = {m + 16, size}; if (gPackFile >= 0) sceIoWrite(gPackFile, m, 16 + z); gPackBytes += 16 + z; sceKernelSignalSema(gPackLock, 1);
}
static void packOpen() {
    gPackLock = sceKernelCreateSema("pack", 0, 1, 1, nullptr); const u64 t = sceKernelGetProcessTimeWide(); u32 good = 0; SceUID f = sceIoOpen(PACK, SCE_O_RDONLY, 0);
    if (f >= 0) { const u32 n = (u32)sceIoLseek(f, 0, SCE_SEEK_END); sceIoLseek(f, 0, SCE_SEEK_SET); u8* m = n ? (u8*)memalign(16, n) : nullptr; u32 have = 0; while (m && have < n) { const int r = sceIoRead(f, m + have, std::min<u32>(n - have, 1 << 20)); if (r <= 0) break; have += r; } sceIoClose(f);
        while (m && good + 16 <= have) { u64 k; u32 z; memcpy(&k, m + good, 8); memcpy(&z, m + good + 8, 4); const u32 all = 16 + ((z + 15) & ~15u); if (z < 64 || z > 1 << 20 || good + all > have) break; gPack[k] = {m + good + 16, z}; good += all; }
        if (good < n) { SceIoStat s; memset(&s, 0, sizeof s); s.st_size = good; sceIoChstat(PACK, &s, 0x0004); } } // (it ended in the middle of one)
    gPackFile = sceIoOpen(PACK, SCE_O_WRONLY | SCE_O_CREAT, 0777); if (gPackFile >= 0) sceIoLseek(gPackFile, good, SCE_SEEK_SET); gPackBytes = good; say("shaders: %u made before, %u KB read in %u ms\n", (u32)gPack.size(), good >> 10, (u32)((sceKernelGetProcessTimeWide() - t) / 1000));
}
static void textKeep(u64 k, const std::string& text) { char n[96]; snprintf(n, sizeof n, "ux0:data/" GAME "/shader_%08x%08x.txt", (unsigned)(k >> 32), (unsigned)k); SceUID f = sceIoOpen(n, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0777); if (f >= 0) { sceIoWrite(f, text.data(), text.size()); sceIoClose(f); } }
static std::string textFor(const Recipe& q) { // (what goes from the vertices to the colours has to be told in the same way in both)
    std::string s = recipeText(q); const bool lit = q.r[LIGHT] & 1; auto swap = [&](const char* what, const std::string& with) { s.replace(s.find(what), strlen(what), with); };
    if (!q.vertex) { swap("FRAGMENT_MAIN", std::string("low4 main(low4 I_COLOR : COLOR0, float4 I_TC01 : TEXCOORD0, float2 I_TC2Z : TEXCOORD1") + (lit ? ", float4 I_PRIM : TEXCOORD2, float4 I_NH : TEXCOORD3, float4 I_LU : TEXCOORD4, float3 I_FOG : TEXCOORD5" : ", float3 I_FOG : TEXCOORD2") + (q.flags & 0x400 ? ", float4 I_AT : WPOS" : "") + ") : COLOR0 { low4 O_FRAGMENT;"); return s; }
    std::string m = "void main("; for (int i = 0; i < q.attributes; i++) { char b[32]; snprintf(b, sizeof b, "float4 a%d, ", i); m += b; } m += "out float4 O_POS : POSITION, out float4 O_COLOR : COLOR0, out float4 O_TC01 : TEXCOORD0, out float2 O_TC2Z : TEXCOORD1"; m += lit ? ", out float4 O_PRIM : TEXCOORD2, out float4 O_NH : TEXCOORD3, out float4 O_LU : TEXCOORD4, out float3 O_FOG : TEXCOORD5" : ", out float3 O_FOG : TEXCOORD2";
    if (q.r[LIGHT] & 0x40000000) { m += ", out float O_NEAR[1] : CLP0"; swap("NEAR_CUT(dz)", "O_NEAR[0] = dz;"); } m += ") {"; swap("VERTEX_MAIN", m); return s;
}
static SceGxmProgram* compile(const std::string& text, bool vertex, u32& size) { // on the compiler's thread; to be freed
    if (!gJob.ready) { if (shark_init(nullptr) < 0 && shark_init("ur0:data/external/libshacccg.suprx") < 0) { say("libshacccg.suprx is missing in ur0:data\n"); hostStop(); } shark_install_log_cb(compilerSays); shark_set_warnings_level(SHARK_WARN_SILENT); gJob.ready = true; }
    size = (u32)text.size(); // (in: the text's; out: the program's.) Vertex programs: O3 breaks the compiler with long ones
    const SceGxmProgram* p = shark_compile_shader_extended(text.c_str(), &size, vertex ? SHARK_VERTEX_SHADER : SHARK_FRAGMENT_SHADER, vertex ? SHARK_OPT_SAFE : SHARK_OPT_FAST, vertex ? 0 : 1, 0, 1);
    SceGxmProgram* o = nullptr; if (p && size) { o = (SceGxmProgram*)malloc(size); memcpy(o, p, size); } shark_clear_output();
    if (!o && vertex) if (size_t k = text.find(", out float O_NEAR[1] : CLP0"); k != std::string::npos) { say("no cut at the near plane\n"); std::string t = text; t.erase(k, 28); t.erase(t.find("O_NEAR[0] = dz;"), 15); return compile(t, vertex, size); }
    return o;
}
static void oldGone() { // (one file each: now all are in one)
    static bool done; if (done) return; done = true; if (SceUID d = sceIoDopen("ux0:data/" GAME "/shader_cache"); d >= 0) { SceIoDirent e; u32 n = 0; for (memset(&e, 0, sizeof e); sceIoDread(d, &e) > 0; memset(&e, 0, sizeof e)) n += sceIoRemove((std::string("ux0:data/" GAME "/shader_cache/") + e.d_name).c_str()) >= 0; sceIoDclose(d); sceIoRmdir("ux0:data/" GAME "/shader_cache"); say("%u files of the versions before are gone\n", n); }
}
static int compilerThread(SceSize, void*) {
    for (;;) {
        SceUInt wait = 50000;
        if (sceKernelWaitSema(gJob.go, 1, &wait) >= 0) { u32 size; gJob.out = compile(gJob.text, gJob.vertex, size); if (gJob.out) gJob.text.assign((const char*)gJob.out, size); sceKernelSignalSema(gJob.done, 1); continue; }
        if (gUrgent || !gLaterGo) continue; sceKernelWaitSema(gLaterLock, 1, nullptr); if (gLater.empty()) { sceKernelSignalSema(gLaterLock, 1); oldGone(); continue; } Recipe q = gLater.back(); gLater.pop_back(); sceKernelSignalSema(gLaterLock, 1);
        std::string text = kHead + textFor(q); const u64 n = keyOf(text, q.vertex); if (packHas(n)) { gMade++; continue; }
        u64 t = sceKernelGetProcessTimeWide(); u32 size; SceGxmProgram* p = compile(text, q.vertex, size); if (p) { packPut(n, p, size); free(p); } else { static const u8 none[64] = {}; packPut(n, none, 64); say("a shader does not compile: %08x%08x\n", (u32)(n >> 32), (u32)n); textKeep(n, text); }
        say("shader made meanwhile: %s in %u ms\n", q.vertex ? "vertices" : "colours", (u32)((sceKernelGetProcessTimeWide() - t) / 1000)); gMade++;
    }
    return 0;
}
struct Program { SceGxmShaderPatcherId id; const SceGxmProgram* p; const SceGxmProgramParameter* u[5]; int at[5]; bool bad; u32 wait; }; // wait: it is being made; what gMade was when it was looked for
static const SceGxmProgram* compileNow(u64 n, const std::string& text, bool vertex) {
    u64 t = sceKernelGetProcessTimeWide(); gUrgent = true; gJob.text = text; gJob.vertex = vertex; sceKernelChangeThreadPriority(gCompiler, 0x10000100); sceKernelSignalSema(gJob.go, 1); sceKernelWaitSema(gJob.done, 1, nullptr); sceKernelChangeThreadPriority(gCompiler, 0x10000100 + 20); gUrgent = false;
    gGpu.compiled++; gGpu.compileUs += (u32)(sceKernelGetProcessTimeWide() - t); if (gJob.out) { packPut(n, gJob.text.data(), (u32)gJob.text.size()); free(gJob.out); } else { static const u8 none[64] = {}; packPut(n, none, 64); say("a shader does not compile: %08x%08x\n", (u32)(n >> 32), (u32)n); textKeep(n, text); } return packGet(n);
}
static Program program(bool vertex, const std::string& body, const Recipe* later = nullptr) {
    std::string text = kHead + body; const u64 n = keyOf(text, vertex); Program r; memset(&r, 0, sizeof r); const u32 made = gMade; const SceGxmProgram* p = packGet(n);
    if (!p && packHas(n)) { r.bad = true; return r; } // (it does not compile)
    if (!p && later) { if (later->key) { sceKernelWaitSema(gLaterLock, 1, nullptr); gLater.push_back(*later); sceKernelSignalSema(gLaterLock, 1); gGpu.compiled++; } r.wait = made + 1; return r; } if (!p) p = compileNow(n, text, vertex); if (!p) { r.bad = true; return r; }
    r.p = p; if (sceGxmShaderPatcherRegisterProgram(gPatcher, p, &r.id) < 0) { say("a shader is not taken: %08x%08x\n", (u32)(n >> 32), (u32)n); r.bad = true; return r; }
    static const char* names[2][5] = {{"tev", "alpha", "cut", nullptr, nullptr}, {"c", "f", "depth", "light", "reach"}};
    for (int i = 0; i < 5; i++) if (names[vertex][i]) r.u[i] = sceGxmProgramFindParameterByName(p, names[vertex][i]);
    for (int i = 0; i < 5; i++) { // whether its place in the buffer is plain: then it can be copied there
        r.at[i] = -1; if (!r.u[i]) continue; static float from[96 * 4], a[1024], b[1024]; const u32 n = sceGxmProgramParameterGetArraySize(r.u[i]) * 4, at = sceGxmProgramParameterGetResourceIndex(r.u[i]); if (n > 96 * 4 || at + n > 1024) continue;
        for (u32 k = 0; k < n; k++) from[k] = k * .37f + 1; memset(a, 0, sizeof a); memset(b, 0, sizeof b); if (sceGxmSetUniformDataF(a, r.u[i], 0, n, from) < 0) continue; memcpy(b + at, from, n * 4); if (!memcmp(a, b, sizeof a)) r.at[i] = (int)at; else { static int said; if (said++ < 5) say("uniform %d: not plain\n", i); }
    }
    return r;
}
static u32* gClearData; static SceGxmTexture gClearTex, gBlackTex; void devClearDepth() {} /* (a screen's depth is new in each picture) */ static SceGxmVertexProgram *gShowV, *gClearV; static SceGxmFragmentProgram *gShowF, *gCopyF; static const SceGxmProgramParameter* gShowU;

static const SceGxmTextureFormat kNative[16] = {SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ABGR, SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ABGR, SCE_GXM_TEXTURE_FORMAT_U5U5U5U1_RGBA, SCE_GXM_TEXTURE_FORMAT_U5U6U5_RGB, SCE_GXM_TEXTURE_FORMAT_U4U4U4U4_RGBA, SCE_GXM_TEXTURE_FORMAT_U8U8_RGGG, SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ABGR, SCE_GXM_TEXTURE_FORMAT_U8_1RRR, SCE_GXM_TEXTURE_FORMAT_U8_R000, SCE_GXM_TEXTURE_FORMAT_U8U8_RGGG, SCE_GXM_TEXTURE_FORMAT_U8_1RRR, SCE_GXM_TEXTURE_FORMAT_U8_R000, SCE_GXM_TEXTURE_FORMAT_ETC1_1BGR};
void gpuInit() {
    SceGxmInitializeParams i; memset(&i, 0, sizeof i); i.displayQueueMaxPendingCount = 2; i.displayQueueCallback = showCallback; i.displayQueueCallbackDataSize = sizeof(void*); i.parameterBufferSize = SCE_GXM_DEFAULT_PARAMETER_BUFFER_SIZE; 
    // (ETC1 is only taken with the extended formats, and those only with this way to begin, as vitaGL does it. If it does not work: without them)
    i.flags = SCE_GXM_INITIALIZE_FLAG_EXTENDED_FORMAT; if (const int e = sceGxmVshInitialize(&i); e < 0) { say("gpu: no extended formats: %08x\n", e); i.flags = 0; CHECK(sceGxmInitialize(&i)); }
    SceGxmContextParams c; memset(&c, 0, sizeof c); c.hostMemSize = SCE_GXM_MINIMUM_CONTEXT_HOST_MEM_SIZE; c.hostMem = malloc(c.hostMemSize);
    c.vdmRingBufferMemSize = SCE_GXM_DEFAULT_VDM_RING_BUFFER_SIZE; c.vdmRingBufferMem = block("vdm", PLAIN, c.vdmRingBufferMemSize);
    c.vertexRingBufferMemSize = 6 << 20; c.vertexRingBufferMem = block("vertex ring", PLAIN, c.vertexRingBufferMemSize);
    c.fragmentRingBufferMemSize = 2 << 20; c.fragmentRingBufferMem = block("fragment ring", PLAIN, c.fragmentRingBufferMemSize);
    c.fragmentUsseRingBufferMemSize = SCE_GXM_DEFAULT_FRAGMENT_USSE_RING_BUFFER_SIZE; c.fragmentUsseRingBufferMem = block("fragment usse ring", PLAIN, c.fragmentUsseRingBufferMemSize, 0); CHECK(sceGxmMapFragmentUsseMemory(c.fragmentUsseRingBufferMem, c.fragmentUsseRingBufferMemSize, &c.fragmentUsseRingBufferOffset));
    CHECK(sceGxmCreateContext(&c, &gCtx));
    SceGxmShaderPatcherParams s; memset(&s, 0, sizeof s); s.hostAllocCallback = hostAlloc; s.hostFreeCallback = hostFree; s.bufferMemSize = 512 << 10; s.bufferMem = block("patcher", PLAIN, s.bufferMemSize);
    s.vertexUsseMemSize = 4 << 20; s.vertexUsseMem = block("vertex programs", PLAIN, s.vertexUsseMemSize, 0); CHECK(sceGxmMapVertexUsseMemory(s.vertexUsseMem, s.vertexUsseMemSize, &s.vertexUsseOffset));
    s.fragmentUsseMemSize = 4 << 20; s.fragmentUsseMem = block("fragment programs", PLAIN, s.fragmentUsseMemSize, 0); CHECK(sceGxmMapFragmentUsseMemory(s.fragmentUsseMem, s.fragmentUsseMemSize, &s.fragmentUsseOffset));
    CHECK(sceGxmShaderPatcherCreate(&s, &gPatcher));
    for (int t = 0; t < 3; t++) {
        SceGxmRenderTargetParams r; memset(&r, 0, sizeof r); r.width = t < 2 ? kW[t] : 960; r.height = t < 2 ? kH[t] : 544; r.scenesPerFrame = t == 0 ? 4 : 2; r.multisampleMode = SCE_GXM_MULTISAMPLE_NONE; r.driverMemBlock = -1; CHECK(sceGxmCreateRenderTarget(&r, t < 2 ? &gRt[t] : &gShowRt));
        if (t < 2) {
            Surface& x = gT[t]; x.data = block("target", CDRAM, kW[t] * kH[t] * 4); memset(x.data, 0, kW[t] * kH[t] * 4); u32 dw = (kW[t] + 31) & ~31, dh = (kH[t] + 31) & ~31;
            CHECK(sceGxmColorSurfaceInit(&x.color, SCE_GXM_COLOR_FORMAT_U8U8U8U8_ABGR, SCE_GXM_COLOR_SURFACE_LINEAR, SCE_GXM_COLOR_SURFACE_SCALE_NONE, SCE_GXM_OUTPUT_REGISTER_SIZE_32BIT, kW[t], kH[t], kW[t], x.data));
            CHECK(sceGxmDepthStencilSurfaceInit(&x.depth, SCE_GXM_DEPTH_STENCIL_FORMAT_DF32_S8, SCE_GXM_DEPTH_STENCIL_SURFACE_TILED, dw, block("depth", CDRAM, dw * dh * 4), block("stencil", CDRAM, dw * dh)));
            CHECK(sceGxmTextureInitLinear(&x.tex, x.data, SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ABGR, kW[t], kH[t], 0)); sceGxmTextureSetMinFilter(&x.tex, SCE_GXM_TEXTURE_FILTER_LINEAR); sceGxmTextureSetMagFilter(&x.tex, SCE_GXM_TEXTURE_FILTER_LINEAR); sceGxmTextureSetUAddrMode(&x.tex, SCE_GXM_TEXTURE_ADDR_CLAMP); sceGxmTextureSetVAddrMode(&x.tex, SCE_GXM_TEXTURE_ADDR_CLAMP);
        }
    }
    gOwn = gT[0].color;
    for (auto& b : gShow) { b.data = block("display", CDRAM, 960 * 544 * 4); memset(b.data, 0, 960 * 544 * 4); CHECK(sceGxmColorSurfaceInit(&b.color, SCE_GXM_COLOR_FORMAT_U8U8U8U8_ABGR, SCE_GXM_COLOR_SURFACE_LINEAR, SCE_GXM_COLOR_SURFACE_SCALE_NONE, SCE_GXM_OUTPUT_REGISTER_SIZE_32BIT, 960, 544, 960, b.data)); CHECK(sceGxmSyncObjectCreate(&b.sync)); }
    gTimedGo = sceKernelCreateSema("timed", 0, 0, 64, nullptr); sceKernelStartThread(sceKernelCreateThread("gpu times", timer, 0x10000100 - 20, 0x4000, 0, SCE_KERNEL_CPU_MASK_USER_2, nullptr), 0, nullptr);
    gRing = (u8*)block("vertices", PLAIN, kRing * 3); gNotes = (volatile u32*)sceGxmGetNotificationRegion();
    if (GAME_SMALLS) momentInit(gSmall = (u8*)block("captures", PLAIN, kSmalls * 480 * 272 * 2), kSmalls); else momentInit(nullptr, 0); for (int i = 0; i < 3; i++) { CHECK(sceGxmTextureInitLinear(&gShownTex[i], gShow[i].data, SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ABGR, 960, 544, 0)); sceGxmTextureSetMinFilter(&gShownTex[i], SCE_GXM_TEXTURE_FILTER_LINEAR); sceGxmTextureSetMagFilter(&gShownTex[i], SCE_GXM_TEXTURE_FILTER_LINEAR); }
    gKeptAll = sceClibMspaceCreate(block("kept vertices", PLAIN, kKept), kKept);
    SceKernelFreeMemorySizeInfo m; m.size = sizeof m; sceKernelGetFreeMemorySize(&m); gArenaSize = std::min<u32>((m.size_cdram - (4 << 20)) & ~0x3FFFFu, 80u << 20); void* gArenaAt = block("textures", CDRAM, gArenaSize); gArena = sceClibMspaceCreate(gArenaAt, gArenaSize);
    say("gpu: textures %u MB; left: %u MB plain, %u MB cdram\n", gArenaSize >> 20, (u32)m.size_user >> 20, ((u32)m.size_cdram - gArenaSize) >> 20);
    for (u32 f = 2; f < 16; f++) if (nativeBits(f)) { SceGxmTexture t; const int e = sceGxmTextureInitSwizzled(&t, gArenaAt, kNative[f], 64, 64, 4); if (e < 0) { gNativeNot |= 1u << f; say("gpu: it does not take textures of kind %u as they are: %08x\n", f, e); } }
    packOpen(); gLaterLock = sceKernelCreateSema("later", 0, 1, 1, nullptr); gJob.go = sceKernelCreateSema("compile", 0, 0, 1, nullptr); gJob.done = sceKernelCreateSema("compiled", 0, 0, 1, nullptr);
    gCompiler = sceKernelCreateThread("compiler", compilerThread, 0x10000100 + 20, 2 << 20, 0, SCE_KERNEL_CPU_MASK_USER_2, nullptr); sceKernelStartThread(gCompiler, 0, nullptr);
    Program v = program(true, "void main(float4 at, out float4 O_POS : POSITION, out float2 tc : TEXCOORD0) { O_POS = float4(at.xy, 0.5, 1.0); tc = at.zw; }\n"), f = program(false, "uniform sampler2D tex0 : TEXUNIT0;\nfloat4 main(float2 tc : TEXCOORD0) : COLOR0 { return float4(tex2D(tex0, tc).xyz, 1.0); }\n"); if (v.bad || f.bad) hostStop();
    SceGxmVertexAttribute a; memset(&a, 0, sizeof a); a.format = SCE_GXM_ATTRIBUTE_FORMAT_F32; a.componentCount = 4; a.regIndex = sceGxmProgramParameterGetResourceIndex(sceGxmProgramFindParameterByName(v.p, "at")); SceGxmVertexStream st; st.stride = 16; st.indexSource = SCE_GXM_INDEX_SOURCE_INDEX_16BIT;
    CHECK(sceGxmShaderPatcherCreateVertexProgram(gPatcher, v.id, &a, 1, &st, 1, &gShowV)); CHECK(sceGxmShaderPatcherCreateFragmentProgram(gPatcher, f.id, SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4, SCE_GXM_MULTISAMPLE_NONE, nullptr, v.p, &gShowF));
    Program cp = program(false, "uniform sampler2D tex0 : TEXUNIT0;\nfloat4 main(float2 tc : TEXCOORD0) : COLOR0 { return tex2D(tex0, tc); }\n"), k = program(true, "void main(float4 at, out float4 O_POS : POSITION, out float2 tc : TEXCOORD0) { O_POS = float4(at.xy, 1.0, 1.0); tc = at.zw; }\n"); if (cp.bad || k.bad) hostStop();
    a.regIndex = sceGxmProgramParameterGetResourceIndex(sceGxmProgramFindParameterByName(k.p, "at")); CHECK(sceGxmShaderPatcherCreateVertexProgram(gPatcher, k.id, &a, 1, &st, 1, &gClearV)); CHECK(sceGxmShaderPatcherCreateFragmentProgram(gPatcher, cp.id, SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4, SCE_GXM_MULTISAMPLE_NONE, nullptr, v.p, &gCopyF));
    { u32* w = gClearData = (u32*)block("clear", CDRAM, 4096); for (int i = 0; i < 64; i++) w[i] = 0; CHECK(sceGxmTextureInitLinear(&gClearTex, w, SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ABGR, 8, 8, 0)); memset(w + 512, 0, 256); CHECK(sceGxmTextureInitLinear(&gBlackTex, w + 512, SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ABGR, 8, 8, 0)); }
}
struct Timed { volatile u32* at; u32 value; int kind; u64 given; }; static Timed gTimed[64]; static u32 gTimedIn, gTimedOut; // (its own thread waits for the end of each scene)
static int timer(SceSize, void*) {
    for (u64 last = 0;;) { sceKernelWaitSema(gTimedGo, 1, nullptr); Timed t = gTimed[gTimedOut++ % 64]; while ((s32)(*t.at - t.value) < 0) { SceGxmNotification w = {(unsigned int*)t.at, t.value}; if (sceGxmNotificationWait(&w) < 0) break; } const u64 n = sceKernelGetProcessTimeWide(), from = t.given > last ? t.given : last; if (n > from) gGpu.sceneUs[t.kind] += (u32)(n - from); last = n; }
    return 0;
}
static void waits(); static u32 gWaitN[2]; static Order gWhen;
static void endScene(u32 note) {
    if (gScene < 0) return; if (gWaitN[0] || gWaitN[1]) waits(); static u32 k; k++; volatile u32* at = note ? gNotes + gSlot : gNotes + 8 + (k & 63); const u32 value = note ? note : k; SceGxmNotification n = {(unsigned int*)at, value}; sceGxmEndScene(gCtx, nullptr, &n);
    if (gTimedGo && gTimedIn - gTimedOut < 60) { gTimed[gTimedIn++ % 64] = {at, value, gScene > 3 ? 3 : gScene, sceKernelGetProcessTimeWide()}; sceKernelSignalSema(gTimedGo, 1); } gScene = -1;
}
static void quad(float x0, float y0, float x1, float y1, float u0, float v0, float u1, float v1, bool side = false) { // y0 is the upper edge; side: u goes down and v goes to the right
    float* p = (float*)ring(64); u16* k = (u16*)ring(8); if (!p || !k) return; const float o[16] = {x0, y0, u0, v0, x1, y0, side ? u0 : u1, side ? v1 : v0, x0, y1, side ? u1 : u0, side ? v0 : v1, x1, y1, u1, v1}; memcpy(p, o, 64); const u16 z[4] = {0, 1, 2, 3}; memcpy(k, z, 8);
    sceGxmSetVertexStream(gCtx, 0, p); sceGxmDraw(gCtx, SCE_GXM_PRIMITIVE_TRIANGLE_STRIP, SCE_GXM_INDEX_FORMAT_U16, k, 4);
}
static void stencil(const Draw* d, bool clear = false) { // (what the context has now is remembered: few draws use it)
    static u32 now = ~0u; static bool off; const bool on = d && d->stencil && d->off < 0; const bool quiet = on && !d->colorMask && d->depthTest && !d->clipped; // (nothing to be seen of it: no program for its colour)
    if (quiet != off) { off = quiet; sceGxmSetFrontFragmentProgramEnable(gCtx, quiet ? SCE_GXM_FRAGMENT_PROGRAM_DISABLED : SCE_GXM_FRAGMENT_PROGRAM_ENABLED); }
    if (!on && d && d->when) { const u32 k = 2 | (d->looks ? 1u : 0u) << 8 | (u32)d->when << 16; if (now == k) return; now = k; sceGxmSetFrontStencilRef(gCtx, d->when); if (d->looks) sceGxmSetFrontStencilFunc(gCtx, SCE_GXM_STENCIL_FUNC_GREATER_EQUAL, SCE_GXM_STENCIL_OP_KEEP, SCE_GXM_STENCIL_OP_KEEP, SCE_GXM_STENCIL_OP_KEEP, 255, 0); else sceGxmSetFrontStencilFunc(gCtx, SCE_GXM_STENCIL_FUNC_ALWAYS, SCE_GXM_STENCIL_OP_KEEP, SCE_GXM_STENCIL_OP_KEEP, SCE_GXM_STENCIL_OP_REPLACE, 255, 255); return; } // (see drawOrder)
    if (!on) { const u32 k = clear ? 1 : 0; if (now == k) return; now = k; const SceGxmStencilOp o = clear ? SCE_GXM_STENCIL_OP_ZERO : SCE_GXM_STENCIL_OP_KEEP; sceGxmSetFrontStencilFunc(gCtx, SCE_GXM_STENCIL_FUNC_ALWAYS, o, o, o, 255, clear ? 255 : 0); return; }
    static const SceGxmStencilFunc F[8] = {SCE_GXM_STENCIL_FUNC_NEVER, SCE_GXM_STENCIL_FUNC_ALWAYS, SCE_GXM_STENCIL_FUNC_EQUAL, SCE_GXM_STENCIL_FUNC_NOT_EQUAL, SCE_GXM_STENCIL_FUNC_LESS, SCE_GXM_STENCIL_FUNC_LESS_EQUAL, SCE_GXM_STENCIL_FUNC_GREATER, SCE_GXM_STENCIL_FUNC_GREATER_EQUAL};
    now = ~0u; sceGxmSetFrontStencilRef(gCtx, d->stencilRef); sceGxmSetFrontStencilFunc(gCtx, F[d->stencil & 7], (SceGxmStencilOp)d->stencilOps[0], (SceGxmStencilOp)d->stencilOps[1], (SceGxmStencilOp)d->stencilOps[2], d->stencilMask, d->stencilWrite);
}
static void plain(int w, int h, SceGxmVertexProgram* v, SceGxmFragmentProgram* f, bool depth) { // the state for one of our own
    sceGxmSetViewport(gCtx, w / 2.f, w / 2.f, h / 2.f, -h / 2.f, 0.5f, 0.5f); sceGxmSetCullMode(gCtx, SCE_GXM_CULL_NONE); sceGxmSetFrontDepthFunc(gCtx, SCE_GXM_DEPTH_FUNC_ALWAYS); sceGxmSetFrontDepthWriteEnable(gCtx, depth ? SCE_GXM_DEPTH_WRITE_ENABLED : SCE_GXM_DEPTH_WRITE_DISABLED); sceGxmSetVertexProgram(gCtx, v); sceGxmSetFragmentProgram(gCtx, f); stencil(nullptr, depth);
}
static bool gClear; static u32 gClearTo; void devClear(u32 c) { gClear = true; gClearTo = c >> 24 | (c >> 8 & 0xFF00) | (c << 8 & 0xFF0000) | c << 24; }
// the upper screen's own memory; which of those shown it is in, or -1
static void upperTo(int k) { gUpper = k; gT[0].color = k < 0 ? gOwn : gShow[k].color; sceGxmTextureSetData(&gT[0].tex, k < 0 ? gT[0].data : gShow[k].data); }
static bool alone() { if (!menuWide()) return false; if (gHudOn) { HudPart p[4]; return hudParts(p) == 1 && p[0].screen == 0 && p[0].to[2] == 960; } return menuLower() != 1; } // (it is all of the picture, but for what is put over it)
static void beginScene(int t) { // (what a screen had stays, with its depth: the picture goes on after something was drawn elsewhere)
    if (gScene == t && !gClear) return;
    if (gScene != t) {
        endScene(0); if (t == 0 && !gDrawn[0]) { if (gDirect = alone()) upperTo(gBack); else if (gUpper >= 0) upperTo(-1); } const bool on = gDrawn[t] && !gClear; if (on) gAgain = gFrameNo; // (its depth is only kept if it is gone on with)
        sceGxmDepthStencilSurfaceSetForceStoreMode(&gT[t].depth, GAME_KEEP_DEPTH || gFrameNo - gAgain < 300 ? SCE_GXM_DEPTH_STENCIL_FORCE_STORE_ENABLED : SCE_GXM_DEPTH_STENCIL_FORCE_STORE_DISABLED); sceGxmDepthStencilSurfaceSetForceLoadMode(&gT[t].depth, on ? SCE_GXM_DEPTH_STENCIL_FORCE_LOAD_ENABLED : SCE_GXM_DEPTH_STENCIL_FORCE_LOAD_DISABLED);
        CHECK(sceGxmBeginScene(gCtx, 0, gRt[t], nullptr, nullptr, t == 0 && gDirect ? gShow[gUpper].sync : nullptr, &gT[t].color, &gT[t].depth)); gScene = t; gDrawn[t] = true;
    }
    if (gClear) { if (gWaitN[0] || gWaitN[1]) waits(); if (!t) gWhen = Order(); gClear = false; static u32 at; if (gClearData[at * 64] != gClearTo) { at = (at + 1) & 7; for (int i = 0; i < 64; i++) gClearData[at * 64 + i] = gClearTo; sceGxmTextureSetData(&gClearTex, gClearData + at * 64); } plain(kW[t], kH[t], gClearV, gCopyF, true); sceGxmSetFragmentTexture(gCtx, 0, &gClearTex); quad(-1, 1, 1, -1, 0, 0, 1, 1); }
}

// ---- textures
struct Tex { void* data; SceGxmTexture t; u32 size; }; static std::vector<Tex> gTex; static u32 gTexBytes;
static std::vector<int> gFreeTex; static u32 gDropped;
void devDrop(int i) { Tex& x = gTex[i]; if (x.data) { gGone.push_back({x.data, gFrameNo}); gTexBytes -= x.size; } x.data = nullptr; x.size = 0; gFreeTex.push_back(i); gDropped++; }
static void* arena(u32 n) {
    void* p = sceClibMspaceMemalign(gArena, 64, n); if (p) return p;
    static bool said; if (!said) { said = true; say("textures: full at %u KB\n", gTexBytes >> 10); }
    endScene(0); sceGxmFinish(gCtx);
    for (int k = 0; k < 3 && !p; k++) { if (k) renderFree(1, k == 1 ? n * 2 + (8u << 20) : ~0u); for (auto& g : gGone) sceClibMspaceFree(gArena, g.p); gGone.clear(); p = sceClibMspaceMemalign(gArena, 64, n); }
    if (!p) say("textures: no room for %u KB\n", n >> 10);
    return p;
}
// a texture that the GPU does not take is not there: what has it is not drawn. Its words as they were would stop the GPU
static void refused(Tex& x) { if (!x.data) return; gGone.push_back({x.data, gFrameNo}); gTexBytes -= x.size; x.data = nullptr; x.size = 0; }
static u32 spread(u32 v) { v = (v | v << 8) & 0xFF00FF; v = (v | v << 4) & 0xF0F0F0F; v = (v | v << 2) & 0x33333333; return (v | v << 1) & 0x55555555; }
int devTexture(int old, int w, int h, int levels, const u32* const* q) {
    u64 t0 = sceKernelGetProcessTimeWide(); if (old < 0 && !gFreeTex.empty()) { old = gFreeTex.back(); gFreeTex.pop_back(); } if (old < 0) { old = (int)gTex.size(); gTex.push_back(Tex()); gTex[old].data = nullptr; } Tex& x = gTex[old];
    if (x.data) { gGone.push_back({x.data, gFrameNo}); gTexBytes -= x.size; } u32 size = 0; for (int l = 0; l < levels; l++) size += (w >> l) * (h >> l) * 4;
    x.size = size; x.data = arena(size); if (!x.data) { x.size = 0; return old; } gTexBytes += size; u32* o = (u32*)x.data;
    for (int l = 0; l < levels; l++) {
        u32 W = w >> l, H = h >> l, m = std::min(W, H), bits = 0; while ((1u << bits) < m) bits++; const u32* s = q[l]; static u32 row[1024];
        for (u32 c = 0; c < W; c++) row[c] = (spread(c & (m - 1)) << 1) | (W > H ? (c >> bits) << (2 * bits) : 0);
        for (u32 y = 0; y < H; y++, s += W) { u32 k = spread(y & (m - 1)) | (H > W ? (y >> bits) << (2 * bits) : 0); for (u32 c = 0; c < W; c++) o[k | row[c]] = s[c]; }
        o += W * H;
    }
    int e = sceGxmTextureInitSwizzled(&x.t, x.data, SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ABGR, w, h, levels > 1 ? levels : 0); if (e < 0) { say("texture %dx%d %d: %08x\n", w, h, levels, e); refused(x); }
    gGpu.textures++; gGpu.textureUs += (u32)(sceKernelGetProcessTimeWide() - t0); gGpu.textureKb = gTexBytes >> 10; return old;
}
int devNative(int old, int w, int h, int levels, const u8* p, u32 f) { // as it is, but for the order
    const u64 t0 = sceKernelGetProcessTimeWide(); if (old < 0 && !gFreeTex.empty()) { old = gFreeTex.back(); gFreeTex.pop_back(); } if (old < 0) { old = (int)gTex.size(); gTex.push_back(Tex()); gTex[old].data = nullptr; }
    { Tex& x = gTex[old]; if (x.data) { gGone.push_back({x.data, gFrameNo}); gTexBytes -= x.size; x.data = nullptr; } } const u32 bits = nativeBits(f); u32 size = 0; for (int l = 0; l < levels; l++) size += (w >> l) * (h >> l) * bits / 8;
    void* data = arena(size); Tex& x = gTex[old]; x.data = data; x.size = data ? size : 0; if (!data) return old; gTexBytes += size; u8* o = (u8*)data;
    for (int l = 0; l < levels; l++) { const u32 W = w >> l, H = h >> l; nativeMake(p, f, W, H, o); o += W * H * bits / 8; p += W * H * (f == 9 ? 8 : f == 10 ? 4 : bits) / 8; }
    const int e = sceGxmTextureInitSwizzled(&x.t, x.data, kNative[f & 15], w, h, levels > 1 ? levels : 0); if (e < 0) { static int said; if (said++ < 20) say("texture (as it is, %u) %dx%d %d: %08x\n", f, w, h, levels, e); refused(x); }
    gGpu.textures++; gGpu.textureUs += (u32)(sceKernelGetProcessTimeWide() - t0); gGpu.textureKb = gTexBytes >> 10; return old;
}
int devAlpha(int old, int w, int h, int levels, const u8* p, bool four) { // one byte each. A block of 8x8 is in the same order here but for x and y, which change places
    u64 t0 = sceKernelGetProcessTimeWide(); if (old < 0 && !gFreeTex.empty()) { old = gFreeTex.back(); gFreeTex.pop_back(); } if (old < 0) { old = (int)gTex.size(); gTex.push_back(Tex()); gTex[old].data = nullptr; }
    { Tex& x = gTex[old]; if (x.data) { gGone.push_back({x.data, gFrameNo}); gTexBytes -= x.size; x.data = nullptr; } } u32 size = 0; for (int l = 0; l < levels; l++) size += (w >> l) * (h >> l);
    void* data = arena(size); Tex& x = gTex[old]; x.data = data; x.size = data ? size : 0; if (!data) return old; gTexBytes += size; u8* o = (u8*)data; static u8 turn[64]; if (!turn[1]) for (int i = 0; i < 64; i++) turn[i] = (u8)((i & 0x15) << 1 | (i & 0x2A) >> 1);
    for (int l = 0; l < levels; l++) {
        u32 W = w >> l, H = h >> l, m = std::min(W, H), bits = 0; while ((1u << bits) < m) bits++; u8 b[64];
        for (u32 y = 0; y < H; y += 8) { u32 k = spread(y & (m - 1)) | (H > W ? (y >> bits) << (2 * bits) : 0);
            for (u32 c = 0; c < W; c += 8) {
                if (four) for (int i = 0; i < 32; i++) { u32 v = *p++; b[turn[i * 2]] = (u8)((v & 15) * 17); b[turn[i * 2 + 1]] = (u8)((v >> 4) * 17); } else for (int i = 0; i < 64; i++) b[turn[i]] = *p++;
                memcpy(o + (k | spread(c & (m - 1)) << 1 | (W > H ? (c >> bits) << (2 * bits) : 0)), b, 64);
            } }
        o += W * H;
    }
    int e = sceGxmTextureInitSwizzled(&x.t, x.data, SCE_GXM_TEXTURE_FORMAT_U8_R000, w, h, levels > 1 ? levels : 0); if (e < 0) { say("texture (alpha) %dx%d %d: %08x\n", w, h, levels, e); refused(x); }
    gGpu.textures++; gGpu.textureUs += (u32)(sceKernelGetProcessTimeWide() - t0); gGpu.textureKb = gTexBytes >> 10; return old;
}
static u16 half(float f) { u32 v; memcpy(&v, &f, 4); int e = (int)(v >> 23 & 255) - 112; if (e <= 0) return 0; return (u16)((v >> 16 & 0x8000) | e << 10 | (v >> 13 & 0x3FF)); }
// textures that are drawn in
struct OffT { SceGxmColorSurface color; int w, h; SceGxmRenderTarget* rt; }; static std::unordered_map<int, OffT> gOffs;
int devTarget(int w, int h) {
    int id = (int)gTex.size(); gTex.push_back(Tex()); Tex& x = gTex[id]; const int pitch = (w + 7) & ~7; x.size = pitch * h * 4; x.data = arena(x.size); if (!x.data) { x.size = 0; say("no room to draw %dx%d\n", w, h); return id; } gTexBytes += x.size; memset(x.data, 0, x.size);
    OffT o; o.w = w; o.h = h; o.rt = nullptr; for (auto& k : gOffs) if (k.second.w == w && k.second.h == h) o.rt = k.second.rt;
    if (!o.rt) { SceGxmRenderTargetParams r; memset(&r, 0, sizeof r); r.width = w; r.height = h; r.scenesPerFrame = 8; r.multisampleMode = SCE_GXM_MULTISAMPLE_NONE; r.driverMemBlock = -1; int e = sceGxmCreateRenderTarget(&r, &o.rt); if (e < 0) { say("a target of %dx%d: %08x\n", w, h, e); return id; } }
    int e = sceGxmColorSurfaceInit(&o.color, SCE_GXM_COLOR_FORMAT_U8U8U8U8_ABGR, SCE_GXM_COLOR_SURFACE_LINEAR, SCE_GXM_COLOR_SURFACE_SCALE_NONE, SCE_GXM_OUTPUT_REGISTER_SIZE_32BIT, w, h, pitch, x.data); if (e < 0) { say("a surface of %dx%d: %08x\n", w, h, e); return id; }
    sceGxmTextureInitLinear(&x.t, x.data, SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ABGR, w, h, 0); gOffs[id] = o; say("drawing in a texture of %dx%d\n", w, h); return id;
}
static bool beginOff(int id) { if (gScene == 16 + id) return true; auto i = gOffs.find(id); if (i == gOffs.end()) return false; endScene(0); int e = sceGxmBeginScene(gCtx, 0, i->second.rt, nullptr, nullptr, nullptr, &i->second.color, nullptr); if (e < 0) { static int said; if (said++ < 5) say("a scene of %dx%d: %08x\n", i->second.w, i->second.h, e); return false; } gScene = 16 + id; return true; }
void devCopy(int from, int to, float w, float h) {
    if (gScene >= 0) endScene(0); if (!beginOff(to)) return; const OffT& o = gOffs[to]; plain(o.w, o.h, gShowV, gCopyF, false); if (from >= 0) { sceGxmTextureSetMinFilter(&gTex[from].t, SCE_GXM_TEXTURE_FILTER_LINEAR); sceGxmTextureSetMagFilter(&gTex[from].t, SCE_GXM_TEXTURE_FILTER_LINEAR); }
    sceGxmSetFragmentTexture(gCtx, 0, from < 0 ? &gT[0].tex : &gTex[from].t); // (the screen's first row is the 3DS's last column)
    if (from < 0) quad(-1, 1, 2 * w - 1, 1 - 2 * h, 0, 1, 1, 0, true); else quad(-1, 1, 2 * w - 1, 1 - 2 * h, 0, 0, 1, h);
}
int devFog(int old, const float* v, int n) { // (a new one each time: the GPU may be reading the last)
    if (old < 0 && !gFreeTex.empty()) { old = gFreeTex.back(); gFreeTex.pop_back(); }
    if (old < 0) { old = (int)gTex.size(); gTex.push_back(Tex()); gTex[old].data = nullptr; } Tex& x = gTex[old]; if (x.data) { gGone.push_back({x.data, gFrameNo}); gTexBytes -= x.size; }
    const int w = (n + 7) & ~7; x.size = w * 2; x.data = arena(x.size); if (!x.data) return -1; gTexBytes += x.size; u16* o = (u16*)x.data; for (int i = 0; i < w; i++) o[i] = half(v[i < n ? i : n - 1]);
    sceGxmTextureInitLinear(&x.t, x.data, SCE_GXM_TEXTURE_FORMAT_F16_RRRR, n, 1, 0); sceGxmTextureSetMinFilter(&x.t, SCE_GXM_TEXTURE_FILTER_LINEAR); sceGxmTextureSetMagFilter(&x.t, SCE_GXM_TEXTURE_FILTER_LINEAR); sceGxmTextureSetUAddrMode(&x.t, SCE_GXM_TEXTURE_ADDR_CLAMP); sceGxmTextureSetVAddrMode(&x.t, SCE_GXM_TEXTURE_ADDR_CLAMP); return old;
}

// ---- the list of those that the game uses, made with a PC that went all over it: they are made at the first start
#include <psp2/ctrl.h>
static std::unordered_map<u64, bool> gListed;
static void meet(bool vertex) { // one that is not in it: kept in a file, for the list to grow
    const Recipe& q = recipeNow(vertex); if (gListed.count(q.key)) return; gListed[q.key] = true; std::string l = recipeLine(q) + "\n"; SceUID f = sceIoOpen("ux0:data/" GAME "/" GAME "_new_shaders.txt", SCE_O_WRONLY | SCE_O_CREAT | SCE_O_APPEND, 0777); if (f >= 0) { sceIoWrite(f, l.data(), l.size()); sceIoClose(f); }
}
static void prepare() {
    std::vector<Recipe> all, after; /* (+: while playing) */ std::unordered_map<u64, bool> names; FILE* f = fopen("app0:shaders.txt", "r"); char b[1024]; Recipe q; int listed = 0; std::string whole = kHead; whole += __DATE__ __TIME__; if (f) { while (fgets(b, sizeof b, f)) whole += b; rewind(f); } const u64 done = keyOf(whole, true); const bool all_ = packHas(done); // (all of this list was made by this very program: nothing to look for)
    if (f) { while (fgets(b, sizeof b, f)) if (const bool plus = b[0] == '+'; recipeRead(b + plus, q)) { gListed[q.key] = true; listed++; if (all_) continue; const u64 n = keyOf(kHead + textFor(q), q.vertex); if (!names[n]) { names[n] = true; if (!packHas(n)) (plus ? after : all).push_back(q); } } fclose(f); }
    say("shaders: %d in the list, %u different, %u to make now, %u while playing\n", listed, (u32)names.size(), (u32)all.size(), (u32)after.size());
    u64 t0 = sceKernelGetProcessTimeWide(); u32 i = 0; int k = 0;
    for (; i < all.size(); i++) {
        u32* p = (u32*)gShow[k].data; memset(p, 0, 960 * 544 * 4); u64 t = sceKernelGetProcessTimeWide() - t0; snprintf(b, sizeof b, "PREPARING THE GRAPHICS: %u OF %u", i + 1, (u32)all.size()); menuText(p, 270, 220, 0xFFFFFFFF, b);
        menuText(p, 270, 250, 0xFFB0B0B0, "ONLY AT THE FIRST START. THE GAME IS SMOOTH LATER."); if (i > 5) { snprintf(b, sizeof b, "ABOUT %u MINUTES LEFT.  START: PLAY NOW, THE REST MEANWHILE", (u32)(t * (all.size() - i) / i / 60000000) + 1); menuText(p, 190, 280, 0xFFB0B0B0, b); }
        for (int y = 320; y < 328; y++) for (int x = 230; x < 730; x++) p[y * 960 + x] = (u32)(x - 230) * all.size() < i * 500 ? 0xFF60E060 : 0xFF404040;
        SceDisplayFrameBuf d; memset(&d, 0, sizeof d); d.size = sizeof d; d.base = p; d.pitch = 960; d.pixelformat = SCE_DISPLAY_PIXELFORMAT_A8B8G8R8; d.width = 960; d.height = 544; sceDisplaySetFrameBuf(&d, SCE_DISPLAY_SETBUF_NEXTFRAME); k ^= 1;
        { const std::string x = kHead + textFor(all[i]); compileNow(keyOf(x, all[i].vertex), x, all[i].vertex); }
        SceCtrlData c; if (sceCtrlPeekBufferPositive(0, &c, 1) >= 0 && c.buttons & SCE_CTRL_START) { i++; break; }
    }
    if (i == all.size() && after.empty() && !all_) { static const u8 none[64] = {}; packPut(done, none, 64); }
    gLater.assign(all.begin() + i, all.end()); gLater.insert(gLater.end(), after.begin(), after.end()); std::reverse(gLater.begin(), gLater.end()); say("shaders: %u made in %u s\n", i, (u32)((sceKernelGetProcessTimeWide() - t0) / 1000000)); gLaterGo = true;
}

// ---- draws
struct Kept { u8* vb; u16* ix; u32 n, size, frame, seen, changes, when[9], sum; }; static std::unordered_map<u64, Kept> gKept;
static void keptDrop(Kept& k) { gKeptGone.push_back({k.ix, gFrameNo}); gKeptBytes -= k.size; k.vb = nullptr; k.ix = nullptr; }
static void keptOld() { // (once each frame)
    size_t n = 0; for (auto& g : gKeptGone) if (g.frame + 3 < gFrameNo) sceClibMspaceFree(gKeptAll, g.p); else gKeptGone[n++] = g; gKeptGone.resize(n); if (gFrameNo % 64) return;
    const u32 age = gKeptBytes > kKept / 4 * 3 ? 8 : 200; for (auto i = gKept.begin(); i != gKept.end();) { if (i->second.frame + age < gFrameNo) { if (i->second.vb) keptDrop(i->second); i = gKept.erase(i); } else { i->second.changes /= 2; ++i; } }
}
static u64 mix(u64 h, u32 v) { h = (h ^ v) * 0x9E3779B97F4A7C15ull; return h ^ h >> 29; }
struct Bound { SceGxmTexture t[7]; u32 has; }; struct Once { Draw d; float c[96][4], fixed[12][4]; SceGxmVertexProgram* vp; SceGxmFragmentProgram* fp; Program *V, *F; u8* vb; u16* ix; u32 n; Bound b; }; static const u32 kOnce = 400; static Once* gOnce; static u32 gOnceN; static bool gNote; // (a picture's draws, for measuring: see measure)
static bool bind(const Draw& d, Bound& b) { // (as they are now: what has to wait may come after one of them has changed)
    static const SceGxmTextureAddrMode kA[8] = {SCE_GXM_TEXTURE_ADDR_CLAMP, SCE_GXM_TEXTURE_ADDR_CLAMP, SCE_GXM_TEXTURE_ADDR_REPEAT, SCE_GXM_TEXTURE_ADDR_MIRROR, SCE_GXM_TEXTURE_ADDR_CLAMP, SCE_GXM_TEXTURE_ADDR_CLAMP, SCE_GXM_TEXTURE_ADDR_REPEAT, SCE_GXM_TEXTURE_ADDR_REPEAT}; b.has = 0;
    for (int i = 0; i < 3; i++) if (d.sampler[i].texture >= 0) {
        const Sampler& s = d.sampler[i]; const Tex& from = gTex[s.texture]; if (!from.data) return false; SceGxmTexture& x = b.t[i] = from.t; b.has |= 1u << i; sceGxmTextureSetUAddrMode(&x, kA[s.wrapS]); sceGxmTextureSetVAddrMode(&x, kA[s.wrapT]);
        sceGxmTextureSetMagFilter(&x, s.magLinear ? SCE_GXM_TEXTURE_FILTER_LINEAR : SCE_GXM_TEXTURE_FILTER_POINT); sceGxmTextureSetMinFilter(&x, s.minLinear ? SCE_GXM_TEXTURE_FILTER_LINEAR : SCE_GXM_TEXTURE_FILTER_POINT); if (s.mip) sceGxmTextureSetMipFilter(&x, SCE_GXM_TEXTURE_MIP_FILTER_ENABLED);
    }
    const int more[4] = {d.fogTexture, d.lightTexture, d.rimTexture, d.edgeTexture}; for (int i = 0; i < 4; i++) if (more[i] >= 0 && gTex[more[i]].data) { b.t[3 + i] = gTex[more[i]].t; b.has |= 8u << i; } return true;
}
static void issue(const Draw& d, SceGxmVertexProgram* vp, SceGxmFragmentProgram* fp, Program& V, Program& F, u8* vb, u16* ix, const Bound& b) {
    float w = kW[d.target], h = kH[d.target]; // (the 3DS's screens are on their side)
    float x0 = (1 - d.view[1] - d.view[3]) * w, y0 = (1 - d.view[0] - d.view[2]) * h, vw = d.view[3] * w, vh = d.view[2] * h;
    if (d.off >= 0) { const OffT& o = gOffs[d.off]; w = o.w; h = o.h; x0 = d.view[0] * w; y0 = (1 - d.view[1] - d.view[3]) * h; vw = d.view[2] * w; vh = d.view[3] * h; }
    sceGxmSetViewport(gCtx, x0 + vw / 2, vw / 2, y0 + vh / 2, -vh / 2, 0.5f, 0.5f);
    sceGxmSetVertexProgram(gCtx, vp); sceGxmSetFragmentProgram(gCtx, fp);
    sceGxmSetCullMode(gCtx, d.cull == 1 ? SCE_GXM_CULL_CCW : d.cull == 2 ? SCE_GXM_CULL_CW : SCE_GXM_CULL_NONE);
    static const SceGxmDepthFunc kD[8] = {SCE_GXM_DEPTH_FUNC_NEVER, SCE_GXM_DEPTH_FUNC_ALWAYS, SCE_GXM_DEPTH_FUNC_EQUAL, SCE_GXM_DEPTH_FUNC_NOT_EQUAL, SCE_GXM_DEPTH_FUNC_LESS, SCE_GXM_DEPTH_FUNC_LESS_EQUAL, SCE_GXM_DEPTH_FUNC_GREATER, SCE_GXM_DEPTH_FUNC_GREATER_EQUAL};
    sceGxmSetFrontDepthFunc(gCtx, kD[d.depthTest]); sceGxmSetFrontDepthWriteEnable(gCtx, d.depthWrite ? SCE_GXM_DEPTH_WRITE_ENABLED : SCE_GXM_DEPTH_WRITE_DISABLED);
    stencil(&d); void* u;
    auto put = [&](const Program& q, int i, const float* x, u32 vecs) { const SceGxmProgramParameter* p = q.u[i]; if (!p) return; vecs = std::min<u32>(vecs, sceGxmProgramParameterGetArraySize(p)); if (q.at[i] >= 0) memcpy((float*)u + q.at[i], x, vecs * 16); else sceGxmSetUniformDataF(u, p, 0, vecs * 4, x); };
    if (sceGxmReserveVertexDefaultUniformBuffer(gCtx, &u) == 0 && u) { put(V, 0, d.c[0], 96); put(V, 1, d.fixed[0], 12); float z[4] = {d.depth[0], d.depth[1], d.off >= 0 ? 1.f : 0.f, d.off >= 0 ? 1.f : 0.f}; put(V, 2, z, 1); if (d.lights) put(V, 3, d.light[0], 13); if (d.reaches) put(V, 4, d.reach[0], 16); }
    if (F.u[0] || F.u[1] || F.u[2]) if (sceGxmReserveFragmentDefaultUniformBuffer(gCtx, &u) == 0 && u) { put(F, 0, d.tev[0], 20); float z[4] = {d.alphaRef, d.alphaOut, 0, 0}; put(F, 1, z, 1); if (d.clipped) { float k[4]; if (d.off < 0) { k[0] = (1 - d.clip[1] - d.clip[3]) * w; k[1] = (1 - d.clip[0] - d.clip[2]) * h; k[2] = (1 - d.clip[1]) * w; k[3] = (1 - d.clip[0]) * h; } else { k[0] = d.clip[0] * w; k[1] = (1 - d.clip[1] - d.clip[3]) * h; k[2] = (d.clip[0] + d.clip[2]) * w; k[3] = (1 - d.clip[1]) * h; } put(F, 2, k, 1); } }
    for (u32 i = 0; i < 7; i++) if (b.has >> i & 1) sceGxmSetFragmentTexture(gCtx, i, &b.t[i]);
    const bool cut = gHudCutOn && gHudPutting; if (cut) sceGxmSetRegionClip(gCtx, SCE_GXM_REGION_CLIP_OUTSIDE, gHudCut[0], gHudCut[1], gHudCut[2] - 1, gHudCut[3] - 1);
    sceGxmSetVertexStream(gCtx, 0, vb); static const SceGxmPrimitiveType kP[3] = {SCE_GXM_PRIMITIVE_TRIANGLES, SCE_GXM_PRIMITIVE_TRIANGLE_STRIP, SCE_GXM_PRIMITIVE_TRIANGLE_FAN};
    int e = sceGxmDraw(gCtx, kP[d.prim], SCE_GXM_INDEX_FORMAT_U16, ix, d.count); if (cut) sceGxmSetRegionClip(gCtx, SCE_GXM_REGION_CLIP_NONE, 0, 0, 0, 0); if (e < 0) { static int said; if (said++ < 5) say("draw: %08x\n", e); }
}
static void note(Once& o, const Draw& d, SceGxmVertexProgram* vp, SceGxmFragmentProgram* fp, Program& V, Program& F, u8* vb, u16* ix, u32 n, const Bound& b) { o.d = d; memcpy(o.c, d.c, sizeof o.c); memcpy(o.fixed, d.fixed, sizeof o.fixed); o.d.c = o.c; o.d.fixed = o.fixed; o.vp = vp; o.fp = fp; o.V = &V; o.F = &F; o.vb = vb; o.ix = ix; o.n = n; o.b = b; }
static void given(const Draw& d, SceGxmVertexProgram* vp, SceGxmFragmentProgram* fp, Program& V, Program& F, u8* vb, u16* ix, u32 n, const Bound& b) { if (gNote && d.off < 0 && !d.target && gOnceN < kOnce) note(gOnce[gOnceN++], d, vp, fp, V, F, vb, ix, n, b); issue(d, vp, fp, V, F, vb, ix, b); }
static const u32 kWaits = 96; static Once* gWaits[2]; // (see drawOrder)
static void waits() { for (int k = 0; k < 2; k++) { const u32 n = gWaitN[k]; gWaitN[k] = 0; for (u32 i = 0; i < n; i++) { Once& o = gWaits[k][i]; given(o.d, o.vp, o.fp, *o.V, *o.F, o.vb, o.ix, o.n, o.b); } } }
void devDraw(const Draw& d) {
    if (d.off < 0 && gTransferred[d.target] && !gHudPutting) gpuPresent(); // (the next frame begins)
    if (d.off < 0 && d.target == 1 && menuLower() == 2) { gClear = false; return; } // nobody sees it
    if (hudTake(d)) return;
    static std::unordered_map<u64, Program> gV, gF; static std::unordered_map<u64, SceGxmVertexProgram*> gVp; static std::unordered_map<u64, SceGxmFragmentProgram*> gFp;
    static bool prepared; if (!prepared) { prepared = true; gGpu.preparing = 1; prepare(); gGpu.preparing = 0; } // (the program's own vertex program is there by now)
    const u64 t0 = sceKernelGetProcessTimeWide(); auto v = gV.find(d.vsKey); if (v == gV.end()) { meet(true); const Recipe q = recipeNow(true); v = gV.emplace(d.vsKey, program(true, textFor(q), &q)).first; }
    auto f = gF.find(d.fsKey); if (f == gF.end()) { meet(false); const Recipe q = recipeNow(false); f = gF.emplace(d.fsKey, program(false, textFor(q), &q)).first; }
    if (v->second.wait) { if (v->second.wait != gMade + 1) { Recipe q = recipeNow(true); q.key = 0; v->second = program(true, textFor(q), &q); } if (v->second.wait) return; } // (not drawn until it is made)
    if (f->second.wait) { if (f->second.wait != gMade + 1) { Recipe q = recipeNow(false); q.key = 0; f->second = program(false, textFor(q), &q); } if (f->second.wait) return; }
    if (v->second.bad || f->second.bad) return;
    // vertices: together, each attribute at a multiple of four
    static const u8 kSize[4] = {1, 1, 2, 4}; static const u8 kFormat[4] = {SCE_GXM_ATTRIBUTE_FORMAT_S8, SCE_GXM_ATTRIBUTE_FORMAT_U8, SCE_GXM_ATTRIBUTE_FORMAT_S16, SCE_GXM_ATTRIBUTE_FORMAT_F32};
    u64 vk = d.vsKey; u32 stride = 0, off[12]; for (int i = 0; i < d.attributes; i++) { const Attribute& a = d.attribute[i]; off[i] = stride; stride += (kSize[a.type] * a.count + 3) & ~3; vk = mix(vk, a.type << 4 | a.count); } if (!stride) return;
    SceGxmVertexProgram*& vp = gVp[vk];
    if (!vp) {
        SceGxmVertexAttribute a[12]; int n = 0; memset(a, 0, sizeof a); for (int i = 0; i < d.attributes; i++) { char b[8]; snprintf(b, sizeof b, "a%d", i); const SceGxmProgramParameter* p = sceGxmProgramFindParameterByName(v->second.p, b); if (!p) continue; a[n].offset = off[i]; a[n].format = kFormat[d.attribute[i].type]; a[n].componentCount = d.attribute[i].count; a[n++].regIndex = sceGxmProgramParameterGetResourceIndex(p); }
        SceGxmVertexStream s; s.stride = stride; s.indexSource = SCE_GXM_INDEX_SOURCE_INDEX_16BIT; int e = sceGxmShaderPatcherCreateVertexProgram(gPatcher, v->second.id, a, n, &s, 1, &vp); if (e < 0) { say("vertex program: %08x\n", e); v->second.bad = true; return; }
    }
    u32 blend = d.blend ? d.blendFunc : 0xFFFFFFFF; u64 fk = mix(mix(mix(d.fsKey, blend), d.colorMask), (u32)d.vsKey); SceGxmFragmentProgram*& fp = gFp[fk];
    if (!fp) {
        SceGxmBlendInfo b; memset(&b, 0, sizeof b); b.colorMask = (d.colorMask & 1 ? SCE_GXM_COLOR_MASK_R : 0) | (d.colorMask & 2 ? SCE_GXM_COLOR_MASK_G : 0) | (d.colorMask & 4 ? SCE_GXM_COLOR_MASK_B : 0) | (d.colorMask & 8 ? SCE_GXM_COLOR_MASK_A : 0);
        static const u8 kE[8] = {SCE_GXM_BLEND_FUNC_ADD, SCE_GXM_BLEND_FUNC_SUBTRACT, SCE_GXM_BLEND_FUNC_REVERSE_SUBTRACT, SCE_GXM_BLEND_FUNC_MIN, SCE_GXM_BLEND_FUNC_MAX, SCE_GXM_BLEND_FUNC_ADD, SCE_GXM_BLEND_FUNC_ADD, SCE_GXM_BLEND_FUNC_ADD};
        static const u8 kB[16] = {SCE_GXM_BLEND_FACTOR_ZERO, SCE_GXM_BLEND_FACTOR_ONE, SCE_GXM_BLEND_FACTOR_SRC_COLOR, SCE_GXM_BLEND_FACTOR_ONE_MINUS_SRC_COLOR, SCE_GXM_BLEND_FACTOR_DST_COLOR, SCE_GXM_BLEND_FACTOR_ONE_MINUS_DST_COLOR, SCE_GXM_BLEND_FACTOR_SRC_ALPHA, SCE_GXM_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA, SCE_GXM_BLEND_FACTOR_DST_ALPHA, SCE_GXM_BLEND_FACTOR_ONE_MINUS_DST_ALPHA, SCE_GXM_BLEND_FACTOR_ONE, SCE_GXM_BLEND_FACTOR_ZERO, SCE_GXM_BLEND_FACTOR_ONE, SCE_GXM_BLEND_FACTOR_ZERO, SCE_GXM_BLEND_FACTOR_SRC_ALPHA_SATURATE, SCE_GXM_BLEND_FACTOR_ONE};
        if (d.blend) { b.colorFunc = kE[blend & 7]; b.alphaFunc = kE[blend >> 8 & 7]; b.colorSrc = kB[blend >> 16 & 15]; b.colorDst = kB[blend >> 20 & 15]; b.alphaSrc = kB[blend >> 24 & 15]; b.alphaDst = kB[blend >> 28]; for (int i = 16; i < 32; i += 4) if ((blend >> i & 15) >= 10 && (blend >> i & 15) <= 13) say("blend with a constant: %08x\n", blend); }
        else { b.colorFunc = b.alphaFunc = SCE_GXM_BLEND_FUNC_NONE; b.colorSrc = b.alphaSrc = SCE_GXM_BLEND_FACTOR_ONE; b.colorDst = b.alphaDst = SCE_GXM_BLEND_FACTOR_ZERO; }
        int e = sceGxmShaderPatcherCreateFragmentProgram(gPatcher, f->second.id, SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4, SCE_GXM_MULTISAMPLE_NONE, d.blend || d.colorMask != 15 ? &b : nullptr, v->second.p, &fp); if (e < 0) { say("fragment program: %08x\n", e); f->second.bad = true; return; }
    }
    const u64 t1 = sceKernelGetProcessTimeWide(); gGpu.findUs += (u32)(t1 - t0); u32 lo = ~0u, hi = 0, n; u16* ix; u8* vb;
    // what stays as it is in the program's memory is put together once, and kept while it is drawn
    Kept* kept = nullptr; if (!d.own && gKeptAll && menuKeep()) {
        u64 key = mix(vk, d.indicesPa); key = mix(key, d.count << 2 | d.wide << 1 | (d.indices != nullptr)); for (int i = 0; i < d.streams; i++) key = mix(mix(key, d.stream[i].pa), d.stream[i].size); for (int i = 0; i < d.attributes; i++) key = mix(key, d.attribute[i].stream << 16 | d.attribute[i].offset);
        kept = &gKept[key]; bool still = kept->frame + 2 >= gFrameNo; if (d.indices && !renderStill(d.indicesPa, d.count << d.wide, kept->when[8])) still = false; for (int i = 0; i < d.streams; i++) if (!renderStill(d.stream[i].pa, d.stream[i].size, kept->when[i < 8 ? i : 7])) still = false; if (d.streams > 8) still = false;
        if (GAME_UNNOTICED) { u32 sum = d.indices ? renderSum(d.indices, d.count << d.wide) : 0; for (int i = 0; i < d.streams; i++) sum = sum * 31 + renderSum(d.stream[i].at, d.stream[i].size); if (still && sum != kept->sum) { still = false; gGpu.unnoticed++; } kept->sum = sum; }
        kept->frame = gFrameNo; if (!still) { if (kept->vb) keptDrop(*kept); if (kept->seen) kept->changes++; kept->seen = 1; } else kept->seen++;
    }
    u8* mv = nullptr; const bool stays = kept && kept->vb; if (stays) { ix = kept->ix; vb = kept->vb; n = kept->n; gGpu.kept++; }
    else {
        const bool keep = kept && kept->seen >= 2 && kept->changes < 20;
        ix = (u16*)ring(d.count * 2); if (!ix) { static bool said; if (!said) say("vertices: no room\n"); said = true; return; }
        if (!d.indices) { lo = 0; hi = d.count - 1; for (u32 i = 0; i < d.count; i++) ix[i] = (u16)i; }
        else { static u16 tmp[65536]; if (d.count > 65536) return; if (d.wide) memcpy(tmp, d.indices, d.count * 2); else for (u32 i = 0; i < d.count; i++) tmp[i] = ((const u8*)d.indices)[i]; for (u32 i = 0; i < d.count; i++) { u32 k = tmp[i]; if (k < lo) lo = k; if (k > hi) hi = k; } for (u32 i = 0; i < d.count; i++) tmp[i] = (u16)(tmp[i] - lo); memcpy(ix, tmp, d.count * 2); }
        n = hi - lo + 1; vb = nullptr; if (keep) { const u32 z = (d.count * 2 + 15) & ~15u; if (u8* p = (u8*)sceClibMspaceMemalign(gKeptAll, 16, z + n * stride)) { memcpy(p, ix, d.count * 2); kept->ix = (u16*)p; kept->vb = vb = p + z; kept->n = n; kept->size = z + n * stride; gKeptBytes += kept->size; } }
        if (!vb) vb = (u8*)ring(n * stride); if (!vb) return;
    mv = momentVertices(n * stride); static u8 row[256 * 192]; // (put together in the cache, then written in order)
    for (u32 at = 0; at < n; at += 256) {
        u32 k = std::min<u32>(256, n - at);
        for (int i = 0; i < d.attributes; i++) {
            const Attribute& a = d.attribute[i]; const Stream& s = d.stream[a.stream]; const u8* p = s.at + (lo + at) * s.stride + a.offset; u8* o = row + off[i]; u32 z = kSize[a.type] * a.count, st = s.stride;
            if (z == 12) for (u32 j = 0; j < k; j++, p += st, o += stride) memcpy(o, p, 12); else if (z == 8) for (u32 j = 0; j < k; j++, p += st, o += stride) memcpy(o, p, 8); else if (z == 4) for (u32 j = 0; j < k; j++, p += st, o += stride) memcpy(o, p, 4);
            else if (z == 3) for (u32 j = 0; j < k; j++, p += st, o += stride) { o[0] = p[0]; o[1] = p[1]; o[2] = p[2]; } else if (z == 6) for (u32 j = 0; j < k; j++, p += st, o += stride) memcpy(o, p, 6); else if (z == 2) for (u32 j = 0; j < k; j++, p += st, o += stride) { o[0] = p[0]; o[1] = p[1]; } else for (u32 j = 0; j < k; j++, p += st, o += stride) memcpy(o, p, z);
        }
        memcpy(vb + at * stride, row, k * stride); if (mv) memcpy(mv + at * stride, row, k * stride);
    }
    }
    momentDraw(d, stride, off, stays ? 0 : lo, n, mv, stays);
    gGpu.vertices += n; gGpu.draws++; const u64 t2 = sceKernelGetProcessTimeWide(); gGpu.vertexUs += (u32)(t2 - t1); struct Rest { u64 t; ~Rest() { gGpu.drawUs += (u32)(sceKernelGetProcessTimeWide() - t); } } rest = {t2};
    if (d.off >= 0) { if (!beginOff(d.off)) return; } else beginScene(d.target);
    Bound b; if (!bind(d, b)) return; d.when = 0; const int k = menuOrder() ? drawOrder(d, gWhen) : 3;
    if (k == 1 || k == 2) { Once*& w = gWaits[k - 1]; if (!w) w = (Once*)malloc(sizeof(Once) * kWaits); if (w) { if (gWaitN[k - 1] == kWaits) waits(); note(w[gWaitN[k - 1]++], d, vp, fp, v->second, f->second, vb, ix, n, b); gGpu.waited++; return; } }
    if (k && (gWaitN[0] || gWaitN[1])) waits();
    if (k == 3 && d.stencil && d.off < 0 && !d.target) { gWhen.off = true; if (gWhen.used) { gWhen.used = false; sceGxmSetFrontFragmentProgramEnable(gCtx, SCE_GXM_FRAGMENT_PROGRAM_DISABLED); plain(kW[0], kH[0], gClearV, gCopyF, false); stencil(nullptr, true); quad(-1, 1, 1, -1, 0, 0, 1, 1); sceGxmSetFrontFragmentProgramEnable(gCtx, SCE_GXM_FRAGMENT_PROGRAM_ENABLED); } } // (from here on the stencil is the program's: it finds it empty)
    given(d, vp, fp, v->second, f->second, vb, ix, n, b);
}

// ---- the picture
// (menuLower: 0 the lower screen in a corner, 1 large, 2 hidden)
void lowerScreen(float* r) { int v = menuLower(); if (v == 0) { r[0] = 960 - 256; r[1] = 544 - 192; r[2] = 256; r[3] = 192; } else if (v == 1) { r[0] = 0; r[1] = 0; r[2] = 725; r[3] = 544; } else r[0] = r[1] = r[2] = r[3] = 0; }
static void showState() { sceGxmSetViewport(gCtx, 480, 480, 272, -272, 0.5f, 0.5f); sceGxmSetCullMode(gCtx, SCE_GXM_CULL_NONE); sceGxmSetFrontDepthFunc(gCtx, SCE_GXM_DEPTH_FUNC_ALWAYS); sceGxmSetFrontDepthWriteEnable(gCtx, SCE_GXM_DEPTH_WRITE_DISABLED); sceGxmSetVertexProgram(gCtx, gShowV); sceGxmSetFragmentProgram(gCtx, gShowF); stencil(nullptr); }
static void small() { // the picture, for the captures
    const int k = momentPicture(); if (k < 0) return; static SceGxmRenderTarget* rt; static SceGxmFragmentProgram* fp; if (!rt) { SceGxmRenderTargetParams r; memset(&r, 0, sizeof r); r.width = 480; r.height = 272; r.scenesPerFrame = 1; r.multisampleMode = SCE_GXM_MULTISAMPLE_NONE; r.driverMemBlock = -1; CHECK(sceGxmCreateRenderTarget(&r, &rt)); }
    (void)fp; SceGxmColorSurface c; if (sceGxmColorSurfaceInit(&c, SCE_GXM_COLOR_FORMAT_U5U6U5_BGR, SCE_GXM_COLOR_SURFACE_LINEAR, SCE_GXM_COLOR_SURFACE_SCALE_NONE, SCE_GXM_OUTPUT_REGISTER_SIZE_32BIT, 480, 272, 480, gSmall + k * 480 * 272 * 2) < 0) return;
    endScene(0); if (sceGxmBeginScene(gCtx, 0, rt, nullptr, nullptr, nullptr, &c, nullptr) < 0) { gScene = -1; return; } gScene = 4; showState(); sceGxmSetViewport(gCtx, 240, 240, 136, -136, 0.5f, 0.5f); sceGxmSetFragmentTexture(gCtx, 0, &gShownTex[gBack]); quad(-1, 1, 1, -1, 0, 0, 1, 1);
}
// What takes the GPU's time: one picture is made again and again while the program waits, without each of its programs in turn. What
// it takes less then is what that one costs. L and R together ask for it; all of it goes to the log.
static volatile int gAsked; volatile bool gMeasuring;
void gpuCapture() { momentAsk(gShow[gFront].data); if (!gAsked) gAsked = 6; }
static u32 once(u64 fs, u64 vs, int how) { // how: 0 as it is, 1 nothing of it, 2 only the vertices, 3 one plain colour, 4 no blended ones, 5 only blended ones, 6 none of the lit ones
    static std::unordered_map<u64, SceGxmFragmentProgram*> plains; static SceGxmShaderPatcherId id; static bool made; if (!made) { made = true; Program p = program(false, "float4 main() : COLOR0 { return float4(0.5, 0.5, 0.5, 1.0); }\n"); if (!p.bad) id = p.id; }
    static u32 k; volatile u32* at = gNotes + 100; sceGxmDepthStencilSurfaceSetForceStoreMode(&gT[0].depth, SCE_GXM_DEPTH_STENCIL_FORCE_STORE_DISABLED); sceGxmDepthStencilSurfaceSetForceLoadMode(&gT[0].depth, SCE_GXM_DEPTH_STENCIL_FORCE_LOAD_DISABLED); if (sceGxmBeginScene(gCtx, 0, gRt[0], nullptr, nullptr, nullptr, &gOwn, &gT[0].depth) < 0) return 0;
    plain(kW[0], kH[0], gClearV, gCopyF, true); sceGxmSetFragmentTexture(gCtx, 0, &gClearTex); quad(-1, 1, 1, -1, 0, 0, 1, 1);
    if (how != 1) for (u32 i = 0; i < gOnceN; i++) { Once& o = gOnce[i]; if ((fs && o.d.fsKey == fs) || (how != 2 && vs && o.d.vsKey == vs) || (how == 2 && vs && o.d.vsKey != vs) || (how == 4 && o.d.blend) || (how == 5 && !o.d.blend) || (how == 6 && o.d.lights)) continue; SceGxmFragmentProgram* fp = o.fp;
        if (how == 3) { SceGxmFragmentProgram*& q = plains[o.d.vsKey]; if (!q && (!id || sceGxmShaderPatcherCreateFragmentProgram(gPatcher, id, SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4, SCE_GXM_MULTISAMPLE_NONE, nullptr, o.V->p, &q) < 0)) { q = nullptr; continue; } fp = q; }
        if (how == 2) sceGxmSetRegionClip(gCtx, SCE_GXM_REGION_CLIP_ALL, 0, 0, 0, 0); static Program none; issue(o.d, o.vp, fp, *o.V, how == 3 ? none : *o.F, o.vb, o.ix, o.b); }
    sceGxmSetRegionClip(gCtx, SCE_GXM_REGION_CLIP_NONE, 0, 0, 0, 0); *at = 0; SceGxmNotification n = {(unsigned int*)at, ++k}; const u64 t = sceKernelGetProcessTimeWide(); sceGxmEndScene(gCtx, nullptr, &n); while (*at != k) if (sceGxmNotificationWait(&n) < 0) break; return (u32)(sceKernelGetProcessTimeWide() - t);
}
static u32 best(u64 fs, u64 vs, int how, int times) { u32 b = ~0u; while (times--) b = std::min(b, once(fs, vs, how)); return b; } // (what disturbs only makes it longer)
static void measure() {
    static int n; gMeasuring = true; sceGxmFinish(gCtx); const u64 began = sceKernelGetProcessTimeWide(); u32 c = 0, vn = 0; for (u32 i = 0; i < gOnceN; i++) c += gOnce[i].d.count, vn += gOnce[i].n;
    const u32 all = best(0, 0, 0, 8), none = best(0, 0, 1, 4), vertices = best(0, 0, 2, 4), flat = best(0, 0, 3, 4), solid = best(0, 0, 4, 4), blended = best(0, 0, 5, 4), unlit = best(0, 0, 6, 4);
    say("measure %d, at %.0f s: the upper screen %.2f ms; nothing %.2f, only its vertices %.2f, one plain colour %.2f, without what is blended %.2f, only that %.2f, without what is lit %.2f; %u draws, %u corners, %u vertices\n", ++n, began / 1e6, all / 1e3, none / 1e3, vertices / 1e3, flat / 1e3, solid / 1e3, blended / 1e3, unlit / 1e3, gOnceN, c, vn);
    struct Part { u64 key; const Once* o; u32 draws, corners, us; }; for (int kind = 0; kind < 2; kind++) {
        std::vector<Part> parts; for (u32 i = 0; i < gOnceN; i++) { const Once& o = gOnce[i]; const u64 key = kind ? o.d.vsKey : o.d.fsKey; size_t j = 0; while (j < parts.size() && parts[j].key != key) j++; if (j == parts.size()) parts.push_back({key, &o, 0, 0, 0}); parts[j].draws++; parts[j].corners += o.d.count; }
        std::sort(parts.begin(), parts.end(), [](const Part& a, const Part& b) { return a.corners > b.corners; });
        for (auto& p : parts) { if (sceKernelGetProcessTimeWide() - began > (kind ? 7000000 : 5000000)) break; if (kind) { const u32 t = best(0, p.key, 2, 3); p.us = t > none ? t - none : 0; } else { const u32 t = best(p.key, 0, 0, 4); p.us = t < all ? all - t : 0; } }
        std::sort(parts.begin(), parts.end(), [](const Part& a, const Part& b) { return a.us > b.us; }); int said = 0;
        for (auto& p : parts) { if (said++ == 16) break; const Draw& d = p.o->d; u32 instructions = 0; memcpy(&instructions, (const u8*)(kind ? p.o->V->p : p.o->F->p) + 60, 4); say("    %s %08x%08x: %.2f ms; %u draws, %u corners, %u instructions, %s%s%s, textures %d\n", kind ? "vertices" : "colours ", (u32)(p.key >> 32), (u32)p.key, p.us / 1e3, p.draws, p.corners, instructions, d.blend ? "blended" : "solid", d.lights ? ", lit" : "", d.clipped ? ", cut" : "", (d.sampler[0].texture >= 0) + (d.sampler[1].texture >= 0) + (d.sampler[2].texture >= 0)); }
    }
    say("    measured in %.1f s\n", (sceKernelGetProcessTimeWide() - began) / 1e6); gMeasuring = false;
}
static void put(int t, float x, float y, float w, float h) { sceGxmSetFragmentTexture(gCtx, 0, &gT[t].tex); quad(x / 480 - 1, 1 - y / 272, (x + w) / 480 - 1, 1 - (y + h) / 272, 0, 0, 1, 1); }
static int gLone; void gpuTransferred(int t) {
    if (t) hudLower(); else { hudUpper(); float r[4]; lowerScreen(r); if (gDirect && gDrawn[0] && !gHudOn && r[2] > 0) { beginScene(0); showState(); put(1, r[0], r[1], r[2], r[3]); } } // (the lower screen as it was last)
    gTransferred[t] = true; gLone = 0;
}
void gpuRefresh() { // (each 60th of a second. A half made picture is waited for: it was shown once when the upper screen took long, a flash)
    if (gTransferred[0] ? GAME_LOWER_FIRST || !gDrawn[1] || gTransferred[1] || ++gLone > 2 : gTransferred[1] && ++gLone > (gDrawn[0] ? 120 : 6)) gpuPresent();
}
void gpuPresent(bool dialog) { // (dialog: the last picture again, with the system's keyboard over it)
    bool upper = false, flip = true; if (!dialog) { if (!gTransferred[0] && !gTransferred[1]) return; gTransferred[0] = gTransferred[1] = false; if (!gDrawn[0] && !gDrawn[1]) return; upper = gDrawn[0]; }
    const u64 t0 = sceKernelGetProcessTimeWide();
    if (!dialog && gDirect) { flip = upper && alone(); if (gScene < 0) { const bool c = gClear; gClear = false; beginScene(1); gClear = c; } gDrawn[0] = gDrawn[1] = false; } // (it is there already. Else what is shown stays)
    else {
        gDrawn[0] = gDrawn[1] = false; endScene(0);
        if (dialog && gUpper >= 0) { CHECK(sceGxmBeginScene(gCtx, 0, gRt[0], nullptr, nullptr, nullptr, &gOwn, nullptr)); gScene = 0; showState(); put(0, 0, 0, 960, 544); endScene(0); upperTo(-1); } // (what is shown there changes from now on)
        CHECK(sceGxmBeginScene(gCtx, 0, gShowRt, nullptr, nullptr, gShow[gBack].sync, &gShow[gBack].color, nullptr)); gScene = 2; showState();
        const float side = menuWide() ? 0 : 26.5f; float r[4]; lowerScreen(r);
        if (gHudOn) { sceGxmSetFragmentTexture(gCtx, 0, &gBlackTex); quad(-1, 1, 1, -1, 0, 0, 1, 1); HudPart k[4]; const int m = hudParts(k);
            for (int i = 0; i < m; i++) { const float *f = k[i].from, *t = k[i].to; const bool all = t[2] == 960 && t[3] == 544; sceGxmSetFragmentTexture(gCtx, 0, &gT[k[i].screen].tex); quad((all ? side : t[0]) / 480 - 1, 1 - t[1] / 272, (all ? 960 - side : t[0] + t[2]) / 480 - 1, 1 - (t[1] + t[3]) / 272, f[0], f[1], f[0] + f[2], f[1] + f[3]); } }
        else if (menuLower() == 1) { put(1, r[0], r[1], r[2], r[3]); put(0, 725, 0, 235, 141); } else { put(0, side, 0, 960 - 2 * side, 544); if (r[2] > 0) put(1, r[0], r[1], r[2], r[3]); }
    }
    if (!dialog) small(); if (gScene < 0) { const bool c = gClear; gClear = false; beginScene(1); gDrawn[1] = false; gClear = c; } gSlotFrame[gSlot] = gFrameNo; endScene(gFrameNo); if (!dialog) momentFrame(gFrameNo); momentSet(menuCapture() == 2);
    if (dialog) { SceCommonDialogUpdateParam u; memset(&u, 0, sizeof u); u.renderTarget.colorSurfaceData = gShow[gBack].data; u.renderTarget.surfaceType = SCE_GXM_COLOR_SURFACE_LINEAR; u.renderTarget.colorFormat = SCE_GXM_COLOR_FORMAT_U8U8U8U8_ABGR; u.renderTarget.width = 960; u.renderTarget.height = 544; u.renderTarget.strideInPixels = 960; u.displaySyncObject = gShow[gBack].sync; sceCommonDialogUpdate(&u); }
    if (dialog || (flip && !gHudHold)) { // (held: the picture is made as ever, and nobody sees it)
        sceGxmPadHeartbeat(&gShow[gBack].color, gShow[gBack].sync); void* a = gShow[gBack].data; const u64 q0 = sceKernelGetProcessTimeWide(); sceGxmDisplayQueueAddEntry(gShow[gFront].sync, gShow[gBack].sync, &a); gGpu.queueUs += (u32)(sceKernelGetProcessTimeWide() - q0); gFront = gBack; gBack = (gBack + 1) % 3;
    }
    if (!dialog && gNote && gOnceN) { gNote = false; measure(); gOnceN = 0; }
    if (!dialog && gAsked && --gAsked == 1) { if (!gOnce) gOnce = (Once*)malloc(sizeof(Once) * kOnce); gOnceN = 0; gNote = gOnce != nullptr; gAsked = 0; }
    keptOld(); gGpu.keptKb = gKeptBytes >> 10; gHudOn = menuLower() == 3; gHudMap = menuMap(); gTextHd = menuText(); gTexNative = menuNative(); renderFrame(); if (gTexBytes > gArenaSize / 100 * 80) renderFree(150, gTexBytes - gArenaSize / 100 * 65); gFrameNo++; gSlot = (gSlot + 1) % 3; gRingAt = 0; // the next part of the vertices' memory: when the GPU is through with it
    const u64 n0 = sceKernelGetProcessTimeWide(); while (gSlotFrame[gSlot] && (s32)(gNotes[gSlot] - gSlotFrame[gSlot]) < 0) { SceGxmNotification w = {(unsigned int*)gNotes + gSlot, gSlotFrame[gSlot]}; if (sceGxmNotificationWait(&w) < 0) break; }
    size_t k = 0; for (auto& g : gGone) if (g.frame + 3 < gFrameNo) sceClibMspaceFree(gArena, g.p); else gGone[k++] = g; gGone.resize(k);
    gGpu.gpuWaitUs += (u32)(sceKernelGetProcessTimeWide() - n0); if (gSlotFrame[gSlot]) momentDone(gSlotFrame[gSlot]);
    gGpu.frames++; gGpu.waitUs += (u32)(sceKernelGetProcessTimeWide() - t0);
}
