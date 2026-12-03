#ifndef _WIN32
#include "fontsys.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <map>
#include <mutex>
#include <vector>

#include "stb_truetype.h"

namespace fontsys {
namespace {

struct FaceRef {
    fs::path path;
    int index = 0;
    bool bold = false;
    bool italic = false;
    std::string family;  // original-case family name
};

struct Index {
    // family name (lowercased) -> candidate faces
    std::map<std::string, std::vector<FaceRef>> byFamily;
    bool built = false;
};

std::string lower(std::string s) {
    for (auto& c : s) c = (char)std::tolower((unsigned char)c);
    return s;
}

// Read a TTF/OTF name-table string (platform-independent; stb handles encodings).
std::string name_string(const stbtt_fontinfo& info, int nameId) {
    int len = 0;
    // Prefer Windows/Unicode (platformID 3), then Mac (1).
    const char* s = stbtt_GetFontNameString(&info, &len, STBTT_PLATFORM_ID_MICROSOFT,
                                            STBTT_MS_EID_UNICODE_BMP, 0x409, nameId);
    if (s && len > 0) {  // UTF-16BE -> ASCII-ish (family names are Latin)
        std::string out;
        for (int i = 1; i < len; i += 2) out.push_back(s[i]);
        return out;
    }
    s = stbtt_GetFontNameString(&info, &len, STBTT_PLATFORM_ID_MAC, 0, 0, nameId);
    if (s && len > 0) return std::string(s, len);
    return "";
}

void add_file(Index& idx, const fs::path& p) {
    FILE* f = fopen(p.c_str(), "rb");
    if (!f) return;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (n <= 0) { fclose(f); return; }
    std::vector<unsigned char> buf((size_t)n);
    if (fread(buf.data(), 1, (size_t)n, f) != (size_t)n) { fclose(f); return; }
    fclose(f);

    for (int face = 0;; face++) {
        int off = stbtt_GetFontOffsetForIndex(buf.data(), face);
        if (off < 0) break;
        stbtt_fontinfo info;
        if (!stbtt_InitFont(&info, buf.data(), off)) break;
        std::string fam = name_string(info, 1);   // family
        std::string sub = lower(name_string(info, 2));  // subfamily (Regular/Bold/Italic...)
        if (!fam.empty()) {
            FaceRef r;
            r.path = p;
            r.index = face;
            r.family = fam;
            r.bold = sub.find("bold") != std::string::npos;
            r.italic = sub.find("italic") != std::string::npos || sub.find("oblique") != std::string::npos;
            idx.byFamily[lower(fam)].push_back(r);
        }
        if (face > 64) break;  // safety
    }
}

void scan_dir(Index& idx, const fs::path& dir) {
    std::error_code ec;
    if (!fs::is_directory(dir, ec)) return;
    for (auto it = fs::recursive_directory_iterator(dir, fs::directory_options::skip_permission_denied, ec);
         it != fs::recursive_directory_iterator(); it.increment(ec)) {
        if (ec) { ec.clear(); continue; }
        if (!it->is_regular_file(ec)) continue;
        std::string ext = lower(it->path().extension().string());
        if (ext == ".ttf" || ext == ".otf" || ext == ".ttc" || ext == ".otc") add_file(idx, it->path());
    }
}

Index& index() {
    static Index idx;
    static std::mutex m;
    std::lock_guard<std::mutex> lk(m);
    if (!idx.built) {
        idx.built = true;
        const char* home = getenv("HOME");
        std::vector<fs::path> dirs = {"/usr/share/fonts", "/usr/local/share/fonts"};
        if (home) {
            dirs.push_back(fs::path(home) / ".fonts");
            dirs.push_back(fs::path(home) / ".local" / "share" / "fonts");
        }
        const char* xdg = getenv("XDG_DATA_HOME");
        if (xdg && *xdg) dirs.push_back(fs::path(xdg) / "fonts");
        for (auto& d : dirs) scan_dir(idx, d);
    }
    return idx;
}

// Known Windows families -> whether they are serif (for choosing a fallback).
bool looks_serif(const std::string& famLower) {
    for (const char* s : {"times", "cambria", "constantia", "georgia", "serif", "roman",
                          "garamond", "minion", "book"})
        if (famLower.find(s) != std::string::npos) return true;
    return false;
}

// Ordered fallback families, by preference, that ship Vietnamese coverage on most Linux boxes.
const std::vector<std::string>& serif_fallbacks() {
    static std::vector<std::string> v = {"dejavu serif", "liberation serif", "noto serif",
                                         "gentium plus", "gentium", "freeserif", "times new roman"};
    return v;
}
const std::vector<std::string>& sans_fallbacks() {
    static std::vector<std::string> v = {"dejavu sans", "liberation sans", "noto sans", "ubuntu",
                                         "freesans", "arial"};
    return v;
}

const FaceRef* pick(const std::vector<FaceRef>& faces, bool bold, bool italic) {
    const FaceRef* best = nullptr;
    int bestScore = -1;
    for (auto& r : faces) {
        int score = (r.bold == bold ? 2 : 0) + (r.italic == italic ? 1 : 0);
        if (score > bestScore) { bestScore = score; best = &r; }
    }
    return best;
}

}  // namespace

bool find_font(const std::string& family, bool bold, bool italic, fs::path& outPath, int& outIndex,
               std::string* actualFamily) {
    Index& idx = index();
    std::string key = lower(family);

    auto tryKey = [&](const std::string& k) -> bool {
        auto it = idx.byFamily.find(k);
        if (it == idx.byFamily.end() || it->second.empty()) return false;
        const FaceRef* r = pick(it->second, bold, italic);
        if (!r) return false;
        outPath = r->path;
        outIndex = r->index;
        if (actualFamily) *actualFamily = r->family;
        return true;
    };

    if (tryKey(key)) return true;

    const auto& fallbacks = looks_serif(key) ? serif_fallbacks() : sans_fallbacks();
    for (auto& f : fallbacks)
        if (tryKey(f)) return true;
    // last resort: the other category
    for (auto& f : (looks_serif(key) ? sans_fallbacks() : serif_fallbacks()))
        if (tryKey(f)) return true;
    // truly last resort: anything at all
    if (!idx.byFamily.empty()) {
        const auto& any = idx.byFamily.begin()->second;
        if (!any.empty()) {
            outPath = any[0].path;
            outIndex = any[0].index;
            if (actualFamily) *actualFamily = any[0].family;
            return true;
        }
    }
    return false;
}

}  // namespace fontsys
#endif
