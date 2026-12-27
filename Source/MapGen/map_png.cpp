#include "map_png.h"
#include <cstdio>
#include <cstring>
#include <filesystem>

namespace mapgen {

static uint64_t mark = 0xCBF29CE484222325ull;

static void add(uint64_t v) {
    mark = (mark ^ v) * 0x9E3779B97F4A7C15ull;
    mark ^= mark >> 29;
}

uint64_t written() {
    const uint64_t was = mark;
    mark = 0xCBF29CE484222325ull;
    return was;
}

bool write_file(const std::string& path, const std::string& data) {
    add(data.size());
    for (size_t i = 0; i < data.size(); i += 8) {
        uint64_t v = 0;
        std::memcpy(&v, data.data() + i, data.size() - i < 8 ? data.size() - i : 8);
        add(v);
    }
    std::error_code e;
    std::filesystem::create_directories(std::filesystem::u8path(path).parent_path(), e);
#ifdef _WIN32
    FILE* f = nullptr;
    if (_wfopen_s(&f, std::filesystem::u8path(path).c_str(), L"wb") != 0 || !f) return false;
#else
    FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) return false;
#endif
    bool ok = fwrite(data.data(), 1, data.size(), f) == data.size();
    return fclose(f) == 0 && ok;
}

static void be32(std::string& s, uint32_t v) { for (int i = 3; i >= 0; --i) s += (char)(v >> (8 * i)); }

static uint32_t crc(const char* p, size_t n) {
    static uint32_t t[256];
    if (!t[1]) for (uint32_t i = 0; i < 256; ++i) { uint32_t c = i; for (int k = 0; k < 8; ++k) c = c & 1 ? 0xEDB88320u ^ (c >> 1) : c >> 1; t[i] = c; }
    uint32_t c = 0xFFFFFFFFu;
    for (size_t i = 0; i < n; ++i) c = t[(c ^ (uint8_t)p[i]) & 255] ^ (c >> 8);
    return ~c;
}

static void chunk(std::string& out, const char* name, const std::string& data) {
    be32(out, (uint32_t)data.size());
    std::string body = name + data;
    out += body;
    be32(out, crc(body.data(), body.size()));
}

bool write_png(const std::string& path, int w, int h, int channels, int bits, const std::vector<uint8_t>& px) {
    const size_t line = (size_t)w * channels * (bits / 8);
    if (px.size() != line * h) return false;
    std::string raw;
    raw.reserve((line + 1) * h);
    for (int y = 0; y < h; ++y) { raw += '\0'; raw.append((const char*)&px[y * line], line); }
    std::string z("\x78\x01", 2);
    for (size_t i = 0; i < raw.size(); i += 65535) {
        size_t n = raw.size() - i < 65535 ? raw.size() - i : 65535;
        z += (char)(i + n == raw.size());
        z += (char)(n & 255); z += (char)(n >> 8); z += (char)(~n & 255); z += (char)((~n >> 8) & 255);
        z.append(raw, i, n);
    }
    uint32_t a = 1, b = 0;
    for (unsigned char c : raw) { a = (a + c) % 65521; b = (b + a) % 65521; }
    be32(z, b << 16 | a);
    std::string out("\x89PNG\r\n\x1a\n", 8), head;
    be32(head, w); be32(head, h);
    head += (char)bits; head += (char)(channels == 1 ? 0 : channels == 3 ? 2 : 6); head += std::string(3, '\0');
    chunk(out, "IHDR", head); chunk(out, "IDAT", z); chunk(out, "IEND", "");
    return write_file(path, out);
}

}  // namespace mapgen
