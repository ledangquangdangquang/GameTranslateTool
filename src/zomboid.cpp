#include "zomboid.h"

#include <algorithm>
#include <cctype>
#include <climits>
#include <stdexcept>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <set>
#include <vector>

#include "gamemaker.h"  // gm_decode_texture, gm_encode_png
#ifdef _WIN32
#include <objbase.h>
#endif

namespace {

fs::path bak_of(fs::path p) { return p += ".bak"; }  // same as project.cpp's

using Log = std::function<void(const std::string&)>;

struct Glyph {
    int id = 0, x = 0, y = 0, w = 0, h = 0, xo = 0, yo = 0, adv = 0, page = 0;
};

// Glyph pixels (BGRA) placed in pen space: (x0, y0) = top-left pixel relative to the pen / line top.
struct Bmp {
    int x0 = 0, y0 = 0, w = 0, h = 0;
    std::vector<uint8_t> px;
    bool empty() const { return w <= 0 || h <= 0; }
    const uint8_t* at(int x, int y) const { return &px[((size_t)y * w + x) * 4]; }
};

int attr(const std::string& line, const char* key, int def = 0) {
    std::string k = std::string(" ") + key + "=";
    size_t p = line.find(k);
    return p == std::string::npos ? def : std::atoi(line.c_str() + p + k.size());
}

std::string attr_str(const std::string& line, const char* key) {
    std::string k = std::string(" ") + key + "=\"";
    size_t p = line.find(k);
    if (p == std::string::npos) return "";
    p += k.size();
    return line.substr(p, line.find('"', p) - p);
}

std::string set_attr(const std::string& line, const char* key, int v) {
    std::string k = std::string(" ") + key + "=";
    size_t p = line.find(k);
    if (p == std::string::npos) return line;
    p += k.size();
    size_t e = p;
    while (e < line.size() && (std::isdigit((unsigned char)line[e]) || line[e] == '-')) e++;
    return line.substr(0, p) + std::to_string(v) + line.substr(e);
}

bool starts(const std::string& s, const char* p) { return s.rfind(p, 0) == 0; }

// visible (alpha) part of b, keeping only rows above pen-space y `below`
Bmp ink(const Bmp& b, int below = INT_MAX) {
    int x0 = b.w, y0 = b.h, x1 = -1, y1 = -1;
    for (int y = 0; y < b.h && b.y0 + y < below; y++)
        for (int x = 0; x < b.w; x++)
            if (b.at(x, y)[3] > 16) {
                x0 = std::min(x0, x), x1 = std::max(x1, x);
                y0 = std::min(y0, y), y1 = std::max(y1, y);
            }
    Bmp o;
    if (x1 < 0) return o;
    o.x0 = b.x0 + x0, o.y0 = b.y0 + y0, o.w = x1 - x0 + 1, o.h = y1 - y0 + 1;
    o.px.resize((size_t)o.w * o.h * 4);
    for (int y = 0; y < o.h; y++) std::copy_n(b.at(x0, y0 + y), (size_t)o.w * 4, &o.px[(size_t)y * o.w * 4]);
    return o;
}

// union (per-channel max) of two pieces on a canvas of the page's empty colour
Bmp merge(const Bmp& a, const Bmp& b, const uint8_t fill[4]) {
    Bmp o;
    o.x0 = std::min(a.x0, b.x0), o.y0 = std::min(a.y0, b.y0);
    o.w = std::max(a.x0 + a.w, b.x0 + b.w) - o.x0, o.h = std::max(a.y0 + a.h, b.y0 + b.h) - o.y0;
    o.px.resize((size_t)o.w * o.h * 4);
    for (size_t i = 0; i < o.px.size(); i++) o.px[i] = fill[i & 3];
    for (const Bmp* s : {&a, &b})
        for (int y = 0; y < s->h; y++)
            for (int x = 0; x < s->w; x++) {
                uint8_t* d = &o.px[((size_t)(s->y0 - o.y0 + y) * o.w + (s->x0 - o.x0 + x)) * 4];
                const uint8_t* p = s->at(x, y);
                for (int c = 0; c < 4; c++) d[c] = std::max(d[c], p[c]);
            }
    return o;
}

struct Font {
    struct Page {
        bool loaded = false;
        int w = 0, h = 0;
        std::vector<uint8_t> px;
    };
    fs::path dir;
    std::string stem;
    int lineH = 0, base = 0, scaleW = 0, scaleH = 0;
    uint8_t fill[4] = {0, 0, 0, 0};
    std::vector<std::string> pageFiles;
    std::vector<Page> pages;
    std::map<int, Glyph> glyphs;

    Page* page(int i) {
        if (i < 0 || i >= (int)pages.size()) return nullptr;
        Page& p = pages[i];
        if (!p.loaded) {
            p.loaded = true;
            std::error_code ec;
            fs::path f = dir / u8path(pageFiles[i]);
            // zomboidDialogue.fnt names "zomboidDialogue.bmfc_0.png"; the file shipped is zomboidDialogue_0.png
            if (pageFiles[i].empty() || !fs::exists(f, ec)) f = dir / u8path(stem + "_" + std::to_string(i) + ".png");
            if (fs::exists(f, ec)) {
                Bytes d = read_file(f);
                if (!gm_decode_texture(d.data(), d.size(), p.w, p.h, p.px)) p.px.clear();
            }
        }
        return p.px.empty() ? nullptr : &p;
    }

    Bmp bmp(int id) {  // the glyph's visible pixels in pen space; empty if missing
        auto it = glyphs.find(id);
        if (it == glyphs.end()) return {};
        const Glyph& g = it->second;
        Page* p = page(g.page);
        if (!p || g.w <= 0 || g.h <= 0 || g.x < 0 || g.y < 0 || g.x + g.w > p->w || g.y + g.h > p->h) return {};
        Bmp b;
        b.x0 = g.xo, b.y0 = g.yo, b.w = g.w, b.h = g.h;
        b.px.resize((size_t)g.w * g.h * 4);
        for (int y = 0; y < g.h; y++)
            std::copy_n(&p->px[((size_t)(g.y + y) * p->w + g.x) * 4], (size_t)g.w * 4, &b.px[(size_t)y * g.w * 4]);
        return ink(b);
    }
};

// G grave, A acute, T tilde, H hook above, D dot below
struct Recipe {
    char32_t cp, base;
    char mark;
};

std::vector<Recipe> recipes() {
    std::vector<Recipe> r;
    // Latin-1 / Extended-A letters of the alphabet a font may lack (upper case; lower case follows)
    static const Recipe extra[] = {{0xC0, 'A', 'G'}, {0xC1, 'A', 'A'}, {0xC3, 'A', 'T'}, {0xC8, 'E', 'G'},
                                   {0xC9, 'E', 'A'}, {0xCC, 'I', 'G'}, {0xCD, 'I', 'A'}, {0xD2, 'O', 'G'},
                                   {0xD3, 'O', 'A'}, {0xD5, 'O', 'T'}, {0xD9, 'U', 'G'}, {0xDA, 'U', 'A'},
                                   {0xDD, 'Y', 'A'}, {0x128, 'I', 'T'}, {0x168, 'U', 'T'}};
    for (auto& e : extra) {
        r.push_back(e);
        r.push_back({(char32_t)(e.cp + (e.cp < 0x100 ? 0x20 : 1)), (char32_t)(e.base + 0x20), e.mark});
    }
    // U+1EA0..U+1EF9: (upper, lower) pairs, base letters in this order with these marks
    static const struct {
        char32_t up, lo;
        const char* marks;
    } runs[] = {{'A', 'a', "DH"},         {0xC2, 0xE2, "AGHTD"},   {0x102, 0x103, "AGHTD"}, {'E', 'e', "DHT"},
                {0xCA, 0xEA, "AGHTD"},    {'I', 'i', "HD"},        {'O', 'o', "DH"},        {0xD4, 0xF4, "AGHTD"},
                {0x1A0, 0x1A1, "AGHTD"}, {'U', 'u', "DH"},        {0x1AF, 0x1B0, "AGHTD"}, {'Y', 'y', "GDHT"}};
    char32_t cp = 0x1EA0;
    for (auto& run : runs)
        for (const char* m = run.marks; *m; m++) {
            r.push_back({cp++, run.up, *m});
            r.push_back({cp++, run.lo, *m});
        }
    return r;  // cp ends at 0x1EFA
}

// the mark centred over ơ/ư is centred over plain o/u (the horn sticks out to the right)
char32_t ref_of(char32_t c) {
    return c == 0x1A0 ? 'O' : c == 0x1A1 ? 'o' : c == 0x1AF ? 'U' : c == 0x1B0 ? 'u' : c;
}

struct Mark {
    bool done = false;
    Bmp px;
    int gap = 1;  // above: px bottom -> letter top; below: baseline (or letter bottom) -> px top
};

Mark& get_mark(Font& f, char m, std::map<char, Mark>& cache) {
    Mark& k = cache[m];
    if (k.done) return k;
    k.done = true;
    int comb = m == 'G' ? 0x300 : m == 'A' ? 0x301 : m == 'T' ? 0x303 : m == 'H' ? 0x309 : 0x323;
    k.px = f.bmp(comb);
    if (m == 'D') {
        if (!k.px.empty()) k.gap = k.px.y0 - f.base;
        else k.px = f.bmp('.'), k.gap = f.lineH / 16;
        k.gap = std::clamp(k.gap, 1, std::max(1, f.lineH / 6));
        return k;
    }
    Bmp a = f.bmp('a');
    if (a.empty()) {
        k.px = {};
        return k;
    }
    if (k.px.empty()) {  // no combining mark: cut the accent off à / á / ã
        int pre = m == 'G' ? 0xE0 : m == 'A' ? 0xE1 : m == 'T' ? 0xE3 : 0;
        if (pre) k.px = ink(f.bmp(pre), a.y0);
    }
    if (!k.px.empty()) k.gap = std::clamp(a.y0 - (k.px.y0 + k.px.h), 1, std::max(1, f.lineH / 8));
    return k;
}

bool compose(Font& f, const Recipe& rc, std::map<char, Mark>& marks, Bmp& out, int& adv) {
    char32_t base = rc.base == 'i' && rc.mark != 'D' ? 0x131 : rc.base;  // ỉ ì í ĩ sit on dotless ı
    auto g = f.glyphs.find((int)base);
    if (g == f.glyphs.end()) return false;
    Bmp b = f.bmp((int)base);
    char32_t refc = ref_of(base);
    Bmp r = refc == base ? b : f.bmp((int)refc);
    const Mark& m = get_mark(f, rc.mark, marks);
    if (b.empty() || r.empty() || m.px.empty()) return false;
    Bmp mk = m.px;
    mk.x0 = (int)std::lround(r.x0 + r.w / 2.0 - mk.w / 2.0);
    mk.y0 = rc.mark == 'D' ? std::max(b.y0 + b.h, f.base) + m.gap : b.y0 - m.gap - mk.h;
    out = merge(b, mk, f.fill);
    adv = g->second.adv;
    return true;
}

std::vector<std::string> split_lines(const std::string& text, std::string& eol) {
    std::vector<std::string> lines;
    eol = text.find("\r\n") != std::string::npos ? "\r\n" : "\n";
    size_t p = 0;
    while (p < text.size()) {
        size_t e = text.find('\n', p);
        if (e == std::string::npos) e = text.size();
        std::string l = text.substr(p, e - p);
        if (!l.empty() && l.back() == '\r') l.pop_back();
        lines.push_back(l);
        p = e + 1;
    }
    return lines;
}

std::set<std::string> page_files(const std::string& text) {
    std::set<std::string> out;
    std::string eol;
    for (auto& l : split_lines(text, eol))
        if (starts(l, "page ")) out.insert(attr_str(l, "file"));
    return out;
}

// letters added; -1 = not a font to touch (non-unicode / SDF / no Latin)
int patch_font(const fs::path& fnt, int& skipped) {
    std::error_code ec;
    fs::path bak = bak_of(fnt);
    std::string eol;
    auto lines = split_lines(read_text(fs::exists(bak, ec) ? bak : fnt), eol);
    Font f;
    f.dir = fnt.parent_path();
    f.stem = pathstr(fnt.stem());
    int unicode = 0, commonLine = -1, charsLine = -1, lastPage = -1, lastChar = -1;
    for (int i = 0; i < (int)lines.size(); i++) {
        const std::string& l = lines[i];
        if (starts(l, "info ")) unicode = attr(l, "unicode");
        else if (starts(l, "common ")) {
            commonLine = i;
            f.lineH = attr(l, "lineHeight"), f.base = attr(l, "base");
            f.scaleW = attr(l, "scaleW"), f.scaleH = attr(l, "scaleH");
            // channel value 4 = "one": an empty pixel there is 255, not 0
            uint8_t rgb = attr(l, "redChnl") == 4 ? 255 : 0;
            f.fill[0] = f.fill[1] = f.fill[2] = rgb;
            f.fill[3] = attr(l, "alphaChnl") == 4 ? 255 : 0;
        } else if (starts(l, "page ")) {
            int id = attr(l, "id");
            if (id < 0 || id > 255) return -1;
            if ((int)f.pageFiles.size() <= id) f.pageFiles.resize(id + 1), f.pages.resize(id + 1);
            f.pageFiles[id] = attr_str(l, "file");
            lastPage = i;
        } else if (starts(l, "chars ")) charsLine = i;
        else if (starts(l, "char ")) {
            Glyph g;
            g.id = attr(l, "id"), g.x = attr(l, "x"), g.y = attr(l, "y"), g.w = attr(l, "width"), g.h = attr(l, "height");
            g.xo = attr(l, "xoffset"), g.yo = attr(l, "yoffset"), g.adv = attr(l, "xadvance"), g.page = attr(l, "page");
            f.glyphs[g.id] = g;
            lastChar = i;
        }
    }
    if (!unicode || commonLine < 0 || lastPage < 0 || lastChar < 0 || f.scaleW <= 0 || f.scaleH <= 0 ||
        !f.glyphs.count('a'))
        return -1;

    std::vector<std::pair<Glyph, Bmp>> made;
    std::map<char, Mark> marks;
    for (auto& rc : recipes()) {
        if (f.glyphs.count((int)rc.cp)) continue;
        Glyph g;
        Bmp b;
        if (!compose(f, rc, marks, b, g.adv) || b.w + 1 > f.scaleW || b.h + 1 > f.scaleH) {
            skipped++;
            continue;
        }
        g.id = (int)rc.cp, g.xo = b.x0, g.yo = b.y0, g.w = b.w, g.h = b.h;
        made.push_back({g, std::move(b)});
    }
    if (made.empty()) return 0;

    // shelf-pack onto new pages the size of the font's own
    const int W = f.scaleW, H = f.scaleH, first = (int)f.pageFiles.size();
    std::vector<std::vector<uint8_t>> pages;
    int px = 0, py = 0, rowH = 0;
    for (auto& [g, b] : made) {
        if (px + b.w + 1 > W) px = 0, py += rowH, rowH = 0;
        if (pages.empty() || py + b.h + 1 > H) {
            pages.emplace_back((size_t)W * H * 4);
            for (size_t i = 0; i < pages.back().size(); i++) pages.back()[i] = f.fill[i & 3];
            px = py = rowH = 0;
        }
        auto& pg = pages.back();
        for (int y = 0; y < b.h; y++) std::copy_n(b.at(0, y), (size_t)b.w * 4, &pg[((size_t)(py + y) * W + px) * 4]);
        g.x = px, g.y = py, g.page = first + (int)pages.size() - 1;
        px += b.w + 1;
        rowH = std::max(rowH, b.h + 1);
    }

    std::vector<std::string> pageLines, charLines;
    for (size_t i = 0; i < pages.size(); i++) {
        int id = first + (int)i;
        std::string name = f.stem + "_" + std::to_string(id) + ".png";  // the game's own page naming
        Bytes png;
        if (!gm_encode_png(pages[i], W, H, png)) throw std::runtime_error("khong ma hoa duoc PNG");
        write_file(f.dir / u8path(name), png);
        pageLines.push_back("page id=" + std::to_string(id) + " file=\"" + name + "\"");
    }
    char buf[256];
    for (auto& [g, b] : made) {
        std::snprintf(buf, sizeof buf,
                      "char id=%-4d x=%-5d y=%-5d width=%-5d height=%-5d xoffset=%-5d yoffset=%-5d xadvance=%-5d page=%-2d chnl=15",
                      g.id, g.x, g.y, g.w, g.h, g.xo, g.yo, g.adv, g.page);
        charLines.push_back(buf);
    }
    lines[commonLine] = set_attr(lines[commonLine], "pages", first + (int)pages.size());
    if (charsLine >= 0) lines[charsLine] = set_attr(lines[charsLine], "count", (int)(f.glyphs.size() + made.size()));
    lines.insert(lines.begin() + lastChar + 1, charLines.begin(), charLines.end());  // after the pages: indexes stay
    lines.insert(lines.begin() + lastPage + 1, pageLines.begin(), pageLines.end());
    std::string out;
    for (auto& l : lines) out += l + eol;
    if (!fs::exists(bak, ec)) fs::copy_file(fnt, bak);
    write_file(fnt, out);
    return (int)made.size();
}

std::vector<fs::path> font_files(const fs::path& dir) {
    std::vector<fs::path> out;
    std::error_code ec;
    for (auto it = fs::directory_iterator(dir, ec); !ec && it != fs::directory_iterator(); it.increment(ec)) {
        std::string n = pathstr(it->path().filename());
        // fonts of the other languages (zomboidSmallChinese, zomboidMenuCN, ...) are never shown with English
        bool other = false;
        for (const char* w : {"Chinese", "Japanese", "Korean", "Cyrillic", "Russian", "Thai", "CN"})
            other |= n.find(w) != std::string::npos;
        if (!other && it->is_regular_file(ec) && it->path().extension() == ".fnt") out.push_back(it->path());
    }
    for (auto it = fs::recursive_directory_iterator(dir / "EN", ec); !ec && it != fs::recursive_directory_iterator();
         it.increment(ec))
        if (it->is_regular_file(ec) && it->path().extension() == ".fnt") out.push_back(it->path());
    std::sort(out.begin(), out.end());
    return out;
}

}  // namespace

int pz_patch_fonts(const fs::path& dir, const Log& log) {
#ifdef _WIN32
    struct Com {  // WIC needs COM on this (worker) thread
        HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        ~Com() { if (SUCCEEDED(hr)) CoUninitialize(); }
    } com;
#endif
    int fonts = 0, letters = 0;
    for (auto& fnt : font_files(dir)) {
        std::string name = pathstr(fs::relative(fnt, dir));
        try {
            int skipped = 0, n = patch_font(fnt, skipped);
            if (n > 0) {
                fonts++, letters += n;
                log("  font " + name + ": +" + std::to_string(n) + " chu" +
                    (skipped ? " (" + std::to_string(skipped) + " chu khong ghep duoc - font thieu chu goc/dau)" : ""));
            }
        } catch (const std::exception& ex) {
            log("  ! font " + name + ": " + ex.what());
        }
    }
    log(fonts ? "Da them chu tieng Viet vao " + std::to_string(fonts) + " font bitmap (" + std::to_string(letters) + " chu)."
              : "Font bitmap da du chu tieng Viet.");
    return fonts;
}

int pz_restore_fonts(const fs::path& dir, const Log& log) {
    int n = 0;
    std::error_code ec;
    std::vector<fs::path> baks;
    for (auto it = fs::recursive_directory_iterator(dir, ec); !ec && it != fs::recursive_directory_iterator(); it.increment(ec))
        if (it->path().extension() == ".bak" && it->path().stem().extension() == ".fnt") baks.push_back(it->path());
    for (auto& bak : baks) {
        fs::path fnt = bak.parent_path() / bak.stem();
        std::error_code e2;
        if (fs::exists(fnt, e2)) {
            auto orig = page_files(read_text(bak));
            for (auto& p : page_files(read_text(fnt)))
                if (!p.empty() && !orig.count(p)) fs::remove(fnt.parent_path() / u8path(p), e2);
        }
        try {
            write_file(fnt, read_file(bak));  // not copy_file(overwrite_existing): broken in some MinGW builds
            n++;
        } catch (const std::exception& ex) {
            log("  ! khong khoi phuc duoc " + pathstr(fnt) + ": " + ex.what());
        }
    }
    if (n) log("  khoi phuc " + std::to_string(n) + " font .fnt (xoa trang chu tieng Viet da them)");
    return n;
}
