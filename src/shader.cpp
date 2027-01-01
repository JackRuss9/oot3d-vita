#include "render.h"
#include <cstdarg>
#include <cstring>
static void put(std::string& s, const char* f, ...) { char b[400]; va_list a; va_start(a, f); vsnprintf(b, sizeof b, f, a); va_end(a); s += b; }

// The PICA's vertex program as text, for one set of its boolean and whole constants.
struct Vs {
    const PicaShader& p; const u32* r; std::string s; int depth = 0; bool ended = false, whole = false; u32 left = 0; // left: where the last block went on
    // What is known while this is written: most constants of a program that serves for everything are always the same, and say which of its
    // ways are gone. Those are left out then. 0 nothing, 1 the number itself, 2 only that it is not nothing
    struct Known { u8 is = 0; float v = 0; }; Known ck[96][4], rk[16][4]; int told[2] = {0, 0}; // (told: 0 not known, 1 true, -1 false)
    Known known(u32 reg, u32 idx, u32 desc, int which, int i) const { static const int neg[3] = {4, 13, 22}, sel[3] = {5, 14, 23}; const int c = desc >> (sel[which] + 6 - 2 * i) & 3; Known k; if (reg >= 0x20) { if (!idx && reg - 0x20 < 96) k = ck[reg - 0x20][c]; } else if (reg >= 0x10) k = rk[reg - 0x10][c]; if (desc >> neg[which] & 1) k.v = -k.v; return k; }
    void forget() { for (auto& x : rk) for (auto& y : x) y = Known(); told[0] = told[1] = 0; }
    void forget(u32 dest, u32 desc) { if (dest >= 0x10) for (int i = 0; i < 4; i++) if (desc >> (3 - i) & 1) rk[dest - 0x10][i] = Known(); }
    static int compare(u32 op, const Known& a, const Known& b) { if (op > 5) return 1; if (a.is == 1 && b.is == 1) { const float x = a.v, y = b.v; const bool t[6] = {x == y, x != y, x < y, x <= y, x > y, x >= y}; return t[op] ? 1 : -1; } if (op < 2 && ((a.is == 2 && b.is == 1 && b.v == 0) || (b.is == 2 && a.is == 1 && a.v == 0))) return op ? 1 : -1; return 0; }
    int decided(u32 w) const { const int x = told[0] * (w >> 25 & 1 ? 1 : -1), y = told[1] * (w >> 24 & 1 ? 1 : -1); switch (w >> 22 & 3) { case 0: return x == 1 || y == 1 ? 1 : x == -1 && y == -1 ? -1 : 0; case 1: return x == -1 || y == -1 ? -1 : x == 1 && y == 1 ? 1 : 0; case 2: return x; default: return y; } }
    static const char* mask(u32 d, char* o) { int n = 0; for (int i = 0; i < 4; i++) if (d >> (3 - i) & 1) o[n++] = "xyzw"[i]; o[n] = 0; return o; }
    std::string src(u32 reg, u32 idx, u32 desc, int which) {
        static const int neg[3] = {4, 13, 22}, sel[3] = {5, 14, 23}; char b[80], w[5];
        for (int i = 0; i < 4; i++) w[i] = "xyzw"[desc >> (sel[which] + 6 - 2 * i) & 3]; w[4] = 0;
        if (reg >= 0x20) { Known k[4]; bool all = true; for (int i = 0; i < 4; i++) { k[i] = known(reg, idx, desc, which, i); all &= k[i].is == 1; } if (all) { std::string o = "float4("; for (int i = 0; i < 4; i++) { snprintf(b, sizeof b, "%.9g", k[i].v + 0.f); o += b; if (!strpbrk(b, ".e")) o += ".0"; o += i < 3 ? ", " : ")"; } return o; } }
        const char* sign = desc >> neg[which] & 1 ? "-" : ""; const char* sw = strcmp(w, "xyzw") ? w : nullptr;
        if (reg < 0x10) snprintf(b, sizeof b, "%sv%u", sign, reg);
        else if (reg < 0x20) snprintf(b, sizeof b, "%sr%u", sign, reg - 0x10);
        else if (idx) snprintf(b, sizeof b, "%sc[%s + %u]", sign, idx == 1 ? "a0x" : idx == 2 ? "a0y" : "aL", reg - 0x20);
        else snprintf(b, sizeof b, "%sc[%u]", sign, reg - 0x20);
        std::string o = b; if (sw) { o += "."; o += sw; } return o;
    }
    void set(u32 dest, u32 desc, const std::string& v, bool scalar = false) {
        char m[5]; mask(desc & 15, m); if (!m[0]) return; forget(dest, desc); bool all = !strcmp(m, "xyzw"); int n = (int)strlen(m); char d[16]; snprintf(d, sizeof d, dest < 0x10 ? "o%u" : "r%u", dest & 15);
        if (scalar) { if (n == 1) put(s, "%s.%s = %s;\n", d, m, v.c_str()); else put(s, "t = %s; %s.%s = float%d(t%s%s%s);\n", v.c_str(), d, m, n, ", t", n > 2 ? ", t" : "", n > 3 ? ", t" : ""); }
        else if (all) put(s, "%s = %s;\n", d, v.c_str()); else put(s, "%s.%s = (%s).%s;\n", d, m, v.c_str(), m);
    }
    std::string cond(u32 w) { bool x = w >> 25 & 1, y = w >> 24 & 1; std::string a = x ? "ccx" : "!ccx", b = y ? "ccy" : "!ccy"; switch (w >> 22 & 3) { case 0: return "(" + a + " || " + b + ")"; case 1: return "(" + a + " && " + b + ")"; case 2: return a; default: return b; } }
    void block(u32 pc, u32 end) {
        if (++depth > 40) { depth--; return; }
        while (pc < end && pc < 512) {
            u32 w = p.code[pc], op = w >> 26, dest = w >> 21 & 31, idx = w >> 19 & 3, s1 = w >> 12 & 127, s2 = w >> 7 & 31, d = p.swizzle[w & 127];
            if (op >= 0x18 && op <= 0x1B) { s1 = w >> 14 & 31; s2 = w >> 7 & 127; }
            bool inv = op >= 0x18 && op <= 0x1B; auto A = [&] { return src(s1, inv ? 0 : idx, d, 0); }; auto Bb = [&] { return src(s2, inv ? idx : 0, d, 1); };
            u32 num = w & 255, to = w >> 10 & 0xFFF; bool flag = r[0x2B0] >> (w >> 22 & 15) & 1;
            switch (op) {
            case 0x00: set(dest, d, A() + " + " + Bb()); break;
            case 0x01: set(dest, d, "dot((" + A() + ").xyz, (" + Bb() + ").xyz)", true); break;
            case 0x02: set(dest, d, "dot(" + A() + ", " + Bb() + ")", true); break;
            case 0x03: case 0x18: set(dest, d, "dot(float4((" + A() + ").xyz, 1.0), " + Bb() + ")", true); break;
            case 0x04: case 0x19: put(s, "q = %s;\n", A().c_str()); put(s, "z = %s;\n", Bb().c_str()); set(dest, d, "float4(1.0, q.y * z.y, q.z, z.w)"); break;
            case 0x05: set(dest, d, "exp2((" + A() + ").x)", true); break;
            case 0x06: set(dest, d, "log2((" + A() + ").x)", true); break;
            case 0x07: put(s, "q = %s;\n", A().c_str()); set(dest, d, "float4(max(q.x, 0.0), clamp(q.y, -127.9961, 127.9961), 0.0, max(q.w, 0.0))"); put(s, "ccx = q.x > 0.0; ccy = q.w > 0.0;\n"); told[0] = told[1] = 0; break;
            case 0x08: set(dest, d, A() + " * " + Bb()); break;
            case 0x09: case 0x1A: set(dest, d, "step(" + Bb() + ", " + A() + ")"); break;
            case 0x0A: case 0x1B: set(dest, d, "(float4(1.0, 1.0, 1.0, 1.0) - step(" + Bb() + ", " + A() + "))"); break;
            case 0x0B: set(dest, d, "floor(" + A() + ")"); break;
            case 0x0C: set(dest, d, "max(" + A() + ", " + Bb() + ")"); break;
            case 0x0D: set(dest, d, "min(" + A() + ", " + Bb() + ")"); break;
            // (nothing by infinite is nothing on the PICA and no number here, and what has such a corner is not drawn: a very big number is as good)
            case 0x0E: { std::string x = "(" + A() + ").x"; set(dest, d, "(abs(" + x + ") > 1e-18 ? 1.0 / " + x + " : 1e18)", true); break; }
            case 0x0F: set(dest, d, "inversesqrt(max((" + A() + ").x, 1e-30))", true); break;
            case 0x12: put(s, "q = %s;\n", A().c_str()); if (d & 8) s += whole ? "a0x = int(floor(q.x));\n" : "a0x = int(q.x);\n"; if (d & 4) s += whole ? "a0y = int(floor(q.y));\n" : "a0y = int(q.y);\n"; break;
            case 0x13: { Known k[4]; for (int i = 0; i < 4; i++) k[i] = known(s1, idx, d, 0, i); set(dest, d, A()); if (dest >= 0x10) for (int i = 0; i < 4; i++) if (d >> (3 - i) & 1) rk[dest - 0x10][i] = k[i]; break; }
            case 0x21: break;
            case 0x22: ended = true; depth--; return;
            case 0x24: block(to, to + num); if (ended) { depth--; return; } break;
            case 0x26: if (flag) { block(to, to + num); if (ended) { depth--; return; } } break;
            case 0x25: if (int k = decided(w)) { if (k > 0) { block(to, to + num); if (ended) { depth--; return; } } break; } put(s, "if (%s) {\n", cond(w).c_str()); block(to, to + num); ended = false; put(s, "}\n"); forget(); break;
            case 0x27: if (flag) block(pc + 1, to); else block(to, to + num); if (ended) { depth--; return; } pc = to + num; continue;
            case 0x28: if (int k = decided(w)) { if (k > 0) block(pc + 1, to); else block(to, to + num); if (ended) { depth--; return; } pc = to + num; continue; }
                { Known was[16][4]; memcpy(was, rk, sizeof was); const int f0 = told[0], f1 = told[1]; put(s, "if (%s) {\n", cond(w).c_str()); block(pc + 1, to); ended = false; if (num) { put(s, "} else {\n"); memcpy(rk, was, sizeof was); told[0] = f0; told[1] = f1; block(to, to + num); ended = false; } put(s, "}\n"); forget(); } pc = to + num; continue;
            case 0x29: { u32 k = r[0x2B1 + (w >> 22 & 3)]; int n = (k & 255) + 1, at = k >> 8 & 255, by = k >> 16 & 255; for (int i = 0; i < n && i < 64; i++) { put(s, "aL = %d;\n", at + i * by); block(pc + 1, to + 1); if (ended) break; } if (ended) { depth--; return; } pc = to + 1; continue; }
            case 0x2C: if (int k = decided(w)) { if (k > 0 && to > pc) { pc = to; continue; } break; }
                if (to > pc) { // (what is jumped over may end with a jump of its own, over what comes after: one way or the other then)
                    put(s, "if (!%s) {\n", cond(w).c_str()); left = 0; block(pc + 1, to); const bool over = ended; const u32 on = left; ended = false; put(s, "}\n"); forget();
                    if (over) { put(s, "else {\n"); block(to, end); put(s, "}\n"); ended = true; depth--; return; }
                    if (on > to && on <= end) { put(s, "else {\n"); block(to, on); put(s, "}\n"); forget(); pc = on; continue; } pc = to; continue; } break;
            case 0x2D: if (flag == !(num & 1) && to > pc) { pc = to; continue; } break;
            case 0x2E: case 0x2F: { static const char* o[8] = {"==", "!=", "<", "<=", ">", ">=", "", ""}; u32 cx = w >> 24 & 7, cy = w >> 21 & 7;
                told[0] = compare(cx, known(s1, idx, d, 0, 0), known(s2, 0, d, 1, 0)); told[1] = compare(cy, known(s1, idx, d, 0, 1), known(s2, 0, d, 1, 1)); if (told[0] && told[1]) break;
                put(s, "q = %s;\n", A().c_str()); put(s, "z = %s;\n", Bb().c_str());
                if (cx < 6) put(s, "ccx = q.x %s z.x;\n", o[cx]); else put(s, "ccx = true;\n"); if (cy < 6) put(s, "ccy = q.y %s z.y;\n", o[cy]); else put(s, "ccy = true;\n"); break; }
            default:
                if (op >= 0x30) {
                    bool i3 = op < 0x38; u32 dd = p.swizzle[w & 31], de = w >> 24 & 31, ix = w >> 22 & 3, a = w >> 17 & 31, b = i3 ? w >> 12 & 31 : w >> 10 & 127, c = i3 ? w >> 5 & 127 : w >> 5 & 31;
                    set(de, dd, src(a, 0, dd, 0) + " * " + src(b, i3 ? 0 : ix, dd, 1) + " + " + src(c, i3 ? ix : 0, dd, 2));
                } else put(s, "// %02x\n", op);
            }
            pc++;
        }
        left = pc; depth--;
    }
};
std::string vertexText(const PicaShader& p, const u32* r, const Attribute* at, int attributes) {
    Vs v{p, r}; v.whole = attributes == 1 && at[0].count == 4; /* (the layouts': numbers with a fraction, which this compiler rounds) */
    const u32 ways = r[0x242] >> 8; if (ways & 1) { // (see vertexWays)
        static const float k[3][4] = {{0, 1, 2, 3}, {0.125f, 0.00390625f, 0.5f, 0.25f}, {3, 4, 5, 6}}; for (int i = 0; i < 3; i++) for (int j = 0; j < 4; j++) v.ck[93 + i][j] = {1, k[i][j]};
        for (int j = 0; j < 3; j++) { v.ck[7][1 + j] = {(u8)(ways >> (1 + j) & 1 ? 2 : 1), 0}; v.ck[10][j] = {1, (float)(ways >> (4 + 3 * j) & 7)}; } }
    v.block(r[0x2BA] & 0x1FF, 512);
    // The way in which a surface is turned is given to the PICA as a quaternion, worked out from the normal and the tangent with many steps, and
    // then undone here. With these programs both are at hand before: they are taken as they are
    int turned = 0; if (ways & 2) { const u32 lit = r[LIGHT]; const std::string from = "r0 = float4(1.0, 0.0, 0.0, 0.0);\n", to = "o1 = r0;\n", tangent = "r13.xyz = (r13.xyzz * r6.xxxx).xyz;\n"; const size_t i = v.s.find(from), j = i == std::string::npos ? i : v.s.find(to, i); bool all = (lit & 1) && j != std::string::npos && v.s.find(from, i + 1) == std::string::npos && v.s.find(to, j + 1) == std::string::npos; const bool both = all && !v.s.compare(i + from.size(), tangent.size(), tangent); bool given = false; for (int i = 0; i < attributes; i++) given |= at[i].reg == 2; /* (the tangent: some have none, and what comes of that is another) */ if ((!both || !given) && (lit & 0x20)) all = false;
        if (all) { turned = both ? 2 : 1; v.s.replace(i, j + to.size() - i, both ? "kN = r14.xyz; kB = cross(kN, r13.xyz); kB = kB * inversesqrt(max(dot(kB, kB), 1e-30)); kT = cross(kB, kN);\n" : "kN = r14.xyz;\n"); } }
    std::string s = "VERTEX_BEGIN\n"; u32 have = 0;
    for (int i = 0; i < attributes; i++) { have |= 1u << at[i].reg; }
    std::string in;
    for (int i = 0; i < attributes; i++) put(in, "VERTEX_IN(%d, a%d)\n", i, i);
    s = in + "UNIFORM_ARRAY(c, 96)\nUNIFORM_ARRAY(f, 12)\nUNIFORM4(depth)\n"; const u32 lit = r[LIGHT]; if (lit & 1) put(s, "UNIFORM_ARRAY(light, %u)\n", 1 + 3 * ((lit >> 1 & 7) + 1)); if (lit & 0x100000) s += "UNIFORM_ARRAY(reach, 16)\n"; s += "VERTEX_MAIN\n";
    for (int i = 0; i < attributes; i++) { static const char* k[4] = {"float4(a%d.x, 0.0, 0.0, 1.0)", "float4(a%d.xy, 0.0, 1.0)", "float4(a%d.xyz, 1.0)", "a%d"}; put(s, "float4 v%d = ", at[i].reg); put(s, k[at[i].count - 1], i); s += ";\n"; }
    u32 n = (r[0x242] & 15) + 1; // the ones with one value for all
    for (u32 a = 0; a < n; a++) { u32 reg = (a < 8 ? r[0x2BB] >> (4 * a) : r[0x2BC] >> (4 * (a - 8))) & 15; if (!(have >> reg & 1)) { put(s, "float4 v%u = f[%u];\n", reg, a); have |= 1u << reg; } }
    for (int i = 0; i < 16; i++) { char k[8]; snprintf(k, sizeof k, "v%d", i); if (!(have >> i & 1) && v.s.find(k) != std::string::npos) put(s, "float4 v%d = float4(0.0, 0.0, 0.0, 1.0);\n", i); }
    s += "float4 q, z; float t; bool ccx = false, ccy = false; int a0x = 0, a0y = 0, aL = 0;\n"; if (turned) s += "float3 kN = float3(0.0, 0.0, 1.0), kT = float3(1.0, 0.0, 0.0), kB = float3(0.0, 1.0, 0.0);\n";
    for (int i = 0; i < 16; i++) { char k[8]; snprintf(k, sizeof k, "r%d", i); if (v.s.find(k) != std::string::npos) put(s, "float4 r%d = float4(0.0, 0.0, 0.0, 1.0);\n", i); snprintf(k, sizeof k, "o%d", i); put(s, "float4 o%d = float4(0.0, 0.0, 0.0, 1.0);\n", i); }
    s += v.s;
    std::string out[24]; int o = 0, m = r[0x4F] & 7;
    for (int i = 0; i < 16 && o < m; i++) if (r[0x2BD] >> i & 1) { for (int k = 0; k < 4; k++) { u32 q = r[0x50 + o] >> (8 * k) & 31; if (q < 24) { char b[16]; snprintf(b, sizeof b, "o%d.%c", i, "xyzw"[k]); out[q] = b; } } o++; }
    auto g = [&](int i, const char* no) { return out[i].empty() ? std::string(no) : out[i]; };
    s += "float4 p = float4(" + g(0, "0.0") + ", " + g(1, "0.0") + ", " + g(2, "0.0") + ", " + g(3, "1.0") + ");\n";
    s += "float dz = p.z * depth.x + depth.y * p.w;\n";
    s += "O_COLOR = clamp(abs(float4(" + g(8, "1.0") + ", " + g(9, "1.0") + ", " + g(10, "1.0") + ", " + g(11, "1.0") + ")), 0.0, 1.0);\n";
    s += "O_TC01 = float4(" + g(12, "0.0") + ", 1.0 - " + g(13, "0.0") + ", " + g(14, "0.0") + ", 1.0 - " + g(15, "0.0") + ");\n";
    s += "O_TC2Z = float2(" + g(22, "0.0") + ", 1.0 - " + g(23, "0.0") + ");\nO_FOG = float3(dz * 0.99224806 + p.w * 0.00387597, p.w * 0.5, p.w);\n"; // (where the fog's table of 129 is looked at: divided by the third while it goes over the surface)
    if (lit & 1) {
        if (turned) s += "float3 eye = float3(" + g(18, "0.0") + ", " + g(19, "0.0") + ", " + g(20, "1.0") + ");\nfloat3 N = kN;\nfloat3 V = eye * (1.0 / sqrt(max(dot(eye, eye), 0.000001)));\nfloat3 prim = light[0].xyz, L, H; float far; float4 nh = float4(0.0, 0.0, 0.0, 0.0);\n"; else {
        s += "float4 qn = float4(" + g(4, "0.0") + ", " + g(5, "0.0") + ", " + g(6, "0.0") + ", " + g(7, "1.0") + "); qn = qn * (1.0 / sqrt(max(dot(qn, qn), 0.000001)));\nfloat3 eye = float3(" + g(18, "0.0") + ", " + g(19, "0.0") + ", " + g(20, "1.0") + ");\n";
        s += "float3 N = float3(2.0 * (qn.x * qn.z + qn.y * qn.w), 2.0 * (qn.y * qn.z - qn.x * qn.w), 1.0 - 2.0 * (qn.x * qn.x + qn.y * qn.y));\nfloat3 V = eye * (1.0 / sqrt(max(dot(eye, eye), 0.000001)));\nfloat3 prim = light[0].xyz, L, H; float far; float4 nh = float4(0.0, 0.0, 0.0, 0.0);\n"; }
        const bool quick = !(lit & 0x60); if (quick) s += "float ln = 0.0;\n"; // (see lightOfVertex)
        for (u32 i = 0; i <= (lit >> 1 & 7); i++) {
            put(s, "L = light[%u].xyz + eye * light[%u].x; far = sqrt(max(dot(L, L), 0.000001)); L = L * (1.0 / far);\n", 1 + 3 * i, 3 + 3 * i);
            if (lit & 0x100000) put(s, "far = clamp(far * light[%u].w + light[%u].w, 0.0, 1.0) * 14.999; a0x = int(floor(far)); far = far - floor(far); L = L * (1.0 + light[%u].z * (reach[a0x].%c * (1.0 - far) + reach[a0x + 1].%c * far - 1.0));\n", 1 + 3 * i, 2 + 3 * i, 3 + 3 * i, "xyzw"[i], "xyzw"[i]);
            if (quick && !i) s += "ln = dot(N, L);\n";
            if ((lit & 0x20) && i < 2) put(s, turned ? "float3 T%u = float3(dot(L, kT), dot(L, kB), dot(L, N));\n" : "float3 T%u = L + 2.0 * cross(-qn.xyz, cross(-qn.xyz, L) + qn.w * L);\n", i);
            put(s, "far = dot(N, L); prim += light[%u].xyz * max(far, far * light[%u].y);\n", 2 + 3 * i, 3 + 3 * i);
            if ((lit & 0x820) == 0x820) put(s, "nh.%c = dot(N, V);\n", "xyzw"[i]); else if (lit & 0x10) put(s, "H = L + V; nh.%c = dot(N, H) * (1.0 / sqrt(max(dot(H, H), 0.000001)));\n", "xyzw"[i]);
        }
        if (!quick && (lit & 0x20000020) == 0x20000000) s += "nh.w = dot(N, L);\n";
        if (quick) { // where the tables are looked at, ready for them: the GPU reads ahead then
            auto at = [&](const char* x, bool both) { char b[96]; snprintf(b, sizeof b, both ? "%s * 0.49805447 + 0.5" : "abs(%s) * 0.99610895 + 0.00194553", x); return std::string(b); };
            s += "float nv = dot(N, V);\nO_PRIM = float4(min(prim, float3(1.0, 1.0, 1.0)), 1.0);\n";
            s += "O_NH = float4(" + at(lit & 0x800 ? "nv" : "nh.x", lit & 0x100) + ", 0.5, " + at(lit & 0x20000000 ? "ln" : lit & 0x10000000 ? "nh.x" : "nv", lit & 0x8000000) + ", 0.5);\n";
            s += "O_LU = float4(" + at(lit & 0x2000000 ? "nh.x" : "nv", lit & 0x400) + ", 0.5, " + at("nh.y", lit & 0x100) + ", 0.5);\n";
        } else s += "O_LU = float4(0.0, 0.0, 0.0, 0.0);\n"; if (quick) ; else
        if (lit & 0x20) { s += "O_PRIM = float4(T0, nh.x);\n"; s += lit >> 1 & 7 ? "O_NH = float4(T1, nh.y);\n" : "O_NH = float4(0.0, 0.0, 0.0, 0.0);\n"; } else s += "O_PRIM = float4(min(prim, float3(1.0, 1.0, 1.0)), dot(N, V));\nO_NH = nh;\n";
    }
    if (lit & 0x40000000) s += "NEAR_CUT(dz)\n"; // (what is before the near plane is cut away: GXM does not)
    s += "POSITION_OUT(p, dz)\nVERTEX_END\n";
    return s;
}

// The six combiners.
static const char* one(std::string& s, u32 src, int stage) {
    switch (src) { case 0: return "color"; case 1: return "prim"; case 2: return "shine"; case 3: return "t0"; case 4: return "t1"; case 5: return "t2"; case 13: return "buf"; case 14: { static char b[4][16]; static int i; i = (i + 1) & 3; snprintf(b[i], 16, "tev[%d]", stage); return b[i]; } case 15: return "last"; default: return "low4(0.0, 0.0, 0.0, 0.0)"; }
}
std::string fragmentText(const u32* r, u32 flags) {
    std::string s; static const int at[6] = {0xC0, 0xC8, 0xD0, 0xD8, 0xF0, 0xF8};
    s = "SAMPLER(0, tex0)\nSAMPLER(1, tex1)\nSAMPLER(2, tex2)\nSAMPLER(3, fogs)\n"; const u32 lit = r[LIGHT]; s += lit & 1 ? "SAMPLER(4, shines)\nSAMPLER(5, rims)\nSAMPLER(6, edges)\nUNIFORM_ARRAY(tev, 20)\n" : "UNIFORM_ARRAY(tev, 8)\n"; s += flags & 0x400 ? "UNIFORM4(alpha)\nUNIFORM4(cut)\nFRAGMENT_MAIN\nif (I_AT.x < cut.x || I_AT.y < cut.y || I_AT.x > cut.z || I_AT.y > cut.w) discard;\n" : "UNIFORM4(alpha)\nFRAGMENT_MAIN\n";
    s += "low4 color = I_COLOR;\nlow4 last = low4(0.0, 0.0, 0.0, 0.0);\nlow4 buf = tev[6]; low4 next = buf;\nlow3 A, B, C, R; low x, y, w, q;\n";
    if (flags & 1) s += "low4 t0 = TEXTURE(tex0, I_TC01.xy);\n"; else s += "low4 t0 = low4(0.0, 0.0, 0.0, 1.0);\n";
    if (flags & 2) s += "low4 t1 = TEXTURE(tex1, I_TC01.zw);\n"; else s += "low4 t1 = low4(0.0, 0.0, 0.0, 1.0);\n";
    if (flags & 4) s += (flags >> 13 & 1) ? "low4 t2 = TEXTURE(tex2, I_TC01.zw);\n" : "low4 t2 = TEXTURE(tex2, I_TC2Z.xy);\n"; else s += "low4 t2 = low4(0.0, 0.0, 0.0, 1.0);\n";
    if (!(lit & 1)) s += "low4 prim = color, shine = low4(0.0, 0.0, 0.0, 0.0);\n";
    else {
        const u32 n = (lit >> 1 & 7) + 1; const bool map = lit & 0x20;
        if (!map) s += "low4 prim = low4(I_PRIM.xyz, 1.0);\n";
        else { put(s, "low3 bump = t%u.xyz * 2.0 - 1.0; low3 lights = tev[13].xyz + tev[14].xyz * max(dot(bump, I_PRIM.xyz), 0.0);\n", (lit >> 6 & 3) % 3); if (n > 1) s += "lights += tev[15].xyz * max(dot(bump, I_NH.xyz), 0.0);\n"; s += "low4 prim = low4(min(lights, 1.0), 1.0);\n"; }
        const bool quick = !(lit & 0x60);
        auto look = [&](const char* t, const char* x, bool both) { char b[200]; snprintf(b, sizeof b, both ? "TEXTURE(%s, float2(%s * 0.49805447 + 0.5, 0.5)).x" : "TEXTURE(%s, float2(abs(%s) * 0.99610895 + 0.00194553, 0.5)).x", t, x); return std::string(b); }; // (257 places, and the ends go on)
        s += "low3 glow = tev[12].xyz;\n"; if ((lit & 0x2000200) == 0x200) s += "glow *= " + (quick ? "TEXTURE(rims, I_LU.xy).x" : look("rims", "I_PRIM.w", lit & 0x400)) + ";\n";
        for (u32 i = 0; i < n; i++) { char w[16]; if (map) { if (i > 1) break; snprintf(w, sizeof w, i ? "I_NH.w" : "I_PRIM.w"); } else snprintf(w, sizeof w, "I_NH.%c", "xyzw"[i]);
            if (lit & 0x10 && (map || !(lit & 0x800) || !i)) { put(s, "glow += tev[%u].xyz * ", 8 + i); s += (quick ? std::string(i ? "TEXTURE(shines, I_LU.zw).x" : "TEXTURE(shines, I_NH.xy).x") : look("shines", !map && lit & 0x800 ? "I_PRIM.w" : w, lit & 0x100)) + ";\n"; }
            if (lit & 0x2000000) { put(s, "glow += tev[%u].xyz * ", 16 + i); s += (quick ? std::string("TEXTURE(rims, I_LU.xy).x") : look("rims", w, lit & 0x400)) + ";\n"; } }
        s += "low4 shine = low4(min(glow, 1.0), 1.0);\n"; if (lit & 0x5000000) { s += "low edge = " + (quick ? "TEXTURE(edges, I_NH.zw).x" : look("edges", lit & 0x20000000 ? map ? "dot(bump, I_PRIM.xyz)" : "I_NH.w" : lit & 0x10000000 ? "I_NH.x" : "I_PRIM.w", lit & 0x8000000)) + ";\n"; if (lit & 0x1000000) s += "prim.w = edge;\n"; if (lit & 0x4000000) s += "shine.w = edge;\n"; }
    }
    for (int i = 0; i < 6; i++) {
        const u32* e = r + at[i]; bool pass = (e[0] & 0xF000F) == 0xF000F && !(e[1] & 0x700F) && !(e[2] & 0xF000F) && !(e[4] & 0x30003);
        if (!pass) {
            static const char* cop[16] = {"%s.xyz", "(1.0 - %s.xyz)", "%s.www", "(1.0 - %s.www)", "%s.xxx", "(1.0 - %s.xxx)", 0, 0, "%s.yyy", "(1.0 - %s.yyy)", 0, 0, "%s.zzz", "(1.0 - %s.zzz)", 0, 0};
            static const char* aop[8] = {"%s.w", "(1.0 - %s.w)", "%s.x", "(1.0 - %s.x)", "%s.y", "(1.0 - %s.y)", "%s.z", "(1.0 - %s.z)"};
            u32 cc = e[2] & 15, ca = e[2] >> 16 & 15;
            static const int needs[16] = {1, 2, 2, 2, 3, 2, 2, 2, 3, 3, 1, 1, 1, 1, 1, 1};
            for (int k = 0; k < needs[cc]; k++) { const char* f = cop[e[1] >> (4 * k) & 15]; put(s, "%c = ", "ABC"[k]); put(s, f ? f : "%s.xyz", one(s, e[0] >> (4 * k) & 15, i)); s += ";\n"; }
            if (cc != 7) for (int k = 0; k < needs[ca]; k++) { put(s, "%c = ", "xyw"[k]); put(s, aop[e[1] >> (12 + 4 * k) & 7], one(s, e[0] >> (16 + 4 * k) & 15, i)); s += ";\n"; }
            static const char* cf[10] = {"A", "A * B", "A + B", "A + B - 0.5", "A * C + B * (1.0 - C)", "A - B", "FULL3(4.0 * dot(A - 0.5, B - 0.5))", "FULL3(4.0 * dot(A - 0.5, B - 0.5))", "A * B + C", "min(A + B, 1.0) * C"};
            static const char* af[10] = {"x", "x * y", "x + y", "x + y - 0.5", "x * w + y * (1.0 - w)", "x - y", "x", "x", "x * y + w", "min(x + y, 1.0) * w"};
            // what comes is between 0 and 1: 0 it stays there, 1 it may be more, 2 less, 3 both
            static const int goes[10] = {0, 0, 1, 3, 0, 2, 3, 3, 1, 0}; const u32 sc = e[4] & 3, sa = e[4] >> 16 & 3;
            auto hold = [&](const char* to, const char* x, u32 scale, int out) { char v[96]; if (scale) { snprintf(v, sizeof v, "(%s) * %d.0", x, 1 << scale); out |= 1; } else snprintf(v, sizeof v, "%s", x); put(s, out == 0 ? "%s = %s;\n" : out == 1 ? "%s = min(%s, 1.0);\n" : out == 2 ? "%s = max(%s, 0.0);\n" : "%s = clamp(%s, 0.0, 1.0);\n", to, v); };
            hold("R", cf[cc < 10 ? cc : 0], sc, goes[cc < 10 ? cc : 0]); if (cc == 7) s += "q = R.x;\n"; else hold("q", af[ca < 10 ? ca : 0], sa, ca == 6 || ca == 7 ? 0 : goes[ca < 10 ? ca : 0]);
            s += "last = low4(R, q);\n";
        }
        s += "buf = next;\n";
        if (i < 4) { if (r[0xE0] >> (8 + i) & 1) s += "next.xyz = last.xyz;\n"; if (r[0xE0] >> (12 + i) & 1) s += "next.w = last.w;\n"; }
    }
    if (r[0x104] & 1) { static const char* f[8] = {"true", 0, "last.w != alpha.x", "last.w == alpha.x", "last.w >= alpha.x", "last.w > alpha.x", "last.w <= alpha.x", "last.w < alpha.x"}; const char* k = f[r[0x104] >> 4 & 7]; if (k) put(s, "if (%s) discard;\n", k); }
    if (flags & 8) s += "last.xyz = lerp(tev[7].xyz, last.xyz, TEXTUREP(fogs, I_FOG).x);\n";
    if (flags & 0x200) s += "last.w = alpha.y;\n"; else if (flags & 0x800) s += "last.w = 1.0;\n"; // (nobody looks at it)
    s += "O_FRAGMENT = last;\nFRAGMENT_END\n";
    return s;
}
