// organs_mesh.cpp -- one organ made fit for the game: triangles in (a soup of parts, open or
// overlapping), its outer surface out, closed, with few triangles and a darker tint in its folds.
//   organs_mesh <in.raw> <out.raw> <cell, metres> <triangles> <close, cells>
// in:  float32 xyz, nine a triangle.  out: int32 verts, tris; verts (float32 x y z fold); int32 tris
// Used by make_organs.py. No libraries.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <queue>
#include <set>
#include <vector>
struct V { double x, y, z; };
static V operator+(V a, V b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
static V operator-(V a, V b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
static V operator*(V a, double s) { return {a.x * s, a.y * s, a.z * s}; }
static double dot(V a, V b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static V cross(V a, V b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
static int nx, ny, nz;
static size_t id(int x, int y, int z) { return ((size_t)z * ny + y) * nx + x; }
static void blur(std::vector<float> &f, int r) {      // a box, an axis at a time
    std::vector<float> g(f.size());
    const size_t st[3] = {1, (size_t)nx, (size_t)nx * ny};
    const int dim[3] = {nx, ny, nz};
    for (int k = 0; k < 3; k++) {
        const int u = (k + 1) % 3, w = (k + 2) % 3;
        for (int q = 0; q < dim[w]; q++)
            for (int p = 0; p < dim[u]; p++) {
                const size_t row = q * st[w] + p * st[u];
                double s = 0;
                for (int i = 0; i < std::min(r, dim[k]); i++) s += f[row + i * st[k]];
                for (int i = 0; i < dim[k]; i++) {
                    if (i + r < dim[k]) s += f[row + (i + r) * st[k]];
                    if (i - r - 1 >= 0) s -= f[row + (i - r - 1) * st[k]];
                    g[row + i * st[k]] = (float)(s / (2 * r + 1));
                }
            }
        f.swap(g);
    }
}
struct Q {      // a quadric
    double a[10] = {};
    void add(V n, double d, double w) {
        const double p[4] = {n.x, n.y, n.z, d};
        int k = 0;
        for (int i = 0; i < 4; i++) for (int j = i; j < 4; j++) a[k++] += p[i] * p[j] * w;
    }
    void add(const Q &o) { for (int i = 0; i < 10; i++) a[i] += o.a[i]; }
    double at(V v) const {
        return a[0] * v.x * v.x + 2 * a[1] * v.x * v.y + 2 * a[2] * v.x * v.z + 2 * a[3] * v.x + a[4] * v.y * v.y +
               2 * a[5] * v.y * v.z + 2 * a[6] * v.y + a[7] * v.z * v.z + 2 * a[8] * v.z + a[9];
    }
    bool best(V &v) const {
        const double A[3][3] = {{a[0], a[1], a[2]}, {a[1], a[4], a[5]}, {a[2], a[5], a[7]}}, b[3] = {-a[3], -a[6], -a[8]};
        const double c0 = A[1][1] * A[2][2] - A[1][2] * A[2][1], c1 = A[1][2] * A[2][0] - A[1][0] * A[2][2], c2 = A[1][0] * A[2][1] - A[1][1] * A[2][0];
        const double D = A[0][0] * c0 + A[0][1] * c1 + A[0][2] * c2, tr = A[0][0] + A[1][1] + A[2][2];
        if (fabs(D) < 1e-4 * tr * tr * tr) return false;
        v.x = (b[0] * c0 + b[1] * (A[0][2] * A[2][1] - A[0][1] * A[2][2]) + b[2] * (A[0][1] * A[1][2] - A[0][2] * A[1][1])) / D;
        v.y = (b[0] * c1 + b[1] * (A[0][0] * A[2][2] - A[0][2] * A[2][0]) + b[2] * (A[0][2] * A[1][0] - A[0][0] * A[1][2])) / D;
        v.z = (b[0] * c2 + b[1] * (A[0][1] * A[2][0] - A[0][0] * A[2][1]) + b[2] * (A[0][0] * A[1][1] - A[0][1] * A[1][0])) / D;
        return true;
    }
};
int main(int argc, char **argv) {
    if (argc < 6) return 1;
    const double cell = atof(argv[3]);
    const size_t want = atoi(argv[4]);
    const int close = atoi(argv[5]);
    FILE *f = fopen(argv[1], "rb");
    if (!f) return 1;
    std::vector<float> in;
    float buf[9];
    while (fread(buf, 4, 9, f) == 9) in.insert(in.end(), buf, buf + 9);
    fclose(f);
    float lo[3] = {1e9f, 1e9f, 1e9f}, hi[3] = {-1e9f, -1e9f, -1e9f};
    for (size_t i = 0; i < in.size(); i++) { lo[i % 3] = std::min(lo[i % 3], in[i]); hi[i % 3] = std::max(hi[i % 3], in[i]); }
    const int pad = 4 + close;
    const V o = {lo[0] - pad * cell, lo[1] - pad * cell, lo[2] - pad * cell};
    nx = (int)((hi[0] - lo[0]) / cell) + 2 * pad + 1; ny = (int)((hi[1] - lo[1]) / cell) + 2 * pad + 1; nz = (int)((hi[2] - lo[2]) / cell) + 2 * pad + 1;
    // its surfaces, sampled a third of a cell apart
    std::vector<uint8_t> s((size_t)nx * ny * nz, 0);
    for (size_t t = 0; t + 8 < in.size(); t += 9) {
        const V a = {in[t], in[t + 1], in[t + 2]}, b = {in[t + 3], in[t + 4], in[t + 5]}, c = {in[t + 6], in[t + 7], in[t + 8]};
        const double L = sqrt(std::max(dot(b - a, b - a), std::max(dot(c - a, c - a), dot(c - b, c - b))));
        const int n = std::max(1, (int)ceil(L / (cell / 3)));
        for (int i = 0; i <= n; i++) for (int j = 0; j <= n - i; j++) {
            const V p = (a + (b - a) * ((double)i / n) + (c - a) * ((double)j / n) - o) * (1 / cell);
            s[id((int)p.x, (int)p.y, (int)p.z)] = 1;
        }
    }
    auto grow = [&](uint8_t what, int by) {
        for (int n = 0; n < by; n++) {
            std::vector<uint8_t> k = s;
            for (int z = 1; z < nz - 1; z++) for (int y = 1; y < ny - 1; y++) for (int x = 1; x < nx - 1; x++) {
                const size_t i = id(x, y, z);
                if (s[i] != what && (s[i - 1] == what || s[i + 1] == what || s[i - nx] == what || s[i + nx] == what || s[i - (size_t)nx * ny] == what || s[i + (size_t)nx * ny] == what)) k[i] = what;
            }
            s.swap(k);
        }
    };
    grow(1, close);
    // what can't be got to from outside is inside
    std::vector<size_t> q{0};
    s[0] = 2;
    for (size_t h = 0; h < q.size(); h++) {
        const size_t i = q[h];
        const int x = (int)(i % nx), y = (int)(i / nx % ny), z = (int)(i / ((size_t)nx * ny));
        auto go = [&](bool ok, size_t j) { if (ok && !s[j]) { s[j] = 2; q.push_back(j); } };
        go(x > 0, i - 1); go(x < nx - 1, i + 1); go(y > 0, i - nx); go(y < ny - 1, i + nx); go(z > 0, i - (size_t)nx * ny); go(z < nz - 1, i + (size_t)nx * ny);
    }
    for (auto &c : s) c = c != 2;
    grow(0, close);
    // only its biggest part
    {
        std::vector<int> l(s.size(), 0);
        int n = 0, best = 0; size_t most = 0;
        for (size_t a = 0; a < s.size(); a++) if (s[a] && !l[a]) {
            l[a] = ++n; q.assign(1, a);
            for (size_t h = 0; h < q.size(); h++) for (size_t d : {(size_t)1, (size_t)nx, (size_t)nx * ny}) for (int g = 0; g < 2; g++) {
                const size_t j = g ? q[h] + d : q[h] - d;
                if (s[j] && !l[j]) { l[j] = n; q.push_back(j); }
            }
            if (q.size() > most) { most = q.size(); best = n; }
        }
        std::vector<size_t> size(n + 1, 0);
        for (int x : l) size[x]++;
        for (size_t a = 0; a < s.size(); a++) s[a] = l[a] && (l[a] == best || size[l[a]] * 5 > most);
    }
    std::vector<float> F(s.size());
    for (size_t i = 0; i < s.size(); i++) F[i] = s[i];
    std::vector<float> wide = F;
    blur(F, 1);
    const int r = std::max(2, (int)(0.004 / cell + 0.5));
    blur(wide, r); blur(wide, r);
    // naive surface nets
    std::vector<int> at(s.size(), -1);
    std::vector<V> P;
    std::vector<int> T;
    for (int z = 0; z < nz - 1; z++) for (int y = 0; y < ny - 1; y++) for (int x = 0; x < nx - 1; x++) {
        double c[8];
        int m = 0;
        for (int k = 0; k < 8; k++) { c[k] = F[id(x + (k & 1), y + (k >> 1 & 1), z + (k >> 2))] - 0.5; m |= (c[k] > 0) << k; }
        if (m == 0 || m == 255) continue;
        V p = {0, 0, 0};
        int n = 0;
        for (int a = 0; a < 8; a++) for (int d = 1; d < 8; d <<= 1) if (!(a & d) && (c[a] > 0) != (c[a | d] > 0)) {
            const double t = c[a] / (c[a] - c[a | d]);
            p = p + V{(a & 1) + (d == 1 ? t : 0), (a >> 1 & 1) + (d == 2 ? t : 0), (a >> 2) + (d == 4 ? t : 0)};
            n++;
        }
        at[id(x, y, z)] = (int)P.size();
        P.push_back(V{(double)x, (double)y, (double)z} + p * (1.0 / n));
    }
    const size_t st[3] = {1, (size_t)nx, (size_t)nx * ny};
    for (int z = 1; z < nz - 1; z++) for (int y = 1; y < ny - 1; y++) for (int x = 1; x < nx - 1; x++) for (int k = 0; k < 3; k++) {
        const size_t i = id(x, y, z);
        const bool a = F[i] > 0.5f, b = F[i + st[k]] > 0.5f;
        if (a == b) continue;
        const size_t u = st[(k + 1) % 3], w = st[(k + 2) % 3];
        int v[4] = {at[i - u - w], at[i - w], at[i], at[i - u]};
        if (!a) std::swap(v[1], v[3]);
        for (int t : {v[0], v[1], v[2], v[0], v[2], v[3]}) T.push_back(t);
    }
    // fewer triangles (edges taken out by quadric error)
    const size_t nv = P.size();
    std::vector<Q> e(nv);
    std::vector<std::set<int>> of(nv);
    std::vector<uint8_t> dead(T.size() / 3, 0);
    std::vector<int> stamp(nv, 0);
    size_t left = T.size() / 3;
    for (size_t t = 0; t < left; t++) {
        const V a = P[T[t * 3]], n = cross(P[T[t * 3 + 1]] - a, P[T[t * 3 + 2]] - a);
        const double l = sqrt(dot(n, n));
        for (int k = 0; k < 3; k++) { of[T[t * 3 + k]].insert((int)t); if (l > 1e-12) e[T[t * 3 + k]].add(n * (1 / l), -dot(n, a) / l, l); }
    }
    struct E { double c; int a, b, sa, sb; V p; bool operator<(const E &o) const { return c > o.c; } };
    std::priority_queue<E> pq;
    auto push = [&](int a, int b) {
        Q s2 = e[a]; s2.add(e[b]);
        V p;
        const V mid = (P[a] + P[b]) * 0.5, d = P[a] - P[b];
        if (!s2.best(p) || dot(p - mid, p - mid) > 2 * dot(d, d)) p = mid;
        pq.push({s2.at(p) + 1e-4 * dot(d, d), a, b, stamp[a], stamp[b], p});
    };
    for (size_t t = 0; t < left; t++) for (int k = 0; k < 3; k++) { const int a = T[t * 3 + k], b = T[t * 3 + (k + 1) % 3]; if (a < b) push(a, b); }
    while (left > want && !pq.empty()) {
        const E x = pq.top(); pq.pop();
        if (stamp[x.a] != x.sa || stamp[x.b] != x.sb) continue;
        std::set<int> na, nb;
        for (int t : of[x.a]) for (int k = 0; k < 3; k++) na.insert(T[t * 3 + k]);
        for (int t : of[x.b]) for (int k = 0; k < 3; k++) nb.insert(T[t * 3 + k]);
        int both = 0;
        for (int v : na) both += v != x.a && v != x.b && nb.count(v);
        if (both != 2) continue;
        bool bad = false;
        for (int side = 0; side < 2 && !bad; side++) for (int t : of[side ? x.b : x.a]) {
            const int *v = &T[t * 3];
            if ((v[0] == x.a || v[1] == x.a || v[2] == x.a) && (v[0] == x.b || v[1] == x.b || v[2] == x.b)) continue;
            V c[3], d[3];
            for (int k = 0; k < 3; k++) { c[k] = P[v[k]]; d[k] = v[k] == x.a || v[k] == x.b ? x.p : c[k]; }
            const V n = cross(c[1] - c[0], c[2] - c[0]), m = cross(d[1] - d[0], d[2] - d[0]);
            if (dot(n, m) <= 0.2 * sqrt(dot(n, n) * dot(m, m))) { bad = true; break; }
        }
        if (bad) continue;
        P[x.a] = x.p; e[x.a].add(e[x.b]);
        stamp[x.a]++; stamp[x.b] = -1;
        for (int t : std::vector<int>(of[x.b].begin(), of[x.b].end())) {
            int *v = &T[t * 3];
            if (v[0] == x.a || v[1] == x.a || v[2] == x.a) {
                dead[t] = 1; left--;
                for (int k = 0; k < 3; k++) of[v[k]].erase(t);
            } else {
                for (int k = 0; k < 3; k++) if (v[k] == x.b) v[k] = x.a;
                of[x.a].insert(t);
            }
        }
        std::set<int> near;
        for (int t : of[x.a]) for (int k = 0; k < 3; k++) if (T[t * 3 + k] != x.a) near.insert(T[t * 3 + k]);
        for (int v : near) push(x.a, v);
    }
    std::vector<int> now(nv, -1), idx;
    std::vector<float> out;
    for (size_t t = 0; t < dead.size(); t++) if (!dead[t]) for (int k = 0; k < 3; k++) {
        const int v = T[t * 3 + k];
        if (now[v] < 0) {
            now[v] = (int)(out.size() / 4);
            const V p = P[v];
            const int x = std::max(0, std::min(nx - 1, (int)(p.x + 0.5))), y = std::max(0, std::min(ny - 1, (int)(p.y + 0.5))), z = std::max(0, std::min(nz - 1, (int)(p.z + 0.5)));
            const V w = o + (p + V{0.5, 0.5, 0.5}) * cell;
            out.insert(out.end(), {(float)w.x, (float)w.y, (float)w.z, wide[id(x, y, z)]});
        }
        idx.push_back(now[v]);
    }
    f = fopen(argv[2], "wb");
    const int32_t head[2] = {(int32_t)(out.size() / 4), (int32_t)(idx.size() / 3)};
    fwrite(head, 4, 2, f); fwrite(out.data(), 4, out.size(), f); fwrite(idx.data(), 4, idx.size(), f);
    fclose(f);
    printf("%s: %zu triangles in, %d x %d x %d, %d out\n", argv[1], in.size() / 9, nx, ny, nz, head[1]);
    return 0;
}
