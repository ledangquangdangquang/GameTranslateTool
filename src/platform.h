// Cross-platform helpers: UTF-8 aware file I/O, UTF conversions, MD5/SHA-256.
// On Windows these wrap the Win32 APIs; on POSIX they are self-contained.
#pragma once
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace plat {

// ------------------------------------------------------------------ files
inline FILE* fopen_path(const fs::path& p, const char* mode) {
#ifdef _WIN32
    wchar_t wm[8] = {};
    for (int i = 0; mode[i] && i < 7; i++) wm[i] = (wchar_t)mode[i];
    return _wfopen(p.wstring().c_str(), wm);
#else
    return std::fopen(p.c_str(), mode);
#endif
}

inline int fseek64(FILE* f, int64_t off, int whence) {
#ifdef _WIN32
    return _fseeki64(f, off, whence);
#else
    return fseeko(f, (off_t)off, whence);
#endif
}

inline int64_t ftell64(FILE* f) {
#ifdef _WIN32
    return _ftelli64(f);
#else
    return (int64_t)ftello(f);
#endif
}

// ------------------------------------------------------------------ UTF conversions
// Decode the next code point from a UTF-8 string; advances i. Invalid bytes -> U+FFFD.
inline char32_t utf8_next(const std::string& s, size_t& i) {
    unsigned char c = (unsigned char)s[i++];
    if (c < 0x80) return c;
    int extra;
    char32_t cp;
    if ((c & 0xE0) == 0xC0) { cp = c & 0x1F; extra = 1; }
    else if ((c & 0xF0) == 0xE0) { cp = c & 0x0F; extra = 2; }
    else if ((c & 0xF8) == 0xF0) { cp = c & 0x07; extra = 3; }
    else return 0xFFFD;
    for (int k = 0; k < extra; k++) {
        if (i >= s.size() || (((unsigned char)s[i]) & 0xC0) != 0x80) return 0xFFFD;
        cp = (cp << 6) | ((unsigned char)s[i++] & 0x3F);
    }
    return cp;
}

inline void utf8_append(std::string& s, char32_t cp) {
    if (cp < 0x80) s.push_back((char)cp);
    else if (cp < 0x800) {
        s.push_back((char)(0xC0 | (cp >> 6)));
        s.push_back((char)(0x80 | (cp & 0x3F)));
    } else if (cp < 0x10000) {
        s.push_back((char)(0xE0 | (cp >> 12)));
        s.push_back((char)(0x80 | ((cp >> 6) & 0x3F)));
        s.push_back((char)(0x80 | (cp & 0x3F)));
    } else {
        s.push_back((char)(0xF0 | (cp >> 18)));
        s.push_back((char)(0x80 | ((cp >> 12) & 0x3F)));
        s.push_back((char)(0x80 | ((cp >> 6) & 0x3F)));
        s.push_back((char)(0x80 | (cp & 0x3F)));
    }
}

// UTF-8 -> UTF-16 (used for Unreal FString and Win32 interop).
inline std::u16string utf8_to_utf16(const std::string& s) {
    std::u16string out;
    size_t i = 0;
    while (i < s.size()) {
        char32_t cp = utf8_next(s, i);
        if (cp >= 0x10000) {
            cp -= 0x10000;
            out.push_back((char16_t)(0xD800 + (cp >> 10)));
            out.push_back((char16_t)(0xDC00 + (cp & 0x3FF)));
        } else {
            out.push_back((char16_t)cp);
        }
    }
    return out;
}

inline std::string utf16_to_utf8(const char16_t* w, size_t n) {
    std::string out;
    for (size_t i = 0; i < n; i++) {
        char32_t cp = w[i];
        if (cp >= 0xD800 && cp <= 0xDBFF && i + 1 < n && w[i + 1] >= 0xDC00 && w[i + 1] <= 0xDFFF) {
            cp = 0x10000 + ((cp - 0xD800) << 10) + (w[++i] - 0xDC00);
        }
        utf8_append(out, cp);
    }
    return out;
}
inline std::string utf16_to_utf8(const std::u16string& w) { return utf16_to_utf8(w.data(), w.size()); }

// UTF-8 -> UTF-32 (code points), used by font rasterizers.
inline std::u32string utf8_to_utf32(const std::string& s) {
    std::u32string out;
    size_t i = 0;
    while (i < s.size()) out.push_back(utf8_next(s, i));
    return out;
}

// ------------------------------------------------------------------ MD5
struct Md5 {
    uint32_t a = 0x67452301, b = 0xefcdab89, c = 0x98badcfe, d = 0x10325476;
    uint64_t len = 0;
    uint8_t buf[64];
    size_t n = 0;

    static uint32_t rol(uint32_t x, int c) { return (x << c) | (x >> (32 - c)); }

    void block(const uint8_t* p) {
        static const uint32_t K[64] = {
            0xd76aa478,0xe8c7b756,0x242070db,0xc1bdceee,0xf57c0faf,0x4787c62a,0xa8304613,0xfd469501,
            0x698098d8,0x8b44f7af,0xffff5bb1,0x895cd7be,0x6b901122,0xfd987193,0xa679438e,0x49b40821,
            0xf61e2562,0xc040b340,0x265e5a51,0xe9b6c7aa,0xd62f105d,0x02441453,0xd8a1e681,0xe7d3fbc8,
            0x21e1cde6,0xc33707d6,0xf4d50d87,0x455a14ed,0xa9e3e905,0xfcefa3f8,0x676f02d9,0x8d2a4c8a,
            0xfffa3942,0x8771f681,0x6d9d6122,0xfde5380c,0xa4beea44,0x4bdecfa9,0xf6bb4b60,0xbebfbc70,
            0x289b7ec6,0xeaa127fa,0xd4ef3085,0x04881d05,0xd9d4d039,0xe6db99e5,0x1fa27cf8,0xc4ac5665,
            0xf4292244,0x432aff97,0xab9423a7,0xfc93a039,0x655b59c3,0x8f0ccc92,0xffeff47d,0x85845dd1,
            0x6fa87e4f,0xfe2ce6e0,0xa3014314,0x4e0811a1,0xf7537e82,0xbd3af235,0x2ad7d2bb,0xeb86d391};
        static const int S[64] = {
            7,12,17,22,7,12,17,22,7,12,17,22,7,12,17,22,
            5,9,14,20,5,9,14,20,5,9,14,20,5,9,14,20,
            4,11,16,23,4,11,16,23,4,11,16,23,4,11,16,23,
            6,10,15,21,6,10,15,21,6,10,15,21,6,10,15,21};
        uint32_t M[16];
        for (int i = 0; i < 16; i++)
            M[i] = p[i*4] | (p[i*4+1]<<8) | (p[i*4+2]<<16) | ((uint32_t)p[i*4+3]<<24);
        uint32_t A=a,B=b,C=c,D=d;
        for (int i = 0; i < 64; i++) {
            uint32_t F; int g;
            if (i < 16) { F = (B&C)|(~B&D); g = i; }
            else if (i < 32) { F = (D&B)|(~D&C); g = (5*i+1)&15; }
            else if (i < 48) { F = B^C^D; g = (3*i+5)&15; }
            else { F = C^(B|~D); g = (7*i)&15; }
            F = F + A + K[i] + M[g];
            A = D; D = C; C = B; B = B + rol(F, S[i]);
        }
        a+=A; b+=B; c+=C; d+=D;
    }
    void update(const void* data, size_t sz) {
        const uint8_t* p = (const uint8_t*)data;
        len += sz;
        while (sz) {
            size_t take = 64 - n; if (take > sz) take = sz;
            memcpy(buf + n, p, take); n += take; p += take; sz -= take;
            if (n == 64) { block(buf); n = 0; }
        }
    }
    void finish(uint8_t out[16]) {
        uint64_t bits = len * 8;
        uint8_t pad = 0x80; update(&pad, 1);
        uint8_t zero = 0;
        while (n != 56) update(&zero, 1);
        uint8_t lb[8];
        for (int i = 0; i < 8; i++) lb[i] = (uint8_t)(bits >> (8*i));
        update(lb, 8);
        uint32_t v[4] = {a,b,c,d};
        for (int i = 0; i < 4; i++) { out[i*4]=v[i]; out[i*4+1]=v[i]>>8; out[i*4+2]=v[i]>>16; out[i*4+3]=v[i]>>24; }
    }
};

inline void md5(const void* data, size_t n, uint8_t out[16]) {
    Md5 m; m.update(data, n); m.finish(out);
}

// ------------------------------------------------------------------ SHA-256
struct Sha256 {
    uint32_t h[8] = {0x6a09e667,0xbb67ae85,0x3c6ef372,0xa54ff53a,0x510e527f,0x9b05688c,0x1f83d9ab,0x5be0cd19};
    uint64_t len = 0;
    uint8_t buf[64];
    size_t n = 0;

    static uint32_t ror(uint32_t x, int c) { return (x >> c) | (x << (32 - c)); }

    void block(const uint8_t* p) {
        static const uint32_t K[64] = {
            0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,
            0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,
            0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,
            0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,
            0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,
            0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,
            0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,
            0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2};
        uint32_t w[64];
        for (int i = 0; i < 16; i++)
            w[i] = ((uint32_t)p[i*4]<<24)|(p[i*4+1]<<16)|(p[i*4+2]<<8)|p[i*4+3];
        for (int i = 16; i < 64; i++) {
            uint32_t s0 = ror(w[i-15],7)^ror(w[i-15],18)^(w[i-15]>>3);
            uint32_t s1 = ror(w[i-2],17)^ror(w[i-2],19)^(w[i-2]>>10);
            w[i] = w[i-16]+s0+w[i-7]+s1;
        }
        uint32_t a=h[0],b=h[1],c=h[2],d=h[3],e=h[4],f=h[5],g=h[6],hh=h[7];
        for (int i = 0; i < 64; i++) {
            uint32_t S1 = ror(e,6)^ror(e,11)^ror(e,25);
            uint32_t ch = (e&f)^(~e&g);
            uint32_t t1 = hh+S1+ch+K[i]+w[i];
            uint32_t S0 = ror(a,2)^ror(a,13)^ror(a,22);
            uint32_t maj = (a&b)^(a&c)^(b&c);
            uint32_t t2 = S0+maj;
            hh=g; g=f; f=e; e=d+t1; d=c; c=b; b=a; a=t1+t2;
        }
        h[0]+=a;h[1]+=b;h[2]+=c;h[3]+=d;h[4]+=e;h[5]+=f;h[6]+=g;h[7]+=hh;
    }
    void update(const void* data, size_t sz) {
        const uint8_t* p = (const uint8_t*)data;
        len += sz;
        while (sz) {
            size_t take = 64 - n; if (take > sz) take = sz;
            memcpy(buf + n, p, take); n += take; p += take; sz -= take;
            if (n == 64) { block(buf); n = 0; }
        }
    }
    void finish(uint8_t out[32]) {
        uint64_t bits = len * 8;
        uint8_t pad = 0x80; update(&pad, 1);
        uint8_t zero = 0;
        while (n != 56) update(&zero, 1);
        uint8_t lb[8];
        for (int i = 0; i < 8; i++) lb[i] = (uint8_t)(bits >> (8*(7-i)));
        update(lb, 8);
        for (int i = 0; i < 8; i++) {
            out[i*4]=h[i]>>24; out[i*4+1]=h[i]>>16; out[i*4+2]=h[i]>>8; out[i*4+3]=h[i];
        }
    }
};

inline std::string to_hex(const uint8_t* p, size_t n) {
    static const char* hx = "0123456789abcdef";
    std::string s; s.reserve(n*2);
    for (size_t i = 0; i < n; i++) { s.push_back(hx[p[i]>>4]); s.push_back(hx[p[i]&15]); }
    return s;
}

}  // namespace plat
