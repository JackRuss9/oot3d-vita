#include "render.h"
#include <cstdarg>
#include <cstring>
static void put(std::string& s, const char* f, ...) { char b[400]; va_list a; va_start(a, f); vsnprintf(b, sizeof b, f, a); va_end(a); s += b; }

// The PICA's vertex program as text, for one set of its boolean and whole constants.
struct Vs {
    const PicaShader& p; const u32* r; std::string s; int depth = 0; bool ended = false;
    static const char* mask(u32 d, char* o) { int n = 0; for (int i = 0; i < 4; i++) if (d >> (3 - i) & 1) o[n++] = "xyzw"[i]; o[n] = 0; return o; }
    std::string src(u32 reg, u32 idx, u32 desc, int which) {
        static const int neg[3] = {4, 13, 22}, sel[3] = {5, 14, 23}; char b[80], w[5];
        for (int i = 0; i < 4; i++) w[i] = "xyzw"[desc >> (sel[which] + 6 - 2 * i) & 3]; w[4] = 0;
        const char* sign = desc >> neg[which] & 1 ? "-" : ""; const char* sw = strcmp(w, "xyzw") ? w : nullptr;
        if (reg < 0x10) snprintf(b, sizeof b, "%sv%u", sign, reg);
        else if (reg < 0x20) snprintf(b, sizeof b, "%sr%u", sign, reg - 0x10);
        else if (idx) snprintf(b, sizeof b, "%sc[%s + %u]", sign, idx == 1 ? "a0x" : idx == 2 ? "a0y" : "aL", reg - 0x20);
        else snprintf(b, sizeof b, "%sc[%u]", sign, reg - 0x20);
        std::string o = b; if (sw) { o += "."; o += sw; } return o;
    }
    void set(u32 dest, u32 desc, const std::string& v, bool scalar = false) {
        char m[5]; mask(desc & 15, m); if (!m[0]) return; bool all = !strcmp(m, "xyzw"); int n = (int)strlen(m); char d[16]; snprintf(d, sizeof d, dest < 0x10 ? "o%u" : "r%u", dest & 15);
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
            case 0x07: put(s, "q = %s;\n", A().c_str()); set(dest, d, "float4(max(q.x, 0.0), clamp(q.y, -127.9961, 127.9961), 0.0, max(q.w, 0.0))"); put(s, "ccx = q.x > 0.0; ccy = q.w > 0.0;\n"); break;
            case 0x08: set(dest, d, A() + " * " + Bb()); break;
            case 0x09: case 0x1A: set(dest, d, "step(" + Bb() + ", " + A() + ")"); break;
            case 0x0A: case 0x1B: set(dest, d, "(float4(1.0, 1.0, 1.0, 1.0) - step(" + Bb() + ", " + A() + "))"); break;
            case 0x0B: set(dest, d, "floor(" + A() + ")"); break;
            case 0x0C: set(dest, d, "max(" + A() + ", " + Bb() + ")"); break;
            case 0x0D: set(dest, d, "min(" + A() + ", " + Bb() + ")"); break;
            // (nothing by infinite is nothing on the PICA and no number here, and what has such a corner is not drawn: a very big number is as good)
            case 0x0E: { std::string x = "(" + A() + ").x"; set(dest, d, "(abs(" + x + ") > 1e-18 ? 1.0 / " + x + " : 1e18)", true); break; }
            case 0x0F: set(dest, d, "inversesqrt(max((" + A() + ").x, 1e-30))", true); break;
            case 0x12: put(s, "q = %s;\n", A().c_str()); if (d & 8) put(s, "a0x = int(q.x);\n"); if (d & 4) put(s, "a0y = int(q.y);\n"); break;
            case 0x13: set(dest, d, A()); break;
            case 0x21: break;
            case 0x22: ended = true; depth--; return;
            case 0x24: block(to, to + num); if (ended) { depth--; return; } break;
            case 0x26: if (flag) { block(to, to + num); if (ended) { depth--; return; } } break;
            case 0x25: put(s, "if (%s) {\n", cond(w).c_str()); block(to, to + num); ended = false; put(s, "}\n"); break;
            case 0x27: if (flag) block(pc + 1, to); else block(to, to + num); if (ended) { depth--; return; } pc = to + num; continue;
            case 0x28: put(s, "if (%s) {\n", cond(w).c_str()); block(pc + 1, to); ended = false; if (num) { put(s, "} else {\n"); block(to, to + num); ended = false; } put(s, "}\n"); pc = to + num; continue;
            case 0x29: { u32 k = r[0x2B1 + (w >> 22 & 3)]; int n = (k & 255) + 1, at = k >> 8 & 255, by = k >> 16 & 255; for (int i = 0; i < n && i < 64; i++) { put(s, "aL = %d;\n", at + i * by); block(pc + 1, to + 1); if (ended) break; } if (ended) { depth--; return; } pc = to + 1; continue; }
            case 0x2C: if (to > pc) { put(s, "if (!%s) {\n", cond(w).c_str()); block(pc + 1, to); ended = false; put(s, "}\n"); pc = to; continue; } break;
            case 0x2D: if (flag == !(num & 1) && to > pc) { pc = to; continue; } break;
            case 0x2E: case 0x2F: { static const char* o[8] = {"==", "!=", "<", "<=", ">", ">=", "", ""}; u32 cx = w >> 24 & 7, cy = w >> 21 & 7;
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
        depth--;
    }
};
std::string vertexText(const u32* r, const Attribute* at, int attributes) {
    Vs v{gPica.vs, r}; v.block(r[0x2BA] & 0x1FF, 512);
    std::string s = "VERTEX_BEGIN\n"; u32 have = 0;
    for (int i = 0; i < attributes; i++) { have |= 1u << at[i].reg; }
    std::string in;
    for (int i = 0; i < attributes; i++) put(in, "VERTEX_IN(%d, a%d)\n", i, i);
    s = in + "UNIFORM_ARRAY(c, 96)\nUNIFORM_ARRAY(f, 12)\nUNIFORM4(depth)\nVERTEX_MAIN\n";
    for (int i = 0; i < attributes; i++) { static const char* k[4] = {"float4(a%d.x, 0.0, 0.0, 1.0)", "float4(a%d.xy, 0.0, 1.0)", "float4(a%d.xyz, 1.0)", "a%d"}; put(s, "float4 v%d = ", at[i].reg); put(s, k[at[i].count - 1], i); s += ";\n"; }
    u32 n = (r[0x242] & 15) + 1; // the ones with one value for all
    for (u32 a = 0; a < n; a++) { u32 reg = (a < 8 ? r[0x2BB] >> (4 * a) : r[0x2BC] >> (4 * (a - 8))) & 15; if (!(have >> reg & 1)) { put(s, "float4 v%u = f[%u];\n", reg, a); have |= 1u << reg; } }
    for (int i = 0; i < 16; i++) { char k[8]; snprintf(k, sizeof k, "v%d", i); if (!(have >> i & 1) && v.s.find(k) != std::string::npos) put(s, "float4 v%d = float4(0.0, 0.0, 0.0, 1.0);\n", i); }
    s += "float4 q, z; float t; bool ccx = false, ccy = false; int a0x = 0, a0y = 0, aL = 0;\n";
    for (int i = 0; i < 16; i++) { char k[8]; snprintf(k, sizeof k, "r%d", i); if (v.s.find(k) != std::string::npos) put(s, "float4 r%d = float4(0.0, 0.0, 0.0, 1.0);\n", i); snprintf(k, sizeof k, "o%d", i); put(s, "float4 o%d = float4(0.0, 0.0, 0.0, 1.0);\n", i); }
    s += v.s;
    std::string out[24]; int o = 0, m = r[0x4F] & 7;
    for (int i = 0; i < 16 && o < m; i++) if (r[0x2BD] >> i & 1) { for (int k = 0; k < 4; k++) { u32 q = r[0x50 + o] >> (8 * k) & 31; if (q < 24) { char b[16]; snprintf(b, sizeof b, "o%d.%c", i, "xyzw"[k]); out[q] = b; } } o++; }
    auto g = [&](int i, const char* no) { return out[i].empty() ? std::string(no) : out[i]; };
    s += "float4 p = float4(" + g(0, "0.0") + ", " + g(1, "0.0") + ", " + g(2, "0.0") + ", " + g(3, "1.0") + ");\n";
    s += "float dz = p.z * depth.x + depth.y * p.w;\n";
    s += "O_COLOR = clamp(abs(float4(" + g(8, "1.0") + ", " + g(9, "1.0") + ", " + g(10, "1.0") + ", " + g(11, "1.0") + ")), 0.0, 1.0);\n";
    s += "O_TC01 = float4(" + g(12, "0.0") + ", 1.0 - " + g(13, "0.0") + ", " + g(14, "0.0") + ", 1.0 - " + g(15, "0.0") + ");\n";
    s += "O_TC2Z = float4(" + g(22, "0.0") + ", 1.0 - " + g(23, "0.0") + ", dz, p.w);\n";
    s += "POSITION_OUT(p, dz)\nVERTEX_END\n";
    return s;
}

// The six combiners.
static const char* one(std::string& s, u32 src, int stage) {
    switch (src) { case 0: case 1: return "color"; case 2: return "low4(0.0, 0.0, 0.0, 0.0)"; case 3: return "t0"; case 4: return "t1"; case 5: return "t2"; case 13: return "buf"; case 14: { static char b[4][16]; static int i; i = (i + 1) & 3; snprintf(b[i], 16, "tev[%d]", stage); return b[i]; } case 15: return "last"; default: return "low4(0.0, 0.0, 0.0, 0.0)"; }
}
std::string fragmentText(const u32* r, u32 flags) {
    std::string s; static const int at[6] = {0xC0, 0xC8, 0xD0, 0xD8, 0xF0, 0xF8};
    s = "SAMPLER(0, tex0)\nSAMPLER(1, tex1)\nSAMPLER(2, tex2)\nSAMPLER(3, fogs)\nUNIFORM_ARRAY(tev, 8)\nUNIFORM4(alpha)\nFRAGMENT_MAIN\n";
    s += "low4 color = I_COLOR;\nlow4 last = low4(0.0, 0.0, 0.0, 0.0);\nlow4 buf = tev[6]; low4 next = buf;\nlow3 A, B, C, R; low x, y, w, q;\n";
    if (flags & 1) s += "low4 t0 = TEXTURE(tex0, I_TC01.xy);\n"; else s += "low4 t0 = low4(0.0, 0.0, 0.0, 1.0);\n";
    if (flags & 2) s += "low4 t1 = TEXTURE(tex1, I_TC01.zw);\n"; else s += "low4 t1 = low4(0.0, 0.0, 0.0, 1.0);\n";
    if (flags & 4) s += (flags >> 13 & 1) ? "low4 t2 = TEXTURE(tex2, I_TC01.zw);\n" : "low4 t2 = TEXTURE(tex2, I_TC2Z.xy);\n"; else s += "low4 t2 = low4(0.0, 0.0, 0.0, 1.0);\n";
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
            put(s, "R = clamp(%s, 0.0, 1.0);\n", cf[cc < 10 ? cc : 0]);
            if (cc == 7) s += "q = R.x;\n"; else put(s, "q = clamp(%s, 0.0, 1.0);\n", af[ca < 10 ? ca : 0]);
            u32 sc = e[4] & 3, sa = e[4] >> 16 & 3; if (sc) put(s, "R = clamp(R * %d.0, 0.0, 1.0);\n", 1 << sc); if (sa) put(s, "q = clamp(q * %d.0, 0.0, 1.0);\n", 1 << sa);
            s += "last = low4(R, q);\n";
        }
        s += "buf = next;\n";
        if (i < 4) { if (r[0xE0] >> (8 + i) & 1) s += "next.xyz = last.xyz;\n"; if (r[0xE0] >> (12 + i) & 1) s += "next.w = last.w;\n"; }
    }
    if (r[0x104] & 1) { static const char* f[8] = {"true", 0, "last.w != alpha.x", "last.w == alpha.x", "last.w >= alpha.x", "last.w > alpha.x", "last.w <= alpha.x", "last.w < alpha.x"}; const char* k = f[r[0x104] >> 4 & 7]; if (k) put(s, "if (%s) discard;\n", k); }
    if (flags & 8) s += "{ float z = clamp(I_TC2Z.z / I_TC2Z.w, 0.0, 1.0); float k = clamp(TEXTURE(fogs, float2((z * 128.0 + 0.5) / 129.0, 0.5)).x, 0.0, 1.0); last.xyz = tev[7].xyz * (1.0 - k) + last.xyz * k; }\n";
    if (flags & 0x200) s += "last.w = alpha.y;\n";
    s += "O_FRAGMENT = last;\nFRAGMENT_END\n";
    return s;
}
