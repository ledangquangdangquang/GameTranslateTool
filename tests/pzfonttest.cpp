// Project Zomboid bitmap fonts: patch a COPY of media/fonts, draw a Vietnamese line with each patched
// font into out.png for a visual check, then restore and confirm every .fnt is byte-identical again.
//   pzfonttest <copy of media/fonts> <out.png>
//   g++ -std=c++17 -Isrc tests/pzfonttest.cpp build/cm/libunitytl_core.a -static -lz -lwindowscodecs -lole32 -lgdi32 -luuid -lbcrypt -lwinhttp -o build/pzfonttest.exe
#include <cassert>
#include <cstdio>
#include <map>

#include "gamemaker.h"
#include "zomboid.h"
#ifdef _WIN32
#include <objbase.h>
#endif

static int attr(const std::string& l, const char* k) {
    std::string key = std::string(" ") + k + "=";
    size_t p = l.find(key);
    return p == std::string::npos ? 0 : std::atoi(l.c_str() + p + key.size());
}

int main(int argc, char** argv) {
    if (argc < 3) return std::printf("pzfonttest <fonts dir copy> <out.png>\n"), 2;
#ifdef _WIN32
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
#endif
    fs::path dir = u8path(argv[1]);
    std::map<fs::path, std::string> before;
    for (auto& e : fs::recursive_directory_iterator(dir))
        if (e.path().extension() == ".fnt") before[e.path()] = read_text(e.path());
    auto log = [](const std::string& s) { std::printf("%s\n", s.c_str()); };
    int n = pz_patch_fonts(dir, log);
    assert(n > 0);

    // draw "Tiếng Việt ..." with every patched font, one row each
    std::u32string text = utf8_to_u32("Tiếng Việt: Ở đây ạ ả ấ ầ ẩ ẫ ậ ắ ằ ẳ ẵ ặ ẹ ẻ ẽ ế ề ể ễ ệ ỉ ị ọ ỏ ố ồ ổ ỗ ộ ớ ờ ở ỡ ợ ụ ủ ứ ừ ử ữ ự ỳ ỵ ỷ ỹ ĩ ũ ẤẦỰỸ");
    const int W = 1800, H = 3600;
    std::vector<uint8_t> img((size_t)W * H * 4, 40);
    for (size_t i = 3; i < img.size(); i += 4) img[i] = 255;
    int penY = 10;
    for (auto& [path, orig] : before) {
        std::string t = read_text(path);
        if (t == orig) continue;
        std::map<int, std::string> chars;
        std::map<int, std::vector<uint8_t>> pages;
        std::map<int, std::pair<int, int>> sizes;
        int lineH = 20;
        size_t p = 0;
        while (p < t.size()) {
            size_t e = t.find('\n', p);
            std::string l = t.substr(p, e - p);
            p = e == std::string::npos ? t.size() : e + 1;
            if (l.rfind("common ", 0) == 0) lineH = attr(l, "lineHeight");
            if (l.rfind("char ", 0) == 0) chars[attr(l, "id")] = l;
            if (l.rfind("page ", 0) == 0) {
                size_t a = l.find("file=\"") + 6;
                fs::path f = path.parent_path() / l.substr(a, l.find('"', a) - a);
                if (!fs::exists(f)) f = path.parent_path() / (path.stem().string() + "_" + std::to_string(attr(l, "id")) + ".png");
                Bytes d = read_file(f);
                int w, h;
                std::vector<uint8_t> px;
                if (gm_decode_texture(d.data(), d.size(), w, h, px)) pages[attr(l, "id")] = px, sizes[attr(l, "id")] = {w, h};
            }
        }
        if (penY + lineH * 2 > H) break;
        int penX = 10;
        for (char32_t c : text) {
            auto it = chars.find((int)c);
            if (it == chars.end()) { penX += lineH / 3; continue; }
            const std::string& l = it->second;
            int pg = attr(l, "page");
            if (!pages.count(pg)) continue;
            auto& px = pages[pg];
            int pw = sizes[pg].first;
            for (int y = 0; y < attr(l, "height"); y++)
                for (int x = 0; x < attr(l, "width"); x++) {
                    int dx = penX + attr(l, "xoffset") + x, dy = penY + lineH / 2 + attr(l, "yoffset") + y;
                    if (dx < 0 || dy < 0 || dx >= W || dy >= H) continue;
                    uint8_t a = px[((size_t)(attr(l, "y") + y) * pw + attr(l, "x") + x) * 4 + 3];
                    uint8_t* d = &img[((size_t)dy * W + dx) * 4];
                    for (int k = 0; k < 3; k++) d[k] = (uint8_t)std::max<int>(d[k], a);
                }
            penX += attr(l, "xadvance");
        }
        penY += lineH * 2;
    }
    Bytes png;
    std::vector<uint8_t> crop(img.begin(), img.begin() + (size_t)W * std::min(H, penY + 10) * 4);
    gm_encode_png(crop, W, std::min(H, penY + 10), png);
    write_file(u8path(argv[2]), png);

    pz_restore_fonts(dir, log);
    for (auto& [path, orig] : before) assert(read_text(path) == orig);
    std::printf("pzfonttest OK (%d fonts)\n", n);
}
