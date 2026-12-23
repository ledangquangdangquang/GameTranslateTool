// Translates the lines of a flat {"key": "text"} JSON file that contain `filter` with the local model
// and checks every placeholder/tag survived (translation_ok):
//   tltest <file.json> <filter> [max] [port] [glossary.json]
// g++ -std=c++17 -O2 -Isrc -o build/tltest.exe tests/tltest.cpp src/translate.cpp src/json.cpp src/bytes.cpp -static -municode -lwinhttp
#ifdef _WIN32
#include <windows.h>
#endif

#include <cstdio>
#include <cstdlib>

#include "../src/bytes.h"
#include "../src/json.h"
#include "../src/translate.h"

static void say(const std::string& s) {
    std::string line = s + "\n";
#ifdef _WIN32
    DWORD w;
    WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), line.data(), (DWORD)line.size(), &w, nullptr);
#else
    fwrite(line.data(), 1, line.size(), stdout);
#endif
}

int main(int argc, char** argv) {
    if (argc < 3) {
        say("tltest <file.json> <filter> [max] [port] [glossary.json]");
        return 2;
    }
    std::string filter = argv[2];
    int max = argc > 3 ? atoi(argv[3]) : 20;
    EngineConfig eng;
    eng.kind = EngineConfig::Local;
    if (argc > 4) eng.port = atoi(argv[4]);
    Json j = Json::parse(read_text(argv[1]));
    Translator tr(argc > 5 ? Glossary::load_or_default(argv[5]) : Glossary{}, eng);
    int n = 0, ok = 0, fail = 0;
    for (auto& [k, v] : j.members()) {
        const std::string& en = v.str();
        if (en.find(filter) == std::string::npos) continue;
        if (n++ >= max) break;
        auto vi = tr.translate(en);
        if (!vi) {
            fail++;
            say("[" + k + "] KHONG DICH DUOC (" + tr.last_error() + ")\n  en: " + en);
            continue;
        }
        bool same = translation_ok(en, *vi);
        ok += same;
        say("[" + k + "] " + (same ? "ok" : "SAI TAG") + "\n  en: " + en + "\n  vi: " + *vi);
    }
    say("\n" + std::to_string(ok) + " ok, " + std::to_string(fail) + " khong dich duoc, " +
        std::to_string(n > max ? max : n) + " dong");
    return 0;
}
