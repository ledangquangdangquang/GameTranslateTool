// Checks gm_strg_apply on a real data.win (in memory, the file is not written):
//   no edits -> byte-identical; edited ids read back translated, every other string unchanged.
// usage: gmstrgtest <data.win>
// build (Windows): g++ -std=c++17 -O2 -Isrc tests/gmstrgtest.cpp build/cm/libunitytl_core.a -lwinhttp -lbcrypt -ldxgi -ldxguid -lwindowscodecs -lgdi32 -lole32 -loleaut32 -luuid -lz -o build/gmstrgtest.exe
#include <cstdio>

#include "../src/gamemaker.h"

int main(int argc, char** argv) {
    if (argc < 2) return std::printf("usage: gmstrgtest <data.win>\n"), 2;
    Bytes orig = read_file(fs::u8path(argv[1]));
    Bytes d = orig;
    gm_strg_apply(d, {});
    if (d != orig) return std::printf("FAIL: no-edit write is not byte-identical\n"), 1;

    auto before = gm_strg_read(d);
    auto en = gm_strg_english(before);
    std::map<uint32_t, std::string> tr;
    for (auto& kv : en) {
        tr[kv.first] = "Tiếng Việt " + std::to_string(kv.first) + " \r\n\t dài hơn bản gốc nhiều lắm nhé";
        if (tr.size() == 50) break;
    }
    int n = gm_strg_apply(d, tr);
    auto after = gm_strg_read(d);
    if (n != (int)tr.size() || after.size() != before.size()) return std::printf("FAIL: count %d\n", n), 1;
    for (size_t i = 0; i < before.size(); i++) {
        auto t = tr.find((uint32_t)i);
        const std::string& want = t != tr.end() ? t->second : before[i];
        if (after[i] != want) return std::printf("FAIL: string %zu\n", i), 1;
    }
    // original bytes (asset names point there) must be untouched
    // only FORM size, last chunk size and the repointed STRG entries may differ
    size_t words = 0;
    for (size_t i = 0; i + 4 <= orig.size(); i += 4)
        if (std::memcmp(&orig[i], &d[i], 4) != 0) words++;
    if (words > tr.size() + 2) return std::printf("FAIL: %zu words of the original changed\n", words), 1;
    std::printf("OK: %zu strings, %zu English, %d rewritten, %zu -> %zu bytes\n", before.size(), en.size(), n,
                orig.size(), d.size());
    return 0;
}
