// Compiled GDScript text tables + embedded .pck on a real game (nothing in the game folder is written):
//   gdctest <game.exe|game.pck> <scratch dir>
// 1) every .gdc this reader handles: gdc_rewrite with no changes == the original token buffer, stored plain
// 2) a text table with every value changed reads back changed, keys and order unchanged
// 3) pck_write of that table (embedded pack: trailer moved): reloads, table reads back, other files unchanged
// g++ -std=c++17 -O2 -Isrc -Ithird_party/zstd -o build/gdctest.exe tests/gdctest.cpp src/godot.cpp src/bytes.cpp build/zstddeclib.o -static -municode -lbcrypt -lz
#include <cstdio>

#include "../src/godot.h"
#include "zstd.h"

static int fails = 0;
static void check(bool ok, const std::string& what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what.c_str());
    fails += !ok;
}

static Bytes plain_of(const Bytes& g) {  // header with size 0 + decompressed body
    uint32_t n = g[8] | g[9] << 8 | g[10] << 16 | (uint32_t)g[11] << 24;
    Bytes out(g.begin(), g.begin() + 12);
    out[8] = out[9] = out[10] = out[11] = 0;
    if (!n) return Bytes(g.begin(), g.end());
    Bytes body(n);
    ZSTD_decompress(body.data(), n, g.data() + 12, g.size() - 12);
    out.insert(out.end(), body.begin(), body.end());
    return out;
}

#ifdef _WIN32
int wmain(int argc, wchar_t** argv) {
#else
int main(int argc, char** argv) {
#endif
    if (argc < 3) {
        std::printf("gdctest <game.exe|game.pck> <scratch dir>\n");
        return 2;
    }
    fs::path in = argv[1], out = fs::path(argv[2]) / ("gdctest_out" + in.extension().string());
    Pck pck = Pck::load(in);
    std::printf("Godot %u.%u.%u, pack v%u, %zu files, embedded=%d\n", pck.major, pck.minor, pck.patch, pck.version,
                pck.files.size(), (int)pck.embedded);
    int read = 0, same = 0;
    const PckFile* table = nullptr;
    GdcPairs pairs;
    for (auto& f : pck.files) {
        if (f.path.size() < 4 || f.path.compare(f.path.size() - 4, 4, ".gdc") != 0) continue;
        Bytes g = pck.read(in, f);
        GdcPairs p;
        if (!gdc_string_pairs(g, p)) continue;
        read++;
        int n = 0;
        same += gdc_rewrite(g, {}, {}, n) == plain_of(g) && n == 0;
        if (!table && p.size() >= 20) table = &f, pairs = p;
    }
    check(read > 0 && same == read, "round trip " + std::to_string(same) + "/" + std::to_string(read) + " .gdc");
    if (!table) return check(false, "no text table"), 1;
    std::map<std::string, std::string> tr;
    for (auto& [k, v] : pairs) tr[k] = "VI " + k;
    int n = 0;
    Bytes changed = gdc_rewrite(pck.read(in, *table), tr, {}, n);
    GdcPairs back;
    bool ok = gdc_string_pairs(changed, back) && back.size() == pairs.size();
    for (size_t i = 0; ok && i < back.size(); i++) ok = back[i].first == pairs[i].first && back[i].second == "VI " + pairs[i].first;
    check(ok && n > 0, table->path + ": " + std::to_string(n) + " values changed, keys kept");

    pck_write(in, pck, {{table->path, changed}}, out);
    Pck p2 = Pck::load(out);
    const PckFile* t2 = p2.find(table->path);
    check(p2.embedded == pck.embedded && t2 && p2.read(out, *t2) == changed, "pck_write: table reads back");
    int diff = 0;
    for (auto& f : pck.files) {
        if (&f == table || (f.flags & 2)) continue;
        const PckFile* g = p2.find(f.path);
        if (!g || g->size != f.size || std::memcmp(g->md5, f.md5, 16) != 0) diff++;
    }
    check(diff == 0, "pck_write: other entries unchanged");
    std::error_code ec;
    fs::remove(out, ec);
    return fails ? 1 : 0;
}
