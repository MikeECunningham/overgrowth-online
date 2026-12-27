// Copyright (c) 2026 crxhvrd. All rights reserved except as licensed.
// SPDX-License-Identifier: LicenseRef-PolyForm-Strict-1.0.0
// Not open source. PolyForm Strict 1.0.0 with additional permissions: see LICENSES/README.md
// Do not copy, port or rewrite this file, in any programming language, for another project without permission.
//
// Overgrowth Online: see card_baker.h
#include "card_baker.h"
#include "stock_path.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <thread>

namespace mapgen {
namespace {

// (the same in Data/GLSL/tree_card.glsl: change both, and kVersion in generated_arena.cpp)
const int kRings = 7, kAround[kRings] = {24, 24, 24, 20, 18, 12, 6};
const float kUp[kRings] = {0, 10, 21, 34, 50, 68, 86};  // degrees over the horizon
const int kFrame = 128, kColumns = 16, kRows = 8;       // of the pictures
const int kFine = 4;                                    // samples across a texel
const float kPixel = 0.0011f;                            // metres a pixel of the game's, a metre off (1440 lines, 70 degrees)
const int kBands = 8;                                   // of the card, each as wide as the tree is there

struct V { float x = 0, y = 0, z = 0; };
V operator+(V a, V b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
V operator-(V a, V b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
V operator*(V a, float s) { return {a.x * s, a.y * s, a.z * s}; }
float dot(V a, V b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
V cross(V a, V b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
V unit(V a) { const float l = std::sqrt(dot(a, a)); return l > 1e-9f ? a * (1 / l) : V{0, 1, 0}; }
V at(const float* p) { return {p[0], p[1], p[2]}; }

float linear(float c) { return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f); }
uint8_t coded(float c) {
    c = std::max(0.0f, std::min(1.0f, c));
    return (uint8_t)(255 * (c <= 0.0031308f ? c * 12.92f : 1.055f * std::pow(c, 1 / 2.4f) - 0.055f) + 0.5f);
}

// The game's pictures: "x.tga_converted.dds", BC1 or BC3, with their mips: a card is painted from the one the game shows where the card takes
// over. (There an elm's leaves are half as bright again as close by, and cover twice as much: all of the elms afar have been seen so)
struct Picture {
    struct Level { int w, h; std::vector<float> p; };  // linear colour, alpha
    std::vector<Level> levels;
    int last = 0;  // (the smallest level still used: in the next ones thin needles are gone, a fir from those is a bare pole)

    // `texels`: how many of the finest level's lie across a pixel
    const Level& level(float texels) const { return levels[std::max(0, std::min(last, (int)std::lround(std::log2(std::max(1.0f, texels)))))]; }

    static void get(const Level& l, float u, float v, float* out) {
        u = (u - std::floor(u)) * l.w - 0.5f; v = (v - std::floor(v)) * l.h - 0.5f;
        const int x = (int)std::floor(u), y = (int)std::floor(v);
        const float a = u - x, b = v - y;
        const int x0 = (x + l.w) % l.w, x1 = (x + 1) % l.w, y0 = (y + l.h) % l.h, y1 = (y + 1) % l.h;
        const float *p = &l.p[((size_t)y0 * l.w + x0) * 4], *q = &l.p[((size_t)y0 * l.w + x1) * 4], *r = &l.p[((size_t)y1 * l.w + x0) * 4], *s = &l.p[((size_t)y1 * l.w + x1) * 4];
        for (int k = 0; k < 4; ++k) out[k] = (p[k] * (1 - a) + q[k] * a) * (1 - b) + (r[k] * (1 - a) + s[k] * a) * b;
    }

    void find_last() {
        double whole = 0;
        for (last = 0; last < (int)levels.size(); ++last) {
            const Level& l = levels[last];
            double there = 0;
            for (size_t i = 3; i < l.p.size(); i += 4) there += l.p[i] >= 0.5f ? 1 : 0;
            there /= (double)l.w * l.h;
            if (last == 0) whole = there;
            if (there < 0.95 * whole) break;
        }
        last = std::max(0, last - 1);
    }

    // The colour of its leaves, and of the light they let by (`through`, another picture of the same leaves), summed up
    void leaves(const Picture& through, double* own, double* by) const {
        for (int y = 0; y < 256; ++y) for (int x = 0; x < 256; ++x) {
            float a[4], b[4];
            get(levels[0], (x + 0.5f) / 256, (y + 0.5f) / 256, a);
            if (a[3] < 0.5f) continue;
            get(through.levels[0], (x + 0.5f) / 256, (y + 0.5f) / 256, b);
            for (int k = 0; k < 3; ++k) { own[k] += a[k]; by[k] += b[k]; }
        }
    }

    bool read(const std::string& path) {
        std::ifstream f(StockPath(path + "_converted.dds"), std::ios::binary);
        if (!f) return false;
        const std::vector<uint8_t> b((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
        if (b.size() < 136 || memcmp(b.data(), "DDS ", 4)) return false;
        const bool alpha = !memcmp(&b[84], "DXT5", 4);
        if (!alpha && memcmp(&b[84], "DXT1", 4)) return false;
        int32_t h, w, count;
        memcpy(&h, &b[12], 4); memcpy(&w, &b[16], 4); memcpy(&count, &b[28], 4);
        if (w < 4 || h < 4 || w > 16384 || h > 16384 || w % 4 || h % 4) return false;
        float light[256];
        for (int i = 0; i < 256; ++i) light[i] = linear(i / 255.0f);
        size_t from = 128;
        for (int i = 0; i < std::max(1, count) && w >= 4 && h >= 4; ++i, w /= 2, h /= 2) {
            const size_t size = (size_t)((w + 3) / 4) * ((h + 3) / 4) * (alpha ? 16 : 8);
            if (from + size > b.size()) break;
            levels.push_back({w, h, std::vector<float>((size_t)w * h * 4)});
            unpack(&b[from], alpha, light, &levels.back());
            from += size;
        }
        find_last();
        return !levels.empty();
    }

    static void unpack(const uint8_t* s, bool alpha, const float* light, Level* l) {
        for (int y = 0; y < l->h; y += 4) for (int x = 0; x < l->w; x += 4) {
            uint8_t a[16];
            memset(a, 255, 16);
            if (alpha) {
                const int a0 = s[0], a1 = s[1];
                uint64_t m = 0;
                for (int k = 0; k < 6; ++k) m |= (uint64_t)s[2 + k] << (8 * k);
                for (int k = 0; k < 16; ++k) {
                    const int c = (int)(m >> (3 * k)) & 7;
                    a[k] = (uint8_t)(c == 0 ? a0 : c == 1 ? a1 : a0 > a1 ? ((8 - c) * a0 + (c - 1) * a1) / 7 : c == 6 ? 0 : c == 7 ? 255 : ((6 - c) * a0 + (c - 1) * a1) / 5);
                }
                s += 8;
            }
            const int c0 = s[0] | s[1] << 8, c1 = s[2] | s[3] << 8;
            const int one[2] = {c0, c1};
            int c[4][3];
            for (int k = 0; k < 2; ++k) { c[k][0] = (one[k] >> 11) * 255 / 31; c[k][1] = (one[k] >> 5 & 63) * 255 / 63; c[k][2] = (one[k] & 31) * 255 / 31; }
            for (int k = 0; k < 3; ++k) {
                const bool four = alpha || c0 > c1;
                c[2][k] = four ? (2 * c[0][k] + c[1][k]) / 3 : (c[0][k] + c[1][k]) / 2;
                c[3][k] = four ? (c[0][k] + 2 * c[1][k]) / 3 : 0;
            }
            uint32_t m;
            memcpy(&m, s + 4, 4);
            for (int k = 0; k < 16; ++k) {
                if (y + k / 4 >= l->h || x + k % 4 >= l->w) continue;
                float* o = &l->p[((size_t)(y + k / 4) * l->w + x + k % 4) * 4];
                for (int q = 0; q < 3; ++q) o[q] = light[c[m >> (2 * k) & 3][q]];
                o[3] = a[k] / 255.0f;
            }
            s += 8;
        }
    }
};

struct Texel { float c[3] = {}, there = 0, n[3] = {}, high = 0, wood = 0; };  // sums over its samples

struct Side { V to, right, up; };  // to: from the tree to the eye
Side side(float around, float up) {
    Side s;
    s.to = {std::cos(up) * std::sin(around), std::sin(up), std::cos(up) * std::cos(around)};
    s.right = unit(cross({0, 1, 0}, s.to));
    s.up = cross(s.to, s.right);
    return s;
}

void paint(const std::vector<CardTri>& tris, const std::vector<CardPart>& parts, const std::vector<Picture>& colors, V centre, float radius, float seen_at, const Side& from, std::vector<Texel>* out) {
    const int n = kFrame * kFine;
    const float scale = n / (2 * radius);
    std::vector<float> depth((size_t)n * n, -1e30f);
    struct Hit { float c[3]; uint8_t part; float n[3]; };
    std::vector<Hit> hits((size_t)n * n);
    for (const CardTri& t : tris) {
        float x[3], y[3], h[3];
        for (int i = 0; i < 3; ++i) {
            const V d = at(t.c[i].p) - centre;
            x[i] = dot(d, from.right) * scale + n * 0.5f; y[i] = n * 0.5f - dot(d, from.up) * scale; h[i] = dot(d, from.to);
        }
        const float area = (x[1] - x[0]) * (y[2] - y[0]) - (x[2] - x[0]) * (y[1] - y[0]);
        if (std::fabs(area) < 1e-5f) continue;
        const Picture& picture = colors[t.part];
        const V whole = cross(at(t.c[1].p) - at(t.c[0].p), at(t.c[2].p) - at(t.c[0].p));
        const float on_it = std::fabs((t.c[1].u - t.c[0].u) * (t.c[2].v - t.c[0].v) - (t.c[2].u - t.c[0].u) * (t.c[1].v - t.c[0].v)) * picture.levels[0].w * picture.levels[0].h;
        const Picture::Level& level = picture.level(kPixel * seen_at * std::sqrt(on_it / std::max(1e-9f, std::sqrt(dot(whole, whole)))));
        const int x0 = std::max(0, (int)std::floor(std::min({x[0], x[1], x[2]}))), x1 = std::min(n - 1, (int)std::ceil(std::max({x[0], x[1], x[2]})));
        const int y0 = std::max(0, (int)std::floor(std::min({y[0], y[1], y[2]}))), y1 = std::min(n - 1, (int)std::ceil(std::max({y[0], y[1], y[2]})));
        for (int j = y0; j <= y1; ++j) for (int i = x0; i <= x1; ++i) {
            const float px = i + 0.5f, py = j + 0.5f;
            const float b = ((px - x[0]) * (y[2] - y[0]) - (x[2] - x[0]) * (py - y[0])) / area, g = ((x[1] - x[0]) * (py - y[0]) - (px - x[0]) * (y[1] - y[0])) / area, a = 1 - b - g;
            if (a < 0 || b < 0 || g < 0) continue;
            const float high = a * h[0] + b * h[1] + g * h[2];
            const size_t k = (size_t)j * n + i;
            if (high <= depth[k]) continue;
            const float u = a * t.c[0].u + b * t.c[1].u + g * t.c[2].u, v = 1 - (a * t.c[0].v + b * t.c[1].v + g * t.c[2].v);
            float s[4];
            Picture::get(level, u, v, s);
            if (!parts[t.part].wood && s[3] < 0.5f) continue;
            depth[k] = high;
            const V normal = unit(at(t.c[0].n) * a + at(t.c[1].n) * b + at(t.c[2].n) * g);
            hits[k] = {{s[0], s[1], s[2]}, (uint8_t)t.part, {normal.x, normal.y, normal.z}};
        }
    }
    out->assign((size_t)kFrame * kFrame, Texel());
    for (int j = 0; j < n; ++j) for (int i = 0; i < n; ++i) {
        const size_t k = (size_t)j * n + i;
        if (depth[k] < -1e29f) continue;
        const Hit& hit = hits[k];
        const CardPart& part = parts[hit.part];
        Texel& t = (*out)[(size_t)(j / kFine) * kFrame + i / kFine];
        for (int c = 0; c < 3; ++c) { t.c[c] += hit.c[c] * (part.wood ? part.tint[c] : 1); t.n[c] += hit.n[c]; }
        t.high += depth[k]; t.wood += part.wood ? 1.0f : 0.0f; t.there += 1;
    }
}

// For each texel with nothing in it the nearest one with something: the card's edge has its colour, and a picture taken a little aside its depth
std::vector<int> nearest(const std::vector<Texel>& t) {
    const int n = kFrame;
    std::vector<int> from((size_t)n * n, -1);
    for (int i = 0; i < n * n; ++i) if (t[i].there > 0) from[i] = i;
    for (int step = n / 2; step > 0; step /= 2) {
        std::vector<int> next = from;
        for (int y = 0; y < n; ++y) for (int x = 0; x < n; ++x) {
            int& best = next[(size_t)y * n + x];
            auto far = [&](int k) { const int dx = k % n - x, dy = k / n - y; return dx * dx + dy * dy; };
            for (int dy = -1; dy <= 1; ++dy) for (int dx = -1; dx <= 1; ++dx) {
                const int a = x + dx * step, b = y + dy * step;
                if (a < 0 || b < 0 || a >= n || b >= n) continue;
                const int k = from[(size_t)b * n + a];
                if (k >= 0 && (best < 0 || far(k) < far(best))) best = k;
            }
        }
        from.swap(next);
    }
    return from;
}

bool write_tga(const std::string& path, int w, int h, const std::vector<uint8_t>& bgra) {
    std::ofstream f(std::filesystem::u8path(path), std::ios::binary);
    const uint8_t head[18] = {0, 0, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0, (uint8_t)(w & 255), (uint8_t)(w >> 8), (uint8_t)(h & 255), (uint8_t)(h >> 8), 32, 0x28};
    f.write((const char*)head, 18);
    f.write((const char*)bgra.data(), (std::streamsize)bgra.size());
    return (bool)f;
}

}  // namespace

bool bake_card(const std::string& game, const std::string& base, const std::vector<CardTri>& tris, const std::vector<CardPart>& parts, Card* card) {
    if (tris.empty() || parts.empty() || parts.size() > 255) return false;
    std::vector<Picture> colors(parts.size());
    double leaf[3] = {}, by[3] = {};
    for (size_t i = 0; i < parts.size(); ++i) {
        if (!colors[i].read(game + "/" + parts[i].color)) return false;
        Picture through;
        if (parts[i].wood || !through.read(game + "/" + parts[i].through)) continue;
        colors[i].leaves(through, leaf, by);
    }
    for (int q = 0; q < 3; ++q) card->through[q] = leaf[q] > 0 ? (float)std::min(4.0, by[q] / leaf[q]) : 0.42f;

    V lo{1e30f, 1e30f, 1e30f}, hi{-1e30f, -1e30f, -1e30f};
    for (const CardTri& t : tris) for (const CardCorner& c : t.c) {
        lo = {std::min(lo.x, c.p[0]), std::min(lo.y, c.p[1]), std::min(lo.z, c.p[2])}; hi = {std::max(hi.x, c.p[0]), std::max(hi.y, c.p[1]), std::max(hi.z, c.p[2])};
    }
    const V centre = (lo + hi) * 0.5f;
    float radius = 0;
    for (const CardTri& t : tris) for (const CardCorner& c : t.c) { const V d = at(c.p) - centre; radius = std::max(radius, dot(d, d)); }
    radius = std::sqrt(radius) * (1 + 6.0f / kFrame);  // (three texels stay free at its edge)
    card->centre[0] = centre.x; card->centre[1] = centre.y; card->centre[2] = centre.z; card->radius = radius;
    card->at = std::max(220, std::min(400, (int)(26 * radius)));

    std::vector<Side> sides;
    std::vector<int> ring;
    for (int r = 0; r < kRings; ++r) for (int i = 0; i < kAround[r]; ++i) { sides.push_back(side(6.2831853f * i / kAround[r], kUp[r] / 57.29578f)); ring.push_back(r); }
    const int wide = kFrame * kColumns, high = kFrame * kRows;
    std::vector<uint8_t> color((size_t)wide * high * 4), facing((size_t)wide * high * 4), shape((size_t)wide * high * 4);
    std::vector<float> reach(sides.size() * kBands, 0.0f);  // (how far from its middle the tree goes in each band, texels)
    std::atomic<int> next(0);
    auto work = [&] {
        std::vector<Texel> t;
        for (int s; (s = next++) < (int)sides.size();) {
            paint(tris, parts, colors, centre, radius, (float)card->at, sides[s], &t);
            const std::vector<int> from = nearest(t);
            for (int y = 0; y < kFrame; ++y) for (int x = 0; x < kFrame; ++x) {
                const size_t o = ((size_t)(s / kColumns * kFrame + y) * wide + s % kColumns * kFrame + x) * 4;
                const int here = y * kFrame + x;
                if (t[here].there > 0) {
                    for (int row = std::max(0, y - 2); row <= std::min(kFrame - 1, y + 2); ++row) {
                        float& r = reach[s * kBands + row * kBands / kFrame];
                        r = std::max(r, std::fabs(x + 0.5f - kFrame * 0.5f) + 3);
                    }
                }
                if (from[here] < 0) continue;
                const Texel& q = t[from[here]];
                const float all = 1 / q.there;
                for (int c = 0; c < 3; ++c) color[o + 2 - c] = coded(q.c[c] * all);
                color[o + 3] = (uint8_t)(255 * t[here].there / (kFine * kFine) + 0.5f);
                const V n = unit({q.n[0], q.n[1], q.n[2]});
                const float sum = std::fabs(n.x) + std::fabs(n.y) + std::fabs(n.z);  // (an octahedron's faces laid flat)
                float a = n.x / sum, b = n.z / sum;
                if (n.y < 0) { const float was = a; a = (1 - std::fabs(b)) * (a < 0 ? -1 : 1); b = (1 - std::fabs(was)) * (b < 0 ? -1 : 1); }
                facing[o] = facing[o + 1] = facing[o + 2] = (uint8_t)(255 * (a * 0.5f + 0.5f) + 0.5f); facing[o + 3] = (uint8_t)(255 * (b * 0.5f + 0.5f) + 0.5f);
                shape[o] = shape[o + 1] = shape[o + 2] = (uint8_t)(255 * q.wood * all + 0.5f);
                shape[o + 3] = (uint8_t)(255 * std::max(0.0f, std::min(1.0f, q.high * all / radius * 0.5f + 0.5f)) + 0.5f);
            }
        }
    };
    std::vector<std::thread> threads;
    for (int i = 0, count = std::max(1, std::min(12, (int)std::thread::hardware_concurrency() - 2)); i < count; ++i) threads.emplace_back(work);
    for (auto& t : threads) t.join();

    // the card: bands as wide as the widest of the pictures there, a corner's x for a look from below 34 degrees, its u for one from above
    float low[kBands] = {}, all[kBands] = {};
    for (size_t s = 0; s < sides.size(); ++s) for (int b = 0; b < kBands; ++b) {
        all[b] = std::max(all[b], reach[s * kBands + b]);
        if (ring[s] <= 3) low[b] = std::max(low[b], reach[s * kBands + b]);
    }
    std::string v, t, f;
    char line[160];
    const float metres = 2 * radius / kFrame;
    for (int b = 0, i = 1; b < kBands; ++b, i += 4) {
        const float y0 = radius * (1 - 2.0f * b / kBands), y1 = radius * (1 - 2.0f * (b + 1) / kBands), x = low[b] * metres, u = std::min(radius, all[b] * metres);
        const float corners[4][2] = {{-1, y0}, {-1, y1}, {1, y1}, {1, y0}};
        for (const auto& c : corners) {
            snprintf(line, sizeof line, "v %.4f %.4f 0\n", c[0] * std::min(radius, x), c[1]); v += line;
            snprintf(line, sizeof line, "vt %.4f %.4f\n", c[0] * u, c[1]); t += line;
        }
        snprintf(line, sizeof line, "f %d/%d/1 %d/%d/1 %d/%d/1\nf %d/%d/1 %d/%d/1 %d/%d/1\n", i, i, i + 1, i + 1, i + 2, i + 2, i, i, i + 2, i + 2, i + 3, i + 3); f += line;
    }
    std::string text = v + t + "vn 0 0 1\n" + f;
    std::replace(text.begin(), text.end(), ',', '.');
    std::ofstream o(std::filesystem::u8path(base + ".obj"), std::ios::binary);
    o << text;
    return (bool)o && write_tga(base + "_c.tga", wide, high, color) && write_tga(base + "_n.tga", wide, high, facing) && write_tga(base + "_d.tga", wide, high, shape);
}

}  // namespace mapgen
