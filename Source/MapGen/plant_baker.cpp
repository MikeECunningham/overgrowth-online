// Overgrowth Online: thick plants for generated ground, out of the game's own cards. The game scatters single tufts, so a meadow was
// tufts standing on a lawn; here some of them grow together, of every size and leaning apart, into one piece about a metre across,
// and a few of those cover the ground. Also the leaves that lie in a wood. Made with the trees (EnsureForestTrees), once.
#include "tree_baker.h"
#include "stock_path.h"

#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <random>
#include <regex>
#include <sstream>

namespace mapgen {
namespace {
namespace fs = std::filesystem;
struct V { double x, y, z; };
struct Mesh {
    std::vector<V> v, vt, vn;
    std::vector<int> f;  // corners, three to a triangle: place, texture, normal
};
std::string read(const std::string& path) {
    std::ifstream f(StockPath(path), std::ios::binary);
    std::stringstream s;
    s << f.rdbuf();
    return s.str();
}
std::string tag(const std::string& xml, const std::string& name) {
    std::smatch m;
    return std::regex_search(xml, m, std::regex("<" + name + ">\\s*([^<]*?)\\s*</" + name + ">")) ? m[1].str() : std::string();
}
bool load(const std::string& path, Mesh* m) {
    std::istringstream in(read(path));
    std::string line, k;
    while (std::getline(in, line)) {
        std::istringstream l(line);
        l >> k;
        V p{0, 0, 0};
        if (line.rfind("v ", 0) == 0) l >> p.x >> p.y >> p.z, m->v.push_back(p);
        else if (line.rfind("vt ", 0) == 0) l >> p.x >> p.y, m->vt.push_back(p);
        else if (line.rfind("vn ", 0) == 0) l >> p.x >> p.y >> p.z, m->vn.push_back(p);
        else if (line.rfind("f ", 0) == 0) {
            std::vector<int> c;
            std::string s;
            while (l >> s) {
                int a = 0, b = 0, n = 0;
                if (std::sscanf(s.c_str(), "%d/%d/%d", &a, &b, &n) < 2) return false;
                c.insert(c.end(), {a - 1, b - 1, n - 1});
            }
            for (size_t i = 2; i < c.size() / 3; ++i)
                for (size_t j : {size_t(0), i - 1, i}) m->f.insert(m->f.end(), {c[3 * j], c[3 * j + 1], c[3 * j + 2]});
        }
    }
    return !m->v.empty() && !m->vt.empty() && !m->f.empty();
}
struct Out {
    std::string v, vt, vn, f;
    int n = 0;
    void corner(V p, V t, V d) {
        char b[96];
        std::snprintf(b, sizeof b, "v %.4f %.4f %.4f\n", p.x, p.y, p.z), v += b;
        std::snprintf(b, sizeof b, "vt %.5f %.5f\n", t.x, t.y), vt += b;
        const double l = std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z) + 1e-9;
        std::snprintf(b, sizeof b, "vn %.4f %.4f %.4f\n", d.x / l, d.y / l, d.z / l), vn += b;
        if (++n % 3 == 0) std::snprintf(b, sizeof b, "f %d/%d/%d %d/%d/%d %d/%d/%d\n", n - 2, n - 2, n - 2, n - 1, n - 1, n - 1, n, n, n), f += b;
    }
    bool write(const std::string& path) const {
        std::ofstream o(fs::u8path(path), std::ios::binary);
        o << v << vt << vn << f;
        return bool(o);
    }
};
struct Kind {
    const char *name, *from;
    int copies;
    double spread, lo, hi, lean, up;  // up: how much of a card's normal is the ground's (a field is lit as one, not card by card)
    const char* avg;                  // the texture's own average colour: the game's files have another plant's in places
};
const Kind kinds[] = {
    {"turf", "Grass/WildGrass", 7, .43, .62, 1.3, .22, .75, "r=\"67\" g=\"86\" b=\"55\""},
    {"tall_turf", "Grass/tall_wild_grass", 4, .33, .42, .8, .16, .7, "r=\"67\" g=\"86\" b=\"55\""},
    {"straw", "Grass/fall_tall_grass", 5, .4, .75, 1.55, .3, .6, "r=\"120\" g=\"97\" b=\"67\""},
    {"wisps", "Grass/brushgrass_clump", 5, .4, .34, .72, .25, .6, "r=\"104\" g=\"98\" b=\"64\""},
    {"sprig", "Grass/WildGrass", 2, .3, .6, 1.15, .25, .75, "r=\"67\" g=\"86\" b=\"55\""},
    {"creeper", "Groundcover1", 6, .46, .28, .55, .12, .6, "r=\"73\" g=\"112\" b=\"79\""}};
}  // namespace

bool bake_plants(const std::string& game, const std::string& out, std::string* problem) {
    std::error_code e;
    fs::create_directories(fs::u8path(out + "Data/Objects/Forest"), e);
    fs::create_directories(fs::u8path(out + "Data/Models/Forest"), e);
    auto object = [&](const std::string& name, const std::string& xml, const std::string& avg) {
        std::string s = "<?xml version=\"2.0\" ?>\n<Type>generic</Type>\n<Object>\n\t<Model>Data/Models/Forest/" + name + ".obj</Model>\n";
        for (const char* t : {"ColorMap", "NormalMap", "TranslucencyMap", "WindMap"})
            if (!tag(xml, t).empty()) s += "\t<" + std::string(t) + ">" + tag(xml, t) + "</" + t + ">\n";
        s += "\t<ShaderName>plant</ShaderName>\n\t<avg_color " + avg + "/>\n\t<flags no_collision = \"true\" double_sided = \"true\"/>\n</Object>\n";
        std::ofstream o(fs::u8path(out + "Data/Objects/Forest/" + name + ".xml"), std::ios::binary);
        o << s;
        return bool(o);
    };
    for (auto& k : kinds) {
        const std::string xml = read(game + "Data/Objects/Plants/Groundcover/" + k.from + ".xml");
        Mesh m;
        if (xml.empty() || !load(game + tag(xml, "Model"), &m)) {
            if (problem) *problem = std::string("no plant ") + k.from;
            return false;
        }
        double foot = 1e9, cx = 0, cz = 0;
        for (auto& p : m.v) foot = std::min(foot, p.y), cx += p.x / m.v.size(), cz += p.z / m.v.size();
        std::minstd_rand rng(1234567);
        auto roll = [&](double a, double b) { return a + (b - a) * double(rng() - 1) / 2147483645.0; };
        Out o;
        for (int c = 0; c < k.copies; ++c) {
            // (spread as seeds in a flower head are: no two on one spot, no rows)
            const double turn = c * 2.399963 + roll(-.4, .4), far = k.spread * std::sqrt((c + .35) / k.copies), yaw = roll(0, 6.283185), s = roll(k.lo, k.hi) * (1.12 - .3 * far / k.spread);
            const double px = far * std::cos(turn), pz = far * std::sin(turn), lean = roll(.2, 1) * k.lean, lx = lean * std::cos(turn), lz = lean * std::sin(turn);
            for (size_t i = 0; i < m.f.size(); i += 3) {
                auto at = [&](V p, bool way) {
                    if (!way) p.x -= cx, p.y -= foot, p.z -= cz;
                    V q{p.x * std::cos(yaw) + p.z * std::sin(yaw), p.y, p.z * std::cos(yaw) - p.x * std::sin(yaw)};
                    if (way) return q;
                    q.x = q.x * s + q.y * s * lx + px, q.z = q.z * s + q.y * s * lz + pz, q.y = q.y * s - .035;
                    return q;
                };
                V n = m.f[i + 2] >= 0 && m.f[i + 2] < int(m.vn.size()) ? at(m.vn[m.f[i + 2]], true) : V{0, 1, 0};
                const double u = k.up;
                o.corner(at(m.v[m.f[i]], false), m.vt[m.f[i + 1]], {n.x * (1 - u) + .4 * lx, std::abs(n.y) * (1 - u) + u, n.z * (1 - u) + .4 * lz});
            }
        }
        if (!o.write(out + "Data/Models/Forest/" + k.name + ".obj") || !object(k.name, xml, k.avg)) {
            if (problem) *problem = std::string("could not write ") + k.name;
            return false;
        }
    }
    // The first campaign's thick grass (its beach and its watchtower) is blades, not cards. That mesh is made four to seven times larger there,
    // and its blades are of loose pieces a millimetre wide, so here they are grown anew: some two hundred to a piece, in
    // tufts, each of its own height and bowing its own way. And the game's cattails, which hardly any level has, for the shores
    {
        std::minstd_rand rng(24681357);
        auto roll = [&](double a, double b) { return a + (b - a) * double(rng() - 1) / 2147483645.0; };
        Out o;
        for (int tuft = 0; tuft < 24; ++tuft) {
            const double round = tuft * 2.399963 + roll(-.4, .4), far = .62 * std::sqrt((tuft + .5) / 24), high = roll(.62, 1.12) * (1.08 - .3 * far);
            const double tx = far * std::cos(round), tz = far * std::sin(round);
            const int blades = 6 + int(roll(0, 6));
            for (int k = 0; k < blades; ++k) {
                // (out of the tuft's middle, the outer ones bowing more)
                const double way = k * 2.399963 + roll(-.6, .6), out_by = std::sqrt((k + .4) / blades), x0 = tx + .075 * out_by * std::cos(way), z0 = tz + .075 * out_by * std::sin(way);
                const double tall = .46 * high * roll(.55, 1.08), bow = tall * (.10 + .55 * out_by * roll(.3, 1)), wide = roll(.0034, .0060), face = way + roll(-1.1, 1.1);
                const double dx = std::cos(way), dz = std::sin(way), ax = -std::sin(face), az = std::cos(face), strip = std::floor(roll(0, 7.999)) / 8;
                V at[4][2], light[4][2];
                const int parts = tall > .24 ? 3 : 2;  // (a short one is nearly straight)
                for (int h = 0; h <= parts; ++h) {
                    const double u = double(h) / parts, broad = wide * (h == 0 ? .8 : h == parts ? 0 : u < .6 ? 1 : .72), along = bow * u * u, up = tall * (u - .22 * u * u * bow / tall) - .02;
                    for (int side = 0; side < 2; ++side) {
                        const double w = side ? 1 : -1;
                        at[h][side] = {x0 + dx * along + ax * broad * w, up, z0 + dz * along + az * broad * w};
                        light[h][side] = {ax * w * .5 + dx * .35 * u, .75, az * w * .5 + dz * .35 * u};
                    }
                }
                auto corner = [&](int h, int side) { o.corner(at[h][side], {strip + (h == parts ? .0625 : side ? .121 : .004), .004 + .992 * h / parts, 0}, light[h][side]); };
                for (int h = 0; h < parts; ++h) {
                    corner(h, 0), corner(h, 1), corner(h + 1, 1);
                    if (h < parts - 1) corner(h, 0), corner(h + 1, 1), corner(h + 1, 0);
                }
            }
        }
        // Eight blades side by side, root at the bottom, as green as the cards' (theirs is one plain colour): a pale rib, fibres along it, the
        // foot bleached, some with a dry tip
        const int W = 128, T = 256, strip = W / 8;
        std::string tga("\0\0\2\0\0\0\0\0\0\0\0\0", 12);
        for (int v : {W, T}) tga += char(v & 255), tga += char(v >> 8);
        tga += char(32), tga += char(8);
        double tone[8], yellow[8], dry[8], fibre[W];
        for (int k = 0; k < 8; ++k) tone[k] = roll(.82, 1.2), yellow[k] = roll(-.05, .13), dry[k] = k % 3 == 1 ? roll(.55, .75) : roll(.86, .97);
        for (double& f : fibre) f = roll(-.10, .10);
        for (int y = 0; y < T; ++y)
            for (int x = 0; x < W; ++x) {
                const int k = x / strip;
                const double u = (y + .5) / T, across = std::abs((x % strip + .5) / strip * 2 - 1);
                const double rib = across < .14 ? .22 : 0, tip = std::min(1.0, std::max(0.0, (u - dry[k]) / .14)), pale = std::max(0.0, 1 - u / .16);
                const double lit = tone[k] * (1 + rib + fibre[x] + .10 * across + roll(-.03, .03)) * (.80 + .38 * u);
                double c[3] = {71 * (1 + yellow[k]), 94, 53 * (1 - yellow[k])};
                const double straw[3] = {142, 124, 76}, bleached[3] = {104, 108, 74};
                for (int i = 0; i < 3; ++i) c[i] += (straw[i] - c[i]) * .85 * tip, c[i] += (bleached[i] - c[i]) * .6 * pale;
                for (int i : {2, 1, 0}) tga += char(int(std::min(255.0, c[i] * lit)));
                tga += char(255);
            }
        std::ofstream picture(fs::u8path(out + "Data/Models/Forest/blades_color.tga"), std::ios::binary);
        picture << tga;
        const std::string xml = "<ColorMap>Data/Models/Forest/blades_color.tga</ColorMap><NormalMap>Data/Textures/diffusebump.tga</NormalMap>";
        if (!picture || !o.write(out + "Data/Models/Forest/blades.obj") || !object("blades", xml, "r=\"72\" g=\"92\" b=\"54\"")) {
            if (problem) *problem = "no blades of grass";
            return false;
        }
    }
    {
        const std::string xml = read(game + "Data/GrassTest/cattail_square.xml");
        Mesh m;
        if (xml.empty() || !load(game + tag(xml, "Model"), &m)) {
            if (problem) *problem = "no cattails";
            return false;
        }
        double foot = 1e9, cx = 0, cz = 0;
        for (const V& p : m.v) foot = std::min(foot, p.y), cx += p.x / m.v.size(), cz += p.z / m.v.size();
        Out o;
        for (size_t i = 0; i < m.f.size(); i += 3) {  // (as they stand, but narrow and as high as a man)
            const V p = m.v[m.f[i]], d = m.f[i + 2] >= 0 && m.f[i + 2] < int(m.vn.size()) ? m.vn[m.f[i + 2]] : V{0, 1, 0};
            o.corner({(p.x - cx) * 3.4, (p.y - foot) * 6.6 - .06, (p.z - cz) * 3.4}, m.vt[m.f[i + 1]], {d.x * .55, std::abs(d.y) * .55 + .45, d.z * .55});
        }
        if (!o.write(out + "Data/Models/Forest/cattails.obj") || !object("cattails", xml, "r=\"85\" g=\"90\" b=\"67\"")) {
            if (problem) *problem = "could not write cattails";
            return false;
        }
    }
    // Fallen leaves: small sprays off the game's young tree, lying every which way, some with an edge up
    const std::string xml = read(game + "Data/Objects/Plants/Trees/temperate/deciduous_sapling.xml");
    std::minstd_rand rng(7654321);
    auto roll = [&](double a, double b) { return a + (b - a) * double(rng() - 1) / 2147483645.0; };
    static const double part[][4] = {{.68, .20, .90, .39}, {.06, .22, .27, .52}, {.14, .72, .35, .97}, {.52, .70, .74, .90}};  // u0 v0 u1 v1
    Out o;
    for (int c = 0; c < 26; ++c) {
        const double turn = c * 2.399963, far = .62 * std::sqrt((c + .4) / 26), yaw = roll(0, 6.283185), size = roll(.045, .09), tilt = roll(-.3, .3), tip = roll(-.3, .3);
        const double* q = part[rng() % 4];
        const V x{std::cos(yaw), tilt, std::sin(yaw)}, z{-std::sin(yaw), tip, std::cos(yaw)};
        auto at = [&](double u, double v) {
            const double px = far * std::cos(turn), pz = far * std::sin(turn);
            o.corner({px + size * (u * x.x + v * z.x), .012 + size * (std::abs(tilt) + std::abs(tip)) * .8 + size * (u * x.y + v * z.y), pz + size * (u * x.z + v * z.z)},
                     {u > 0 ? q[2] : q[0], v > 0 ? q[3] : q[1], 0}, {-tilt * .5 * x.x, 1, -tip * .5 * z.z});
        };
        at(-1, -1), at(1, 1), at(1, -1), at(-1, -1), at(-1, 1), at(1, 1);
    }
    if (xml.empty() || !o.write(out + "Data/Models/Forest/fallen_leaves.obj") || !object("fallen_leaves", xml, "r=\"97\" g=\"111\" b=\"57\"")) {
        if (problem) *problem = "could not make the leaves";
        return false;
    }
    return true;
}
}  // namespace mapgen
