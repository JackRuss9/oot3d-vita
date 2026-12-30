#include "mod.h"
#include <algorithm>
#include <dirent.h>
#include <sys/stat.h>
std::string gModIps, gModFiles;
std::vector<u8> modRead(const std::string& path) {
    std::vector<u8> d; FILE* f = fopen(path.c_str(), "rb"); if (!f) return d; fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    if (n > 0) { d.resize((size_t)n); if (fread(d.data(), 1, d.size(), f) != d.size()) d.clear(); } fclose(f); return d;
}
static u64 gWanted; static bool wanted(const std::vector<u8>& d) { u64 h = 0xcbf29ce484222325ull; for (u8 b : d) h = (h ^ b) * 0x100000001b3ull; return h == gWanted; }
static u32 le(const u8* p, int n) { u32 v = 0; for (int i = 0; i < n; i++) v |= (u32)p[i] << (8 * i); return v; }

// The zip as it was downloaded
namespace {
struct Bits { const u8 *p, *end; u32 v = 0; int n = 0; bool bad = false;
    u32 get(int k) { while (n < k) { if (p >= end) { bad = true; v |= 0; n += 8; continue; } v |= (u32)*p++ << n; n += 8; } u32 r = v & ((1u << k) - 1); v >>= k; n -= k; return r; } };
struct Codes { u16 count[16] = {}, symbol[288] = {};
    void make(const u8* len, int n) { memset(count, 0, sizeof count); for (int i = 0; i < n; i++) count[len[i]]++; count[0] = 0; u16 at[16] = {}; for (int i = 1; i < 16; i++) at[i] = at[i - 1] + count[i - 1]; for (int i = 0; i < n; i++) if (len[i]) symbol[at[len[i]]++] = (u16)i; }
    int read(Bits& b) const { int code = 0, first = 0, at = 0; for (int l = 1; l < 16; l++) { code |= (int)b.get(1); int c = count[l]; if (code - c < first) return symbol[at + code - first]; at += c; first = (first + c) << 1; code <<= 1; } b.bad = true; return 256; } };
}
static bool inflate(const u8* p, size_t n, std::vector<u8>& out, size_t size) {
    static const u16 lb[29] = {3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,35,43,51,59,67,83,99,115,131,163,195,227,258}, db[30] = {1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,257,385,513,769,1025,1537,2049,3073,4097,6145,8193,12289,16385,24577};
    static const u8 le_[29] = {0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2,3,3,3,3,4,4,4,4,5,5,5,5,0}, de[30] = {0,0,0,0,1,1,2,2,3,3,4,4,5,5,6,6,7,7,8,8,9,9,10,10,11,11,12,12,13,13}, order[19] = {16,17,18,0,8,7,9,6,10,5,11,4,12,3,13,2,14,1,15};
    Bits b{p, p + n}; out.clear(); out.reserve(size); bool last;
    do { last = b.get(1); u32 type = b.get(2);
        if (type == 0) { b.v = 0; b.n = 0; if (b.end - b.p < 4) return false; u32 k = le(b.p, 2); b.p += 4; if ((size_t)(b.end - b.p) < k) return false; out.insert(out.end(), b.p, b.p + k); b.p += k; continue; }
        if (type == 3) return false; u8 len[320] = {}; Codes L, D;
        if (type == 1) { for (int i = 0; i < 288; i++) len[i] = i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : 8; L.make(len, 288); memset(len, 5, 30); D.make(len, 30); }
        else { int nl = (int)b.get(5) + 257, nd = (int)b.get(5) + 1, nc = (int)b.get(4) + 4; if (nl > 286 || nd > 30) return false; u8 c[19] = {}; for (int i = 0; i < nc; i++) c[order[i]] = (u8)b.get(3); Codes C; C.make(c, 19);
            for (int i = 0; i < nl + nd && !b.bad;) { int s = C.read(b); if (s < 16) len[i++] = (u8)s; else { int v = 0, k; if (s == 16) { if (!i) return false; v = len[i - 1]; k = 3 + (int)b.get(2); } else if (s == 17) k = 3 + (int)b.get(3); else k = 11 + (int)b.get(7); if (i + k > nl + nd) return false; while (k--) len[i++] = (u8)v; } }
            L.make(len, nl); D.make(len + nl, nd); }
        for (;;) { int s = L.read(b); if (b.bad || out.size() > size) return false; if (s < 256) { out.push_back((u8)s); continue; } if (s == 256) break; s -= 257; if (s >= 29) return false; u32 k = lb[s] + b.get(le_[s]); int d = D.read(b); if (d >= 30) return false; size_t back = db[d] + b.get(de[d]); if (back > out.size()) return false; while (k--) out.push_back(out[out.size() - back]); }
    } while (!last && !b.bad);
    return !b.bad && out.size() == size;
}
static void folders(const std::string& path) { for (size_t i = path.find('/'); i != std::string::npos; i = path.find('/', i + 1)) if (i) mkdir(path.substr(0, i).c_str(), 0777); }
struct Entry { std::string name; u32 how, packed, size, at; };
static bool takeOut(FILE* f, long n, const Entry& x, std::vector<u8>& o) {
    u8 h[30]; fseek(f, (long)x.at, SEEK_SET); if (fread(h, 1, 30, f) != 30 || (long)x.packed > n) return false; fseek(f, (long)(le(h + 26, 2) + le(h + 28, 2)), SEEK_CUR);
    std::vector<u8> p(x.packed); if (x.packed && fread(p.data(), 1, p.size(), f) != p.size()) return false; if (x.how == 0) { o = p; return true; } return x.how == 8 && inflate(p.data(), p.size(), o, x.size);
}
static bool unzip(const std::string& zip, const std::string& to, u32 size) { // what goes with the code.ips that is wanted: there is one for each country
    FILE* f = fopen(zip.c_str(), "rb"); if (!f) return false; fseek(f, 0, SEEK_END); long n = ftell(f), k = std::min(n, 65557L); std::vector<u8> e((size_t)k); fseek(f, n - k, SEEK_SET); bool ok = fread(e.data(), 1, (size_t)k, f) == (size_t)k; long i = k - 22;
    while (ok && i >= 0 && le(&e[(size_t)i], 4) != 0x06054b50) i--;
    if (!ok || i < 0) { fclose(f); return false; }
    std::vector<u8> d(le(&e[(size_t)i + 12], 4)); if ((long)d.size() > n) { fclose(f); return false; } fseek(f, (long)le(&e[(size_t)i + 16], 4), SEEK_SET); if (fread(d.data(), 1, d.size(), f) != d.size()) { fclose(f); return false; }
    std::vector<Entry> all; std::vector<u8> ips; std::string base; bool have = false; static const std::string kIps = "exefs/code.ips";
    for (size_t p = 0; p + 46 <= d.size() && le(&d[p], 4) == 0x02014b50;) { u32 a = le(&d[p + 28], 2), b = le(&d[p + 30], 2), c = le(&d[p + 32], 2); if (p + 46 + a > d.size()) break; Entry x{std::string((char*)&d[p + 46], a), le(&d[p + 10], 2), le(&d[p + 20], 4), le(&d[p + 24], 4), le(&d[p + 42], 4)}; p += 46 + a + b + c;
        for (char& q : x.name) if (q == '\\') q = '/'; if (x.name.find("..") == std::string::npos) all.push_back(x); }
    for (auto& x : all) { size_t m = x.name.size(); if (have || x.size != size || m < kIps.size() || x.name.compare(m - kIps.size(), kIps.size(), kIps)) continue; have = takeOut(f, n, x, ips) && wanted(ips); if (have) base = x.name.substr(0, m - kIps.size()); }
    if (!have) { fclose(f); return false; }
    int made = 0; auto keep = [&](const std::string& name, const std::vector<u8>& o) { std::string t = to + "/" + name; folders(t); FILE* g = fopen(t.c_str(), "wb"); if (!g || fwrite(o.data(), 1, o.size(), g) != o.size()) ok = false; if (g) fclose(g); made++; };
    for (auto& x : all) if (ok && x.name.compare(0, base.size() + 6, base + "romfs/") == 0 && x.name.back() != '/') { std::vector<u8> o; ok = takeOut(f, n, x, o); if (ok) keep(x.name.substr(base.size()), o); }
    if (ok) keep(kIps, ips); // (the last: with it all is there)
    fclose(f); printf("mod: %d files out of %s%s\n", made, zip.c_str(), ok ? "" : ": it did not go well"); return ok;
}
static bool isDir(const std::string& p) { struct stat s; return !stat(p.c_str(), &s) && S_ISDIR(s.st_mode); }
static bool look(const std::string& dir, u32 size, int deep, std::vector<std::string>& zips) {
    std::vector<std::string> names; DIR* d = opendir(dir.c_str()); if (!d) return false; while (dirent* e = readdir(d)) if (e->d_name[0] != '.') names.push_back(e->d_name); closedir(d); std::sort(names.begin(), names.end());
    for (auto& n : names) { std::string p = dir + "/" + n; struct stat s; if (n == "code.ips" && !stat(p.c_str(), &s) && (u32)s.st_size == size && wanted(modRead(p))) { gModIps = p; size_t up = dir.rfind('/'); for (std::string r : {dir + "/romfs", up == std::string::npos ? "romfs" : dir.substr(0, up) + "/romfs"}) if (gModFiles.empty() && isDir(r)) gModFiles = r; return true; }
        if (n.size() > 4 && (n.substr(n.size() - 4) == ".zip" || n.substr(n.size() - 4) == ".ZIP")) zips.push_back(p); }
    if (deep) for (auto& n : names) if (n != "saves" && n != "shader_cache" && n != "romfs" && isDir(dir + "/" + n) && look(dir + "/" + n, size, deep - 1, zips)) return true;
    return false;
}
bool modFind(const char* dir, u32 size, u64 hash) { gWanted = hash;
    std::vector<std::string> zips; gModIps.clear(); gModFiles.clear(); if (look(dir, size, 9, zips)) return true;
    for (auto& z : zips) if (unzip(z, std::string(dir) + "/mod", size)) { std::vector<std::string> none; return look(std::string(dir) + "/mod", size, 2, none); }
    return false;
}
bool modPatch(const std::vector<u8>& p, u8* at, u32 size) {
    if (p.size() < 8 || memcmp(p.data(), "PATCH", 5)) return false; size_t i = 5;
    while (i + 3 <= p.size()) { u32 to = p[i] << 16 | p[i + 1] << 8 | p[i + 2]; i += 3; if (to == 0x454F46) return true; if (i + 2 > p.size()) return false; u32 n = p[i] << 8 | p[i + 1]; i += 2;
        if (n) { if (i + n > p.size() || to + n > size) return false; memcpy(at + to, &p[i], n); i += n; } else { if (i + 3 > p.size()) return false; n = p[i] << 8 | p[i + 1]; if (to + n > size) return false; memset(at + to, p[i + 2], n); i += 3; } }
    return false;
}

// The cartridge's list of files with the mod's in it: what is in their place lies behind the end of the cartridge's own
struct Extent { u64 at, size; std::vector<u8> mem; int file; };
static std::vector<Extent> gExtents; static u64 gListsEnd, gOwnEnd, gMoved; // the lists, all in one piece as the game wants them; then the cartridge's data, a little further on than it was; then the mod's
#ifdef __vita__
#include <psp2/io/fcntl.h>
static int openFile(const char* p) { return sceIoOpen(p, SCE_O_RDONLY, 0); }
static u32 readFile(int f, void* p, u32 n, u64 at) { int r = sceIoPread(f, p, n, (SceOff)at); return r < 0 ? 0 : (u32)r; }
#else
#include <fcntl.h>
#include <unistd.h>
static int openFile(const char* p) { return open(p, O_RDONLY); }
static u32 readFile(int f, void* p, u32 n, u64 at) { ssize_t r = pread64(f, p, n, (off64_t)at); return r < 0 ? 0 : (u32)r; }
#endif
static u32 nameHash(u32 parent, const std::string& n) { u32 h = parent ^ 123456789; for (u8 c : n) { h = h >> 5 | h << 27; h ^= c; } return h; }
static bool same(const u8* name, u32 bytes, const std::string& n) { if (bytes != n.size() * 2) return false; for (size_t i = 0; i < n.size(); i++) if (le(name + i * 2, 2) != (u8)n[i]) return false; return true; }
static void put(std::vector<u8>& v, size_t at, u32 x) { memcpy(&v[at], &x, 4); }
static u32 at32(const std::vector<u8>& v, size_t at) { return at + 4 <= v.size() ? le(&v[at], 4) : 0xFFFFFFFF; }
struct Lists { u32 h[10]; std::vector<u8> dirs, hash, files; u64 end; int put = 0, added = 0; };
static void merge(Lists& l, const std::string& dir, u32 parent) {
    DIR* d = opendir(dir.c_str()); if (!d) return; std::vector<std::string> names; while (dirent* e = readdir(d)) if (e->d_name[0] != '.') names.push_back(e->d_name); closedir(d); std::sort(names.begin(), names.end());
    for (auto& n : names) { std::string p = dir + "/" + n;
        if (isDir(p)) { u32 k = at32(l.dirs, parent + 8); while (k != 0xFFFFFFFF && k + 24 <= l.dirs.size() && !same(&l.dirs[k + 24], at32(l.dirs, k + 20), n)) k = at32(l.dirs, k + 4); if (k == 0xFFFFFFFF) printf("mod: no folder %s in the game\n", p.c_str()); else merge(l, p, k); continue; }
        struct stat s; if (stat(p.c_str(), &s)) continue; int f = openFile(p.c_str()); if (f < 0) { printf("mod: %s does not open\n", p.c_str()); continue; }
        u32 k = at32(l.dirs, parent + 12); while (k != 0xFFFFFFFF && k + 32 <= l.files.size() && !same(&l.files[k + 32], at32(l.files, k + 28), n)) k = at32(l.files, k + 4);
        if (k == 0xFFFFFFFF) { k = (u32)l.files.size(); u32 bytes = (u32)n.size() * 2; l.files.resize(k + 32 + ((bytes + 3) & ~3u)); size_t b = nameHash(parent, n) % (l.hash.size() / 4) * 4;
            put(l.files, k, parent); put(l.files, k + 4, at32(l.dirs, parent + 12)); put(l.dirs, parent + 12, k); put(l.files, k + 24, at32(l.hash, b)); put(l.hash, b, k); put(l.files, k + 28, bytes); for (size_t i = 0; i < n.size(); i++) l.files[k + 32 + i * 2] = (u8)n[i]; l.added++; } else l.put++;
        l.end = (l.end + 15) & ~15ull; u64 o = l.end - l.h[9]; memcpy(&l.files[k + 8], &o, 8); o = (u64)s.st_size; memcpy(&l.files[k + 16], &o, 8); gExtents.push_back({l.end, (u64)s.st_size, {}, f}); l.end += (u64)s.st_size; }
}
bool modRomfs() {
    int f = openFile(gRom); if (f < 0) return false; Lists l; auto get = [&](u32 at, u32 n) { std::vector<u8> v(n < 0x1000000 ? n : 0); if (readFile(f, v.data(), (u32)v.size(), gRomfs + at) != v.size()) v.clear(); return v; };
    if (readFile(f, l.h, 40, gRomfs) != 40 || l.h[0] != 0x28) { printf("mod: the game's files are not as they should be\n"); return false; }
    l.dirs = get(l.h[3], l.h[4]); l.hash = get(l.h[5], l.h[6]); l.files = get(l.h[7], l.h[8]); if (l.dirs.size() < 24 || l.hash.empty() || l.files.empty()) return false;
    if (l.h[7] < l.h[5] || l.h[7] < l.h[3] || l.h[7] + l.h[8] > l.h[9]) return false; const u32 data = l.h[9], room = 0x10000; // (for the names added)
    gMoved = room; l.h[9] += room; gOwnEnd = gRomfsSize + room; l.end = gOwnEnd; merge(l, gModFiles, 0); if (gExtents.empty() || l.files.size() > l.h[8] + room) return false;
    printf("mod: %d files instead of the game's, %d more\n", l.put, l.added); l.h[8] = (u32)l.files.size(); gListsEnd = l.h[9];
    std::vector<u8> all = get(0, data); if (all.empty()) return false; all.resize((size_t)gListsEnd); memcpy(&all[0], l.h, 40); memcpy(&all[l.h[3]], l.dirs.data(), l.dirs.size()); memcpy(&all[l.h[5]], l.hash.data(), l.hash.size()); memcpy(&all[l.h[7]], l.files.data(), l.files.size());
    gRomfsSize = l.end; gExtents.push_back({0, gListsEnd, std::move(all), -1}); return true;
}
bool modOverlay(int f, void* p, u32 n, u64 at, u32& got) {
    if (gExtents.empty() || at < gRomfs) return false; u64 a = at - gRomfs; { u64 b = std::max(a, gListsEnd), t = std::min(a + n, gOwnEnd); if (b < t) readFile(f, (u8*)p + (b - a), (u32)(t - b), gRomfs + b - gMoved); }
    for (const Extent& e : gExtents) { u64 b = std::max(a, e.at), t = std::min(a + n, e.at + e.size); if (b >= t) continue; u8* to = (u8*)p + (b - a); if (e.file < 0) memcpy(to, &e.mem[(size_t)(b - e.at)], (size_t)(t - b)); else readFile(e.file, to, (u32)(t - b), b - e.at); }
    got = n; return true;
}
