#include "tree_baker.h"
#include "card_baker.h"
#include "bark.h"
#include "stock_path.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <numeric>
#include <sstream>

namespace mapgen {
namespace {

namespace fs = std::filesystem;

struct V3 { double x = 0, y = 0, z = 0; };
V3 operator+(V3 a, V3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
V3 operator-(V3 a, V3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
V3 operator*(V3 a, double s) { return {a.x * s, a.y * s, a.z * s}; }
V3 cross(V3 a, V3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
double len(V3 a) { return std::sqrt(a.x * a.x + a.y * a.y + a.z * a.z); }
V3 unit(V3 a) { const double l = len(a); return l > 1e-12 ? a * (1 / l) : V3{0, 1, 0}; }

struct Corner { V3 p, n; double u, v; };
struct Tri { Corner c[3]; int cluster; };
struct Mesh { std::vector<Tri> tris; int clusters = 0; };
double area(const Tri& t) { return len(cross(t.c[1].p - t.c[0].p, t.c[2].p - t.c[0].p)) / 2; }

struct Box {
    V3 lo{1e30, 1e30, 1e30}, hi{-1e30, -1e30, -1e30};
    void add(V3 p) { lo = {std::min(lo.x, p.x), std::min(lo.y, p.y), std::min(lo.z, p.z)}; hi = {std::max(hi.x, p.x), std::max(hi.y, p.y), std::max(hi.z, p.z)}; }
    V3 middle() const { return (lo + hi) * 0.5; }
};
Box box_of(const std::vector<Tri>& t) { Box b; for (const Tri& a : t) for (const Corner& c : a.c) b.add(c.p); return b; }

bool read_text(const std::string& path, std::string* s) {
    std::ifstream f(StockPath(path), std::ios::binary);
    if (!f) return false;
    std::stringstream b; b << f.rdbuf(); *s = b.str();
    return true;
}
std::string node(const std::string& s, const char* name) {  // <Name> text </Name>
    const std::string open = std::string("<") + name + ">";
    const size_t i = s.find(open), j = s.find(std::string("</") + name, i);
    if (i == std::string::npos || j == std::string::npos) return "";
    std::string t = s.substr(i + open.size(), j - i - open.size());
    const size_t a = t.find_first_not_of(" \t\r\n"), b = t.find_last_not_of(" \t\r\n");
    return a == std::string::npos ? "" : t.substr(a, b - a + 1);
}
std::string attribute(const std::string& tag, const std::string& name) {  // (whole names: " s0=")
    for (size_t i = tag.find(name + "=\""); i != std::string::npos; i = tag.find(name + "=\"", i + 1))
        if (i > 0 && isspace((unsigned char)tag[i - 1])) { const size_t a = i + name.size() + 2; return tag.substr(a, tag.find('"', a) - a); }
    return "";
}
double number(const std::string& tag, const char* name, double other) { const std::string v = attribute(tag, name); return v.empty() ? other : strtod(v.c_str(), nullptr); }

// The engine's reading of an .obj, the model moved to its box's middle
bool read_obj(const std::string& path, Mesh* m) {
    std::string s;
    if (!read_text(path, &s)) return false;
    std::vector<V3> v, n; std::vector<std::pair<double, double>> t;
    std::vector<int> root; std::map<std::array<int64_t, 3>, int> same; std::vector<int> joint;
    auto find = [&](int a) { while (root[a] != a) a = root[a] = root[root[a]]; return a; };
    std::vector<int> first;
    for (size_t i = 0; i < s.size();) {
        size_t e = s.find('\n', i); if (e == std::string::npos) e = s.size();
        const std::string line = s.substr(i, e - i); i = e + 1;
        const char* p = line.c_str(); while (*p == ' ' || *p == '\t') ++p;
        char* q;
        if (p[0] == 'v' && (p[1] == ' ' || p[1] == 'n')) {
            V3 a; p += p[1] == 'n' ? 2 : 1; a.x = strtod(p, &q); a.y = strtod(q, &q); a.z = strtod(q, &q);
            if (line.find("vn") != std::string::npos) { n.push_back(a); continue; }
            v.push_back(a);
            const std::array<int64_t, 3> key = {std::llround(a.x * 10000), std::llround(a.y * 10000), std::llround(a.z * 10000)};
            auto it = same.emplace(key, (int)root.size()); if (it.second) root.push_back((int)root.size());
            joint.push_back(it.first->second);
        } else if (p[0] == 'v' && p[1] == 't') {
            const double a = strtod(p + 2, &q), b = strtod(q, &q); t.push_back({a, b});
        } else if (p[0] == 'f' && (p[1] == ' ' || p[1] == '\t')) {
            std::vector<std::array<int, 3>> c;
            for (p += 1; *p;) {
                while (*p == ' ' || *p == '\t' || *p == '\r') ++p;
                if (!*p) break;
                std::array<int, 3> k = {0, 0, 0};
                for (int j = 0; j < 3; ++j) { k[j] = (int)strtol(p, &q, 10); p = q; if (*p != '/') break; ++p; }
                while (*p && *p != ' ' && *p != '\t' && *p != '\r') ++p;
                for (int j = 0; j < 3; ++j) { const int size = (int)(j == 0 ? v.size() : j == 1 ? t.size() : n.size()); k[j] = k[j] < 0 ? size + k[j] : k[j] - 1; if (k[j] >= size) k[j] = -1; }
                if (k[0] < 0) return false;
                c.push_back(k);
            }
            for (size_t j = 1; j + 1 < c.size(); ++j) {
                Tri a; const std::array<int, 3>* k[3] = {&c[0], &c[j], &c[j + 1]};
                for (int w = 0; w < 3; ++w) {
                    a.c[w].p = v[(*k[w])[0]]; a.c[w].u = (*k[w])[1] >= 0 ? t[(*k[w])[1]].first : 0; a.c[w].v = (*k[w])[1] >= 0 ? t[(*k[w])[1]].second : 0;
                    a.c[w].n = (*k[w])[2] >= 0 ? n[(*k[w])[2]] : V3{0, 0, 0};
                }
                const V3 flat = unit(cross(a.c[1].p - a.c[0].p, a.c[2].p - a.c[0].p));
                for (Corner& w : a.c) if (len(w.n) < 1e-6) w.n = flat;
                root[find(joint[(*k[1])[0]])] = find(joint[(*k[0])[0]]); root[find(joint[(*k[2])[0]])] = find(joint[(*k[0])[0]]);
                first.push_back(joint[(*k[0])[0]]); m->tris.push_back(a);
            }
        }
    }
    if (m->tris.empty()) return false;
    std::map<int, int> ids;
    for (size_t i = 0; i < m->tris.size(); ++i) m->tris[i].cluster = ids.emplace(find(first[i]), (int)ids.size()).first->second;
    m->clusters = (int)ids.size();
    const V3 c = box_of(m->tris).middle();
    for (Tri& a : m->tris) for (Corner& w : a.c) w.p = w.p - c;
    return true;
}

struct Object { std::string xml, color, shader; Mesh mesh; };

void dress(std::vector<Tri>* tris, const Bark& bark, double scale) {
    std::vector<BarkCorner> c;
    for (const Tri& t : *tris) for (const Corner& k : t.c) c.push_back({k.p.x, k.p.y, k.p.z, k.u, k.v});
    lay_bark(&c, bark, scale);
    for (size_t i = 0; i < c.size(); ++i) { Corner& k = (*tris)[i / 3].c[i % 3]; k.u = c[i].u; k.v = c[i].v; }
}

struct Group { std::string xml; bool plant = false, turned = false; std::vector<Tri> tris; int clusters = 0; double area = 0, tint[3] = {0, 0, 0}; };

struct Placed {  // an object's place: q as the levels have it, scale per axis
    V3 t, s; double q[4];
    bool matrix = false; double r[16] = {};  // (or, in the older files the prefabs are, r0..r15: the turn's matrix by columns, as GetTSRinfo reads it)
    V3 turn(V3 p) const {
        if (matrix) return {r[0] * p.x + r[4] * p.y + r[8] * p.z, r[1] * p.x + r[5] * p.y + r[9] * p.z, r[2] * p.x + r[6] * p.y + r[10] * p.z};
        const V3 u{q[0], q[1], q[2]}; const V3 a = cross(u, p) * 2;
        return p + a * q[3] + cross(u, a);
    }
    bool turned() const {
        if (matrix) return std::abs(r[1]) + std::abs(r[2]) + std::abs(r[4]) + std::abs(r[6]) + std::abs(r[8]) + std::abs(r[9]) > 0.02;
        return std::abs(q[0]) + std::abs(q[1]) + std::abs(q[2]) > 0.02;
    }
};

// Each cluster's cards drawn in about their own middles
std::vector<Tri> shrunk(std::vector<Tri> all, double k) {
    for (Tri& t : all) {
        const V3 m = (t.c[0].p + t.c[1].p + t.c[2].p) * (1.0 / 3.0);
        for (Corner& c : t.c) c.p = m + (c.p - m) * k;
    }
    return all;
}

// Clusters left out, the others enlarged so that as much leaf is seen; the crown keeps its size
std::vector<Tri> thinner(const std::vector<Tri>& all, int clusters, int want_tris, double most) {
    std::vector<double> area_of(clusters, 0); std::vector<int> count(clusters, 0); std::vector<V3> middle(clusters); std::vector<int> order(clusters);
    double total = 0;
    for (const Tri& t : all) { const double a = area(t); area_of[t.cluster] += a; ++count[t.cluster]; total += a; for (const Corner& c : t.c) middle[t.cluster] = middle[t.cluster] + c.p * (1.0 / 3); }
    for (int i = 0; i < clusters; ++i) middle[i] = count[i] ? middle[i] * (1.0 / count[i]) : middle[i];
    // evenly over the crown: repeatedly the cluster furthest from those kept, big ones before small
    std::vector<double> away(clusters, 1e30); std::vector<char> kept(clusters, 0);
    const double usual = total / std::max(1, clusters);
    int tris = 0; double got = 0;
    for (int n = 0; n < clusters && tris < want_tris; ++n) {
        int best = -1; double most_so_far = -1;
        for (int i = 0; i < clusters; ++i) if (!kept[i] && count[i]) {
            const double worth = std::min(away[i], 1e6) * std::sqrt(std::min(2.0, area_of[i] / usual)) / std::sqrt(1 + count[i] / 12.0);
            if (worth > most_so_far) { most_so_far = worth; best = i; }
        }
        if (best < 0) break;
        kept[best] = 1; tris += count[best]; got += area_of[best];
        for (int i = 0; i < clusters; ++i) away[i] = std::min(away[i], len(middle[i] - middle[best]));
    }
    const double grow = std::min(most, std::sqrt(total / std::max(got, 1e-9)));
    const Box was = box_of(all); const V3 heart = was.middle();
    std::vector<Tri> out;
    for (const Tri& t : all) if (kept[t.cluster]) {
        Tri a = t;
        for (Corner& c : a.c) c.p = middle[t.cluster] + (c.p - middle[t.cluster]) * grow;
        out.push_back(a);
    }
    const Box now = box_of(out);
    const double kx = (was.hi.x - was.lo.x) / (now.hi.x - now.lo.x), ky = (was.hi.y - was.lo.y) / (now.hi.y - now.lo.y), kz = (was.hi.z - was.lo.z) / (now.hi.z - now.lo.z);
    for (Tri& t : out) for (Corner& c : t.c) {
        const V3 d = c.p - now.middle();
        c.p = heart + V3{d.x * std::min(1.0, kx), d.y * std::min(1.0, ky), d.z * std::min(1.0, kz)};
    }
    return out;
}

// The order in which a crown's clusters go as one walks away from it, the last to go first: evenly over the crown, repeatedly the cluster
// furthest from those already there, big ones before small
std::vector<int> crown_order(const std::vector<Tri>& all, int clusters) {
    std::vector<double> area_of(clusters, 0), away(clusters, 1e30); std::vector<int> count(clusters, 0), order(clusters, 0); std::vector<V3> middle(clusters); std::vector<char> kept(clusters, 0);
    double total = 0;
    for (const Tri& t : all) { const double a = area(t); area_of[t.cluster] += a; ++count[t.cluster]; total += a; for (const Corner& c : t.c) middle[t.cluster] = middle[t.cluster] + c.p * (1.0 / 3); }
    for (int i = 0; i < clusters; ++i) middle[i] = count[i] ? middle[i] * (1.0 / count[i]) : middle[i];
    const double usual = total / std::max(1, clusters);
    for (int n = 0; n < clusters; ++n) {
        int best = -1; double most = -1;
        for (int i = 0; i < clusters; ++i) if (!kept[i]) {
            const double worth = count[i] ? std::min(away[i], 1e6) * std::sqrt(std::min(2.0, area_of[i] / usual)) / std::sqrt(1 + count[i] / 12.0) : -0.5;
            if (worth > most) { most = worth; best = i; }
        }
        kept[best] = 1; order[best] = n;
        for (int i = 0; i < clusters; ++i) away[i] = std::min(away[i], len(middle[i] - middle[best]));
    }
    return order;
}

// The clusters of a crown that are still there where `share` of them are, each as much larger about its own middle as covers for the rest.
// The game shrinks them away one by one and lets the others grow (envobject.vert, CrownPoint), so where this one takes over from a fuller one
// both look the same. Its texture's u carries each cluster's place in the order (Model::CrownClusters takes it off again)
// The larger they are, the nearer the crown's own middle they stand: else the tree swelled as one walked away from it. `spread`: how wide a
// cluster is to how wide the crown is, squared (as their leaf is spread about the middles: that stays the same). Where the clusters are so large
// that this isn't enough, all of it shrinks
struct Crowned { V3 heart; double across = 0, up = 0; };  // (apart: a fir is far taller than it is wide)

Crowned crown_spread(const std::vector<Tri>& all, int clusters) {
    std::vector<double> area_of(clusters, 0); std::vector<V3> middle(clusters); std::vector<int> count(clusters, 0); double total = 0, in[2] = {}, out[2] = {};
    for (const Tri& t : all) { area_of[t.cluster] += area(t); ++count[t.cluster]; for (const Corner& c : t.c) middle[t.cluster] = middle[t.cluster] + c.p * (1.0 / 3); }
    Crowned k;
    for (int i = 0; i < clusters; ++i) if (count[i]) { middle[i] = middle[i] * (1.0 / count[i]); k.heart = k.heart + middle[i] * area_of[i]; total += area_of[i]; }
    k.heart = k.heart * (1.0 / std::max(total, 1e-9));
    for (int i = 0; i < clusters; ++i) if (count[i]) { const V3 d = middle[i] - k.heart; out[0] += (d.x * d.x + d.z * d.z) * area_of[i]; out[1] += d.y * d.y * area_of[i]; }
    for (const Tri& t : all) for (const Corner& c : t.c) { const V3 d = c.p - middle[t.cluster]; in[0] += (d.x * d.x + d.z * d.z) * area(t) / 3; in[1] += d.y * d.y * area(t) / 3; }
    k.across = in[0] / std::max(out[0], 1e-9); k.up = in[1] / std::max(out[1], 1e-9);
    return k;
}

// (envobject.vert's CrownPoint has the same: change both)
struct Grown { double size, in; };
Grown grown(double spread, double grow) {
    const double in = std::sqrt(std::max(0.25, 1 - (grow * grow - 1) * spread)), all = std::sqrt((1 + spread) / (in * in + grow * grow * spread));
    return {grow * all, in * all};
}

std::vector<Tri> crown_of(const std::vector<Tri>& all, int clusters, const std::vector<int>& order, const Crowned& crown, double share, double grow) {
    const Grown a_by = grown(crown.across, grow), u_by = grown(crown.up, grow);
    std::vector<int> count(clusters, 0); std::vector<V3> middle(clusters);
    for (const Tri& t : all) { ++count[t.cluster]; for (const Corner& c : t.c) middle[t.cluster] = middle[t.cluster] + c.p * (1.0 / 3); }
    std::vector<Tri> out;
    for (const Tri& t : all) if (order[t.cluster] + 0.5 < share * clusters) {
        const V3 m = middle[t.cluster] * (1.0 / count[t.cluster]);
        Tri a = t;
        const V3 h = crown.heart, d = m - h;
        for (Corner& c : a.c) c.p = h + V3{d.x * a_by.in + (c.p.x - m.x) * a_by.size, d.y * u_by.in + (c.p.y - m.y) * u_by.size, d.z * a_by.in + (c.p.z - m.z) * a_by.size}, c.u += 2.0 * order[t.cluster];
        out.push_back(a);
    }
    return out;
}

// A crown is lit as one round thing, not as a heap of cards: normals mostly outward
void round_light(std::vector<Tri>* tris, double how_much) {
    const Box b = box_of(*tris); const V3 c = b.middle() - V3{0, (b.hi.y - b.lo.y) * 0.2, 0};
    const double w = std::max(1e-6, (b.hi.x - b.lo.x + b.hi.z - b.lo.z) / 4), h = std::max(1e-6, (b.hi.y - b.lo.y) / 2);
    for (Tri& t : *tris) for (Corner& k : t.c) {
        const V3 d = k.p - c; const V3 out = unit({d.x / w, d.y / h, d.z / w});
        V3 n = unit(k.n); if (n.x * out.x + n.y * out.y + n.z * out.z < 0) n = n * -1;
        k.n = unit(n * (1 - how_much) + out * how_much);
    }
}

bool write_text(const std::string& path, const std::string& s) {
    std::error_code e; fs::create_directories(fs::u8path(path).parent_path(), e);
    std::ofstream f(fs::u8path(path), std::ios::binary); f.write(s.data(), (std::streamsize)s.size());
    return (bool)f;
}

std::string fmt(const char* f, double a) { char b[48]; snprintf(b, sizeof b, f, a); for (char* p = b; *p; ++p) if (*p == ',') *p = '.'; return b; }

bool write_obj(const std::string& path, const std::vector<Tri>& tris) {
    std::string v, vt, vn, f; std::map<std::string, int> seen[3]; std::string* lists[3] = {&v, &vt, &vn};
    auto index = [&](int which, const std::string& line) { auto it = seen[which].emplace(line, (int)seen[which].size() + 1); if (it.second) *lists[which] += line; return it.first->second; };
    for (const Tri& t : tris) {
        f += "f";
        for (const Corner& c : t.c) {
            const int a = index(0, "v " + fmt("%.4f", c.p.x) + " " + fmt("%.4f", c.p.y) + " " + fmt("%.4f", c.p.z) + "\n"), b = index(1, "vt " + fmt("%.5f", c.u) + " " + fmt("%.5f", c.v) + "\n"),
                      n = index(2, "vn " + fmt("%.3f", c.n.x) + " " + fmt("%.3f", c.n.y) + " " + fmt("%.3f", c.n.z) + "\n");
            f += " " + std::to_string(a) + "/" + std::to_string(b) + "/" + std::to_string(n);
        }
        f += "\n";
    }
    return write_text(path, v + vt + vn + f);
}

// The source object's own file with another model, and its draw range
std::string object_xml(std::string s, const std::string& model, int near_m, int far_m) {
    size_t i = s.find("<Model>"), j = s.find("</Model>");
    s.replace(i, j - i, "<Model>" + model);
    if (near_m || far_m) s.insert(s.rfind("</Object>"), "\t<DrawRange near=\"" + std::to_string(near_m) + "\" far=\"" + std::to_string(far_m) + "\"/>\n");
    return s;
}

struct Wanted { const char* name; const char* prefab; };
const Wanted kTrees[] = {
    {"elm_small", "elm_small"}, {"elm_large", "elm_large"}, {"elm_dead", "elm_dead"}, {"fir_tree", "fir_tree"}, {"fir_tree_sparse", "fir_tree_sparse"}, {"fir_tree_capped", "fir_tree_capped"},
    {"fir_dead", "fir_dead"}, {"pine", "temperate/med_dirty_pineneedles"}, {"lugaru_tree", "lugaru_tree"}};
const int kMid = 120, kAway = 280, kFar = 280;  // metres: where the fewer leaves, and the fewest, begin; how far the smaller boughs go

}  // namespace

std::vector<Tree> bake_trees(const std::string& game, const std::string& out, std::string* problem) {
    std::vector<Tree> trees; std::map<std::string, Object> objects;
    auto stop = [&](const std::string& what) { if (problem) *problem = what; return std::vector<Tree>(); };
    for (const Wanted& want : kTrees) {
        std::string s;
        if (!read_text(game + "/Data/Objects/Plants/Trees/prefabs/" + want.prefab + ".xml", &s)) return stop(std::string("no prefab ") + want.prefab);
        std::map<std::string, Group> groups;
        for (size_t i = s.find("<EnvObject "); i != std::string::npos; i = s.find("<EnvObject ", i + 1)) {
            const std::string tag = s.substr(i, s.find('>', i) - i), file = attribute(tag, "type_file");
            if (!objects.count(file)) {
                Object o;
                if (!read_text(game + "/" + file, &o.xml)) return stop("no object " + file);
                o.color = node(o.xml, "ColorMap"); o.shader = node(o.xml, "ShaderName");
                if (!read_obj(game + "/" + node(o.xml, "Model"), &o.mesh)) return stop("no model for " + file);
                objects[file] = o;
            }
            const Object& o = objects[file];
            Group& g = groups[o.color + "|" + o.shader];
            if (g.xml.empty()) { g.xml = o.xml; g.plant = o.shader.compare(0, 5, "plant") == 0; }
            Placed at = {{number(tag, "t0", 0), number(tag, "t1", 0), number(tag, "t2", 0)}, {number(tag, "s0", 1), number(tag, "s1", 1), number(tag, "s2", 1)},
                         {number(tag, "q0", 0), number(tag, "q1", 0), number(tag, "q2", 0), number(tag, "q3", 1)}};
            // (no quaternion: the matrix, as the engine falls back to it; without either, no turn)
            if (tag.find(" q0=") == std::string::npos && tag.find(" r0=") != std::string::npos) {
                at.matrix = true;
                for (int k = 0; k < 16; ++k) at.r[k] = number(tag, ("r" + std::to_string(k)).c_str(), k % 5 == 0 ? 1 : 0);
            }
            double mine = 0;
            for (Tri t : o.mesh.tris) {
                for (Corner& c : t.c) {
                    c.p = at.t + at.turn({c.p.x * at.s.x, c.p.y * at.s.y, c.p.z * at.s.z});
                    c.n = unit(at.turn({c.n.x / at.s.x, c.n.y / at.s.y, c.n.z / at.s.z}));
                }
                t.cluster += g.clusters; mine += area(t); g.tris.push_back(t);
            }
            // (a part turned in its place: its texture's normals stay behind, the shader takes the corners' own)
            g.turned = g.turned || at.turned();
            g.clusters += o.mesh.clusters; g.area += mine;
            const char* rgb[3] = {"color_r", "color_g", "color_b"};
            for (int c = 0; c < 3; ++c) g.tint[c] += mine * number(tag, rgb[c], 1);
        }
        const Group* crown = nullptr; const Group* trunk = nullptr; double wood = 0; Box whole;
        for (auto& g : groups) {
            if (!g.second.turned || g.second.plant) continue;
            std::string& x = g.second.xml;
            const size_t a = x.find("<ShaderName>") + 12, b = x.find("</ShaderName>");
            const std::string was = x.substr(a, b - a);
            x.replace(a, b - a, (was.compare(0, 9, "envobject") == 0 ? was : "envobject #TANGENT") + " #TURNED");
        }
        for (const auto& g : groups) {
            const Group*& k = g.second.plant ? crown : trunk;
            const Box b = box_of(g.second.tris);
            if (!g.second.plant) wood += g.second.area;
            // (the trunk is what reaches lowest, the crown what has most leaf)
            if (!k || (g.second.plant ? g.second.area > k->area : b.lo.y < box_of(k->tris).lo.y)) k = &g.second;
            whole.add(b.lo); whole.add(b.hi);
        }
        if (!trunk || !crown) return stop(std::string("no trunk or crown in ") + want.name);
        const Box tb = box_of(trunk->tris); const double tall = tb.hi.y - tb.lo.y;
        Box foot; double girth = 0;
        for (const Tri& t : trunk->tris) for (const Corner& c : t.c) if (c.p.y < tb.lo.y + tall * 0.04) foot.add(c.p);
        const V3 origin{foot.middle().x, tb.lo.y, foot.middle().z};
        Box breast;
        for (const Tri& t : trunk->tris) for (const Corner& c : t.c) if (c.p.y > tb.lo.y + tall * 0.05 && c.p.y < tb.lo.y + tall * 0.25) breast.add(c.p);
        girth = breast.hi.x > breast.lo.x ? std::min(breast.hi.x - breast.lo.x, breast.hi.z - breast.lo.z) / 2 : 0.3;

        Tree tree; tree.name = want.name; tree.height = whole.hi.y - origin.y; tree.trunk_radius = girth;
        const Box cb = box_of(crown->tris); tree.crown_radius = (cb.hi.x - cb.lo.x + cb.hi.z - cb.lo.z) / 4;
        bool written = true;
        // What global illumination's rays meet in the crown's place, whatever its distance: a fifth of its clusters, solid,
        // each card shrunk to what its picture's leaves cover (they are 14 to 30 % of it), so as much light comes through
        double solid = 0.28; const char* gain = " r=\"1\" g=\"1\" b=\"1\"";
        const std::string picture = node(crown->xml, "ColorMap");
        if (picture.find("evergreen_sapling") != std::string::npos) { solid = 0.14; gain = " r=\"1.45\" g=\"1.75\" b=\"1.35\""; }  // (its picture is dark between the needles)
        else if (picture.find("winter_bush") != std::string::npos) solid = 0.22;
        else if (picture.find("dead_bleached") != std::string::npos) solid = 0.24;
        std::vector<Tri> gi = shrunk(thinner(crown->tris, crown->clusters, std::max(250, (int)crown->tris.size() / 5), 2.2), std::sqrt(solid));
        const V3 gi_middle = box_of(gi).middle();
        for (Tri& t : gi) for (Corner& k : t.c) k.p = k.p - gi_middle;
        written = written && write_obj(out + "/Data/Models/Forest/" + tree.name + "_gi.obj", gi);
        std::string crown_tag; const Crowned spread = crown_spread(crown->tris, crown->clusters);
        auto with_gi = [&](std::string xml, const V3& c) {
            const V3 d = gi_middle - c;
            const V3 h = spread.heart - c;
            xml.insert(xml.rfind("</Object>"), crown_tag + " spread=\"" + fmt("%.6f", spread.across) + "\" spread_up=\"" + fmt("%.6f", spread.up) + "\" x=\"" + fmt("%.4f", h.x) + "\" y=\"" + fmt("%.4f", h.y) + "\" z=\"" + fmt("%.4f", h.z) + "\"/>\n");
            xml.insert(xml.rfind("</Object>"), "\t<GiModel x=\"" + fmt("%.4f", d.x) + "\" y=\"" + fmt("%.4f", d.y) + "\" z=\"" + fmt("%.4f", d.z) + "\"" + gain + ">Data/Models/Forest/" + tree.name + "_gi.obj</GiModel>\n");
            return xml;
        };
        // All of the tree on a card, for afar. (Its picture missing: the tree goes on as it did, triangles however far off)
        std::vector<Tri> leaves = crown->tris; round_light(&leaves, 0.6);  // (all versions lit alike)
        Card card; V3 card_middle;
        std::vector<CardTri> all_of_it; std::vector<CardPart> all_parts;
        auto on_card = [&](const Group& g, const std::vector<Tri>& tris) {
            CardPart p; p.color = node(g.xml, "ColorMap"); p.through = node(g.xml, "TranslucencyMap"); p.wood = !g.plant;
            for (int k = 0; k < 3; ++k) p.tint[k] = (float)(g.tint[k] / std::max(g.area, 1e-9));
            for (const Tri& t : tris) {
                CardTri a; a.part = (int)all_parts.size();
                for (int w = 0; w < 3; ++w) { const Corner& c = t.c[w]; a.c[w] = {{(float)c.p.x, (float)c.p.y, (float)c.p.z}, {(float)c.n.x, (float)c.n.y, (float)c.n.z}, (float)c.u, (float)c.v}; }
                all_of_it.push_back(a);
            }
            all_parts.push_back(p);
        };
        const auto aside = [&](const Group& g) { return &g != trunk && &g != crown && g.area > (g.plant ? crown->area * 0.1 : wood * 0.1); };
        on_card(*trunk, trunk->tris); on_card(*crown, leaves);
        for (const auto& g : groups) if (aside(g.second)) on_card(g.second, g.second.tris);
        const std::string card_file = "Data/Models/Forest/" + tree.name + "_card";
        const bool carded = bake_card(game, out + "/" + card_file, all_of_it, all_parts, &card);
        if (carded) card_middle = {card.centre[0], card.centre[1], card.centre[2]};
        auto with_card = [&](std::string xml, const char* what, const V3& c) {
            if (!carded) return xml;
            std::string tag = "\t<Card at=\"" + std::to_string(card.at) + (strcmp(what, "leaves_mid") ? "\"/>\n" : "\" until=\"1\"/>\n");
            if (!strncmp(what, "far", 3)) {
                const V3 d = card_middle - c;
                tag = "\t<Card at=\"" + std::to_string(strcmp(what, "far") ? 0 : card.at) + "\" x=\"" + fmt("%.4f", d.x) + "\" y=\"" + fmt("%.4f", d.y) + "\" z=\"" + fmt("%.4f", d.z) + "\" radius=\"" + fmt("%.4f", card.radius) +
                      "\" r=\"" + fmt("%.3f", card.through[0]) + "\" g=\"" + fmt("%.3f", card.through[1]) + "\" b=\"" + fmt("%.3f", card.through[2]) + "\">" + card_file + "</Card>\n";
            }
            xml.insert(xml.rfind("</Object>"), tag);
            return xml;
        };
        auto part = [&](const char* what, const Group& g, std::vector<Tri> tris, int near_m, int far_m) {
            const V3 c = box_of(tris).middle();
            for (Tri& t : tris) for (Corner& k : t.c) k.p = k.p - c;
            const std::string id = tree.name + "_" + what, model = "Data/Models/Forest/" + id + ".obj";
            TreePart p; p.file = "Data/Objects/Forest/" + id + ".xml"; p.near_m = near_m; p.far_m = far_m; p.tris = (int)tris.size();
            p.centre[0] = c.x - origin.x; p.centre[1] = c.y - origin.y; p.centre[2] = c.z - origin.z;
            for (int k = 0; k < 3; ++k) p.tint[k] = g.tint[k] / std::max(g.area, 1e-9);
            written = written && write_obj(out + "/" + model, tris) && write_text(out + "/" + p.file, with_card(&g == crown ? with_gi(object_xml(g.xml, model, near_m, far_m), c) : object_xml(g.xml, model, near_m, far_m), what, c));
            tree.parts.push_back(p);
        };
        // (the cards keep the game's bark: in our pictures it has the same mean colour)
        const auto wooden = [&](Group* g) {
            const Bark* bark = strstr(want.name, "_dead") ? nullptr : bark_for(node(g->xml, "ColorMap"));  // (bare wood has none)
            if (!bark) return;
            dress(&g->tris, *bark, strcmp(want.name, "elm_large") ? strcmp(want.name, "pine") ? 0.8 : 0.5 : 0.42);
            g->xml = bark_xml(node(g->xml, "Model"), *bark);
        };
        for (auto& g : groups) if (&g.second == trunk || (aside(g.second) && !g.second.plant)) wooden(&g.second);
        part("trunk", *trunk, trunk->tris, 0, 1000);  // (as far as one sees: crowns on the horizon hung in the air)
        int extra = 0;
        for (const auto& g : groups) if (aside(g.second)) part(("more" + std::to_string(++extra)).c_str(), g.second, g.second.tris, 0, kFar);
        // (envobject.vert's CrownPoint: past 50 m the share of its clusters that is there falls with the distance ^ 1.85, to 0.0435 at 272 m, and
        // those of the next 0.3 of that share are on their way out. Each of these has all that may still be seen where it begins, 4 % nearer)
        const std::vector<int> order = crown_order(crown->tris, crown->clusters);
        const double all_of = 1.01, mid_of = 1.3 * std::pow(50.0 / (kMid * 0.95), 1.85), least = 0.0436 * std::min(3.5, 1 + spread.across / 0.035), away_of = 1.3 * least;  // (large boughs, a fir's: with as few left as of a pine's hundreds of small ones it was a thin pale pole)
        std::vector<Tri> mid = crown_of(leaves, crown->clusters, order, spread, mid_of, std::sqrt(1 / mid_of)), away = crown_of(leaves, crown->clusters, order, spread, away_of, std::sqrt(1 / away_of));
        leaves = crown_of(leaves, crown->clusters, order, spread, all_of, 1);
        auto crowned = [&](double share, double grow) { return "\t<Crown clusters=\"" + std::to_string(crown->clusters) + "\" share=\"" + fmt("%.5f", share) + "\" least=\"" + fmt("%.5f", least) + "\" size=\"" + fmt("%.5f", grown(spread.across, grow).size) + "\" in=\"" + fmt("%.5f", grown(spread.across, grow).in) + "\" size_up=\"" + fmt("%.5f", grown(spread.up, grow).size) + "\" in_up=\"" + fmt("%.5f", grown(spread.up, grow).in) + "\""; };
        crown_tag = crowned(1.3, 1);
        part("leaves", *crown, leaves, 0, kMid);
        written = written && write_text(out + "/Data/Objects/Forest/" + tree.name + "_leaves_whole.xml", with_gi(object_xml(crown->xml, "Data/Models/Forest/" + tree.name + "_leaves.obj", 0, 0), box_of(leaves).middle()));  // (one model at any distance: an arena's)
        crown_tag = crowned(mid_of, std::sqrt(1 / mid_of));
        part("leaves_mid", *crown, mid, kMid, kAway);
        crown_tag = crowned(away_of, std::sqrt(1 / away_of));
        part("far", *crown, away, kAway, 0); part("far_only", *crown, away, 0, 0);
        if (!written) return stop("can't write under " + out);
        trees.push_back(tree);
    }
    return trees;
}

bool bake_logs(const std::string& game, const std::string& out, std::string* problem) {
    static const struct { const char* name; double scale; } kLogs[] = {{"broken_branch", 0.5}, {"evergreen_log", 0.4}, {"small_evergreen_log", 0.5}, {"evergreen_roots", 0.85}, {"evergreen_stump", 0.21}};
    for (const auto& log : kLogs) for (const char* wood : {"_mossy", "_rotting"}) {
        const std::string id = std::string(log.name) + wood;
        Object o;
        if (!read_text(game + "/Data/Objects/Plants/Trees/temperate/" + id + ".xml", &o.xml)) {
            if (problem) *problem = "no " + id;
            return false;
        }
        const Bark* bark = bark_for(node(o.xml, "ColorMap"));
        const std::string model = "Data/Models/Forest/" + id + ".obj";
        if (!bark || !read_obj(game + "/" + node(o.xml, "Model"), &o.mesh)) { if (problem) *problem = "no bark or model for " + id; return false; }
        dress(&o.mesh.tris, *bark, log.scale);
        if (!write_obj(out + "/" + model, o.mesh.tris) || !write_text(out + "/Data/Objects/Forest/" + id + ".xml", bark_xml(model, *bark))) { if (problem) *problem = "can't write " + id; return false; }
    }
    return true;
}

bool write_tree_list(const std::vector<Tree>& trees, const std::string& path) {
    std::string o = "[\n";
    for (size_t i = 0; i < trees.size(); ++i) {
        const Tree& t = trees[i];
        o += " {\"name\": \"" + t.name + "\", \"height\": " + fmt("%.2f", t.height) + ", \"crown_radius\": " + fmt("%.2f", t.crown_radius) + ", \"trunk_radius\": " + fmt("%.2f", t.trunk_radius) + ", \"parts\": [\n";
        for (size_t k = 0; k < t.parts.size(); ++k) {
            const TreePart& p = t.parts[k];
            o += "  {\"file\": \"" + p.file + "\", \"centre\": [" + fmt("%.4f", p.centre[0]) + ", " + fmt("%.4f", p.centre[1]) + ", " + fmt("%.4f", p.centre[2]) + "], \"tint\": [" + fmt("%.3f", p.tint[0]) + ", " +
                 fmt("%.3f", p.tint[1]) + ", " + fmt("%.3f", p.tint[2]) + "], \"near\": " + std::to_string(p.near_m) + ", \"far\": " + std::to_string(p.far_m) + ", \"tris\": " + std::to_string(p.tris) + "}" + (k + 1 < t.parts.size() ? ",\n" : "]}");
        }
        o += i + 1 < trees.size() ? ",\n" : "\n";
    }
    return write_text(path, o + "]\n");
}

}  // namespace mapgen
