// How many programs a list of recipes comes to: texts frame.bin list.txt > the list with one line for each
#include "../src/render.h"
#include "replay.h"
#include <map>
int devTexture(int, int, int, int, const u32* const*) { return 0; } int devAlpha(int, int, int, int, const u8*, bool) { return 0; } void devDrop(int) {} int devFog(int, const float*) { return 0; } void devDraw(const Draw&) {}
int main(int, char** v) { renderTouched(0, ~0u); replay(v[1]); FILE* f = fopen(v[2], "r"); char b[1024]; std::map<std::string, std::string> m; Recipe q; int n = 0; while (fgets(b, 1024, f)) if (recipeRead(b, q)) { n++; m.emplace(recipeText(q), recipeLine(q)); }
    int vs = 0; size_t big = 0; for (auto& x : m) { puts(x.second.c_str()); vs += x.second[0] == 'v'; big = std::max(big, x.first.size()); } fprintf(stderr, "%d recipes, %zu programs, %d of vertices, the longest %zu\n", n, m.size(), vs, big); }
