#include "godot.h"

#include <zlib.h>

#include <algorithm>
#include <cstdio>

#include "platform.h"
#include "zstd.h"

using plat::fseek64;
using plat::ftell64;

namespace {

const uint32_t kMagic = 0x43504447;  // "GDPC"
const uint32_t kDirEncrypted = 1, kSparseBundle = 4;
const uint32_t kFileEncrypted = 1;

struct File {
    FILE* f = nullptr;
    fs::path p;
    File(const fs::path& path, const char* mode) : p(path) {
        f = plat::fopen_path(path, mode);
        if (!f) throw std::runtime_error("khong mo duoc file: " + pathstr(path));
    }
    ~File() { if (f) fclose(f); }
    void seek(uint64_t at) { fseek64(f, (long long)at, SEEK_SET); }
    uint64_t tell() { return (uint64_t)ftell64(f); }
    uint64_t size() {
        uint64_t at = tell();
        fseek64(f, 0, SEEK_END);
        uint64_t n = tell();
        seek(at);
        return n;
    }
    void get(void* dst, size_t n) {
        if (fread(dst, 1, n, f) != n) throw ParseError("doc vuot qua cuoi file .pck");
    }
    void put(const void* src, size_t n) {
        if (n && fwrite(src, 1, n, f) != n) throw std::runtime_error("ghi file loi (het dung luong?): " + pathstr(p));
    }
    uint32_t u32() { uint8_t b[4]; get(b, 4); return b[0] | b[1] << 8 | b[2] << 16 | (uint32_t)b[3] << 24; }
    uint64_t u64() { uint64_t lo = u32(); return lo | (uint64_t)u32() << 32; }
    void put_u32(uint32_t v) {
        uint8_t b[4];
        for (int i = 0; i < 4; i++) b[i] = (uint8_t)(v >> (8 * i));
        put(b, 4);
    }
    void put_u64(uint64_t v) {
        uint8_t b[8];
        for (int i = 0; i < 8; i++) b[i] = (uint8_t)(v >> (8 * i));
        put(b, 8);
    }
};

// Pack embedded in an executable: the file ends with u64 pack size + "GDPC" (Godot reads it from there).
bool embedded_start(File& f, uint64_t& start) {
    uint64_t n = f.size();
    if (n < 64) return false;
    f.seek(n - 4);
    if (f.u32() != kMagic) return false;
    f.seek(n - 12);
    uint64_t ds = f.u64();
    if (ds + 12 > n) return false;
    start = n - 12 - ds;
    f.seek(start);
    return f.u32() == kMagic;
}

}  // namespace

void md5_digest(const uint8_t* p, size_t n, uint8_t out[16]) {
    plat::md5(p, n, out);
}

bool Pck::is_pck(const fs::path& p) {
    FILE* f = plat::fopen_path(p, "rb");
    if (!f) return false;
    uint8_t b[4] = {};
    bool ok = fread(b, 1, 4, f) == 4 && (b[0] | b[1] << 8 | b[2] << 16 | (uint32_t)b[3] << 24) == kMagic;
    fclose(f);
    if (ok) return true;
    try {
        File ff(p, "rb");
        uint64_t start = 0;
        return embedded_start(ff, start);
    } catch (const std::exception&) {
        return false;
    }
}

Pck Pck::load(const fs::path& p) {
    File f(p, "rb");
    Pck k;
    k.fileSize = f.size();
    if (f.u32() != kMagic) {
        if (!embedded_start(f, k.start)) throw ParseError("khong phai file .pck cua Godot (thieu GDPC)");
        k.embedded = true;
    }
    k.version = f.u32();
    k.major = f.u32();
    k.minor = f.u32();
    k.patch = f.u32();
    if (k.version < 2 || k.version > 4)
        throw ParseError("phien ban .pck chua ho tro: " + std::to_string(k.version));
    k.flags = f.u32();
    if (k.flags & (kDirEncrypted | kSparseBundle)) throw ParseError(".pck ma hoa / sparse bundle: chua ho tro");
    k.fileBase = f.u64();
    if (k.flags & 2) k.fileBase += k.start;  // PACK_REL_FILEBASE (always set for an embedded pack)
    if (k.version >= 3) f.seek(k.start + f.u64());  // directory offset (data comes first, directory at the end)
    else for (int i = 0; i < 16; i++) f.u32();  // V2: reserved, directory right after the header
    uint32_t count = f.u32();
    k.files.reserve(count);
    for (uint32_t i = 0; i < count; i++) {
        PckFile e;
        uint32_t sl = f.u32();
        if (sl > 4096) throw ParseError("duong dan trong .pck qua dai - file hong?");
        std::string path(sl, '\0');
        f.get(path.data(), sl);
        path.resize(strnlen(path.data(), sl));  // paths are NUL-padded to a multiple of 4
        if (path.rfind("res://", 0) == 0) path.erase(0, 6);
        e.path = path;
        e.entryAt = f.tell();
        e.offset = k.fileBase + f.u64();
        e.size = f.u64();
        f.get(e.md5, 16);
        e.flags = f.u32();
        if (e.offset + e.size > k.fileSize && !(e.flags & 2)) throw ParseError("file trong .pck vuot qua cuoi: " + path);
        k.files.push_back(std::move(e));
    }
    return k;
}

const PckFile* Pck::find(const std::string& path) const {
    for (auto& f : files)
        if (f.path == path) return &f;
    return nullptr;
}

Bytes Pck::read(const fs::path& p, const PckFile& e) const {
    if (e.flags & kFileEncrypted) throw ParseError("file ma hoa trong .pck: " + e.path);
    File f(p, "rb");
    f.seek(e.offset);
    Bytes b((size_t)e.size);
    f.get(b.data(), b.size());
    return b;
}

bool godot_find_pck(const fs::path& dir, fs::path& pck) {
    std::error_code ec;
    fs::path any;
    for (auto it = fs::directory_iterator(dir, ec); !ec && it != fs::directory_iterator(); it.increment(ec)) {
        const fs::path& p = it->path();
        if (!it->is_regular_file(ec) || p.extension() != ".pck" || !Pck::is_pck(p)) continue;
        fs::path exe = p;
        exe.replace_extension(".exe");
        if (fs::exists(exe, ec)) {
            pck = p;
            return true;
        }
        if (any.empty()) any = p;
    }
    if (any.empty()) {  // no .pck: the pack embedded in the game's .exe
        for (auto it = fs::directory_iterator(dir, ec); !ec && it != fs::directory_iterator(); it.increment(ec)) {
            const fs::path& p = it->path();
            if (it->is_regular_file(ec) && (p.extension() == ".exe" || p.extension() == ".EXE") && Pck::is_pck(p)) {
                any = p;
                break;
            }
        }
    }
    if (any.empty()) return false;
    pck = any;
    return true;
}

// ------------------------------------------------------------------ .fontdata (FontFile resource)
namespace {

uint32_t le32(const Bytes& b, size_t at) {
    if (at + 4 > b.size()) throw ParseError("resource Godot hong");
    return b[at] | b[at + 1] << 8 | b[at + 2] << 16 | (uint32_t)b[at + 3] << 24;
}
uint64_t le64(const Bytes& b, size_t at) { return le32(b, at) | (uint64_t)le32(b, at + 4) << 32; }
void set_le32(Bytes& b, size_t at, uint32_t v) {
    for (int i = 0; i < 4; i++) b[at + i] = (uint8_t)(v >> (8 * i));
}
void set_le64(Bytes& b, size_t at, uint64_t v) {
    set_le32(b, at, (uint32_t)v);
    set_le32(b, at + 4, (uint32_t)(v >> 32));
}

// "RSCC" + mode + block size + total + (total / block + 1) compressed sizes + blocks
Bytes rscc_decompress(const Bytes& res) {
    uint32_t mode = le32(res, 4), bs = le32(res, 8), total = le32(res, 12);
    if (bs == 0) throw ParseError("RSCC hong");
    uint32_t bc = total / bs + 1;
    size_t at = 16 + 4ull * bc;
    Bytes out(total);
    for (uint32_t i = 0; i < bc; i++) {
        uint32_t cs = le32(res, 16 + 4 * i);
        size_t want = i == bc - 1 ? total % bs : bs;
        if (at + cs > res.size()) throw ParseError("RSCC hong");
        if (want) {
            size_t got = 0;
            if (mode == 2) {  // zstd
                got = ZSTD_decompress(out.data() + (size_t)i * bs, want, res.data() + at, cs);
                if (ZSTD_isError(got)) throw ParseError("RSCC: loi giai nen zstd");
            } else if (mode == 1 || mode == 3) {  // deflate (zlib) / gzip
                z_stream z{};
                inflateInit2(&z, 15 + 32);
                z.next_in = (Bytef*)(res.data() + at);
                z.avail_in = cs;
                z.next_out = out.data() + (size_t)i * bs;
                z.avail_out = (uInt)want;
                inflate(&z, Z_FINISH);
                got = want - z.avail_out;
                inflateEnd(&z);
            } else {
                throw ParseError("RSCC: kieu nen " + std::to_string(mode) + " chua ho tro");
            }
            if (got != want) throw ParseError("RSCC: giai nen thieu du lieu");
        }
        at += cs;
    }
    return out;
}

struct FontRes {
    Bytes plain;                      // "RSRC" + body; every stored offset is a position in it
    size_t lenAt = 0, dataAt = 0;     // "data" byte array: its u32 length, its first byte
    uint32_t len = 0;
    std::vector<size_t> offsetFields;  // u64 offsets that point into the body (internal resources, import metadata)
};

FontRes parse_fontres(const Bytes& res) {
    if (res.size() < 8) throw ParseError("resource Godot hong");
    FontRes r;
    bool compressed = std::memcmp(res.data(), "RSCC", 4) == 0;
    if (!compressed && std::memcmp(res.data(), "RSRC", 4) != 0) throw ParseError("khong phai resource Godot");
    if (compressed) {
        // the compressed stream has no magic: its offsets are 4 bytes short of the plain file's
        Bytes body = rscc_decompress(res);
        r.plain = Bytes{'R', 'S', 'R', 'C'};
        r.plain.insert(r.plain.end(), body.begin(), body.end());
    } else {
        r.plain = res;
    }
    const Bytes& b = r.plain;
    size_t p = 4;
    if (le32(b, p) != 0) throw ParseError("resource big-endian chua ho tro");
    p += 20;
    auto str = [&] { uint32_t n = le32(b, p); p += 4 + n; };
    str();  // type
    size_t importAt = p;
    p += 8;
    uint32_t flags = le32(b, p);
    p += 4 + 8;  // flags, uid
    if (flags & 8) str();  // script class
    p += 11 * 4;
    uint32_t nstr = le32(b, p);
    p += 4;
    std::vector<std::string> strings;
    for (uint32_t i = 0; i < nstr; i++) {
        uint32_t n = le32(b, p);
        if (p + 4 + n > b.size()) throw ParseError("resource Godot hong");
        strings.emplace_back((const char*)b.data() + p + 4, strnlen((const char*)b.data() + p + 4, n));
        p += 4 + n;
    }
    uint32_t next = le32(b, p);
    p += 4;
    for (uint32_t i = 0; i < next; i++) {
        str();
        str();
        if (flags & 2) p += 8;
    }
    uint32_t nint = le32(b, p);
    p += 4;
    uint64_t main = 0;
    for (uint32_t i = 0; i < nint; i++) {
        str();
        r.offsetFields.push_back(p);
        main = le64(b, p);
        p += 8;
    }
    if (le64(b, importAt)) r.offsetFields.push_back(importAt);
    if (compressed) {
        for (size_t f : r.offsetFields) set_le64(r.plain, f, le64(r.plain, f) + 4);
        main += 4;
    }
    // main resource: type, property count, then "data" = PackedByteArray (31)
    p = (size_t)main;
    str();
    p += 4;
    uint32_t name = le32(b, p);
    std::string pname = name & 0x80000000 ? std::string((const char*)b.data() + p + 4, name & 0x7FFFFFFF)
                        : name < strings.size() ? strings[name] : "";
    if (pname != "data" || le32(b, p + 4) != 31) throw ParseError("FontFile khong co du lieu font (data)");
    r.lenAt = p + 8;
    r.len = le32(b, r.lenAt);
    r.dataAt = r.lenAt + 4;
    if (r.dataAt + r.len > b.size()) throw ParseError("resource Godot hong");
    return r;
}

}  // namespace

bool fontdata_ttf(const Bytes& res, Bytes& ttf) {
    FontRes r = parse_fontres(res);
    ttf.assign(r.plain.begin() + r.dataAt, r.plain.begin() + r.dataAt + r.len);
    return true;
}

Bytes fontdata_with_ttf(const Bytes& res, const Bytes& ttf) {
    FontRes r = parse_fontres(res);
    size_t oldEnd = r.dataAt + (r.len + 3) / 4 * 4;
    Bytes out(r.plain.begin(), r.plain.begin() + r.lenAt);
    out.resize(out.size() + 4);
    set_le32(out, r.lenAt, (uint32_t)ttf.size());
    out.insert(out.end(), ttf.begin(), ttf.end());
    while ((out.size() - r.dataAt) % 4) out.push_back(0);
    int64_t delta = (int64_t)out.size() - (int64_t)oldEnd;
    out.insert(out.end(), r.plain.begin() + oldEnd, r.plain.end());
    for (size_t f : r.offsetFields) {
        uint64_t v = le64(out, f);
        if (v > r.dataAt) set_le64(out, f, v + delta);
    }
    return out;
}

void pck_write(const fs::path& in, const Pck& pck, const std::map<std::string, Bytes>& replace,
               const fs::path& out) {
    std::vector<std::pair<const PckFile*, const Bytes*>> todo;
    for (auto& [path, data] : replace) {
        const PckFile* e = pck.find(path);
        if (!e) throw ParseError("khong thay trong .pck: " + path);
        if (e->flags & kFileEncrypted) throw ParseError("file ma hoa trong .pck: " + path);
        todo.push_back({e, &data});
    }
    fs::path tmp = out;
    tmp += ".tmp";
    fs::copy_file(in, tmp, fs::copy_options::overwrite_existing);
    try {
        File f(tmp, "r+b");
        uint64_t end = f.size();
        if (end != pck.fileSize) throw ParseError("file .pck goc da thay doi kich thuoc");
        if (pck.embedded) end -= 12;  // the trailer goes behind the new data
        for (auto& [e, data] : todo) {
            uint64_t at = (end + 15) / 16 * 16;  // Godot keeps file data 16-byte aligned
            static const uint8_t zero[16] = {};
            f.seek(end);
            f.put(zero, (size_t)(at - end));
            f.put(data->data(), data->size());
            end = at + data->size();
            uint8_t md5[16];
            md5_digest(data->data(), data->size(), md5);
            f.seek(e->entryAt);
            f.put_u64(at - pck.fileBase);
            f.put_u64(data->size());
            f.put(md5, 16);
        }
        if (pck.embedded) {
            static const uint8_t zero[16] = {};
            f.seek(end);
            if (end + 12 < pck.fileSize) f.put(zero, (size_t)(pck.fileSize - 12 - end));  // nothing replaced
            end = std::max(end, pck.fileSize - 12);
            f.put_u64(end - pck.start);
            f.put_u32(kMagic);
        }
    } catch (...) {
        std::error_code ec;
        fs::remove(tmp, ec);
        throw;
    }
    std::error_code ec;
    fs::rename(tmp, out, ec);
    if (ec) {
        fs::remove(out, ec);
        fs::rename(tmp, out);
    }
}

// ------------------------------------------------------------------ compiled GDScript (.gdc)
namespace {

// Layout of modules/gdscript/gdscript_tokenizer_buffer.cpp (TOKENIZER_VERSION 100/101, Godot 4.3-4.7):
// "GDSC", version, decompressed size (0 = stored plain) + zstd stream of: identifier/constant/line/token
// counts, identifiers (UTF-32 ^ 0xB6), constants (encode_variant), line map, column map, tokens. A token
// is u32 type|index<<8|0x80 + u32 line (8 bytes), or 1 byte type + u32 line for one without type bits.
const uint32_t kTokByte = 0x80, kTokMask = 0x7F;
// Token::Type values that stayed put from 4.3 to 4.7 (COLON did not: 83 -> 84, so it is read off the data)
const uint32_t kTokLiteral = 3, kTokBraceOpen = 75, kTokComma = 79;

struct Gdc {
    uint32_t version = 0;
    Bytes idents;                       // identifier table, as stored
    std::vector<Bytes> consts;          // encoded Variants, as stored
    std::vector<char> isStr;            // constant is a String
    std::vector<std::string> str;       // its text
    Bytes maps;                         // line + column maps, as stored
    uint32_t lineCount = 0;
    struct Tok { uint32_t v, line; bool wide; };
    std::vector<Tok> toks;
    uint32_t type(size_t i) const { return i < toks.size() ? toks[i].v & kTokMask : ~0u; }
    uint32_t index(size_t i) const { return toks[i].v >> 8; }
    bool str_lit(size_t i) const { return type(i) == kTokLiteral && index(i) < isStr.size() && isStr[index(i)]; }
};

bool gdc_parse(const Bytes& in, Gdc& g) {
    if (in.size() < 12 || std::memcmp(in.data(), "GDSC", 4) != 0) return false;
    g.version = le32(in, 4);
    if (g.version != 100 && g.version != 101) return false;
    uint32_t plain = le32(in, 8);
    Bytes c;
    if (!plain) c.assign(in.begin() + 12, in.end());
    else {
        c.resize(plain);
        size_t got = ZSTD_decompress(c.data(), plain, in.data() + 12, in.size() - 12);
        if (ZSTD_isError(got) || got != plain) return false;
    }
    try {
        uint32_t nid = le32(c, 0), ncon = le32(c, 4), nline = le32(c, 8), ntok = le32(c, 12);
        size_t p = 16;
        for (uint32_t i = 0; i < nid; i++) p += 4 + 4ull * le32(c, p);
        if (p > c.size()) return false;
        g.idents.assign(c.begin() + 16, c.begin() + p);
        for (uint32_t i = 0; i < ncon; i++) {
            uint32_t t = le32(c, p);
            size_t len;
            bool text = false;
            switch (t & 0xFF) {
                case 0: len = 4; break;                                     // null
                case 1: len = 8; break;                                     // bool
                case 2: case 3: len = 4 + ((t & 0x10000) ? 8 : 4); break;   // int / float (64-bit flag)
                case 4: case 21: {                                          // String / StringName
                    uint32_t n = le32(c, p + 4);
                    len = 8 + (n + 3) / 4 * 4;
                    text = (t & 0xFF) == 4;
                    if (p + 8 + n > c.size()) return false;
                    g.str.emplace_back((const char*)c.data() + p + 8, n);
                    break;
                }
                default: return false;  // NodePath literal etc.: no text table here
            }
            if (!text && (t & 0xFF) != 21) g.str.emplace_back();
            if (p + len > c.size()) return false;
            g.consts.emplace_back(c.begin() + p, c.begin() + p + len);
            g.isStr.push_back(text);
            p += len;
        }
        g.lineCount = nline;
        if (p + 16ull * nline > c.size()) return false;
        g.maps.assign(c.begin() + p, c.begin() + p + 16ull * nline);
        p += 16ull * nline;
        g.toks.reserve(ntok);
        for (uint32_t i = 0; i < ntok; i++) {
            if (p >= c.size()) return false;
            if (c[p] & kTokByte) {
                g.toks.push_back({le32(c, p) & ~kTokByte, le32(c, p + 4), true});
                p += 8;
            } else {
                g.toks.push_back({c[p], le32(c, p + 1), false});
                p += 5;
            }
        }
        return p == c.size();
    } catch (const ParseError&) {
        return false;
    }
}

// Every `"key": "value"` of every dictionary literal: calls f(key token, value token)
template <class F>
void gdc_each_pair(const Gdc& g, F f) {
    for (size_t i = 0; i + 3 < g.toks.size(); i++) {
        if (g.type(i) != kTokBraceOpen || !g.str_lit(i + 1) || g.type(i + 3) != kTokLiteral) continue;
        uint32_t colon = g.type(i + 2);
        size_t j = i + 1;
        while (g.type(j) == kTokLiteral && g.type(j + 1) == colon && g.type(j + 2) == kTokLiteral) {
            if (g.str_lit(j) && g.str_lit(j + 2)) f(j, j + 2);
            j += 3;
            if (g.type(j) != kTokComma) break;
            j++;
        }
        i = j - 1;
    }
}

}  // namespace

bool gdc_string_pairs(const Bytes& gdc, GdcPairs& pairs) {
    Gdc g;
    if (!gdc_parse(gdc, g)) return false;
    pairs.clear();
    gdc_each_pair(g, [&](size_t k, size_t v) { pairs.push_back({g.str[g.index(k)], g.str[g.index(v)]}); });
    return true;
}

Bytes gdc_rewrite(const Bytes& gdc, const std::map<std::string, std::string>& valueByKey,
                  const std::map<std::string, std::string>& rename, int& n) {
    Gdc g;
    if (!gdc_parse(gdc, g)) throw ParseError("khong doc duoc script .gdc");
    auto encode = [](const std::string& s) {
        Bytes b(8 + (s.size() + 3) / 4 * 4, 0);
        set_le32(b, 0, 4);
        set_le32(b, 4, (uint32_t)s.size());
        std::memcpy(b.data() + 8, s.data(), s.size());
        return b;
    };
    int renamed = 0;
    for (size_t i = 0; i < g.consts.size(); i++) {
        auto r = g.isStr[i] ? rename.find(g.str[i]) : rename.end();

        if (r == rename.end()) continue;
        g.consts[i] = encode(r->second);
        g.str[i] = r->second;
        renamed++;
    }
    // A key and its value can share one constant ("LEVEL UP": "LEVEL UP"), so a new value gets a new
    // constant and only the value token is pointed at it.
    std::map<std::string, uint32_t> added;
    n = renamed;
    gdc_each_pair(g, [&](size_t k, size_t v) {
        auto t = valueByKey.find(g.str[g.index(k)]);
        if (t == valueByKey.end() || t->second == g.str[g.index(v)]) return;
        auto a = added.find(t->second);
        if (a == added.end()) {
            a = added.emplace(t->second, (uint32_t)g.consts.size()).first;
            g.consts.push_back(encode(t->second));
            g.isStr.push_back(1);
            g.str.push_back(t->second);
        }
        g.toks[v].v = kTokLiteral | a->second << 8;
        g.toks[v].wide = true;
        n++;
    });
    Bytes c(16);
    uint32_t nid = 0;
    for (size_t p = 0; p < g.idents.size(); p += 4 + 4ull * le32(g.idents, p)) nid++;
    set_le32(c, 0, nid);
    set_le32(c, 4, (uint32_t)g.consts.size());
    set_le32(c, 8, g.lineCount);
    set_le32(c, 12, (uint32_t)g.toks.size());
    c.insert(c.end(), g.idents.begin(), g.idents.end());
    for (auto& k : g.consts) c.insert(c.end(), k.begin(), k.end());
    c.insert(c.end(), g.maps.begin(), g.maps.end());
    for (auto& t : g.toks) {
        size_t at = c.size();
        if (t.wide) {
            c.resize(at + 8);
            set_le32(c, at, t.v | kTokByte);
            set_le32(c, at + 4, t.line);
        } else {
            c.resize(at + 5);
            c[at] = (uint8_t)t.v;
            set_le32(c, at + 1, t.line);
        }
    }
    Bytes out{'G', 'D', 'S', 'C', 0, 0, 0, 0, 0, 0, 0, 0};
    set_le32(out, 4, g.version);
    out.insert(out.end(), c.begin(), c.end());
    return out;
}
