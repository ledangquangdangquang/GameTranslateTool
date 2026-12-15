// Unreal LocalizeTextData (.uasset/.uexp from `retoc to-legacy`) on real game files (nothing is written):
//   ltdtest <dir with DA_LocalizeTextData_*.uexp/.uasset>
// 1) every .uexp: ltd_build(ltd_parse(x)) == x byte for byte
// 2) one row's English text changed to Vietnamese: parses back with that text, all other rows unchanged,
//    and ltd_fix_header moves the two size fields by exactly the size difference
// g++ -std=c++17 -O2 -Isrc -o build/ltdtest.exe tests/ltdtest.cpp src/unreal.cpp src/bytes.cpp src/ttf.cpp src/csv.cpp src/formats.cpp ... (easier: link build/cm/libunitytl_core.a)
#include <algorithm>
#include <cstdio>
#include <cstring>

#include "../src/unreal.h"

static int fails = 0;
static void check(bool ok, const std::string& what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what.c_str());
    fails += !ok;
}

int main(int argc, char** argv) {
    if (argc < 2) {
        std::printf("usage: ltdtest <dir>\n");
        return 2;
    }
    std::error_code ec;
    int files = 0;
    for (auto it = fs::directory_iterator(fs::u8path(argv[1]), ec); !ec && it != fs::directory_iterator(); it.increment(ec)) {
        if (it->path().extension() != ".uexp") continue;
        std::string name = it->path().filename().string();
        Bytes b = read_file(it->path());
        LocalizeTextData d;
        if (!ltd_parse(b, d)) {
            check(false, name + " parses");
            continue;
        }
        files++;
        check(ltd_build(d) == b, name + " round-trip (" + std::to_string(d.rows.size()) + " rows)");
        if (files > 1 || d.rows.empty()) continue;

        size_t en = 1;
        while (en < d.langs.size() && d.langs[en] != "en") en++;
        LocalizeTextData e = d;
        e.rows[0].second[en] += " - Địa Ngục";  // forces UTF-16, so the size always changes
        Bytes nb = ltd_build(e);
        LocalizeTextData back;
        check(ltd_parse(nb, back) && back.rows.size() == d.rows.size() &&
                  back.rows[0].second[en] == e.rows[0].second[en],
              name + " edited row reads back");
        bool rest = true;
        for (size_t r = 1; r < d.rows.size(); r++) rest = rest && back.rows[r] == d.rows[r];
        check(rest, name + " other rows unchanged");

        fs::path ua = it->path();
        ua.replace_extension(".uasset");
        Bytes a = read_file(ua), a2 = a;
        check(ltd_fix_header(a2, b.size(), nb.size()), name + " header fields found");
        int64_t old1 = (int64_t)b.size() - 4, new1 = (int64_t)nb.size() - 4;
        size_t diffs = 0;
        for (size_t i = 0; i < a.size(); i++) diffs += a[i] != a2[i];
        Bytes probe(8);
        std::memcpy(probe.data(), &new1, 8);
        check(diffs > 0 && diffs <= 16 && std::search(a2.begin(), a2.end(), probe.begin(), probe.end()) != a2.end() &&
                  old1 != new1,
              name + " header sizes updated");
    }
    check(files > 0, "found LocalizeTextData files");
    std::printf("%s\n", fails ? "FAILED" : "ALL OK");
    return fails ? 1 : 0;
}
