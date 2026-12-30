// The renderer on a PC, for looking at kept frames: gl frame.bin... writes frame.bin.png.ppm (upper and lower screens)
#define GL_GLEXT_PROTOTYPES
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GL/gl.h>
#include <GL/glext.h>
#include "../src/render.h"
#include "replay.h"
#include <unordered_map>
static const int W[2] = {960, 640}, Hh[2] = {544, 480}; static GLuint gFbo[2], gColor[2];
static const char* kHead = "#version 330\n#define float2 vec2\n#define float3 vec3\n#define float4 vec4\n#define low float\n#define low3 vec3\n#define low4 vec4\n#define FULL3(x) vec3(x)\n#define TEXTURE(s, c) texture(s, c)\n#define SAMPLER(i, n) uniform sampler2D n;\n#define UNIFORM_ARRAY(n, k) uniform vec4 n[k];\n#define UNIFORM4(n) uniform vec4 n;\n";
static const char* kV = "#define VERTEX_IN(i, n) layout(location = i) in vec4 n;\n#define VERTEX_MAIN void main() {\n#define VERTEX_END }\nout vec4 O_COLOR, O_TC01, O_TC2Z;\n#define POSITION_OUT(p, z) gl_Position = vec4(-p.y, p.x, (z) * 2.0 - p.w, p.w);\n";
static const char* kF = "in vec4 O_COLOR, O_TC01, O_TC2Z;\n#define I_COLOR O_COLOR\n#define I_TC01 O_TC01\n#define I_TC2Z O_TC2Z\nout vec4 O_FRAGMENT;\n#define FRAGMENT_MAIN void main() {\n#define FRAGMENT_END }\n";
static size_t gBytesV;
static GLuint compile(GLenum t, const std::string& s) { GLuint x = glCreateShader(t); const char* p = s.c_str(); glShaderSource(x, 1, &p, 0); glCompileShader(x); GLint ok; glGetShaderiv(x, GL_COMPILE_STATUS, &ok); if (!ok) { char b[2000]; glGetShaderInfoLog(x, 2000, 0, b); printf("%s\n%s\n", s.c_str(), b); exit(1); } return x; }
int devTexture(int old, int w, int h, int levels, const u32* const* q) { GLuint t = old; if (old < 0) glGenTextures(1, &t); glBindTexture(GL_TEXTURE_2D, t); for (int l = 0; l < levels; l++) glTexImage2D(GL_TEXTURE_2D, l, GL_RGBA8, w >> l, h >> l, 0, GL_RGBA, GL_UNSIGNED_BYTE, q[l]); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, levels - 1); return t; }
int devFog(int old, const float* v) { GLuint t = old; if (old < 0) glGenTextures(1, &t); glBindTexture(GL_TEXTURE_2D, t); glTexImage2D(GL_TEXTURE_2D, 0, GL_R32F, 129, 1, 0, GL_RED, GL_FLOAT, v); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE); return t; }
void devDraw(const Draw& d) {
    static std::unordered_map<u64, GLuint> P; GLuint& p = P[d.vsKey * 31 + d.fsKey];
    if (!p) { std::string v = kHead + std::string(kV) + recipeText(recipeNow(true)), f = kHead + std::string(kF) + recipeText(recipeNow(false)); if (getenv("SHOW")) printf("%s\n----\n%s\n====\n", v.c_str(), f.c_str()); p = glCreateProgram(); glAttachShader(p, compile(GL_VERTEX_SHADER, v)); glAttachShader(p, compile(GL_FRAGMENT_SHADER, f)); glLinkProgram(p); GLint ok; glGetProgramiv(p, GL_LINK_STATUS, &ok); if (!ok) { printf("link\n"); exit(1); } }
    { size_t z = 0; for (int i = 0; i < d.streams; i++) z += d.stream[i].size; gBytesV += z; }
    if (getenv("CG")) { // the same text as the Vita's compiler gets, but for its texture reads
        static const char* kHead = "#define low float\n#define low3 float3\n#define low4 float4\n#define FULL3(x) low3(x, x, x)\n#define TEXTURE(s, c) s.Sample(sss, c)\n#define inversesqrt rsqrt\nSamplerState sss;\n#define SAMPLER(i, n) Texture2D n;\n#define UNIFORM_ARRAY(n, k) uniform float4 n[k];\n#define UNIFORM4(n) uniform float4 n;\n#define VERTEX_IN(i, n)\n#define POSITION_OUT(p, z) O_POS = float4(-p.y, p.x, (z) * 2.0 - p.w, p.w);\n#define VERTEX_END }\n#define FRAGMENT_END return O_FRAGMENT; }\n#define FRAGMENT_MAIN low4 main(float4 I_COLOR : COLOR0, float4 I_TC01 : TEXCOORD0, float4 I_TC2Z : TEXCOORD1) : SV_Target { low4 O_FRAGMENT;\n";
        std::string s = recipeText(recipeNow(true)), m = "void main("; char b[64]; for (int i = 0; i < d.attributes; i++) { snprintf(b, sizeof b, "float4 a%d : A%d, ", i, i); m += b; } m += "out float4 O_POS : SV_POSITION, out float4 O_COLOR : COLOR0, out float4 O_TC01 : TEXCOORD0, out float4 O_TC2Z : TEXCOORD1) {"; s.replace(s.find("VERTEX_MAIN"), 11, m);
        for (int k = 0; k < 2; k++) { snprintf(b, sizeof b, "/tmp/cg/%016llx.%s", (unsigned long long)(k ? d.fsKey : d.vsKey), k ? "frag" : "vert"); FILE* f = fopen(b, "w"); std::string t = kHead + (k ? recipeText(recipeNow(false)) : s); fwrite(t.data(), 1, t.size(), f); fclose(f); }
    }
    glUseProgram(p); glBindFramebuffer(GL_FRAMEBUFFER, gFbo[d.target]); int w = W[d.target], h = Hh[d.target];
    glViewport((int)((1 - d.view[1] - d.view[3]) * w), (int)(d.view[0] * h), (int)(d.view[3] * w + .5f), (int)(d.view[2] * h + .5f));
    auto U = [&](const char* n) { return glGetUniformLocation(p, n); };
    glUniform4fv(U("c"), 96, d.c[0]); glUniform4fv(U("f"), 12, d.fixed[0]); glUniform4f(U("depth"), d.depth[0], d.depth[1], 0, 0); glUniform4fv(U("tev"), 8, d.tev[0]); glUniform4f(U("alpha"), d.alphaRef, 0, 0, 0);
    static GLuint vb, ib; if (!vb) { glGenBuffers(1, &vb); glGenBuffers(1, &ib); GLuint va; glGenVertexArrays(1, &va); glBindVertexArray(va); }
    std::vector<u8> all; size_t at[12]; for (int i = 0; i < d.streams; i++) { at[i] = all.size(); all.insert(all.end(), d.stream[i].at, d.stream[i].at + d.stream[i].size); while (all.size() & 15) all.push_back(0); }
    glBindBuffer(GL_ARRAY_BUFFER, vb); glBufferData(GL_ARRAY_BUFFER, all.size(), all.data(), GL_STREAM_DRAW);
    static const GLenum T[4] = {GL_BYTE, GL_UNSIGNED_BYTE, GL_SHORT, GL_FLOAT};
    for (int i = 0; i < 12; i++) if (i < d.attributes) { const Attribute& a = d.attribute[i]; glEnableVertexAttribArray(i); glVertexAttribPointer(i, a.count, T[a.type], GL_FALSE, d.stream[a.stream].stride, (void*)(at[a.stream] + a.offset)); } else glDisableVertexAttribArray(i);
    static const GLenum Wr[8] = {GL_CLAMP_TO_EDGE, GL_CLAMP_TO_EDGE, GL_REPEAT, GL_MIRRORED_REPEAT, GL_CLAMP_TO_EDGE, GL_CLAMP_TO_EDGE, GL_REPEAT, GL_REPEAT};
    static const char* N[3] = {"tex0", "tex1", "tex2"};
    for (int i = 0; i < 3; i++) if (d.sampler[i].texture >= 0) { const Sampler& s = d.sampler[i]; glActiveTexture(GL_TEXTURE0 + i); glBindTexture(GL_TEXTURE_2D, s.texture); glUniform1i(U(N[i]), i); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, Wr[s.wrapS]); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, Wr[s.wrapT]); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, s.magLinear ? GL_LINEAR : GL_NEAREST); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, s.mip ? (s.minLinear ? GL_LINEAR_MIPMAP_LINEAR : GL_NEAREST_MIPMAP_NEAREST) : s.minLinear ? GL_LINEAR : GL_NEAREST); }
    if (d.fogTexture >= 0) { glActiveTexture(GL_TEXTURE3); glBindTexture(GL_TEXTURE_2D, d.fogTexture); glUniform1i(U("fogs"), 3); } glActiveTexture(GL_TEXTURE0);
    static const GLenum F[8] = {GL_NEVER, GL_ALWAYS, GL_EQUAL, GL_NOTEQUAL, GL_LESS, GL_LEQUAL, GL_GREATER, GL_GEQUAL}; glEnable(GL_DEPTH_TEST); glDepthFunc(F[d.depthTest]); glDepthMask(d.depthWrite);
    glColorMask(d.colorMask & 1, d.colorMask >> 1 & 1, d.colorMask >> 2 & 1, d.colorMask >> 3 & 1);
    static const GLenum B[16] = {GL_ZERO, GL_ONE, GL_SRC_COLOR, GL_ONE_MINUS_SRC_COLOR, GL_DST_COLOR, GL_ONE_MINUS_DST_COLOR, GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_DST_ALPHA, GL_ONE_MINUS_DST_ALPHA, GL_CONSTANT_COLOR, GL_ONE_MINUS_CONSTANT_COLOR, GL_CONSTANT_ALPHA, GL_ONE_MINUS_CONSTANT_ALPHA, GL_SRC_ALPHA_SATURATE, GL_ONE};
    static const GLenum E[8] = {GL_FUNC_ADD, GL_FUNC_SUBTRACT, GL_FUNC_REVERSE_SUBTRACT, GL_MIN, GL_MAX, GL_FUNC_ADD, GL_FUNC_ADD, GL_FUNC_ADD};
    if (d.blend) { u32 b = d.blendFunc; glEnable(GL_BLEND); glBlendEquationSeparate(E[b & 7], E[b >> 8 & 7]); glBlendFuncSeparate(B[b >> 16 & 15], B[b >> 20 & 15], B[b >> 24 & 15], B[b >> 28]); glBlendColor(d.blendColor[0], d.blendColor[1], d.blendColor[2], d.blendColor[3]); } else glDisable(GL_BLEND);
    if (d.cull) { glEnable(GL_CULL_FACE); glCullFace(GL_BACK); glFrontFace(d.cull == 1 ? GL_CW : GL_CCW); } else glDisable(GL_CULL_FACE);
    static const GLenum M[3] = {GL_TRIANGLES, GL_TRIANGLE_STRIP, GL_TRIANGLE_FAN};
    if (d.indices) { glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ib); glBufferData(GL_ELEMENT_ARRAY_BUFFER, d.count * (d.wide ? 2 : 1), d.indices, GL_STREAM_DRAW); glDrawElements(M[d.prim], d.count, d.wide ? GL_UNSIGNED_SHORT : GL_UNSIGNED_BYTE, 0); } else glDrawArrays(M[d.prim], 0, d.count);
}
int main(int n, char** v) {
    EGLDisplay y = eglGetPlatformDisplay(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, 0); eglInitialize(y, 0, 0); eglBindAPI(EGL_OPENGL_API);
    const int ca[] = {EGL_SURFACE_TYPE, EGL_PBUFFER_BIT, EGL_RENDERABLE_TYPE, EGL_OPENGL_BIT, EGL_NONE}, xa[] = {EGL_CONTEXT_MAJOR_VERSION, 3, EGL_CONTEXT_MINOR_VERSION, 3, EGL_NONE}; EGLConfig cf; int nc = 0; eglChooseConfig(y, ca, &cf, 1, &nc);
    EGLContext c = eglCreateContext(y, nc ? cf : EGL_NO_CONFIG_KHR, EGL_NO_CONTEXT, xa); if (!c || !eglMakeCurrent(y, EGL_NO_SURFACE, EGL_NO_SURFACE, c)) return puts("no GL"), 1;
    for (int i = 0; i < 2; i++) { GLuint z; glGenFramebuffers(1, gFbo + i); glGenTextures(1, gColor + i); glGenRenderbuffers(1, &z); glBindFramebuffer(GL_FRAMEBUFFER, gFbo[i]); glBindTexture(GL_TEXTURE_2D, gColor[i]); glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, W[i], Hh[i], 0, GL_RGBA, GL_UNSIGNED_BYTE, 0); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR); glBindRenderbuffer(GL_RENDERBUFFER, z); glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, W[i], Hh[i]); glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, gColor[i], 0); glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, z); }
    for (int k = 1; k < n; k++) {
        for (int i = 0; i < 2; i++) { glBindFramebuffer(GL_FRAMEBUFFER, gFbo[i]); glColorMask(1, 1, 1, 1); glDepthMask(1); glClearColor(1, 0, 1, 1); glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT); }
        renderTouched(0, ~0u); if (!replay(v[k])) { printf("%s?\n", v[k]); continue; } renderFrame(); printf("vertices %zu KB\n", gBytesV >> 10); gBytesV = 0; GLenum e = glGetError(); if (e) printf("GL %x\n", e);
        std::string o = std::string(v[k]) + ".ppm"; FILE* f = fopen(o.c_str(), "wb"); fprintf(f, "P6 1600 544 255\n"); static u8 a[960 * 544 * 4], b[640 * 480 * 4]; glPixelStorei(GL_PACK_ALIGNMENT, 1);
        glBindFramebuffer(GL_FRAMEBUFFER, gFbo[0]); glReadPixels(0, 0, 960, 544, GL_RGBA, GL_UNSIGNED_BYTE, a); glBindFramebuffer(GL_FRAMEBUFFER, gFbo[1]); glReadPixels(0, 0, 640, 480, GL_RGBA, GL_UNSIGNED_BYTE, b);
        for (int y = 0; y < 544; y++) for (int x = 0; x < 1600; x++) { static const u8 z[4] = {}; const u8* q = x < 960 ? a + ((543 - y) * 960 + x) * 4 : y < 480 ? b + ((479 - y) * 640 + x - 960) * 4 : z; fwrite(q, 1, 3, f); } fclose(f);
    }
}
