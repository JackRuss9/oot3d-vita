// The renderer's draws on the Vita's GPU.
#include "../src/render.h"
#include "vita.h"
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
#include <cstdio>
#include <cstdlib>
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
static int gScene = -1; static bool gDrawn[2], gTransferred[2]; static volatile u32* gNotes; static u32 gFrameNo = 1;

static void* block(const char* name, u32 type, u32 size, u32 attr = SCE_GXM_MEMORY_ATTRIB_RW) {
    size = (size + (type == SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW ? 0x3FFFF : 0xFFF)) & ~(type == SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW ? 0x3FFFFu : 0xFFFu);
    SceUID b = sceKernelAllocMemBlock(name, (SceKernelMemBlockType)type, size, nullptr); void* p = nullptr; if (b < 0) { say("memory for %s (%u KB): %08x\n", name, size >> 10, b); hostStop(); }
    sceKernelGetMemBlockBase(b, &p); if (attr) CHECK(sceGxmMapMemory(p, size, (SceGxmMemoryAttribFlags)attr)); return p;
}
#define CDRAM SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW
#define PLAIN SCE_KERNEL_MEMBLOCK_TYPE_USER_RW_UNCACHE
static void* gArena; static u32 gArenaSize;                // textures
struct Gone { void* p; u32 frame; }; static std::vector<Gone> gGone;
static u8* gRing; static const u32 kRing = 5 << 20; static u32 gRingAt; static int gSlot; static u32 gSlotFrame[3]; // vertices of a frame
static void* ring(u32 n, u32 align = 16) { gRingAt = (gRingAt + align - 1) & ~(align - 1); if (gRingAt + n > kRing) return nullptr; void* p = gRing + gSlot * kRing + gRingAt; gRingAt += n; return p; }

static void black(u32* p, int x, int y, int w, int h) { if (w > 0) for (int j = y; j < y + h; j++) memset(p + j * 960 + x, 0, w * 4); }
static void showCallback(const void* d) {
    u32* px = (u32*)*(void* const*)d; if (menuLower() == 1) black(px, 725, 141, 235, 403); else if (!menuWide()) { black(px, 0, 0, 27, 544); black(px, 933, 0, 27, menuLower() == 0 ? 352 : 544); } // (what the two screens leave)
    menuDraw(*(void* const*)d);
    SceDisplayFrameBuf f; memset(&f, 0, sizeof f); f.size = sizeof f; f.base = *(void* const*)d; f.pitch = 960; f.pixelformat = SCE_DISPLAY_PIXELFORMAT_A8B8G8R8; f.width = 960; f.height = 544;
    sceDisplaySetFrameBuf(&f, SCE_DISPLAY_SETBUF_NEXTFRAME); sceDisplayWaitSetFrameBuf();
}
static void* hostAlloc(void*, unsigned int n) { return malloc(n); }
static void hostFree(void*, void* p) { free(p); }

// ---- programs. The compiler wants a large stack, so it has a thread of its own; what it makes is kept in files.
#define SHADERS "ux0:data/oot3d/shader_cache"
static const char* kHead = "#define low half\n#define low3 half3\n#define low4 half4\n#define FULL3(x) low3(x, x, x)\n#define TEXTURE(s, c) tex2D(s, c)\n#define inversesqrt rsqrt\n#define SAMPLER(i, n) uniform sampler2D n : TEXUNIT##i;\n#define UNIFORM_ARRAY(n, k) uniform float4 n[k];\n#define UNIFORM4(n) uniform float4 n;\n#define VERTEX_IN(i, n)\n"
    "#define POSITION_OUT(p, z) O_POS = float4(-p.y, p.x, (z) * 2.0 - p.w, p.w);\n#define VERTEX_END }\n#define FRAGMENT_END return O_FRAGMENT; }\n#define FRAGMENT_MAIN low4 main(float4 I_COLOR : COLOR0, float4 I_TC01 : TEXCOORD0, float4 I_TC2Z : TEXCOORD1) : COLOR0 { low4 O_FRAGMENT;\n";
static struct { std::string text; bool vertex; SceGxmProgram* out; SceUID go, done; bool ready; } gJob;
static std::vector<Recipe> gLater; static volatile bool gUrgent, gLaterGo; static SceUID gCompiler; // (made while nothing else is asked for)
static void compilerSays(const char* m, shark_log_level l, int line) { if (l == SHARK_LOG_ERROR) say("shader, line %d: %s\n", line, m); }
static std::string fileOf(const std::string& text, bool vertex) { // (by what it is made from)
    u64 key = 0xcbf29ce484222325ull; for (char x : text) key = (key ^ (u8)x) * 0x100000001b3ull; char n[96]; snprintf(n, sizeof n, SHADERS "/%08x%08x.%c", (unsigned)(key >> 32), (unsigned)key, vertex ? 'v' : 'f'); return n; }
static bool fileThere(const std::string& n) { SceIoStat s; return sceIoGetstat(n.c_str(), &s) >= 0 && s.st_size >= 64; }
static void fileWrite(const std::string& n, const void* p, u32 z) { SceUID f = sceIoOpen(n.c_str(), SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0777); if (f >= 0) { sceIoWrite(f, p, z); sceIoClose(f); } }
static std::string textFor(const Recipe& q) {
    std::string s = recipeText(q); if (!q.vertex) return s; std::string m = "void main("; char b[32]; for (int i = 0; i < q.attributes; i++) { snprintf(b, sizeof b, "float4 a%d, ", i); m += b; }
    m += "out float4 O_POS : POSITION, out float4 O_COLOR : COLOR0, out float4 O_TC01 : TEXCOORD0, out float4 O_TC2Z : TEXCOORD1) {"; s.replace(s.find("VERTEX_MAIN"), 11, m); return s;
}
static SceGxmProgram* compile(const std::string& text, bool vertex, u32& size) { // on the compiler's thread; to be freed
    if (!gJob.ready) { if (shark_init(nullptr) < 0 && shark_init("ur0:data/external/libshacccg.suprx") < 0) { say("libshacccg.suprx is missing in ur0:data\n"); hostStop(); } shark_install_log_cb(compilerSays); shark_set_warnings_level(SHARK_WARN_SILENT); gJob.ready = true; }
    size = (u32)text.size(); // (in: the text's; out: the program's.) Vertex programs: O3 breaks the compiler with long ones
    const SceGxmProgram* p = shark_compile_shader_extended(text.c_str(), &size, vertex ? SHARK_VERTEX_SHADER : SHARK_FRAGMENT_SHADER, vertex ? SHARK_OPT_SAFE : SHARK_OPT_FAST, vertex ? 0 : 1, 0, 1);
    SceGxmProgram* o = nullptr; if (p && size) { o = (SceGxmProgram*)malloc(size); memcpy(o, p, size); } shark_clear_output(); return o;
}
static int compilerThread(SceSize, void*) {
    for (;;) {
        SceUInt wait = 50000;
        if (sceKernelWaitSema(gJob.go, 1, &wait) >= 0) { u32 size; gJob.out = compile(gJob.text, gJob.vertex, size); if (gJob.out) gJob.text.assign((const char*)gJob.out, size); sceKernelSignalSema(gJob.done, 1); continue; }
        if (gUrgent || !gLaterGo || gLater.empty()) continue; Recipe q = gLater.back(); gLater.pop_back(); std::string text = kHead + textFor(q), n = fileOf(text, q.vertex); if (fileThere(n)) continue;
        u32 size; SceGxmProgram* p = compile(text, q.vertex, size); if (p) { fileWrite(n, p, size); free(p); }
    }
    return 0;
}
struct Program { SceGxmShaderPatcherId id; const SceGxmProgram* p; const SceGxmProgramParameter* u[4]; bool bad; };
static SceGxmProgram* fileRead(const std::string& n) {
    SceUID f = sceIoOpen(n.c_str(), SCE_O_RDONLY, 0); if (f < 0) return nullptr; int z = (int)sceIoLseek(f, 0, SCE_SEEK_END); sceIoLseek(f, 0, SCE_SEEK_SET);
    SceGxmProgram* p = (SceGxmProgram*)malloc(z > 64 ? z : 64); if (z < 64 || sceIoRead(f, p, z) != z || sceGxmProgramCheck(p) < 0) { free(p); p = nullptr; } sceIoClose(f); return p;
}
static SceGxmProgram* compileNow(const std::string& n, const std::string& text, bool vertex) {
    u64 t = sceKernelGetProcessTimeWide(); gUrgent = true; gJob.text = text; gJob.vertex = vertex; sceKernelChangeThreadPriority(gCompiler, 0x10000100); sceKernelSignalSema(gJob.go, 1); sceKernelWaitSema(gJob.done, 1, nullptr); sceKernelChangeThreadPriority(gCompiler, 0x10000100 + 20); gUrgent = false;
    gGpu.compiled++; gGpu.compileUs += (u32)(sceKernelGetProcessTimeWide() - t); if (gJob.out) fileWrite(n, gJob.text.data(), gJob.text.size()); else { say("a shader does not compile: %s\n", n.c_str()); fileWrite(n + ".txt", text.data(), text.size()); } return gJob.out;
}
static Program program(bool vertex, const std::string& body) {
    std::string text = kHead + body, n = fileOf(text, vertex); Program r; memset(&r, 0, sizeof r); SceGxmProgram* p = fileRead(n); if (!p) p = compileNow(n, text, vertex); if (!p) { r.bad = true; return r; }
    r.p = p; if (sceGxmShaderPatcherRegisterProgram(gPatcher, p, &r.id) < 0) { say("a shader is not taken: %s\n", n.c_str()); r.bad = true; return r; }
    static const char* names[2][4] = {{"tev", "alpha", nullptr, nullptr}, {"c", "f", "depth", nullptr}};
    for (int i = 0; i < 4; i++) if (names[vertex][i]) r.u[i] = sceGxmProgramFindParameterByName(p, names[vertex][i]);
    return r;
}
static SceGxmVertexProgram* gShowV; static SceGxmFragmentProgram* gShowF; static const SceGxmProgramParameter* gShowU;

void gpuInit() {
    SceGxmInitializeParams i; memset(&i, 0, sizeof i); i.displayQueueMaxPendingCount = 2; i.displayQueueCallback = showCallback; i.displayQueueCallbackDataSize = sizeof(void*); i.parameterBufferSize = SCE_GXM_DEFAULT_PARAMETER_BUFFER_SIZE; CHECK(sceGxmInitialize(&i));
    SceGxmContextParams c; memset(&c, 0, sizeof c); c.hostMemSize = SCE_GXM_MINIMUM_CONTEXT_HOST_MEM_SIZE; c.hostMem = malloc(c.hostMemSize);
    c.vdmRingBufferMemSize = SCE_GXM_DEFAULT_VDM_RING_BUFFER_SIZE; c.vdmRingBufferMem = block("vdm", PLAIN, c.vdmRingBufferMemSize);
    c.vertexRingBufferMemSize = 6 << 20; c.vertexRingBufferMem = block("vertex ring", PLAIN, c.vertexRingBufferMemSize);
    c.fragmentRingBufferMemSize = 2 << 20; c.fragmentRingBufferMem = block("fragment ring", PLAIN, c.fragmentRingBufferMemSize);
    c.fragmentUsseRingBufferMemSize = SCE_GXM_DEFAULT_FRAGMENT_USSE_RING_BUFFER_SIZE; c.fragmentUsseRingBufferMem = block("fragment usse ring", PLAIN, c.fragmentUsseRingBufferMemSize, 0); CHECK(sceGxmMapFragmentUsseMemory(c.fragmentUsseRingBufferMem, c.fragmentUsseRingBufferMemSize, &c.fragmentUsseRingBufferOffset));
    CHECK(sceGxmCreateContext(&c, &gCtx));
    SceGxmShaderPatcherParams s; memset(&s, 0, sizeof s); s.hostAllocCallback = hostAlloc; s.hostFreeCallback = hostFree; s.bufferMemSize = 256 << 10; s.bufferMem = block("patcher", PLAIN, s.bufferMemSize);
    s.vertexUsseMemSize = 1 << 20; s.vertexUsseMem = block("vertex programs", PLAIN, s.vertexUsseMemSize, 0); CHECK(sceGxmMapVertexUsseMemory(s.vertexUsseMem, s.vertexUsseMemSize, &s.vertexUsseOffset));
    s.fragmentUsseMemSize = 2 << 20; s.fragmentUsseMem = block("fragment programs", PLAIN, s.fragmentUsseMemSize, 0); CHECK(sceGxmMapFragmentUsseMemory(s.fragmentUsseMem, s.fragmentUsseMemSize, &s.fragmentUsseOffset));
    CHECK(sceGxmShaderPatcherCreate(&s, &gPatcher));
    for (int t = 0; t < 3; t++) {
        SceGxmRenderTargetParams r; memset(&r, 0, sizeof r); r.width = t < 2 ? kW[t] : 960; r.height = t < 2 ? kH[t] : 544; r.scenesPerFrame = 2; r.multisampleMode = SCE_GXM_MULTISAMPLE_NONE; r.driverMemBlock = -1; CHECK(sceGxmCreateRenderTarget(&r, t < 2 ? &gRt[t] : &gShowRt));
        if (t < 2) {
            Surface& x = gT[t]; x.data = block("target", CDRAM, kW[t] * kH[t] * 4); memset(x.data, 0, kW[t] * kH[t] * 4); u32 dw = (kW[t] + 31) & ~31, dh = (kH[t] + 31) & ~31;
            CHECK(sceGxmColorSurfaceInit(&x.color, SCE_GXM_COLOR_FORMAT_U8U8U8U8_ABGR, SCE_GXM_COLOR_SURFACE_LINEAR, SCE_GXM_COLOR_SURFACE_SCALE_NONE, SCE_GXM_OUTPUT_REGISTER_SIZE_32BIT, kW[t], kH[t], kW[t], x.data));
            CHECK(sceGxmDepthStencilSurfaceInit(&x.depth, SCE_GXM_DEPTH_STENCIL_FORMAT_DF32, SCE_GXM_DEPTH_STENCIL_SURFACE_TILED, dw, block("depth", CDRAM, dw * dh * 4), nullptr));
            CHECK(sceGxmTextureInitLinear(&x.tex, x.data, SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ABGR, kW[t], kH[t], 0)); sceGxmTextureSetMinFilter(&x.tex, SCE_GXM_TEXTURE_FILTER_LINEAR); sceGxmTextureSetMagFilter(&x.tex, SCE_GXM_TEXTURE_FILTER_LINEAR); sceGxmTextureSetUAddrMode(&x.tex, SCE_GXM_TEXTURE_ADDR_CLAMP); sceGxmTextureSetVAddrMode(&x.tex, SCE_GXM_TEXTURE_ADDR_CLAMP);
        }
    }
    for (auto& b : gShow) { b.data = block("display", CDRAM, 960 * 544 * 4); memset(b.data, 0, 960 * 544 * 4); CHECK(sceGxmColorSurfaceInit(&b.color, SCE_GXM_COLOR_FORMAT_U8U8U8U8_ABGR, SCE_GXM_COLOR_SURFACE_LINEAR, SCE_GXM_COLOR_SURFACE_SCALE_NONE, SCE_GXM_OUTPUT_REGISTER_SIZE_32BIT, 960, 544, 960, b.data)); CHECK(sceGxmSyncObjectCreate(&b.sync)); }
    gRing = (u8*)block("vertices", PLAIN, kRing * 3); gNotes = (volatile u32*)sceGxmGetNotificationRegion();
    SceKernelFreeMemorySizeInfo m; m.size = sizeof m; sceKernelGetFreeMemorySize(&m); gArenaSize = std::min<u32>((m.size_cdram - (4 << 20)) & ~0x3FFFFu, 80u << 20); gArena = sceClibMspaceCreate(block("textures", CDRAM, gArenaSize), gArenaSize);
    say("gpu: textures %u MB; left: %u MB plain, %u MB cdram\n", gArenaSize >> 20, (u32)m.size_user >> 20, ((u32)m.size_cdram - gArenaSize) >> 20);
    { SceUID o = sceIoDopen("ux0:data/oot3d/shaders"); if (o >= 0) { SceIoDirent e; for (memset(&e, 0, sizeof e); sceIoDread(o, &e) > 0; memset(&e, 0, sizeof e)) { std::string n = e.d_name; if (n.size() >= 18 && n[16] == '.') sceIoRemove(("ux0:data/oot3d/shaders/" + n).c_str()); } sceIoDclose(o); sceIoRmdir("ux0:data/oot3d/shaders"); } } // (test 6's)
    sceIoMkdir(SHADERS, 0777); gJob.go = sceKernelCreateSema("compile", 0, 0, 1, nullptr); gJob.done = sceKernelCreateSema("compiled", 0, 0, 1, nullptr);
    gCompiler = sceKernelCreateThread("compiler", compilerThread, 0x10000100 + 20, 2 << 20, 0, SCE_KERNEL_CPU_MASK_USER_2, nullptr); sceKernelStartThread(gCompiler, 0, nullptr);
    Program v = program(true, "void main(float4 at, out float4 O_POS : POSITION, out float2 tc : TEXCOORD0) { O_POS = float4(at.xy, 0.5, 1.0); tc = at.zw; }\n"), f = program(false, "uniform sampler2D tex0 : TEXUNIT0;\nfloat4 main(float2 tc : TEXCOORD0) : COLOR0 { return float4(tex2D(tex0, tc).xyz, 1.0); }\n"); if (v.bad || f.bad) hostStop();
    SceGxmVertexAttribute a; memset(&a, 0, sizeof a); a.format = SCE_GXM_ATTRIBUTE_FORMAT_F32; a.componentCount = 4; a.regIndex = sceGxmProgramParameterGetResourceIndex(sceGxmProgramFindParameterByName(v.p, "at")); SceGxmVertexStream st; st.stride = 16; st.indexSource = SCE_GXM_INDEX_SOURCE_INDEX_16BIT;
    CHECK(sceGxmShaderPatcherCreateVertexProgram(gPatcher, v.id, &a, 1, &st, 1, &gShowV)); CHECK(sceGxmShaderPatcherCreateFragmentProgram(gPatcher, f.id, SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4, SCE_GXM_MULTISAMPLE_NONE, nullptr, v.p, &gShowF));
}
static void endScene(u32 note) { if (gScene < 0) return; SceGxmNotification n = {(unsigned int*)gNotes + gSlot, note}; sceGxmEndScene(gCtx, nullptr, note ? &n : nullptr); gScene = -1; }
static void beginScene(int t) { if (gScene == t) return; endScene(0); CHECK(sceGxmBeginScene(gCtx, 0, gRt[t], nullptr, nullptr, nullptr, &gT[t].color, &gT[t].depth)); gScene = t; gDrawn[t] = true; }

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
    int e = sceGxmTextureInitSwizzled(&x.t, x.data, SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ABGR, w, h, levels > 1 ? levels : 0); if (e < 0) say("texture %dx%d %d: %08x\n", w, h, levels, e);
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
    int e = sceGxmTextureInitSwizzled(&x.t, x.data, SCE_GXM_TEXTURE_FORMAT_U8_R000, w, h, levels > 1 ? levels : 0); if (e < 0) say("texture (alpha) %dx%d %d: %08x\n", w, h, levels, e);
    gGpu.textures++; gGpu.textureUs += (u32)(sceKernelGetProcessTimeWide() - t0); gGpu.textureKb = gTexBytes >> 10; return old;
}
static u16 half(float f) { u32 v; memcpy(&v, &f, 4); int e = (int)(v >> 23 & 255) - 112; if (e <= 0) return 0; return (u16)((v >> 16 & 0x8000) | e << 10 | (v >> 13 & 0x3FF)); }
int devFog(int old, const float* v) { // (a new one each time: the GPU may be reading the last)
    if (old < 0) { old = (int)gTex.size(); gTex.push_back(Tex()); gTex[old].data = nullptr; } Tex& x = gTex[old]; if (x.data) { gGone.push_back({x.data, gFrameNo}); gTexBytes -= x.size; }
    x.size = 136 * 2; x.data = arena(x.size); if (!x.data) return -1; gTexBytes += x.size; u16* o = (u16*)x.data; for (int i = 0; i < 136; i++) o[i] = half(v[i < 129 ? i : 128]);
    sceGxmTextureInitLinear(&x.t, x.data, SCE_GXM_TEXTURE_FORMAT_F16_RRRR, 129, 1, 0); sceGxmTextureSetMinFilter(&x.t, SCE_GXM_TEXTURE_FILTER_LINEAR); sceGxmTextureSetMagFilter(&x.t, SCE_GXM_TEXTURE_FILTER_LINEAR); sceGxmTextureSetUAddrMode(&x.t, SCE_GXM_TEXTURE_ADDR_CLAMP); sceGxmTextureSetVAddrMode(&x.t, SCE_GXM_TEXTURE_ADDR_CLAMP); return old;
}

// ---- the list of those that the game uses, made with a PC that went all over it: they are made at the first start
#include <psp2/ctrl.h>
static std::unordered_map<u64, bool> gListed;
static void meet(bool vertex) { // one that is not in it: kept in a file, for the list to grow
    const Recipe& q = recipeNow(vertex); if (gListed.count(q.key)) return; gListed[q.key] = true; std::string l = recipeLine(q) + "\n"; SceUID f = sceIoOpen("ux0:data/oot3d/oot3d_new_shaders.txt", SCE_O_WRONLY | SCE_O_CREAT | SCE_O_APPEND, 0777); if (f >= 0) { sceIoWrite(f, l.data(), l.size()); sceIoClose(f); }
}
static void prepare() {
    std::vector<Recipe> all; std::vector<std::string> names; FILE* f = fopen("app0:shaders.txt", "r"); char b[1024]; Recipe q; int listed = 0;
    if (f) { while (fgets(b, sizeof b, f)) if (recipeRead(b, q)) { gListed[q.key] = true; listed++; std::string n = fileOf(kHead + textFor(q), q.vertex); if (std::find(names.begin(), names.end(), n) == names.end() && !fileThere(n)) { all.push_back(q); names.push_back(n); } } fclose(f); }
    say("shaders: %d in the list, %u to make\n", listed, (u32)all.size()); if (all.empty()) return;
    u64 t0 = sceKernelGetProcessTimeWide(); u32 i = 0; int k = 0;
    for (; i < all.size(); i++) {
        u32* p = (u32*)gShow[k].data; memset(p, 0, 960 * 544 * 4); u64 t = sceKernelGetProcessTimeWide() - t0; snprintf(b, sizeof b, "PREPARING THE GRAPHICS: %u OF %u", i + 1, (u32)all.size()); menuText(p, 270, 220, 0xFFFFFFFF, b);
        menuText(p, 270, 250, 0xFFB0B0B0, "ONLY AT THE FIRST START. THE GAME IS SMOOTH LATER."); if (i > 5) { snprintf(b, sizeof b, "ABOUT %u MINUTES LEFT.  START: PLAY NOW, THE REST MEANWHILE", (u32)(t * (all.size() - i) / i / 60000000) + 1); menuText(p, 190, 280, 0xFFB0B0B0, b); }
        for (int y = 320; y < 328; y++) for (int x = 230; x < 730; x++) p[y * 960 + x] = (u32)(x - 230) * all.size() < i * 500 ? 0xFF60E060 : 0xFF404040;
        SceDisplayFrameBuf d; memset(&d, 0, sizeof d); d.size = sizeof d; d.base = p; d.pitch = 960; d.pixelformat = SCE_DISPLAY_PIXELFORMAT_A8B8G8R8; d.width = 960; d.height = 544; sceDisplaySetFrameBuf(&d, SCE_DISPLAY_SETBUF_NEXTFRAME); k ^= 1;
        SceGxmProgram* x = compileNow(names[i], kHead + textFor(all[i]), all[i].vertex); free(x);
        SceCtrlData c; if (sceCtrlPeekBufferPositive(0, &c, 1) >= 0 && c.buttons & SCE_CTRL_START) { i++; break; }
    }
    gLater.assign(all.begin() + i, all.end()); std::reverse(gLater.begin(), gLater.end()); say("shaders: %u made in %u s\n", i, (u32)((sceKernelGetProcessTimeWide() - t0) / 1000000)); gLaterGo = true;
}

// ---- draws
static u64 mix(u64 h, u32 v) { h = (h ^ v) * 0x9E3779B97F4A7C15ull; return h ^ h >> 29; }
void devDraw(const Draw& d) {
    if (gTransferred[d.target]) gpuPresent(); // (the next frame begins)
    if (d.target == 1 && menuLower() == 2) return; // nobody sees it
    static std::unordered_map<u64, Program> gV, gF; static std::unordered_map<u64, SceGxmVertexProgram*> gVp; static std::unordered_map<u64, SceGxmFragmentProgram*> gFp;
    static bool prepared; if (!prepared) { prepared = true; prepare(); } // (the program's own vertex program is there by now)
    auto v = gV.find(d.vsKey); if (v == gV.end()) { meet(true); v = gV.emplace(d.vsKey, program(true, textFor(recipeNow(true)))).first; }
    auto f = gF.find(d.fsKey); if (f == gF.end()) { meet(false); f = gF.emplace(d.fsKey, program(false, textFor(recipeNow(false)))).first; }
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
    u32 lo = ~0u, hi = 0; u16* ix = (u16*)ring(d.count * 2); if (!ix) { static bool said; if (!said) say("vertices: no room\n"); said = true; return; }
    if (!d.indices) { lo = 0; hi = d.count - 1; for (u32 i = 0; i < d.count; i++) ix[i] = (u16)i; }
    else { static u16 tmp[65536]; if (d.count > 65536) return; if (d.wide) memcpy(tmp, d.indices, d.count * 2); else for (u32 i = 0; i < d.count; i++) tmp[i] = ((const u8*)d.indices)[i]; for (u32 i = 0; i < d.count; i++) { u32 k = tmp[i]; if (k < lo) lo = k; if (k > hi) hi = k; } for (u32 i = 0; i < d.count; i++) tmp[i] = (u16)(tmp[i] - lo); memcpy(ix, tmp, d.count * 2); }
    u32 n = hi - lo + 1; u8* vb = (u8*)ring(n * stride); if (!vb) return; gGpu.vertices += n; gGpu.draws++;
    static u8 row[256 * 192]; // (put together in the cache, then written in order)
    for (u32 at = 0; at < n; at += 256) {
        u32 k = std::min<u32>(256, n - at);
        for (int i = 0; i < d.attributes; i++) {
            const Attribute& a = d.attribute[i]; const Stream& s = d.stream[a.stream]; const u8* p = s.at + (lo + at) * s.stride + a.offset; u8* o = row + off[i]; u32 z = kSize[a.type] * a.count, st = s.stride;
            if (z == 12) for (u32 j = 0; j < k; j++, p += st, o += stride) memcpy(o, p, 12); else if (z == 8) for (u32 j = 0; j < k; j++, p += st, o += stride) memcpy(o, p, 8); else if (z == 4) for (u32 j = 0; j < k; j++, p += st, o += stride) memcpy(o, p, 4);
            else if (z == 3) for (u32 j = 0; j < k; j++, p += st, o += stride) { o[0] = p[0]; o[1] = p[1]; o[2] = p[2]; } else if (z == 6) for (u32 j = 0; j < k; j++, p += st, o += stride) memcpy(o, p, 6); else if (z == 2) for (u32 j = 0; j < k; j++, p += st, o += stride) { o[0] = p[0]; o[1] = p[1]; } else for (u32 j = 0; j < k; j++, p += st, o += stride) memcpy(o, p, z);
        }
        memcpy(vb + at * stride, row, k * stride);
    }
    beginScene(d.target); float w = kW[d.target], h = kH[d.target]; // (the 3DS's screens are on their side)
    float x0 = (1 - d.view[1] - d.view[3]) * w, y0 = (1 - d.view[0] - d.view[2]) * h, vw = d.view[3] * w, vh = d.view[2] * h;
    sceGxmSetViewport(gCtx, x0 + vw / 2, vw / 2, y0 + vh / 2, -vh / 2, 0.5f, 0.5f);
    sceGxmSetVertexProgram(gCtx, vp); sceGxmSetFragmentProgram(gCtx, fp);
    sceGxmSetCullMode(gCtx, d.cull == 1 ? SCE_GXM_CULL_CCW : d.cull == 2 ? SCE_GXM_CULL_CW : SCE_GXM_CULL_NONE);
    static const SceGxmDepthFunc kD[8] = {SCE_GXM_DEPTH_FUNC_NEVER, SCE_GXM_DEPTH_FUNC_ALWAYS, SCE_GXM_DEPTH_FUNC_EQUAL, SCE_GXM_DEPTH_FUNC_NOT_EQUAL, SCE_GXM_DEPTH_FUNC_LESS, SCE_GXM_DEPTH_FUNC_LESS_EQUAL, SCE_GXM_DEPTH_FUNC_GREATER, SCE_GXM_DEPTH_FUNC_GREATER_EQUAL};
    sceGxmSetFrontDepthFunc(gCtx, kD[d.depthTest]); sceGxmSetFrontDepthWriteEnable(gCtx, d.depthWrite ? SCE_GXM_DEPTH_WRITE_ENABLED : SCE_GXM_DEPTH_WRITE_DISABLED);
    void* u; Program &V = v->second, &F = f->second;
    auto put = [&](const SceGxmProgramParameter* p, const float* x, u32 vecs) { if (p) sceGxmSetUniformDataF(u, p, 0, std::min<u32>(vecs, sceGxmProgramParameterGetArraySize(p)) * 4, x); };
    if (sceGxmReserveVertexDefaultUniformBuffer(gCtx, &u) == 0 && u) { put(V.u[0], d.c[0], 96); put(V.u[1], d.fixed[0], 12); float z[4] = {d.depth[0], d.depth[1], 0, 0}; put(V.u[2], z, 1); }
    if (F.u[0] || F.u[1]) if (sceGxmReserveFragmentDefaultUniformBuffer(gCtx, &u) == 0 && u) { put(F.u[0], d.tev[0], 8); float z[4] = {d.alphaRef, d.alphaOut, 0, 0}; put(F.u[1], z, 1); }
    static const SceGxmTextureAddrMode kA[8] = {SCE_GXM_TEXTURE_ADDR_CLAMP, SCE_GXM_TEXTURE_ADDR_CLAMP, SCE_GXM_TEXTURE_ADDR_REPEAT, SCE_GXM_TEXTURE_ADDR_MIRROR, SCE_GXM_TEXTURE_ADDR_CLAMP, SCE_GXM_TEXTURE_ADDR_CLAMP, SCE_GXM_TEXTURE_ADDR_REPEAT, SCE_GXM_TEXTURE_ADDR_REPEAT};
    for (int i = 0; i < 3; i++) if (d.sampler[i].texture >= 0) {
        const Sampler& s = d.sampler[i]; Tex& x = gTex[s.texture]; if (!x.data) return; sceGxmTextureSetUAddrMode(&x.t, kA[s.wrapS]); sceGxmTextureSetVAddrMode(&x.t, kA[s.wrapT]);
        sceGxmTextureSetMagFilter(&x.t, s.magLinear ? SCE_GXM_TEXTURE_FILTER_LINEAR : SCE_GXM_TEXTURE_FILTER_POINT); sceGxmTextureSetMinFilter(&x.t, s.minLinear ? SCE_GXM_TEXTURE_FILTER_LINEAR : SCE_GXM_TEXTURE_FILTER_POINT); if (s.mip) sceGxmTextureSetMipFilter(&x.t, SCE_GXM_TEXTURE_MIP_FILTER_ENABLED);
        sceGxmSetFragmentTexture(gCtx, i, &x.t);
    }
    if (d.fogTexture >= 0) sceGxmSetFragmentTexture(gCtx, 3, &gTex[d.fogTexture].t);
    sceGxmSetVertexStream(gCtx, 0, vb); static const SceGxmPrimitiveType kP[3] = {SCE_GXM_PRIMITIVE_TRIANGLES, SCE_GXM_PRIMITIVE_TRIANGLE_STRIP, SCE_GXM_PRIMITIVE_TRIANGLE_FAN};
    int e = sceGxmDraw(gCtx, kP[d.prim], SCE_GXM_INDEX_FORMAT_U16, ix, d.count); if (e < 0) { static int said; if (said++ < 5) say("draw: %08x\n", e); }
}

// ---- the picture
// (menuLower: 0 the lower screen in a corner, 1 large, 2 hidden)
void lowerScreen(float* r) { int v = menuLower(); if (v == 0) { r[0] = 960 - 256; r[1] = 544 - 192; r[2] = 256; r[3] = 192; } else if (v == 1) { r[0] = 0; r[1] = 0; r[2] = 725; r[3] = 544; } else r[0] = r[1] = r[2] = r[3] = 0; }
void gpuTransferred(int t) { gTransferred[t] = true; }
void gpuPresent() {
    if (!gTransferred[0] && !gTransferred[1]) return; gTransferred[0] = gTransferred[1] = false; if (!gDrawn[0] && !gDrawn[1]) return; gDrawn[0] = gDrawn[1] = false; endScene(0);
    u64 t0 = sceKernelGetProcessTimeWide();
    CHECK(sceGxmBeginScene(gCtx, 0, gShowRt, nullptr, nullptr, gShow[gBack].sync, &gShow[gBack].color, nullptr)); gScene = 2;
    float r[4]; lowerScreen(r); struct { int t; float x, y, w, h; } q[2]; int n = 0;
    float side = menuWide() ? 0 : 26.5f; if (menuLower() == 1) { q[n++] = {1, r[0], r[1], r[2], r[3]}; q[n++] = {0, 725, 0, 235, 141}; } else { q[n++] = {0, side, 0, 960 - 2 * side, 544}; if (r[2] > 0) q[n++] = {1, r[0], r[1], r[2], r[3]}; }
    sceGxmSetViewport(gCtx, 480, 480, 272, -272, 0.5f, 0.5f); sceGxmSetCullMode(gCtx, SCE_GXM_CULL_NONE); sceGxmSetFrontDepthFunc(gCtx, SCE_GXM_DEPTH_FUNC_ALWAYS); sceGxmSetFrontDepthWriteEnable(gCtx, SCE_GXM_DEPTH_WRITE_DISABLED); sceGxmSetVertexProgram(gCtx, gShowV); sceGxmSetFragmentProgram(gCtx, gShowF);
    for (int i = 0; i < n; i++) {
        float x0 = q[i].x / 480 - 1, x1 = (q[i].x + q[i].w) / 480 - 1, y0 = 1 - q[i].y / 272, y1 = 1 - (q[i].y + q[i].h) / 272; float* p = (float*)ring(64); u16* k = (u16*)ring(8); if (!p || !k) break;
        const float o[16] = {x0, y0, 0, 0, x1, y0, 1, 0, x0, y1, 0, 1, x1, y1, 1, 1}; memcpy(p, o, 64); const u16 z[4] = {0, 1, 2, 3}; memcpy(k, z, 8);
        sceGxmSetFragmentTexture(gCtx, 0, &gT[q[i].t].tex); sceGxmSetVertexStream(gCtx, 0, p); sceGxmDraw(gCtx, SCE_GXM_PRIMITIVE_TRIANGLE_STRIP, SCE_GXM_INDEX_FORMAT_U16, k, 4);
    }
    gSlotFrame[gSlot] = gFrameNo; endScene(gFrameNo); sceGxmPadHeartbeat(&gShow[gBack].color, gShow[gBack].sync);
    void* a = gShow[gBack].data; sceGxmDisplayQueueAddEntry(gShow[gFront].sync, gShow[gBack].sync, &a); gFront = gBack; gBack = (gBack + 1) % 3;
    renderFrame(); if (gTexBytes > gArenaSize / 100 * 80) renderFree(150, gTexBytes - gArenaSize / 100 * 65); gFrameNo++; gSlot = (gSlot + 1) % 3; gRingAt = 0; // the next part of the vertices' memory: when the GPU is through with it
    while (gSlotFrame[gSlot] && (s32)(gNotes[gSlot] - gSlotFrame[gSlot]) < 0) { SceGxmNotification w = {(unsigned int*)gNotes + gSlot, gSlotFrame[gSlot]}; if (sceGxmNotificationWait(&w) < 0) break; }
    size_t k = 0; for (auto& g : gGone) if (g.frame + 3 < gFrameNo) sceClibMspaceFree(gArena, g.p); else gGone[k++] = g; gGone.resize(k);
    gGpu.frames++; gGpu.waitUs += (u32)(sceKernelGetProcessTimeWide() - t0);
}
