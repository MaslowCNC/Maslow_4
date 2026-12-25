// octoroute.cpp - a small negotiated-congestion ("PathFinder") router for one-off edits of a KiCad board.
// Grid router: 45/90 degree tracks, no turn sharper than 90 degrees, layers F.Cu / In2.Cu / B.Cu, through vias.
// Nets keep their present copper until something is in its way; then they are ripped up and routed again, and nets
// that fight for the same place pay more for it each round until nobody overlaps.  Input and output are plain text,
// written and read by octoroute.py.      c++ -O3 -march=native -std=c++17 -o octoroute octoroute.cpp
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iostream>
#include <map>
#include <queue>
#include <set>
#include <sstream>
#include <string>
#include <vector>
using namespace std;
struct P2 { double x, y; };
struct Shape { int net, mask; double clr; int kind; vector<P2> p; double r; int cls; double bx0, by0, bx1, by1; };
// kind 0 = capsule (p[0]-p[1], half width r), 1 = polygon.  cls 0 copper, 1 board edge or unplated hole, 2 unplated hole
// (hole clearance only), 3 neither tracks nor vias, 4 drill, 5 a surface pad (no via in or at it), 6 no tracks
struct Seg { int l; P2 a, b; };                      // l = 0 F, 1 In2, 2 B
struct Via { P2 a; };
struct Route { vector<Seg> s; vector<Via> v; };
struct Access { int l; double x, y, r; int kind; vector<P2> p; double k; };   // kind 0 disc, 1 polygon
struct Net { string name; double hw, clr, viar, viad; vector<vector<Access>> g; Route r; bool has = false, dirty = false; int fails = 0; };
static double X0, Y0, S; static int NX, NY; static const int NL = 3;
static vector<Shape> st; static vector<Net> nets;
static double lc[3] = {1.0, 1.25, 1.1}, VIA = 2.5, T45 = 0.15, T90 = 0.7, EDGE = 0.5, HOLE = 0.25, MARG = 0.01;
static vector<float> zone[3]; static vector<float> hist_[3]; static vector<uint8_t> region;
static inline int id(int i, int j) { return j * NX + i; }
static double segd2(double px, double py, const P2 &a, const P2 &b) {
    double dx = b.x - a.x, dy = b.y - a.y, L = dx * dx + dy * dy, t = L > 0 ? ((px - a.x) * dx + (py - a.y) * dy) / L : 0;
    t = t < 0 ? 0 : t > 1 ? 1 : t; double ex = a.x + t * dx - px, ey = a.y + t * dy - py; return ex * ex + ey * ey; }
static bool inside(double x, double y, const vector<P2> &p) {
    bool c = false; size_t n = p.size();
    for (size_t i = 0, j = n - 1; i < n; j = i++) if ((p[i].y > y) != (p[j].y > y) && x < (p[j].x - p[i].x) * (y - p[i].y) / (p[j].y - p[i].y) + p[i].x) c = !c;
    return c; }
static double dist(double x, double y, const Shape &s) {           // to the copper's edge (0 inside)
    if (s.kind == 0) return max(0.0, sqrt(segd2(x, y, s.p[0], s.p[1])) - s.r);
    if (s.cls != 1 && inside(x, y, s.p)) return 0;
    double d = 1e18; for (size_t i = 0, j = s.p.size() - 1; i < s.p.size(); j = i++) d = min(d, segd2(x, y, s.p[j], s.p[i])); return sqrt(d); }
static double segseg(const P2 &a, const P2 &b, const P2 &c, const P2 &d) {
    auto cr = [](P2 o, P2 p, P2 q) { return (p.x - o.x) * (q.y - o.y) - (p.y - o.y) * (q.x - o.x); };
    double d1 = cr(c, d, a), d2 = cr(c, d, b), d3 = cr(a, b, c), d4 = cr(a, b, d);
    if (((d1 > 0) != (d2 > 0)) && ((d3 > 0) != (d4 > 0)) && d1 != 0 && d2 != 0 && d3 != 0 && d4 != 0) return 0;
    return sqrt(min(min(segd2(a.x, a.y, c, d), segd2(b.x, b.y, c, d)), min(segd2(c.x, c.y, a, b), segd2(d.x, d.y, a, b)))); }
template <class F> static void raster(const Shape &s, double R, F f) {
    int i0 = max(0, (int)ceil((s.bx0 - R - X0) / S)), i1 = min(NX - 1, (int)floor((s.bx1 + R - X0) / S));
    int j0 = max(0, (int)ceil((s.by0 - R - Y0) / S)), j1 = min(NY - 1, (int)floor((s.by1 + R - Y0) / S));
    for (int j = j0; j <= j1; j++) for (int i = i0; i <= i1; i++) if (dist(X0 + i * S, Y0 + j * S, s) < R) f(id(i, j)); }
static void box(Shape &s) { s.bx0 = s.by0 = 1e9; s.bx1 = s.by1 = -1e9; for (auto &q : s.p) { s.bx0 = min(s.bx0, q.x); s.bx1 = max(s.bx1, q.x); s.by0 = min(s.by0, q.y); s.by1 = max(s.by1, q.y); }
    if (s.kind == 0) { s.bx0 -= s.r; s.by0 -= s.r; s.bx1 += s.r; s.by1 += s.r; } }
static double need(const Net &n, const Shape &s, bool via) {       // distance the centre line (or via centre) must keep from the shape
    double w = via ? n.viar : n.hw;
    if (s.cls == 1) return w + EDGE; if (s.cls == 2) return w + HOLE; if (s.cls == 3) return w; if (s.cls == 4) return via ? n.viad / 2 + 0.25 : -1;
    if (s.cls == 5) return via ? w + 0.05 : -1; if (s.cls == 6) return via ? -1 : w;
    return w + max(n.clr, s.clr); }
static Shape cap(int l, P2 a, P2 b, double r) { Shape s; s.net = 0; s.mask = l < 0 ? 15 : 1 << l; s.clr = 0; s.kind = 0; s.p = {a, b}; s.r = r; s.cls = 0; box(s); return s; }
static vector<uint8_t> bt[3], bv; static vector<uint8_t> softT[3], softV; static vector<float> G; static vector<uint32_t> Par; static vector<uint16_t> Stamp; static uint16_t stamp = 0;
static void maps(int k) {
    Net &n = nets[k]; size_t N = (size_t)NX * NY;
    for (int l = 0; l < 3; l++) softT[l].assign(N, 0); softV.assign(N, 0);
    static vector<array<vector<uint8_t>, 4>> cache(nets.size());      // what never moves is drawn once per net
    if (cache[k][3].empty()) {
        for (auto &m : cache[k]) m.assign(N, 0);
        for (size_t q = 0; q < N; q++) if (!region[q]) for (auto &m : cache[k]) m[q] = 1;
        for (auto &s : st) { if (s.net == k && s.cls != 4) continue;
            double R = need(n, s, false) + MARG; if (R > MARG) for (int l = 0; l < 3; l++) if (s.mask >> l & 1) raster(s, R, [&](int q) { cache[k][l][q] = 1; });
            R = need(n, s, true) + MARG; if (R > MARG) raster(s, R, [&](int q) { cache[k][3][q] = 1; }); } }
    for (int l = 0; l < 3; l++) bt[l] = cache[k][l]; bv = cache[k][3];
    for (size_t m = 0; m < nets.size(); m++) { if ((int)m == k || !nets[m].has) continue; Net &o = nets[m]; double c = max(n.clr, o.clr) + MARG;
        for (auto &g : o.r.s) { Shape s = cap(g.l, g.a, g.b, o.hw); raster(s, n.hw + c, [&](int q) { if (softT[g.l][q] < 250) softT[g.l][q]++; }); raster(s, n.viar + c, [&](int q) { if (softV[q] < 250) softV[q]++; }); }
        for (auto &g : o.r.v) { Shape s = cap(-1, g.a, g.a, o.viar); raster(s, n.hw + c, [&](int q) { for (int l = 0; l < 3; l++) if (softT[l][q] < 250) softT[l][q]++; }); raster(s, n.viar + c, [&](int q) { if (softV[q] < 250) softV[q]++; }); } } }
static bool clash(int a, int b, vector<pair<int, P2>> *where = nullptr) {      // exact geometry
    Net &n = nets[a], &o = nets[b]; if (!n.has || !o.has) return false; double c = max(n.clr, o.clr) - 0.002; bool hit = false;
    auto mark = [&](int l, P2 p) { hit = true; if (where) where->push_back({l, p}); };
    for (auto &s : n.r.s) { for (auto &t : o.r.s) if (s.l == t.l && segseg(s.a, s.b, t.a, t.b) < n.hw + o.hw + c) { double L = hypot(s.b.x - s.a.x, s.b.y - s.a.y); int m = max(1, (int)(L / S));
                for (int i = 0; i <= m; i++) { P2 q{s.a.x + (s.b.x - s.a.x) * i / m, s.a.y + (s.b.y - s.a.y) * i / m}; if (sqrt(segd2(q.x, q.y, t.a, t.b)) < n.hw + o.hw + c + S) mark(s.l, q); } hit = true; }
        for (auto &v : o.r.v) if (sqrt(segd2(v.a.x, v.a.y, s.a, s.b)) < n.hw + o.viar + c) mark(s.l, v.a); }
    for (auto &v : n.r.v) { for (auto &t : o.r.s) if (sqrt(segd2(v.a.x, v.a.y, t.a, t.b)) < n.viar + o.hw + c) mark(t.l, v.a);
        for (auto &w : o.r.v) if (hypot(v.a.x - w.a.x, v.a.y - w.a.y) < n.viar + o.viar + c) for (int l = 0; l < 3; l++) mark(l, v.a); }
    return hit; }
static string badStatic(int k) {
    Net &n = nets[k]; char b[200];
    for (auto &s : st) { if (s.net == k || s.cls == 5) continue;
        for (auto &g : n.r.s) if (s.mask >> g.l & 1) { double R = need(n, s, false) - 0.002; if (R <= 0) continue; double L = hypot(g.b.x - g.a.x, g.b.y - g.a.y); int m = max(1, (int)ceil(L / 0.05));
            for (int i = 0; i <= m; i++) { double x = g.a.x + (g.b.x - g.a.x) * i / m, y = g.a.y + (g.b.y - g.a.y) * i / m; if (dist(x, y, s) < R) { snprintf(b, 200, "track L%d at (%.2f,%.2f) near shape net %d cls %d (%.2f,%.2f)", g.l, x, y, s.net, s.cls, s.p[0].x, s.p[0].y); return b; } } }
        for (auto &v : n.r.v) if (need(n, s, true) > 0 && dist(v.a.x, v.a.y, s) < need(n, s, true) - 0.002) { snprintf(b, 200, "via (%.2f,%.2f) near shape net %d cls %d (%.2f,%.2f)", v.a.x, v.a.y, s.net, s.cls, s.p[0].x, s.p[0].y); return b; } }
    return ""; }
static const int DX[8] = {1, 1, 0, -1, -1, -1, 0, 1}, DY[8] = {0, 1, 1, 1, 0, -1, -1, -1};
struct QE { float f; uint32_t s; bool goal; bool operator<(const QE &o) const { return f > o.f; } };
static void nodesOf(const Access &a, vector<pair<int, float>> &out) {   // access nodes with their extra cost
    double x0, y0, x1, y1; if (a.kind == 0) { x0 = a.x - a.r; x1 = a.x + a.r; y0 = a.y - a.r; y1 = a.y + a.r; }
    else { x0 = y0 = 1e9; x1 = y1 = -1e9; for (auto &q : a.p) { x0 = min(x0, q.x); x1 = max(x1, q.x); y0 = min(y0, q.y); y1 = max(y1, q.y); } }
    for (int j = max(0, (int)ceil((y0 - Y0) / S)); j <= min(NY - 1, (int)floor((y1 - Y0) / S)); j++) for (int i = max(0, (int)ceil((x0 - X0) / S)); i <= min(NX - 1, (int)floor((x1 - X0) / S)); i++) {
        double x = X0 + i * S, y = Y0 + j * S; if (a.kind == 0 ? hypot(x - a.x, y - a.y) > a.r + 1e-9 : !inside(x, y, a.p)) continue; out.push_back({id(i, j), (float)(a.k * hypot(x - a.x, y - a.y))}); }
    if (out.empty()) { int i = (int)lround((a.x - X0) / S), j = (int)lround((a.y - Y0) / S); if (i >= 0 && j >= 0 && i < NX && j < NY) out.push_back({id(i, j), 0}); } }
static bool route(int k, double pf) {
    Net &n = nets[k]; maps(k); size_t N = (size_t)NX * NY; Route R; vector<vector<pair<int, float>>> acc[3];
    vector<vector<array<float, 3>>> dummy; int ng = n.g.size();
    vector<map<pair<int, int>, float>> gn(ng);
    for (int g = 0; g < ng; g++) for (auto &a : n.g[g]) { vector<pair<int, float>> o; nodesOf(a, o); for (int l = 0; l < 3; l++) if (a.l >> l & 1) for (auto &q : o) {
        if (a.r > 0 || a.kind == 1) { bool open = false; for (auto &z : o) open |= !bt[l][z.first]; if (open && bt[l][q.first]) continue; }   // not where the end would be too near to something
         auto key = make_pair(l, q.first); auto it = gn[g].find(key); if (it == gn[g].end() || it->second > q.second) gn[g][key] = q.second; } }
    set<int> left; for (int g = 1; g < ng; g++) left.insert(g);
    map<pair<int, int>, float> tree = gn[0];
    while (!left.empty()) {
        map<pair<int, int>, pair<float, int>> goal; double gx0 = 1e9, gy0 = 1e9, gx1 = -1e9, gy1 = -1e9;
        for (int g : left) for (auto &q : gn[g]) { auto it = goal.find(q.first); if (it == goal.end() || it->second.first > q.second) goal[q.first] = {q.second, g}; int i = q.first.second % NX, j = q.first.second / NX; gx0 = min(gx0, (double)i); gx1 = max(gx1, (double)i); gy0 = min(gy0, (double)j); gy1 = max(gy1, (double)j); }
        auto h = [&](int i, int j) { double dx = i < gx0 ? gx0 - i : i > gx1 ? i - gx1 : 0, dy = j < gy0 ? gy0 - j : j > gy1 ? j - gy1 : 0; return (float)((max(dx, dy) + 0.41421356 * min(dx, dy)) * S); };
        vector<uint8_t> isgoal(N, 0); for (auto &q : goal) isgoal[q.first.second] |= 1 << q.first.first;
        if (++stamp == 0) { fill(Stamp.begin(), Stamp.end(), 0); stamp = 1; }
        priority_queue<QE> pq; auto sid = [&](int l, int q, int d) { return (uint32_t)(((size_t)l * N + q) * 9 + d); };
        for (auto &q : tree) { uint32_t s = sid(q.first.first, q.first.second, 8); G[s] = q.second; Par[s] = UINT32_MAX; Stamp[s] = stamp; pq.push({q.second + h(q.first.second % NX, q.first.second / NX), s, false}); }
        uint32_t end = UINT32_MAX; long pops = 0;
        while (!pq.empty()) {
            QE e = pq.top(); pq.pop(); if (e.goal) { end = e.s; break; }
            uint32_t s = e.s; int d = s % 9; size_t w = s / 9; int l = w / N, q = w % N, i = q % NX, j = q / NX; float g = G[s];
            if (e.f > g + h(i, j) + 1e-4f) continue; pops++;
            if (isgoal[q] >> l & 1 && Par[s] != UINT32_MAX) pq.push({g + goal[{l, q}].first, s, true});
            for (int t = 0; t < 8; t++) { double tc = 0; if (d < 8) { int a = abs(t - d); a = min(a, 8 - a); if (a > 2) continue; tc = a == 1 ? T45 : a == 2 ? T90 : 0; }
                int ni = i + DX[t], nj = j + DY[t]; if (ni < 0 || nj < 0 || ni >= NX || nj >= NY) continue; int nq = id(ni, nj); if (bt[l][nq] && !(isgoal[nq] >> l & 1)) continue;
                double len = (t & 1 ? 1.41421356 : 1.0) * S; float ng2 = g + (float)(tc + len * (lc[l] * zone[l][nq] + hist_[l][nq] + softT[l][nq] * pf));
                uint32_t ns = sid(l, nq, t); if (Stamp[ns] == stamp && G[ns] <= ng2) continue; Stamp[ns] = stamp; G[ns] = ng2; Par[ns] = s; pq.push({ng2 + h(ni, nj), ns, false}); }
            if (!bv[q]) for (int m = 0; m < 3; m++) if (m != l && !bt[m][q]) { float ng2 = g + (float)(VIA + softV[q] * pf * 1.2 + hist_[0][q] * 0.3); uint32_t ns = sid(m, q, 8); if (Stamp[ns] == stamp && G[ns] <= ng2) continue; Stamp[ns] = stamp; G[ns] = ng2; Par[ns] = s; pq.push({ng2 + h(i, j), ns, false}); } }
        if (end == UINT32_MAX) return false;
        vector<array<int, 2>> path; for (uint32_t s = end; s != UINT32_MAX; s = Par[s]) path.push_back({(int)(s / 9 / N), (int)(s / 9 % N)}); reverse(path.begin(), path.end());
        int g = goal[{path.back()[0], path.back()[1]}].second; left.erase(g);
        for (auto &q : gn[g]) { auto it = tree.find(q.first); if (it == tree.end() || it->second > q.second) tree[q.first] = q.second; }
        for (auto &q : path) tree[{q[0], q[1]}] = 0;
        auto at = [&](int q) { return P2{X0 + (q % NX) * S, Y0 + (q / NX) * S}; };
        for (size_t a = 0; a + 1 < path.size();) { if (path[a][0] != path[a + 1][0]) { R.v.push_back({at(path[a][1])}); a++; continue; }
            int dq = path[a + 1][1] - path[a][1]; size_t b = a + 1; while (b + 1 < path.size() && path[b + 1][0] == path[a][0] && path[b + 1][1] - path[b][1] == dq) b++; R.s.push_back({path[a][0], at(path[a][1]), at(path[b][1])}); a = b; } }
    // a via that ended up doubled (two branches at one place) is one via
    vector<Via> v; for (auto &q : R.v) { bool dup = false; for (auto &w : v) dup |= hypot(q.a.x - w.a.x, q.a.y - w.a.y) < 1e-6; if (!dup) v.push_back(q); } R.v = v;
    n.r = R; n.has = true; return true; }
int main(int argc, char **argv) {
    ifstream f(argv[1]); string line; int maxit = argc > 3 ? atoi(argv[3]) : 60; vector<pair<int, vector<P2>>> regs; struct Zc { int l; double c; vector<P2> p; }; vector<Zc> zs;
    auto pts = [](istringstream &i) { int n; i >> n; vector<P2> p(n); for (auto &q : p) i >> q.x >> q.y; return p; };
    while (getline(f, line)) { istringstream i(line); string t; if (!(i >> t) || t[0] == '#') continue;
        if (t == "GRID") i >> X0 >> Y0 >> NX >> NY >> S; else if (t == "COST") i >> lc[0] >> lc[1] >> lc[2] >> VIA >> T45 >> T90; else if (t == "MARG") i >> MARG;
        else if (t == "NET") { Net n; int k; i >> k >> n.hw >> n.clr >> n.viar >> n.viad; getline(i, n.name); n.name.erase(0, n.name.find_first_not_of(' ')); nets.push_back(n); }
        else if (t == "S") { Shape s; s.kind = 0; s.p.resize(2); i >> s.cls >> s.net >> s.mask >> s.clr >> s.p[0].x >> s.p[0].y >> s.p[1].x >> s.p[1].y >> s.r; box(s); st.push_back(s); }
        else if (t == "P") { Shape s; s.kind = 1; s.r = 0; i >> s.cls >> s.net >> s.mask >> s.clr; s.p = pts(i); box(s); st.push_back(s); }
        else if (t == "A") { int k, g; Access a; i >> k >> g >> a.l >> a.kind >> a.k >> a.x >> a.y >> a.r; if (a.kind == 1) a.p = pts(i); if ((int)nets[k].g.size() <= g) nets[k].g.resize(g + 1); nets[k].g[g].push_back(a); }
        else if (t == "I") { int k; Seg s; i >> k >> s.l >> s.a.x >> s.a.y >> s.b.x >> s.b.y; nets[k].r.s.push_back(s); nets[k].has = true; }
        else if (t == "V") { int k; Via v; i >> k >> v.a.x >> v.a.y; nets[k].r.v.push_back(v); nets[k].has = true; }
        else if (t == "REG") { int in; i >> in; regs.push_back({in, pts(i)}); } else if (t == "ZC") { Zc z; i >> z.l >> z.c; z.p = pts(i); zs.push_back(z); }
        else if (t == "DIRTY") { int k; i >> k; nets[k].dirty = true; } else cerr << "? " << line << "\n"; }
    size_t N = (size_t)NX * NY; region.assign(N, 0); for (int l = 0; l < 3; l++) { zone[l].assign(N, 1); hist_[l].assign(N, 0); }
    for (auto &r : regs) for (int j = 0; j < NY; j++) for (int i = 0; i < NX; i++) if (inside(X0 + i * S, Y0 + j * S, r.second)) region[id(i, j)] = r.first;
    for (auto &z : zs) for (int j = 0; j < NY; j++) for (int i = 0; i < NX; i++) if (inside(X0 + i * S, Y0 + j * S, z.p)) zone[z.l][id(i, j)] = z.c;
    G.assign(N * 27, 0); Par.assign(N * 27, 0); Stamp.assign(N * 27, 0);
    int K = nets.size(); set<int> todo;
    for (int k = 0; k < K; k++) { if (nets[k].g.size() < 2) { if (nets[k].has) cerr << nets[k].name << ": fewer than two ends, kept\n"; continue; }
        if (!nets[k].has) nets[k].dirty = true; if (nets[k].has) { string w = badStatic(k); if (!w.empty()) { nets[k].dirty = true; cerr << nets[k].name << ": " << w << "\n"; } } if (nets[k].dirty) { todo.insert(k); nets[k].has = false; } }
    cerr << todo.size() << " of " << K << " nets to route\n"; double pf = 1.0; int it = 0; set<int> changed = todo; vector<string> lost;
    for (it = 1; it <= maxit; it++) {
        vector<int> order(todo.begin(), todo.end()); if (it % 2 == 0) reverse(order.begin(), order.end());
        if (it % 3 == 0 && order.size() > 1) rotate(order.begin(), order.begin() + it % order.size(), order.end());
        for (int k : order) { changed.insert(k); Route keep = nets[k].r; bool had = nets[k].has; nets[k].has = false; if (!route(k, pf)) { if (++nets[k].fails == 1) cerr << "  no way for " << nets[k].name << "\n"; nets[k].r = keep; nets[k].has = had; } }
        todo.clear(); int pairs = 0; string who;
        for (int a = 0; a < K; a++) for (int b = a + 1; b < K; b++) { vector<pair<int, P2>> w; if (clash(a, b, &w)) { pairs++; todo.insert(a); todo.insert(b); if (who.size() < 300) who += " [" + nets[a].name + "|" + nets[b].name + "]";
                    for (auto &q : w) { int i = (int)lround((q.second.x - X0) / S), j = (int)lround((q.second.y - Y0) / S); for (int dj = -1; dj <= 1; dj++) for (int di = -1; di <= 1; di++) if (i + di >= 0 && j + dj >= 0 && i + di < NX && j + dj < NY) hist_[q.first][id(i + di, j + dj)] += 0.4f; } } }
        for (int k = 0; k < K; k++) if (!nets[k].has && nets[k].g.size() > 1) todo.insert(k);
        for (auto t = todo.begin(); t != todo.end();) if (nets[*t].g.size() < 2) t = todo.erase(t); else ++t;
        cerr << "round " << it << ": " << pairs << " clashes" << who << "\n"; if (todo.empty()) break; pf = min(pf * 1.35, 400.0); }
    ofstream o(argv[2]); int bad = 0;
    for (int k = 0; k < K; k++) { Net &n = nets[k]; if (!n.has && n.g.size() > 1) { cerr << "UNROUTED " << n.name << "\n"; bad++; continue; } if (!changed.count(k)) continue;
        string w = badStatic(k); if (!w.empty()) { cerr << "BAD " << n.name << " " << w << "\n"; bad++; } o << "NET " << n.name << "\n"; double L = 0;
        for (auto &s : n.r.s) { o << "T " << s.l << " " << s.a.x << " " << s.a.y << " " << s.b.x << " " << s.b.y << "\n"; L += hypot(s.a.x - s.b.x, s.a.y - s.b.y); } for (auto &v : n.r.v) o << "V " << v.a.x << " " << v.a.y << "\n"; cerr << "  " << n.name << ": " << n.r.s.size() << " tracks, " << n.r.v.size() << " vias, " << L << " mm\n"; }
    cerr << (todo.empty() && !bad ? "OK" : "NOT DONE") << " after " << it << " rounds\n"; return todo.empty() && !bad ? 0 : 1; }
