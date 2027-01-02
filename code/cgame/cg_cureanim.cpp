/*
===========================================================================
Brutally MoHAA: the medic's hands at work in the medical menu (cg_cure.cpp)

While a treatment step runs (the server's "busy" step, fgame/g_cure.cpp), the menu's figure of the
wounded man is looked at close up where the step is done, and the medic's hands do it there: at the
wound, on the side of him that faces you (the nearest spot the hands can reach), or where the step
belongs (morphine in the thigh, tablets at the mouth, plasma in the crook of the arm).

Everything here is drawn as polygons lit on the CPU (brutalgore/xraybone: the colours as given): the
hands, the sleeves, the tools and what they leave (iodine, powder, stitches, bandage turns). No art
from the game or anyone else. The steps (ccSteps in cg_cure.cpp):
  1 extract      forceps into the wound, the round drawn out and shown
  2 iodine       a swab painted round the wound from the middle out
  3 sulfa powder the envelope tapped over the wound, the powder settling
  4 stop bleeding a tourniquet round the limb above it, its stick turned; else a pad pressed hard
  5 suture       needle holder and curved needle, four stitches across the wound, pulled tight
  6 dress        the field dressing laid on, its bandage wound round and tied
  7 splint       the wire splint laid along the limb and bound on
  8 burn dressing ointment spread, gauze laid on
  9 morphine     the syrette jabbed into the thigh and squeezed
 10 sulfa tablets tablets to the mouth, then the canteen
 11 plasma       the bottle held up, the needle into the arm, the plasma going down
===========================================================================
*/

#include "cg_local.h"
#include "cg_xray.h"
#include "../tiki/tiki_shared.h"

#include <math.h>
#include <vector>
#include <string>

namespace {

struct V {
    float x, y, z;
};
inline V operator+(V a, V b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline V operator-(V a, V b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline V operator*(V a, float s) { return {a.x * s, a.y * s, a.z * s}; }
inline float Dot(V a, V b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline V Cross(V a, V b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
inline float Len(V a) { return sqrtf(Dot(a, a)); }
inline V Norm(V a)
{
    float l = Len(a);
    return l > 1e-6f ? a * (1.0f / l) : V {0, 0, 1};
}
inline V Lerp(V a, V b, float t) { return a + (b - a) * t; }
inline V FromVec(const vec3_t v) { return {v[0], v[1], v[2]}; }
inline float Clamp01(float t) { return t < 0 ? 0 : t > 1 ? 1 : t; }
inline float Smooth(float t)
{
    t = Clamp01(t);
    return t * t * (3 - 2 * t);
}
// how far through the stretch from a to b t is, eased
inline float Phase(float t, float a, float b) { return Smooth((t - a) / (b - a)); }
// turned by angle about axis
inline V Turn(V v, V axis, float a)
{
    const float c = cosf(a), s = sinf(a);
    return v * c + Cross(axis, v) * s + axis * (Dot(axis, v) * (1 - c));
}
inline float Rand(int seed, int i)
{
    unsigned h = (unsigned)seed * 2654435761u + (unsigned)i * 40503u;
    h ^= h >> 13;
    h *= 0x5bd1e995u;
    h ^= h >> 15;
    return (h & 0xffff) / 65535.0f;
}

// ----------------------------------------------------------------------------- drawing
qhandle_t caShader;
V         caLight, caEye;
// the medic's right: the screen's right, as the figure is looked at; the wound's face (toward you)
V         caRight, caOut, caUp;
// Everything is made about the site, at a size of its own, then scaled up to him by caPS: a limb of his,
// radius r, is made as one of radius r / caPS touching the same spot, and so comes out on him exactly
V         caPivot;
float     caPS = 1.0f;
inline void ToWorld(const V &p, float *xyz)
{
    const V w = caPivot + (p - caPivot) * caPS;
    xyz[0] = w.x, xyz[1] = w.y, xyz[2] = w.z;
}
int       caPolys;
// the kit's models: design units a centimetre (a little over life size beside his hands, so they read at a glance)
const float KIT_K = 0.5f;
const int CA_MAX_POLYS = 2000;

const V SKIN = {0.84f, 0.64f, 0.51f}, SLEEVE = {0.35f, 0.34f, 0.21f}, CUFF = {0.28f, 0.27f, 0.17f}, STEEL = {0.70f, 0.72f, 0.75f},
        BLOOD = {0.42f, 0.03f, 0.02f}, DARK_BLOOD = {0.22f, 0.01f, 0.01f}, GAUZE = {0.90f, 0.88f, 0.80f},
        KHAKI = {0.62f, 0.56f, 0.40f}, IODINE = {0.46f, 0.20f, 0.06f}, POWDER = {0.95f, 0.94f, 0.88f};

// one flat polygon, lit as it faces: shine 0 cloth and skin, up to 1 steel and glass
bool caNoDraw; // (the hand's own polys, worked out but not drawn: the game's arms are drawn in their place)

void Poly(const V *p, int n, V col, float shine)
{
    polyVert_t v[8];
    if (caNoDraw) {
        return;
    }
    if (caPolys >= CA_MAX_POLYS || n < 3 || n > 8) {
        return;
    }
    V nrm = Norm(Cross(p[1] - p[0], p[2] - p[0]));
    V mid = p[0];
    for (int i = 1; i < n; i++) {
        mid = mid + p[i];
    }
    mid = mid * (1.0f / n);
    V toEye = Norm(caEye - mid);
    if (Dot(nrm, toEye) < 0) {
        nrm = nrm * -1; // (both sides drawn: the one seen is lit)
    }
    float lit  = 0.42f + 0.58f * Q_max(0.0f, Dot(nrm, caLight));
    V     half = Norm(caLight + toEye);
    float spec = shine > 0 ? shine * powf(Q_max(0.0f, Dot(nrm, half)), 24.0f) : 0.0f;
    float rgb[3] = {col.x * lit + spec, col.y * lit + spec, col.z * lit + spec};
    for (int i = 0; i < n; i++) {
        ToWorld(p[i], v[i].xyz);
        v[i].st[0] = v[i].st[1] = 0;
        for (int k = 0; k < 3; k++) {
            float c           = rgb[k] * 255;
            v[i].modulate[k] = (byte)(c > 255 ? 255 : c < 0 ? 0 : c);
        }
        v[i].modulate[3] = 255;
    }
    if (cgi.R_AddPolyToScene(caShader, n, v, 0)) {
        caPolys++;
    }
}

void Quad(V a, V b, V c, V d, V col, float shine = 0)
{
    V p[4] = {a, b, c, d};
    Poly(p, 4, col, shine);
}

// the same, lit at each corner by its own normal (a round thing looks round)
void PolyN(const V *p, const V *nn, int n, V col, float shine)
{
    polyVert_t v[8];
    if (caNoDraw) {
        return;
    }
    if (caPolys >= CA_MAX_POLYS || n < 3 || n > 8) {
        return;
    }
    V face = Norm(Cross(p[1] - p[0], p[2] - p[0]));
    float flip = Dot(face, caEye - p[0]) < 0 ? -1.0f : 1.0f;
    for (int i = 0; i < n; i++) {
        V     nr   = nn[i] * flip;
        V     toEye = Norm(caEye - p[i]);
        if (Dot(nr, toEye) < 0) {
            nr = nr * -1; // (its far side seen through a gap: lit as the near)
        }
        float lit  = 0.42f + 0.58f * Q_max(0.0f, Dot(nr, caLight)) + 0.12f * Q_max(0.0f, Dot(nr, toEye));
        V     half = Norm(caLight + toEye);
        float spec = shine > 0 ? shine * powf(Q_max(0.0f, Dot(nr, half)), 24.0f) : 0.0f;
        float rgb[3] = {col.x * lit + spec, col.y * lit + spec, col.z * lit + spec};
        ToWorld(p[i], v[i].xyz);
        v[i].st[0] = v[i].st[1] = 0;
        for (int k = 0; k < 3; k++) {
            float c          = rgb[k] * 255;
            v[i].modulate[k] = (byte)(c > 255 ? 255 : c < 0 ? 0 : c);
        }
        v[i].modulate[3] = 255;
    }
    if (cgi.R_AddPolyToScene(caShader, n, v, 0)) {
        caPolys++;
    }
}

// any two directions square to d
void Across(V d, V &e1, V &e2)
{
    d  = Norm(d);
    e1 = Norm(Cross(d, fabsf(d.z) < 0.9f ? V {0, 0, 1} : V {1, 0, 0}));
    e2 = Cross(d, e1);
}

// a round rod (a finger, a sleeve, a bottle) from a to b, its radius ra to rb; ends closed
void Tube(V a, V b, float ra, float rb, int sides, V col, float shine = 0, bool caps = true, float twist = 0)
{
    V d = b - a, e1, e2;
    if (Len(d) < 1e-4f) {
        return;
    }
    Across(d, e1, e2);
    V ra_[8], rb_[8], on[8];
    sides = sides < 3 ? 3 : sides > 8 ? 8 : sides;
    for (int i = 0; i < sides; i++) {
        float t = twist + (float)i / sides * 2 * M_PI;
        V     o = e1 * cosf(t) + e2 * sinf(t);
        ra_[i]  = a + o * ra;
        rb_[i]  = b + o * rb;
        on[i]   = o;
    }
    for (int i = 0; i < sides; i++) {
        int j = (i + 1) % sides;
        V   q[4] = {ra_[i], ra_[j], rb_[j], rb_[i]}, qn[4] = {on[i], on[j], on[j], on[i]};
        PolyN(q, qn, 4, col, shine);
    }
    if (caps) {
        Poly(ra_, sides, col, shine);
        Poly(rb_, sides, col, shine);
    }
}

// a box: its middle, its three half-sides as directions
void Box(V c, V hx, V hy, V hz, V col, float shine = 0)
{
    V p[8];
    for (int i = 0; i < 8; i++) {
        p[i] = c + hx * ((i & 1) ? 1.0f : -1.0f) + hy * ((i & 2) ? 1.0f : -1.0f) + hz * ((i & 4) ? 1.0f : -1.0f);
    }
    Quad(p[0], p[1], p[3], p[2], col, shine);
    Quad(p[4], p[5], p[7], p[6], col, shine);
    Quad(p[0], p[1], p[5], p[4], col, shine);
    Quad(p[2], p[3], p[7], p[6], col, shine);
    Quad(p[0], p[2], p[6], p[4], col, shine);
    Quad(p[1], p[3], p[7], p[5], col, shine);
}

void Ball(V c, float r, V col, float shine = 0, int rings = 4, int segs = 6)
{
    // (rings of quads round it, each corner lit by its own normal: round to look at)
    V at[7][9];
    rings = Q_min(6, Q_max(2, rings)), segs = Q_min(8, Q_max(3, segs));
    for (int i = 0; i <= rings; i++) {
        float la = M_PI * i / rings - M_PI / 2;
        for (int j = 0; j <= segs; j++) {
            float lo = 2 * M_PI * j / segs;
            at[i][j] = V {cosf(la) * cosf(lo), cosf(la) * sinf(lo), sinf(la)};
        }
    }
    for (int i = 0; i < rings; i++) {
        for (int j = 0; j < segs; j++) {
            V n[4] = {at[i][j], at[i][j + 1], at[i + 1][j + 1], at[i + 1][j]};
            V q[4] = {c + n[0] * r, c + n[1] * r, c + n[2] * r, c + n[3] * r};
            PolyN(q, n, 4, col, shine);
        }
    }
}

// where a point is on him: moved in or out to be lift off his skin (the site's limb or trunk), along the same
// line out from his middle (no site: where it is)
struct Site;
const Site *caSite;
V Conform(V p, float lift);

// a round patch on him, lying on his skin: middle c, its face n, radii along e1 and the other way
void Patch(V c, V n, V e1, float r1, float r2, V col, int sides = 8, float ragged = 0, int seed = 0)
{
    V e2 = Norm(Cross(n, e1));
    e1   = Norm(Cross(e2, n));
    sides = sides > 8 ? 8 : sides < 3 ? 3 : sides;
    V     ring[2][8], mid = c;
    float lift = 0;
    if (caSite) {
        lift = Dot(c - Conform(c, 0), n);
        mid  = Conform(c, lift);
    }
    for (int i = 0; i < sides; i++) {
        float t = (float)i / sides * 2 * M_PI, k = 1 - ragged * Rand(seed, i);
        for (int r = 0; r < 2; r++) {
            V q = c + (e1 * (cosf(t) * r1) + e2 * (sinf(t) * r2)) * (k * (r ? 1.0f : 0.55f));
            ring[r][i] = caSite ? Conform(q, lift) : q;
        }
    }
    for (int i = 0; i < sides; i++) {
        int j = (i + 1) % sides;
        V   tri[3] = {mid, ring[0][i], ring[0][j]}, q[4] = {ring[0][i], ring[1][i], ring[1][j], ring[0][j]};
        Poly(tri, 3, col, 0);
        Poly(q, 4, col, 0);
    }
}

void QuadT(qhandle_t sh, V a, V b, V c, V d, float u0, float u1, float v0, float v1);
qhandle_t caPadTex, caStripTex; // (a pad's top, a bandage's turns: woven, where the kit is drawn)

// a pad on him (gauze, a dressing, tape): middle c, half-sizes along e1 and e2, thick, bent to lie on him
void Pad(V c, V e1, V e2, float thick, V col)
{
    const int N = 4;
    V         top[N + 1][N + 1], bot[N + 1][N + 1];
    V         n    = Norm(Cross(e1, e2));
    float     lift = caSite ? Dot(c - Conform(c, 0), n) : 0;
    for (int i = 0; i <= N; i++) {
        for (int j = 0; j <= N; j++) {
            V q       = c + e1 * (2.0f * i / N - 1) + e2 * (2.0f * j / N - 1);
            bot[i][j] = caSite ? Conform(q, lift - thick) : q - n * thick;
            top[i][j] = caSite ? Conform(q, lift + thick) : q + n * thick;
        }
    }
    for (int i = 0; i < N; i++) {
        for (int j = 0; j < N; j++) {
            if (caPadTex) {
                QuadT(caPadTex, top[i][j], top[i + 1][j], top[i + 1][j + 1], top[i][j + 1], (float)i / N, (float)(i + 1) / N, (float)j / N, (float)(j + 1) / N);
            } else {
                Quad(top[i][j], top[i + 1][j], top[i + 1][j + 1], top[i][j + 1], col, 0.05f);
            }
        }
        Quad(top[i][0], top[i + 1][0], bot[i + 1][0], bot[i][0], col * 0.92f);
        Quad(top[i][N], top[i + 1][N], bot[i + 1][N], bot[i][N], col * 0.92f);
        Quad(top[0][i], top[0][i + 1], bot[0][i + 1], bot[0][i], col * 0.92f);
        Quad(top[N][i], top[N][i + 1], bot[N][i + 1], bot[N][i], col * 0.92f);
    }
}

// a strip along points (a bandage turn, a thread), its face n at each, w wide
void Strip(const V *pts, const V *nrm, int n, float w, V col)
{
    for (int i = 0; i + 1 < n; i++) {
        V d  = pts[i + 1] - pts[i];
        V s0 = Norm(Cross(nrm[i], d)) * (w * 0.5f), s1 = Norm(Cross(nrm[i + 1], d)) * (w * 0.5f);
        if (caStripTex) {
            QuadT(caStripTex, pts[i] - s0, pts[i] + s0, pts[i + 1] + s1, pts[i + 1] - s1, 0, 1, i * 0.3f, (i + 1) * 0.3f);
        } else {
            Quad(pts[i] - s0, pts[i] + s0, pts[i + 1] + s1, pts[i + 1] - s1, col, 0.05f);
        }
    }
}

// ----------------------------------------------------------------------------- the aidman's kit
// The tools as models (misc/brutalgore/kit/make_kit.py: each made here from the real 1944 item's measurements,
// in centimetres, its labels drawn there too), read from models/brutalgore/kit_meshes.txt; each part has its own
// textured shader, lit here corner by corner. cg_cureKit 0 (or no file) draws the simpler tools of v0.63.
struct KitVert {
    V     p, n;
    float u, v;
};
struct KitPart {
    qhandle_t            sh;
    float                shine;
    bool                 label; // (squeezed with the tube: the syrette's)
    std::vector<int>     first, count;
    std::vector<KitVert> v;
    char                 shName[24];
};
struct KitMesh {
    char                 name[24];
    std::vector<KitPart> parts;
};
std::vector<KitMesh> kitMeshes;
int                  kitState;      // 0 not read, 1 read, -1 none
float                kitSquash = 0; // (the syrette, squeezed flat as it empties: its tube, behind x -0.2)
float                kitClipX  = 1e9f; // (the plasma's level: nothing of the liquid above it)
const char          *kitHide   = NULL; // (a part not drawn: the syrette's needle cover once off, the canteen's cap)

bool KitOn()
{
    if (!cgi.Cvar_Get("cg_cureKit", "1", CVAR_ARCHIVE)->integer) {
        return false;
    }
    if (kitState == 0) {
        kitState = -1;
        void *buf = NULL;
        long  len = cgi.FS_ReadFile("models/brutalgore/kit_meshes.txt", &buf, qtrue);
        if (len > 0 && buf) {
            std::string txt((const char *)buf, len);
            cgi.FS_FreeFile(buf);
            const char *c = txt.c_str();
            KitMesh    *m = NULL;
            KitPart    *pt = NULL;
            int         polysLeft = 0;
            char        line[256];
            while (*c) {
                int n = 0;
                while (c[n] && c[n] != '\n' && n < 255) {
                    line[n] = c[n];
                    n++;
                }
                line[n] = 0;
                c += n;
                if (*c == '\n') {
                    c++;
                }
                if (!strncmp(line, "mesh ", 5)) {
                    kitMeshes.push_back(KitMesh());
                    m = &kitMeshes.back();
                    Q_strncpyz(m->name, line + 5, sizeof(m->name));
                    pt = NULL;
                } else if (!strncmp(line, "part ", 5) && m) {
                    char sh[64];
                    if (sscanf(line + 5, "%63s %d", sh, &polysLeft) != 2) {
                        continue;
                    }
                    m->parts.push_back(KitPart());
                    pt        = &m->parts.back();
                    pt->sh    = cgi.R_RegisterShader(va("brutalgore/%s", sh));
                    pt->shine = !strcmp(sh, "kit_steel") ? 0.75f : !strcmp(sh, "kit_glass") ? 0.9f : !strcmp(sh, "kit_alu") ? 0.5f
                              : !strcmp(sh, "kit_steeldark") || !strcmp(sh, "kit_cap") || !strcmp(sh, "kit_ointment") ? 0.3f
                              : !strcmp(sh, "kit_syrette") ? 0.45f : 0.0f;
                    pt->label = !strcmp(sh, "kit_syrette") || !strcmp(sh, "kit_ointment");
                    Q_strncpyz(pt->shName, sh, sizeof(pt->shName));
                } else if (pt && line[0] && !strchr(line, ' ')) {
                    int cnt = atoi(line);
                    pt->first.push_back((int)pt->v.size());
                    pt->count.push_back(cnt);
                } else if (pt && line[0]) {
                    KitVert k;
                    if (sscanf(line, "%f %f %f %f %f %f %f %f", &k.p.x, &k.p.y, &k.p.z, &k.n.x, &k.n.y, &k.n.z, &k.u, &k.v) == 8) {
                        pt->v.push_back(k);
                    }
                }
            }
            if (!kitMeshes.empty()) {
                kitState = 1;
            }
        }
        if (kitState < 0) {
            cgi.Printf("cureanim: no kit models (models/brutalgore/kit_meshes.txt), the plain tools drawn\n");
        }
    }
    return kitState > 0;
}

// a model of the kit at o, its own x along ax, y along ay, z along az (the three square), its centimetres
// KIT_K design units each times scale
void Kit(const char *name, V o, V ax, V ay, V az, float scale = 1, float fade = 1)
{
    if (caNoDraw || !KitOn()) {
        return;
    }
    const KitMesh *m = NULL;
    for (auto &k : kitMeshes) {
        if (!strcmp(k.name, name)) {
            m = &k;
        }
    }
    if (!m) {
        return;
    }
    const float k = KIT_K * scale;
    polyVert_t  pv[8];
    for (auto &pt : m->parts) {
        if (kitHide && !strcmp(pt.shName, kitHide)) {
            continue;
        }
        for (size_t f = 0; f < pt.first.size(); f++) {
            int n = pt.count[f];
            if (n < 3 || n > 8 || caPolys >= CA_MAX_POLYS) {
                continue;
            }
            V wp[8], wn[8];
            for (int i = 0; i < n; i++) {
                const KitVert &kv = pt.v[pt.first[f] + i];
                V              p = kv.p, nn = kv.n;
                if (pt.label && kitSquash > 0 && p.x < -0.2f) {
                    p.z *= 1 - 0.7f * kitSquash;
                }
                if (p.x > kitClipX) {
                    p.x = kitClipX;
                }
                wp[i] = o + (ax * p.x + ay * p.y + az * p.z) * k;
                wn[i] = Norm(ax * nn.x + ay * nn.y + az * nn.z);
            }
            V     face = Cross(wp[1] - wp[0], wp[2] - wp[0]);
            float flip = Dot(face, caEye - wp[0]) < 0 ? -1.0f : 1.0f;
            (void)flip;
            for (int i = 0; i < n; i++) {
                const KitVert &kv    = pt.v[pt.first[f] + i];
                V              nr    = wn[i];
                V              toEye = Norm(caEye - wp[i]);
                if (Dot(nr, toEye) < 0) {
                    nr = nr * -1;
                }
                float lit  = 0.45f + 0.6f * Q_max(0.0f, Dot(nr, caLight)) + 0.1f * Q_max(0.0f, Dot(nr, toEye));
                V     half = Norm(caLight + toEye);
                float spec = pt.shine > 0 ? pt.shine * powf(Q_max(0.0f, Dot(nr, half)), 28.0f) : 0.0f;
                ToWorld(wp[i], pv[i].xyz);
                pv[i].st[0] = kv.u;
                pv[i].st[1] = kv.v;
                for (int c = 0; c < 3; c++) {
                    float x           = (lit + spec) * 255;
                    pv[i].modulate[c] = (byte)(x > 255 ? 255 : x < 0 ? 0 : x);
                }
                pv[i].modulate[3] = (byte)(255 * Clamp01(fade));
            }
            if (cgi.R_AddPolyToScene(pt.sh, n, pv, 0)) {
                caPolys++;
            }
        }
    }
}

// a textured face of four corners (a dressing's top, a label), its texture from (0,0) to (1,1)
void QuadT(qhandle_t sh, V a, V b, V c, V d, float u0, float u1, float v0, float v1)
{
    if (caNoDraw || caPolys >= CA_MAX_POLYS) {
        return;
    }
    V          p[4] = {a, b, c, d};
    float      st[4][2] = {{u0, v0}, {u1, v0}, {u1, v1}, {u0, v1}};
    polyVert_t pv[4];
    V          nrm = Norm(Cross(b - a, c - a));
    V          mid = (a + c) * 0.5f;
    if (Dot(nrm, caEye - mid) < 0) {
        nrm = nrm * -1;
    }
    float lit = 0.45f + 0.6f * Q_max(0.0f, Dot(nrm, caLight));
    for (int i = 0; i < 4; i++) {
        ToWorld(p[i], pv[i].xyz);
        pv[i].st[0] = st[i][0];
        pv[i].st[1] = st[i][1];
        for (int k = 0; k < 3; k++) {
            float x           = lit * 255;
            pv[i].modulate[k] = (byte)(x > 255 ? 255 : x);
        }
        pv[i].modulate[3] = 255;
    }
    if (cgi.R_AddPolyToScene(sh, 4, pv, 0)) {
        caPolys++;
    }
}

qhandle_t KitShader(const char *name)
{
    return KitOn() ? cgi.R_RegisterShader(va("brutalgore/%s", name)) : 0;
}

// ----------------------------------------------------------------------------- hands
// A hand: its wrist, where its fingers point, the back of it; how far its fingers curl, how far thumb and
// forefinger close on each other (a pinch, holding a tool). Thumb on the left of the fingers, seen from its
// back, for the right hand; the left is its mirror.
struct Hand {
    V     wrist, fwd, back;
    float curl = 0.15f, pinch = 0, flat = 0;
    bool  left = false;
    V     elbow;        // where the forearm goes back to
    V     grip;         // (out) between thumb and forefinger tips
};

// the point a pinch holds, from the wrist, in the hand's own axes (fingers x, thumb side y, back z)
const float HS = 1.0f;   // (the hand's own size: the whole scene is scaled up to him, caPS)
const V GRIP_LOCAL = {3.9f * HS, 0.75f * HS, -1.0f * HS};

// where the wrist goes so the pinch is at g, the hand turned so
V WristFor(V g, V fwd, V back, bool left)
{
    V x = Norm(fwd), y = Norm(Cross(back, x));
    V z = Cross(x, y);
    if (left) {
        y = y * -1;
    }
    return g - x * GRIP_LOCAL.x - y * GRIP_LOCAL.y - z * GRIP_LOCAL.z;
}

// each hand the step wants this frame, for the game's own first-person arms to be put there (FpsArms)
struct HandRec {
    V     wrist, fwd, back, grip;
    float curl, pinch, flat;
    bool  left;
};
std::vector<HandRec> caHands;
bool caOwnHands; // (cg_cureAnimHands 1: the hands made of polys, as in v0.63)

void DrawHandPolys(Hand &h);

void DrawHand(Hand &h)
{
    caNoDraw = !caOwnHands;
    DrawHandPolys(h);
    caNoDraw = false;
    HandRec r;
    r.wrist = h.wrist, r.fwd = h.fwd, r.back = h.back, r.grip = h.grip;
    r.curl = h.curl, r.pinch = h.pinch, r.flat = h.flat, r.left = h.left;
    for (auto &o : caHands) {
        if (o.left == r.left) {
            o = r; // (one of each: the last wins)
            return;
        }
    }
    caHands.push_back(r);
}

void DrawHandPolys(Hand &h)
{
    V x = Norm(h.fwd), y = Norm(Cross(h.back, x));
    V z = Cross(x, y);
    if (h.left) {
        y = y * -1; // (the thumb on the other side)
    }
    auto At = [&](float a, float b, float c) { return h.wrist + (x * a + y * b + z * c) * HS; };
    // the palm: its four bones side by side under the skin (round, not a slab), the fleshy pad under them,
    // the wrist
    static const float bones[4] = {1.0f, 0.34f, -0.34f, -0.96f};
    for (int f = 0; f < 4; f++) {
        Tube(At(0.25f, bones[f] * 0.55f, 0.02f), At(3.0f, bones[f], 0.05f), 0.5f * HS, (f == 3 ? 0.42f : 0.46f) * HS, 7, SKIN, 0, false);
        Ball(At(3.05f, bones[f], 0.1f), (f == 3 ? 0.4f : 0.44f) * HS, SKIN, 0, 2, 6);
    }
    Tube(At(0.5f, 0.45f, -0.28f), At(2.7f, 0.55f, -0.3f), 0.52f * HS, 0.48f * HS, 7, SKIN, 0, false);
    Tube(At(0.5f, -0.45f, -0.28f), At(2.7f, -0.6f, -0.3f), 0.55f * HS, 0.48f * HS, 7, SKIN, 0, false);
    Tube(At(-0.6f, 0, 0), At(0.55f, 0, -0.05f), 0.92f * HS, 0.98f * HS, 8, SKIN, 0, false);
    // the fingers: forefinger on the thumb's side
    static const float side[4]   = {1.05f, 0.36f, -0.36f, -1.02f};
    static const float lens[4][3] = {{1.45f, 0.95f, 0.72f}, {1.6f, 1.05f, 0.78f}, {1.5f, 1.0f, 0.74f}, {1.15f, 0.78f, 0.62f}};
    static const float bend[3]   = {1.05f, 1.45f, 1.0f};
    V tips[4];
    for (int f = 0; f < 4; f++) {
        float c = h.curl + (f == 0 ? h.pinch * 0.35f : h.pinch * 0.5f);
        c       = c > 1 ? 1 : c;
        c *= 1 - h.flat;
        V p = At(3.05f, side[f] * (f == 3 ? 0.95f : 1.0f), 0.05f), d = x;
        // (spread a little: the outer fingers fan out)
        d       = Norm(d + y * (side[f] * 0.08f));
        float r = (f == 3 ? 0.31f : 0.36f) * HS;
        for (int s = 0; s < 3; s++) {
            d = Norm(Turn(d, y, c * bend[s] * (h.left ? 1 : 1) * 1.0f * (1)) * 1.0f);
            // (curling is toward the palm, -z: a turn about y by +angle takes x to -z)
            V q = p + d * (lens[f][s] * HS);
            Tube(p, q, r, r * 0.92f, 7, SKIN, 0, false);
            Ball(q, r * (s == 2 ? 0.92f : 0.95f), SKIN, 0, 2, 6);
            p = q;
            r *= 0.92f;
        }
        tips[f] = p;
    }
    // the thumb: from the heel of the hand, across to the forefinger as it pinches
    {
        V     b    = At(0.9f, 1.2f, -0.3f);
        Tube(At(0.2f, 0.55f, -0.25f), b, 0.62f * HS, 0.5f * HS, 7, SKIN, 0, false);
        V     open = Norm(x * 0.55f + y * 0.75f - z * 0.35f);
        V     to   = Norm(tips[0] - b);
        V     d    = Norm(Lerp(open, to, Clamp01(h.pinch * 0.9f + h.curl * 0.3f)));
        float L    = 2.9f * HS;
        if (h.pinch > 0) {
            L = Lerp(V {2.9f * HS, 0, 0}, V {Len(tips[0] - b) * 0.98f, 0, 0}, h.pinch).x;
        }
        static const float part[3] = {0.42f, 0.33f, 0.25f};
        V     p                  = b;
        float r                  = 0.44f * HS;
        for (int s = 0; s < 3; s++) {
            V q = p + d * (L * part[s]);
            Tube(p, q, r, r * 0.88f, 7, SKIN, 0, false);
            Ball(q, r * 0.9f, SKIN, 0, 2, 6);
            p = q;
            r *= 0.86f;
            d = Norm(Turn(d, Norm(Cross(d, z)), -0.12f * (1 - h.pinch)));
        }
        h.grip = (p + tips[0]) * 0.5f;
    }
    // the forearm, then the sleeve (olive drab, a darker cuff) going back out of sight: from the wrist back
    // along the hand, bending off to its own side and down, out of the picture (never at the eye)
    {
        // (from the bottom corners of the picture, as your own arms would come in)
        V away  = Norm(caRight * (h.left ? -0.5f : 0.5f) - caUp * 0.75f + caOut * 0.45f);
        h.elbow = h.wrist + Norm(x * -0.75f + away * 0.9f) * (8.0f * HS);
        V     e   = Norm(h.elbow - h.wrist);
        V     a0  = h.wrist + x * (0.2f * HS);
        V     a1  = h.wrist + e * (3.0f * HS);
        float rw  = 1.05f * HS;
        Tube(a0, a1, rw, 1.2f * HS, 6, SKIN, 0, false);
        V c0 = a1, c1 = a1 + e * (0.9f * HS);
        Tube(c0, c1, 1.55f * HS, 1.6f * HS, 7, CUFF, 0, true);
        Tube(c1, h.elbow, 1.6f * HS, 1.85f * HS, 7, SLEEVE, 0, false);
        V up = h.elbow + Norm(away * 1.2f + e * 0.3f) * (16.0f * HS);
        Tube(h.elbow, up, 1.85f * HS, 2.2f * HS, 7, SLEEVE, 0, false);
    }
}

// ----------------------------------------------------------------------------- tools
// forceps (or a needle holder): two jaws from the grip to the tips, open wide by open (0 to 1)
void Forceps(V grip, V dir, V across, float open, float len = 4.2f, bool holder = false)
{
    dir    = Norm(dir);
    across = Norm(across - dir * Dot(across, dir));
    V hinge = grip - dir * 1.6f;
    for (int j = 0; j < 2; j++) {
        float s  = j ? 1.0f : -1.0f;
        V     tip = grip + dir * len + across * (s * (0.08f + 0.55f * open));
        V     mid = grip + across * (s * (0.18f + 0.25f * open));
        Tube(hinge, mid, 0.13f, 0.15f, 4, STEEL, 0.8f);
        Tube(mid, tip, 0.15f, 0.06f, 4, STEEL, 0.8f);
        if (holder) {
            // (a needle holder's rings, where the fingers would go: the grip's end)
            V ring = hinge - dir * 0.5f + across * (s * 0.45f);
            Tube(hinge, ring, 0.08f, 0.08f, 4, STEEL, 0.8f);
        }
    }
}

bool KitOn();
void Kit(const char *name, V o, V ax, V ay, V az, float scale, float fade);
// the kit's forceps (or needle holder): tips at tip, pointing dir, the jaws opening across `across`; where the
// fingers go, the rings, comes back
V KitForceps(V tip, V dir, V across, float open, bool holder)
{
    const float k = KIT_K;
    dir    = Norm(dir);
    across = Norm(across - dir * Dot(across, dir));
    V           up    = Cross(dir, across);
    const float joint = 9.0f, tipX = holder ? 12.5f : 14.3f;
    V           hinge = tip - dir * ((tipX - joint) * k);
    float       th    = 0.03f + 0.2f * open;
    for (int j = 0; j < 2; j++) {
        float a  = j ? th : -th;
        V     ax = Turn(dir, up, a), ay = Turn(across, up, a) * (j ? -1.0f : 1.0f);
        Kit(holder ? "holder" : "forceps", hinge - ax * (joint * k), ax, ay, Norm(Cross(ax, ay)), 1, 1);
    }
    return hinge - dir * ((joint + 0.2f) * k);
}

// a round as drawn out: a lead nose on a copper-brown jacket
void Round(V c, V dir, float scale = 1)
{
    dir = Norm(dir);
    Tube(c - dir * (0.35f * scale), c + dir * (0.2f * scale), 0.17f * scale, 0.17f * scale, 6, V {0.55f, 0.36f, 0.2f}, 0.6f);
    Tube(c + dir * (0.2f * scale), c + dir * (0.45f * scale), 0.17f * scale, 0.06f * scale, 6, V {0.36f, 0.33f, 0.32f}, 0.4f);
}

// ----------------------------------------------------------------------------- his skin, as the figure stands
// (skinned here as the renderer does it, tr_model.cpp SkelWeightGetXyz, from the pose the figure is drawn in:
// where the hands are to touch him)
std::vector<V>   skinV;
std::vector<int> skinT;
std::vector<int> skinBone;     // each vertex's main bone
int              skinTime = -1;
const void      *skinTiki;

void Skin(const refEntity_t *body)
{
    static float pose[128 * 12];
    if (skinTime == cg.time && skinTiki == body->tiki) {
        return;
    }
    skinTime = cg.time;
    skinTiki = body->tiki;
    skinV.clear();
    skinT.clear();
    skinBone.clear();
    dtiki_t *tiki = body->tiki;
    int      n    = tiki ? cgi.Gore_GetPose((refEntity_t *)body, pose, 128) : 0;
    if (n <= 0) {
        return;
    }
    const float s = tiki->load_scale * (body->scale > 0 ? body->scale : 1.0f);
    for (int mesh = 0; mesh < tiki->numMeshes; mesh++) {
        skelHeaderGame_t *skel = cgi.Gore_GetSkel(tiki->mesh[mesh]);
        if (!skel) {
            continue;
        }
        skelSurfaceGame_t *sf = skel->pSurfaces;
        for (int k = 0; k < skel->numSurfaces && sf; k++, sf = sf->pNext) {
            const int base = (int)skinV.size();
            byte     *v    = (byte *)sf->pVerts;
            for (int j = 0; j < sf->numVerts; j++) {
                skeletorVertex_t *sv = (skeletorVertex_t *)v;
                skelWeight_t     *w  = (skelWeight_t *)(v + sizeof(skeletorVertex_t) + sizeof(skeletorMorph_t) * sv->numMorphs);
                float             o[3] = {0, 0, 0}, most = 0;
                int               main = -1;
                for (int q = 0; q < sv->numWeights; q++, w++) {
                    // (through its channel, as the renderer goes, every mesh alike)
                    int b = w->boneIndex >= 0 && w->boneIndex < skel->numBones ? cgi.Gore_GetLocalChannel(tiki, skel->pBones[w->boneIndex].channel) : -1;
                    if (b < 0 || b >= n) {
                        continue;
                    }
                    if (w->boneWeight > most) {
                        most = w->boneWeight, main = b;
                    }
                    const float *m = pose + b * 12;
                    for (int c = 0; c < 3; c++) {
                        o[c] += (w->offset[0] * m[c * 3 + 0] + w->offset[1] * m[c * 3 + 1] + w->offset[2] * m[c * 3 + 2] + m[9 + c])
                              * w->boneWeight;
                    }
                }
                V p = FromVec(body->origin);
                for (int c = 0; c < 3; c++) {
                    p = p + FromVec(body->axis[c]) * ((o[c] + tiki->load_origin[c]) * s);
                }
                skinV.push_back(p);
                skinBone.push_back(main);
                v += sizeof(skeletorVertex_t) + sizeof(skeletorMorph_t) * sv->numMorphs + sizeof(skelWeight_t) * sv->numWeights;
            }
            for (int j = 0; j < sf->numTriangles * 3; j++) {
                skinT.push_back(base + sf->pTriangles[j]);
            }
        }
    }
}

// where a line from a, going d, meets his skin: the first meeting after skip (what he holds, his other hand, is
// further out than that), no further than far. qfalse if it doesn't
V     skinSegA, skinSegB;   // the part looked for: skin no further than skinSegR from this bone (0: all of him)
float skinSegR;
bool NearSeg(V p)
{
    V     ab = skinSegB - skinSegA;
    float f  = Dot(p - skinSegA, ab) / Q_max(1e-6f, Dot(ab, ab));
    f        = Q_max(-0.15f, Q_min(1.15f, f));
    V q      = skinSegA + ab * f;
    return Len(p - q) < skinSegR;
}

bool SkinRay(V a, V d, float far, V &hit, float skip = 0, float layer = 0)
{
    float best = far, first = far, last = -1;
    bool  got  = false;
    static std::vector<float> hits;
    hits.clear();
    for (size_t t = 0; t + 2 < skinT.size(); t += 3) {
        const V &p0 = skinV[skinT[t]], &p1 = skinV[skinT[t + 1]], &p2 = skinV[skinT[t + 2]];
        if (skinSegR > 0 && !NearSeg((p0 + p1 + p2) * (1.0f / 3))) {
            continue;       // (not the part that's looked for: what he holds, his other arm)
        }
        V        e1 = p1 - p0, e2 = p2 - p0, h = Cross(d, e2);
        float    det = Dot(e1, h);
        if (fabsf(det) < 1e-7f) {
            continue;
        }
        V     w = a - p0, g = Cross(w, e1);
        float u = Dot(w, h) / det, vv = Dot(d, g) / det, k = Dot(e2, g) / det;
        if (u >= 0 && vv >= 0 && u + vv <= 1 && k > skip && k < far) {
            hits.push_back(k);
            got = true;
        }
    }
    if (got) {
        // (the first skin met; with layer, the outermost of what lies over it within layer: his jacket over
        // his trousers, what's on him over his skin)
        for (float k : hits) {
            first = Q_min(first, k);
        }
        for (float k : hits) {
            if (k <= first + layer) {
                last = Q_max(last, k);
            }
        }
        best = layer > 0 ? last : first;
        hit  = a + d * best;
    }
    return got;
}

// ----------------------------------------------------------------------------- where the step is done
struct Site {
    V     centre;   // the middle of the part there (bone, or the trunk's middle)
    V     at;       // on his skin, facing you
    V     out;      // his skin's face there
    V     along;    // the limb's length (down the limb; up the trunk)
    V     side;     // across: out x along (your left)
    float radius;   // of the limb there
    bool  limb;
    V     fwd;      // his front
};



bool FindSite(const refEntity_t *body, int part, const V cam, Site &s)
{
    static const char *names[] = {"Bip01 Head",      "Bip01 Neck",     "Bip01 Spine2",  "Bip01 Spine1", "Bip01 Spine",
                                  "Bip01 L UpperArm", "Bip01 L Forearm", "Bip01 R UpperArm", "Bip01 R Forearm", "Bip01 L Thigh",
                                  "Bip01 L Calf",     "Bip01 R Thigh",  "Bip01 R Calf",  "Bip01 Pelvis"};
    const int   N       = sizeof(names) / sizeof(names[0]);
    vec3_t      at[N];
    qboolean    got[N];
    if (!CG_PlayerBody_FigureBones(body, names, N, at, got)) {
        return false;
    }
    V B[N];
    for (int i = 0; i < N; i++) {
        B[i] = FromVec(at[i]);
    }
    const V up = {0, 0, 1};
    s.fwd      = Norm(FromVec(body->axis[0]));
    V     a, b;
    float f = 0.5f, depth = 0, width = 0, off = 0;
    s.limb = false;
    switch (part) {
    case 0:
        if (!got[0]) {
            return false;
        }
        a = B[0], b = B[0] + up * 6.0f, f = 0.55f, depth = 4.0f, width = 3.6f, off = 0.8f;
        break;
    case 1:
        if (!got[1] || !got[0]) {
            return false;
        }
        a = B[1], b = B[0], f = 0.5f, depth = 2.3f, width = 2.4f, off = 0.5f;
        break;
    case 2:
        if (!got[2] || !got[3]) {
            return false;
        }
        a = B[3], b = B[2], f = 0.85f, depth = 4.6f, width = 6.6f, off = 2.4f;
        break;
    case 3:
        if (!got[4] || !got[2]) {
            return false;
        }
        a = B[4], b = B[2], f = 0.4f, depth = 4.4f, width = 6.0f, off = 2.0f;
        break;
    case 4:
    case 5: {
        int u = part == 4 ? 5 : 7;
        if (!got[u] || !got[u + 1]) {
            return false;
        }
        a = B[u], b = B[u + 1], f = 0.6f, depth = width = 1.95f, s.limb = true;
        break;
    }
    default: {
        int u = part == 6 ? 9 : 11;
        if (!got[u] || !got[u + 1]) {
            return false;
        }
        a = B[u], b = B[u + 1], f = 0.58f, depth = width = 3.1f, s.limb = true;
        break;
    }
    }
    s.along  = Norm(b - a);
    s.centre = a + (b - a) * f + s.fwd * off;
    V to     = cam - s.centre;
    to       = to - s.along * Dot(to, s.along);
    s.out    = Norm(to);
    // (the trunk is wider than it is deep: how far out the skin is this way round)
    V     fw = Norm(s.fwd - s.along * Dot(s.fwd, s.along));
    float c = Dot(s.out, fw), sn = sqrtf(Q_max(0.0f, 1 - c * c));
    s.radius = depth * width / sqrtf((width * c) * (width * c) + (depth * sn) * (depth * sn) + 1e-6f);
    s.at     = s.centre + s.out * s.radius;
    // (his own skin there, where there is one: from well out, back in to him)
    Skin(body);
    V hit;
    // (from outside him, the first skin of that part of him: skin near its bone, not what he holds or his other arm)
    skinSegA = a, skinSegB = b;
    skinSegR = s.limb ? s.radius * 2.2f + 1.5f : s.radius * 1.6f + 3.0f;
    const float from = 30.0f;
    const float was  = s.radius;
    // (from his bone out: the first skin it meets is his own, not his hand hanging by his leg or his pouches)
    (void)from;
    if (SkinRay(s.centre, s.out, 20.0f, hit, 0.6f, 2.5f) && Dot(hit - s.centre, s.out) > 0.6f) {
        s.radius = Dot(hit - s.centre, s.out);
        s.at     = hit;
    }
    if (cgi.Cvar_Get("cg_cureAnimDebug", "0", 0)->integer > 1) {
        float dmin = 1e9f;
        int   near = 0;
        for (size_t i = 0; i < skinV.size(); i++) {
            if (NearSeg(skinV[i])) {
                near++;
                dmin = Q_min(dmin, Len(skinV[i] - s.centre));
            }
        }
        cgi.Printf("cureanim: part %d: %d verts near its bone, nearest %.2f; skin at %.2f (guess %.2f)\n", part, near, dmin, s.radius, was);
    }
    skinSegR = 0;
    s.side   = Norm(Cross(s.out, s.along));
    {
        static int last;
        if (cgi.Cvar_Get("cg_cureAnimDebug", "0", 0)->integer && cg.time - last > 1000) {
            last = cg.time;
            V lo = {1e9f, 1e9f, 1e9f}, hi = {-1e9f, -1e9f, -1e9f};
            for (const V &q : skinV) {
                lo = {Q_min(lo.x, q.x), Q_min(lo.y, q.y), Q_min(lo.z, q.z)};
                hi = {Q_max(hi.x, q.x), Q_max(hi.y, q.y), Q_max(hi.z, q.z)};
            }
            cgi.Printf("cureanim: skin %.1f %.1f %.1f to %.1f %.1f %.1f, load_scale %.3f scale %.3f origin %.1f %.1f %.1f\n", lo.x, lo.y, lo.z, hi.x,
                       hi.y, hi.z, body->tiki->load_scale, body->scale, body->tiki->load_origin[0], body->tiki->load_origin[1], body->tiki->load_origin[2]);
            cgi.Printf("cureanim: part %d centre %.1f %.1f %.1f out %.2f %.2f %.2f radius %.2f at %.1f %.1f %.1f skin %d verts\n", part,
                       s.centre.x, s.centre.y, s.centre.z, s.out.x, s.out.y, s.out.z, s.radius, s.at.x, s.at.y, s.at.z, (int)skinV.size());
        }
    }
    return true;
}

// how far out his skin is the way d goes (d square to his length): a limb round, the trunk wider than deep,
// exactly his radius where the site faces you
float SkinOut(const Site &s, V d)
{
    if (s.limb) {
        return s.radius;
    }
    V    fw = Norm(s.fwd - s.along * Dot(s.fwd, s.along));
    auto E  = [&](V q) {
        float c = Dot(q, fw), sn = sqrtf(Q_max(0.0f, 1 - c * c));
        const float depth = 0.9f, width = 1.15f;
        return depth * width / sqrtf((width * c) * (width * c) + (depth * sn) * (depth * sn) + 1e-6f);
    };
    return s.radius * E(d) / E(s.out);
}

// a point on him round the part: at angle a from where it faces you (about its length), h along it
V Around(const Site &s, float a, float h, float lift)
{
    V d = Turn(s.out, s.along, a);
    return s.centre + s.along * h + d * (SkinOut(s, d) + lift);
}

V Conform(V p, float lift)
{
    const Site &s = *caSite;
    float       h = Dot(p - s.centre, s.along);
    V           r = p - s.centre - s.along * h;
    if (Len(r) < 1e-4f) {
        return p;
    }
    V d = Norm(r);
    return s.centre + s.along * h + d * (SkinOut(s, d) + lift);
}

// a wound on him there: a ragged dark hole with blood round it
void Wound(const Site &s, float size, int seed, float bleed)
{
    Patch(s.at + s.out * 0.03f, s.out, s.along, 1.35f * size, 1.1f * size, BLOOD * 0.9f, 8, 0.35f, seed);
    Patch(s.at + s.out * 0.06f, s.out, s.along, 0.55f * size, 0.45f * size, DARK_BLOOD, 7, 0.3f, seed + 1);
    // (a run of blood down him)
    if (bleed > 0) {
        V down = Norm(V {0, 0, -1} - s.out * Dot(V {0, 0, -1}, s.out));
        V a = s.at + s.out * 0.05f, b = a + down * (1.6f + 1.4f * bleed) + s.side * 0.2f;
        Quad(a + s.side * 0.22f, a - s.side * 0.22f, b - s.side * 0.12f, b + s.side * 0.12f, BLOOD);
    }
}

// a medic's left hand holding him still, flat, just off the wound (above it, toward his middle)
void SteadyingHand(const Site &s, float t, float press)
{
    // (on your left of the wound, lying on him, its fingertips at the wound's edge holding the skin taut)
    Hand l;
    l.left  = true;
    V tip   = s.at - caRight * (1.6f + 0.25f * press) + s.along * (s.limb ? -0.4f : 0.4f) + s.out * 0.45f;
    V fwd   = Norm(caRight * 0.85f - s.out * 0.25f + V {0, 0, 1} * 0.2f);
    l.fwd   = Norm(fwd - s.out * Dot(fwd, s.out) * 0.6f);
    l.back  = Norm(s.out - l.fwd * Dot(s.out, l.fwd));
    l.wrist = tip - l.fwd * (6.6f * HS) + s.out * (0.55f * HS);
    l.curl  = 0.22f + 0.1f * press;
    l.flat  = 0.35f;
    DrawHand(l);
}

// the medic's right hand holding a tool, the tool's pinch at g, pointing dir
Hand ToolHand(const Site &s, V g, V dir, float pinch)
{
    Hand r;
    r.fwd   = Norm(dir);
    // (the back of the hand toward you and up: a pen grip)
    V b     = Norm(s.out * 0.8f + V {0, 0, 1} * 0.5f + caRight * 0.2f);
    r.back  = Norm(b - r.fwd * Dot(b, r.fwd));
    r.wrist = WristFor(g, r.fwd, r.back, false);
    r.pinch = pinch;
    r.curl  = 0.35f;
    r.elbow = r.wrist - r.fwd * 6.5f + s.out * 5.0f + caRight * 3.5f - V {0, 0, 1} * 2.0f;
    DrawHand(r);
    return r;
}

// ----------------------------------------------------------------------------- the steps
void Extract(const Site &s, float t, int seed)
{
    Wound(s, 1.0f, seed, 0.3f);
    SteadyingHand(s, t, Phase(t, 0.15f, 0.25f));
    // the forceps: come in, go in, open, grip, draw out the round, show it
    V     in   = s.out * -1.0f;
    float go   = Phase(t, 0.0f, 0.18f), deep = Phase(t, 0.2f, 0.38f) - Phase(t, 0.55f, 0.72f);
    float wig  = (t > 0.3f && t < 0.55f) ? sinf(t * 70) * 0.15f : 0;
    float open = Phase(t, 0.38f, 0.45f) - Phase(t, 0.5f, 0.55f);
    V     tip  = s.at + s.out * (6.0f * (1 - go) + 0.4f) + caRight * (4.0f * (1 - go)) + in * (1.6f * deep) + s.side * wig;
    float show = Phase(t, 0.74f, 0.88f);
    tip        = tip + s.out * (4.5f * show) + s.along * (-2.0f * show) * (s.limb ? 1.0f : -1.0f);
    V dir      = Norm(Lerp(Norm(in * 0.5f + caRight * -0.85f + V {0, 0, -1} * 0.1f), Norm(in * 0.15f + caRight * -0.9f), show));
    float L    = 4.2f;
    V grip     = tip - dir * L;
    if (KitOn()) {
        grip = KitForceps(tip, dir, Norm(Cross(dir, s.out)), open, false);
    } else {
        Forceps(grip, dir, Norm(Cross(dir, s.out)), open);
    }
    ToolHand(s, grip, dir, 0.75f - 0.2f * open);
    // the round in the jaws, from the moment they close on it
    if (t >= 0.55f) {
        float drop = Phase(t, 0.92f, 1.0f);
        V     r    = tip + V {0, 0, -1} * (6.0f * drop * drop);
        if (drop < 0.98f) {
            Round(r, Turn(dir, s.out, 1.2f), 1.0f);
        }
        // (and blood off it, drops falling)
        for (int i = 0; i < 3 && t < 0.8f; i++) {
            float ph = fmodf(t * 6 + i * 0.33f, 1.0f);
            Ball(tip + V {0, 0, -1} * (ph * 2.5f) + s.side * (Rand(seed, i) - 0.5f) * 0.3f, 0.09f, BLOOD);
        }
    }
}

void Iodine(const Site &s, float t, int seed)
{
    // the painted skin: from the middle out, the swab going round
    float R = 0.5f + 2.0f * Phase(t, 0.05f, 0.85f);
    Patch(s.at + s.out * 0.02f, s.out, s.along, R, R * 0.92f, IODINE, 8, 0.12f, seed);
    Wound(s, 0.9f, seed, 0);
    SteadyingHand(s, t, 0.5f);
    float a   = t * 4.5f * 2 * M_PI;
    float lift = t < 0.08f ? (1 - t / 0.08f) * 4 : t > 0.9f ? (t - 0.9f) / 0.1f * 4 : 0;
    V tip     = s.at + s.out * (0.3f + lift) + (s.along * cosf(a) + s.side * sinf(a)) * (R * 0.85f);
    V dir     = Norm(s.out * -0.45f + caRight * -0.85f + V {0, 0, -1} * 0.15f);
    // the swab: a stick with a brown tip
    V g = tip - dir * 3.0f;
    if (KitOn()) {
        V e1, e2;
        Across(dir, e1, e2);
        Kit("swab", tip - dir * (1.32f * KIT_K), dir, e1, e2, 1, 1);
        g = tip - dir * (6.3f * KIT_K);
    } else {
        Tube(g - dir * 0.6f, tip - dir * 0.3f, 0.09f, 0.08f, 4, V {0.78f, 0.66f, 0.45f});
        Tube(tip - dir * 0.55f, tip, 0.26f, 0.2f, 5, IODINE * 0.9f, 0, true);
    }
    ToolHand(s, g, dir, 0.9f);
}

void Sulfa(const Site &s, float t, int seed)
{
    Wound(s, 0.9f, seed, 0);
    // the powder on it: specks, more as it goes
    int num = (int)(28 * Phase(t, 0.2f, 0.9f));
    for (int i = 0; i < num; i++) {
        float a = Rand(seed, i * 3) * 2 * M_PI, r = sqrtf(Rand(seed, i * 3 + 1)) * 1.5f;
        V     c = s.at + s.out * 0.09f + (s.along * cosf(a) + s.side * sinf(a)) * r;
        Patch(c, s.out, s.along, 0.22f, 0.18f, POWDER, 5);
    }
    if (t > 0.6f) {
        Patch(s.at + s.out * 0.08f, s.out, s.along, 1.1f * Phase(t, 0.6f, 0.95f), 0.9f * Phase(t, 0.6f, 0.95f), POWDER * 0.96f, 8, 0.3f, seed);
    }
    SteadyingHand(s, t, 0.3f);
    // the shaker envelope, tipped over it and tapped
    float in  = Phase(t, 0.0f, 0.15f) - Phase(t, 0.9f, 1.0f);
    float tap = t > 0.18f && t < 0.88f ? 0.25f * fabsf(sinf(t * 45)) : 0;
    V mouth   = s.at + s.out * (3.2f + 5 * (1 - in) + tap) + caRight * (1.0f + 4 * (1 - in)) + s.along * (s.limb ? -0.6f : 0.6f);
    V dir     = Norm(s.out * -0.7f + caRight * -0.5f);
    V c       = mouth - dir * 1.5f;
    if (KitOn()) {
        V sd = Norm(s.side - dir * Dot(s.side, dir));
        Kit("sulfa", mouth - dir * (4.6f * KIT_K), dir, sd, Norm(Cross(dir, sd)), 1, 1);
        c = mouth - dir * (5.5f * KIT_K);
    } else {
        Box(c, dir * 1.5f, s.side * 0.9f, Norm(Cross(dir, s.side)) * 0.12f, V {0.86f, 0.84f, 0.76f});
        Box(c + Norm(Cross(dir, s.side)) * 0.13f, dir * 0.8f, s.side * 0.6f, Norm(Cross(dir, s.side)) * 0.01f, V {0.55f, 0.15f, 0.1f}); // (its print)
    }
    // the powder falling
    for (int i = 0; i < 10 && t > 0.15f && t < 0.9f; i++) {
        float ph = fmodf(t * 5 + i * 0.1f, 1.0f);
        V     p  = Lerp(mouth, s.at + s.out * 0.1f + (s.along * (Rand(seed, i) - 0.5f) + s.side * (Rand(seed, i + 40) - 0.5f)) * 1.8f, ph);
        Ball(p, 0.07f, POWDER);
    }
    ToolHand(s, c - dir * 0.6f, dir, 0.8f);
}

void StopBleeding(const Site &s, float t, int seed)
{
    if (s.limb) {
        // a tourniquet round the limb two hands' width above the wound (toward him)
        Wound(s, 1.0f, seed, 1.0f - Phase(t, 0.6f, 0.95f));
        float h = -2.4f;           // (along is down the limb: above is back up it)
        float wrap = Phase(t, 0.0f, 0.35f), turn = Phase(t, 0.38f, 0.85f);
        float tight = 0.35f - 0.3f * turn;
        const int n = 14;
        V pts[n + 1], nrm[n + 1];
        int m = (int)(n * wrap) + 1;
        for (int i = 0; i <= n && i < m + 1; i++) {
            float a = (float)i / n * 2 * M_PI * Q_min(1.0f, wrap + 0.01f);
            pts[i]  = Around(s, a, h, tight + 0.05f);
            nrm[i]  = Norm(pts[i] - (s.centre + s.along * h));
        }
        caStripTex = KitShader("kit_dressing");
        Strip(pts, nrm, Q_min(n + 1, m + 1), 1.3f, KHAKI);
        caStripTex = 0;
        if (KitOn()) {
            // (its buckle, where the band starts)
            V st0 = Around(s, 0.0f, h, tight + 0.12f), no = Norm(st0 - (s.centre + s.along * h));
            V bd  = Norm(Cross(no, s.along));
            Kit("buckle", st0 - bd * (0.7f * KIT_K), bd, s.along, no, 1, 1);
        }
        // its stick, at the front, turned
        V c = Around(s, 0, h, tight + 0.35f);
        if (wrap > 0.9f) {
            float a   = turn * 2 * 2 * M_PI;
            V     d   = Turn(s.side, s.out, a);
            if (KitOn()) {
                V ay = Norm(Cross(s.out, d));
                Kit("windlass", c, d, ay, Norm(Cross(d, ay)), 1, 1);
            } else {
                Tube(c - d * 1.6f, c + d * 1.6f, 0.17f, 0.17f, 5, V {0.45f, 0.33f, 0.2f});
            }
            // (the twist it makes in the band)
            Ball(c - s.out * 0.15f, 0.45f, KHAKI * 0.85f);
            Hand r;
            V   end = c + d * 1.4f;
            r.fwd   = Norm(s.out * -0.35f + caRight * -0.9f);
            r.back  = Norm(s.out + V {0, 0, 0.6f});
            r.back  = Norm(r.back - r.fwd * Dot(r.back, r.fwd));
            r.wrist = WristFor(end, r.fwd, r.back, false);
            r.pinch = 0.85f;
            r.curl  = 0.4f;
            r.elbow = r.wrist + s.out * 5 + caRight * 4 - r.fwd * 5;
            DrawHand(r);
        } else {
            // both hands drawing the band round
            V   e = pts[Q_min(n, m)];
            Hand r;
            r.fwd   = Norm(Cross(s.along, e - (s.centre + s.along * h)) * -1.0f + s.out * -0.3f);
            r.back  = Norm(e - (s.centre + s.along * h));
            r.back  = Norm(r.back - r.fwd * Dot(r.back, r.fwd));
            r.wrist = WristFor(e + r.back * 0.3f, r.fwd, r.back, false);
            r.pinch = 0.9f;
            r.elbow = r.wrist + s.out * 6 + caRight * 4;
            DrawHand(r);
        }
        // the other hand holds the band's start
        Hand l;
        l.left  = true;
        V st    = Around(s, -0.35f, h, tight + 0.1f);
        l.fwd   = Norm(caRight * 0.75f + s.out * -0.4f + s.along * 0.3f);
        l.back  = Norm(s.out);
        l.back  = Norm(l.back - l.fwd * Dot(l.back, l.fwd));
        l.wrist = WristFor(st, l.fwd, l.back, true);
        l.pinch = 0.8f;
        l.elbow = l.wrist + s.out * 6 - caRight * 4 - s.along * 3;
        DrawHand(l);
    } else {
        // where no tourniquet goes: a pad pressed hard onto it with both hands
        Wound(s, 1.0f, seed, 1.0f - Phase(t, 0.5f, 0.95f));
        float in = Phase(t, 0.0f, 0.25f), press = t > 0.3f ? 0.5f + 0.5f * sinf(t * 18) : 0;
        V     c  = s.at + s.out * (0.3f + 6 * (1 - in) - 0.15f * press) + caRight * (3 * (1 - in));
        caPadTex = KitShader("kit_gauze");
        Pad(c, s.along * 1.7f, s.side * 1.7f, 0.28f, GAUZE);
        caPadTex = 0;
        if (t > 0.45f) {
            Patch(c + s.out * 0.29f, s.out, s.along, 0.9f * Phase(t, 0.45f, 1.0f), 0.8f * Phase(t, 0.45f, 1.0f), BLOOD, 8, 0.4f, seed);
        }
        // (both hands flat on it, one over the other, the arms straight, your weight on it: from your right)
        for (int k = 0; k < 2; k++) {
            Hand h;
            h.left  = k == 1;
            V f     = Norm(caRight * -0.85f + s.along * (s.limb ? 0.2f : -0.35f) * (k ? -1.0f : 1.0f));
            h.fwd   = Norm(f - s.out * Dot(f, s.out));
            h.back  = s.out;
            h.back  = Norm(h.back - h.fwd * Dot(h.back, h.fwd));
            // (the palm's middle on the pad's; the upper hand on the lower's back, turned across it)
            h.wrist = c + s.out * (0.75f + 1.0f * k) - h.fwd * 1.6f + caRight * (k ? 0.5f : 0.0f);
            h.flat  = 0.9f;
            h.curl  = 0.05f + 0.15f * k;
            DrawHand(h);
        }
    }
}

void Suture(const Site &s, float t, int seed)
{
    // the wound as a slit along the limb (across the trunk's length), closing as it is stitched
    const int NS = 4;
    float     done = t * NS;            // stitches done so far (and how far through the next)
    int       k    = (int)done;
    float     ph   = done - k;
    V         u = s.along, w = s.side;
    float open = 0.42f * (1 - Clamp01((done) / NS)) + 0.06f;
    Patch(s.at + s.out * 0.02f, s.out, u, 1.7f, open + 0.35f, BLOOD * 0.9f, 8, 0.2f, seed);
    Patch(s.at + s.out * 0.04f, s.out, u, 1.45f, open, DARK_BLOOD, 8, 0.1f, seed + 1);
    // the stitches made: each across the slit, its knot beside it
    for (int i = 0; i < NS && i < k; i++) {
        float a = -0.9f + 1.8f * (i + 0.5f) / NS;
        V     p = s.at + s.out * 0.08f + u * a;
        Tube(p + w * 0.42f, p - w * 0.42f, 0.04f, 0.04f, 4, V {0.08f, 0.08f, 0.1f}, 0, false);
        Ball(p + w * 0.45f + s.out * 0.05f, 0.08f, V {0.08f, 0.08f, 0.1f});
    }
    // the tissue forceps in the left hand, holding the edge
    {
        V    tip = s.at + s.out * 0.3f - w * 0.55f + u * (-0.9f + 1.8f * (Q_min(k, NS - 1) + 0.5f) / NS);
        V    dir = Norm(s.out * -0.35f + caRight * 0.9f + V {0, 0, -1} * 0.1f);
        V    rings = tip - dir * 3.4f;
        if (KitOn()) {
            rings = KitForceps(tip, dir, u, 0.1f, false);
        } else {
            Forceps(rings, dir, u, 0.1f, 3.4f);
        }
        Hand l;
        l.left  = true;
        l.fwd   = dir;
        V b     = Norm(s.out * 0.8f + V {0, 0, 1} * 0.5f + caRight * 0.2f);
        l.back  = Norm(b - dir * Dot(b, dir));
        l.wrist = WristFor(rings, l.fwd, l.back, true);
        l.pinch = 0.75f;
        l.curl  = 0.35f;
        l.elbow = l.wrist - dir * 6 + s.out * 5 - caRight * 3.5f;
        DrawHand(l);
    }
    // the curved needle, driven through: in on your right of the slit, under it, out on the left
    if (k < NS) {
        float a    = -0.9f + 1.8f * (k + 0.5f) / NS;
        V     mid  = s.at + u * a;                 // (the slit's middle at this stitch)
        float turn = Phase(ph, 0.1f, 0.6f);        // how far round it has gone
        float pull = Phase(ph, 0.6f, 0.95f);       // the thread drawn through after it
        // the needle is half a circle in the plane across the slit, about a centre just above the skin
        V     ctr  = mid + s.out * 0.15f;
        float R    = 0.6f;
        float ang  = M_PI * turn;                  // its point, from your right over to the left, under the skin
        V pts[8];
        for (int i = 0; i < 7; i++) {
            float b = ang + (float)i / 6 * M_PI * -1.0f;   // (the rest of it, behind the point)
            pts[i]  = ctr + (w * -cosf(b) + s.out * -sinf(b)) * R;
        }
        V point = pts[0], eye = pts[6];
        if (pull > 0) {
            // (pulled out and up: the needle follows the holder)
            V lift = s.out * (2.5f * pull) + caRight * (2.0f * pull);
            for (int i = 0; i < 7; i++) {
                pts[i] = pts[i] + lift;
            }
            eye = pts[6];
            point = pts[0];
        }
        for (int i = 0; i + 1 < 7; i++) {
            Tube(pts[i], pts[i + 1], 0.045f, 0.045f, 4, STEEL, 0.9f, false);
        }
        // the thread from its eye back to the last stitch (or off the side)
        V from = k > 0 ? s.at + s.out * 0.1f + u * (-0.9f + 1.8f * (k - 0.5f) / NS) + w * 0.45f : mid + w * 0.6f + u * -1.2f;
        V sag  = (from + eye) * 0.5f + V {0, 0, -0.6f * (1 - pull)};
        Tube(from, sag, 0.03f, 0.03f, 3, V {0.08f, 0.08f, 0.1f}, 0, false);
        Tube(sag, eye, 0.03f, 0.03f, 3, V {0.08f, 0.08f, 0.1f}, 0, false);
        // the needle holder clamps the needle near its eye
        V hold = pts[4];
        V dir  = Norm(s.out * -0.35f + caRight * -0.9f);
        V hr = hold - dir * 4.0f;
        if (KitOn()) {
            hr = KitForceps(hold, dir, s.out, 0.05f, true);
        } else {
            Forceps(hr, dir, s.out, 0.05f, 4.0f, true);
        }
        ToolHand(s, hr, dir, 0.7f);
        (void)point;
    } else {
        ToolHand(s, s.at + s.out * 6 + caRight * 4, Norm(s.out * -0.5f - caRight * 0.8f), 0.7f);
    }
}

// the bandage's turns round the part over the pad: along the limb from h0 to h1, as far as got (0 to 1)
void BandageTurns(const Site &s, float h0, float h1, float turns, float got, float lift, V col, V *end)
{
    const int N = 56;
    V         pts[N + 1], nrm[N + 1];
    int       m = (int)(N * Clamp01(got));
    for (int i = 0; i <= m; i++) {
        float f = (float)i / N;
        float a = f * turns * 2 * M_PI;
        float h = h0 + (h1 - h0) * f;
        pts[i]  = Around(s, a, h, lift + 0.02f * i / N);
        nrm[i]  = Norm(pts[i] - (s.centre + s.along * h));
    }
    if (m > 0) {
        Strip(pts, nrm, m + 1, 1.2f, col);
    }
    *end = pts[m];
}

void Dress(const Site &s, float t, int seed)
{
    Wound(s, 0.9f, seed, 0);
    float in = Phase(t, 0.0f, 0.3f);
    // the field dressing's pad, laid on
    V c = s.at + s.out * (0.35f + 7 * (1 - in)) + caRight * (4 * (1 - in));
    V e1 = s.along, e2 = s.side;
    if (!s.limb) {
        e1 = s.side, e2 = s.along;
    }
    caPadTex = KitShader("kit_gauze");
    Pad(c, e1 * 1.9f, e2 * 1.7f, 0.3f, GAUZE);
    caPadTex = KitShader("kit_dressing");
    Pad(c + s.out * 0.33f, e1 * 1.95f, e2 * 0.5f, 0.03f, KHAKI); // (its tails across it)
    caPadTex = 0;
    if (t < 0.35f) {
        ToolHand(s, c + caRight * 1.9f + s.out * 0.2f, Norm(caRight * -0.9f - s.out * 0.2f), 0.9f);
        SteadyingHand(s, t, 0);
        return;
    }
    // and its tails wound round and tied
    V   end;
    float got = Phase(t, 0.38f, 0.92f);
    caStripTex = KitShader("kit_dressing");
    BandageTurns(s, s.limb ? -1.6f : -1.3f, s.limb ? 1.6f : 1.3f, s.limb ? 2.5f : 1.2f, got, 0.38f, KHAKI, &end);
    caStripTex = 0;
    Hand r;
    V    o  = Norm(end - (s.centre + s.along * Dot(end - s.centre, s.along)));
    r.fwd   = Norm(Cross(s.along, o) * -1.0f + s.out * -0.2f);
    r.back  = Norm(o - r.fwd * Dot(o, r.fwd));
    r.wrist = WristFor(end + o * 0.4f, r.fwd, r.back, false);
    r.pinch = 0.9f;
    r.curl  = 0.3f;
    r.elbow = r.wrist + s.out * 6 + caRight * 4 - r.fwd * 3;
    DrawHand(r);
    if (t > 0.92f) {
        // the knot
        Ball(s.at + s.out * 0.75f + s.side * 1.4f, 0.35f, KHAKI * 0.9f);
        Tube(s.at + s.out * 0.75f + s.side * 1.4f, s.at + s.out * 0.9f + s.side * 2.2f - s.along * 0.5f, 0.15f, 0.1f, 4, KHAKI * 0.9f);
    }
    SteadyingHand(s, t, 0.6f);
}

void Splint(const Site &s, float t, int seed)
{
    Wound(s, 0.8f, seed, 0);
    float in = Phase(t, 0.0f, 0.3f);
    // the wire ladder splint along the limb, on your side of it
    V     o  = s.out * (s.radius + 0.45f + 7 * (1 - in));
    float L  = s.limb ? 7.5f : 5.0f;
    V     a  = s.centre + o - s.along * L + caRight * (3 * (1 - in)), b = s.centre + o + s.along * L + caRight * (3 * (1 - in));
    for (int k = 0; k < 2; k++) {
        V sd = s.side * (k ? 0.85f : -0.85f);
        Tube(a + sd, b + sd, 0.12f, 0.12f, 4, V {0.55f, 0.56f, 0.55f}, 0.5f, true);
    }
    for (int i = 0; i <= 12; i++) {
        V p = Lerp(a, b, i / 12.0f);
        Tube(p - s.side * 0.85f, p + s.side * 0.85f, 0.06f, 0.06f, 3, V {0.55f, 0.56f, 0.55f}, 0.5f, false);
    }
    // bound on at both ends and over the wound
    V   end = s.at;
    float got = Phase(t, 0.35f, 0.95f);
    for (int j = 0; j < 3; j++) {
        float g = Clamp01(got * 3 - j);
        if (g <= 0) {
            break;
        }
        float h = j == 0 ? -L + 1.5f : j == 1 ? L - 1.5f : 0;
        caStripTex = KitShader("kit_gauze");
        BandageTurns(s, h - 0.7f, h + 0.7f, 1.6f, g, 0.75f, GAUZE, &end);
        caStripTex = 0;
    }
    Hand r;
    V    oo = Norm(end - (s.centre + s.along * Dot(end - s.centre, s.along)));
    r.fwd   = Norm(Cross(s.along, oo) * -1.0f + s.out * -0.2f);
    r.back  = Norm(oo - r.fwd * Dot(oo, r.fwd));
    r.wrist = WristFor(end + oo * 0.4f, r.fwd, r.back, false);
    r.pinch = 0.9f;
    r.curl  = 0.3f;
    r.elbow = r.wrist + s.out * 6 + caRight * 4 - r.fwd * 3;
    DrawHand(r);
    // (the roll in it)
    Tube(r.grip - s.along * 0.6f, r.grip + s.along * 0.6f, 0.55f, 0.55f, 6, GAUZE);
    // the other holds the splint on
    Hand l;
    l.left  = true;
    V hold  = Lerp(a, b, 0.25f) + s.out * 0.2f;
    l.fwd   = Norm(s.side * 0.8f + s.out * -0.3f);
    l.back  = s.out;
    l.back  = Norm(l.back - l.fwd * Dot(l.back, l.fwd));
    l.wrist = hold - l.fwd * (3.2f * HS) + s.out * (0.9f * HS);
    l.flat  = 0.6f;
    l.elbow = l.wrist + s.out * 6 - caRight * 4 - s.along * 3;
    DrawHand(l);
}

void Burn(const Site &s, float t, int seed)
{
    // the burn: raw red, blistered
    Patch(s.at + s.out * 0.02f, s.out, s.along, 2.0f, 1.6f, V {0.62f, 0.16f, 0.1f}, 8, 0.3f, seed);
    for (int i = 0; i < 5; i++) {
        float a = Rand(seed, i) * 2 * M_PI, r = Rand(seed, i + 9) * 1.3f;
        Ball(s.at + (s.along * cosf(a) + s.side * sinf(a)) * r, 0.22f, V {0.85f, 0.7f, 0.55f}, 0.6f);
    }
    // the ointment spread over it
    float sp = Phase(t, 0.1f, 0.5f);
    if (sp > 0) {
        Patch(s.at + s.out * 0.18f, s.out, s.along, 2.2f * sp, 1.8f * sp, V {0.86f, 0.78f, 0.45f}, 8, 0.2f, seed + 3);
    }
    if (t < 0.5f) {
        // the tube in the right hand, squeezed; the left's fingers spreading it in circles
        V  nz  = s.at + s.out * (1.0f + 4 * (1 - Phase(t, 0, 0.12f))) + caRight * 1.2f;
        V  dir = Norm(s.out * -0.5f + caRight * -0.8f);
        V th = nz - dir * 2.2f;
        if (KitOn()) {
            V e1, e2;
            Across(dir, e1, e2);
            V o = nz - dir * (0.62f * KIT_K);
            kitSquash = 0.6f * sp;
            Kit("ointment", o, dir, e1, e2, 1, 1);
            kitSquash = 0;
            th = nz - dir * (4.0f * KIT_K);
        } else {
            Tube(nz - dir * 3.4f, nz - dir * 0.5f, 0.45f, 0.45f - 0.2f * sp, 6, V {0.88f, 0.88f, 0.9f}, 0.5f);
            Tube(nz - dir * 0.5f, nz, 0.2f, 0.15f, 5, V {0.2f, 0.3f, 0.55f}, 0.3f);
        }
        ToolHand(s, th, dir, 0.6f + 0.3f * sp);
        Hand l;
        l.left  = true;
        float a = t * 30;
        V tip   = s.at + s.out * 0.5f + (s.along * cosf(a) + s.side * sinf(a)) * 1.0f;
        l.fwd   = Norm(s.along * -0.2f - s.out * 0.35f + caRight * 0.8f);
        l.back  = s.out;
        l.back  = Norm(l.back - l.fwd * Dot(l.back, l.fwd));
        l.wrist = tip - l.fwd * (5.5f * HS) + s.out * (1.0f * HS);
        l.curl  = 0.2f;
        l.elbow = l.wrist + s.out * 6 - caRight * 4;
        DrawHand(l);
        return;
    }
    // then the gauze laid on and smoothed flat
    float in = Phase(t, 0.5f, 0.72f);
    V     c  = s.at + s.out * (0.3f + 6 * (1 - in)) + caRight * (3 * (1 - in));
    caPadTex = KitShader("kit_gauze");
    Pad(c, s.along * 2.5f, s.side * 2.2f, 0.05f, GAUZE);
    caPadTex = 0;
    Hand r;
    float sm = t > 0.72f ? sinf(t * 20) * 0.9f : 0;
    r.fwd   = Norm(s.along * -0.25f - s.out * 0.2f + caRight * -0.9f);
    r.back  = s.out;
    r.back  = Norm(r.back - r.fwd * Dot(r.back, r.fwd));
    r.wrist = c + s.out * (1.0f * HS) - r.fwd * (3.0f * HS) + s.along * sm;
    r.flat  = 0.85f;
    r.elbow = r.wrist + s.out * 6 + caRight * 4;
    DrawHand(r);
}

void Morphine(const Site &s, float t, int seed)
{
    // the syrette: a soft tube, its needle, into the muscle of his thigh, squeezed flat
    float in    = Phase(t, 0.0f, 0.28f), jab = Phase(t, 0.28f, 0.38f), sq = Phase(t, 0.4f, 0.8f), out = Phase(t, 0.85f, 1.0f);
    V     dir   = Norm(s.out * -0.7f + caRight * -0.7f);
    V     tipAt = s.at + s.out * (0.2f + 6 * (1 - in) + 3 * out) + caRight * (3 * (1 - in)) + dir * (0.7f * (jab - out * jab));
    V     hub   = tipAt - dir * 1.0f;
    if (KitOn()) {
        // the syrette: its needle's glassine cover off before it goes in; squeezed flat from the back
        V e1, e2;
        Across(dir, e1, e2);
        V ay = Norm(caRight - dir * Dot(caRight, dir));
        V o  = tipAt - dir * (2.9f * KIT_K * 1.5f);
        kitSquash = sq;
        kitHide   = in > 0.85f ? "kit_glass" : NULL;
        Kit("syrette", o, dir, ay, Norm(Cross(dir, ay)), 1.5f, 1);
        kitSquash = 0;
        kitHide   = NULL;
        ToolHand(s, o - dir * (2.6f * KIT_K * 1.5f), dir, 0.6f + 0.35f * sq);
        if (jab > 0.5f && out < 0.5f) {
            Ball(s.at + s.out * 0.05f, 0.12f, BLOOD);
        }
        SteadyingHand(s, t, 0.5f);
        (void)seed, (void)e1, (void)e2;
        return;
    }
    Tube(tipAt, hub, 0.03f, 0.04f, 3, STEEL, 0.9f, false);
    V back = hub - dir * 2.3f;
    // (squeezed: flatter one way, as it empties)
    V e1, e2;
    Across(dir, e1, e2);
    float r = 0.48f;
    for (int i = 0; i < 6; i++) {
        float a0 = i / 6.0f * 2 * M_PI, a1 = (i + 1) / 6.0f * 2 * M_PI;
        V     o0 = e1 * (cosf(a0) * r) + e2 * (sinf(a0) * r * (1 - 0.75f * sq));
        V     o1 = e1 * (cosf(a1) * r) + e2 * (sinf(a1) * r * (1 - 0.75f * sq));
        Quad(hub + o0 * 0.5f, hub + o1 * 0.5f, back + o1, back + o0, V {0.6f, 0.6f, 0.62f}, 0.5f);
    }
    Tube(back, back - dir * 0.3f, r, r * 0.6f, 6, V {0.6f, 0.6f, 0.62f}, 0.5f);
    Hand h = ToolHand(s, back - dir * 0.2f, dir, 0.6f + 0.35f * sq);
    (void)h;
    if (jab > 0.5f && out < 0.5f) {
        Ball(s.at + s.out * 0.05f, 0.12f, BLOOD);
    }
    SteadyingHand(s, t, 0.5f);
    (void)seed;
}

void Tablets(const Site &s, float t, int seed, const refEntity_t *body)
{
    // his mouth: his face's front, low
    V fwd   = Norm(FromVec(body->axis[0]));
    V mouth = s.centre + fwd * (s.radius * 0.95f) + V {0, 0, -1.6f};
    if (t < 0.45f) {
        // two tablets from the hand to his lips
        float in = Phase(t, 0.0f, 0.3f);
        V     p  = Lerp(mouth + s.out * 6 + caRight * 5 + V {0, 0, -3}, mouth + fwd * 0.4f, in);
        for (int k = 0; k < 2; k++) {
            V c = p + s.side * (k ? 0.35f : -0.35f);
            Tube(c - V {0, 0, 0.09f}, c + V {0, 0, 0.09f}, 0.28f, 0.28f, 6, V {0.96f, 0.96f, 0.93f});
        }
        ToolHand(s, p + caRight * 0.3f, Norm(mouth - (mouth + s.out * 6 + caRight * 5)), 0.9f);
    } else {
        // the canteen to his mouth, tipped
        float tip = Phase(t, 0.45f, 0.7f) - Phase(t, 0.9f, 1.0f);
        V     d   = Norm(Lerp(V {0, 0, 1}, Norm(V {0, 0, 1} * 0.3f - fwd * 0.9f), tip));
        V     neck = mouth + fwd * 0.6f + s.out * (1 - tip) * 3;
        V     base = neck - d * -1.0f - d * 5.5f;
        V     top  = neck - d * 0.8f;
        base       = top - d * 5.0f;
        if (KitOn()) {
            // the M1910 in its cover, its cap off (left hanging on its chain)
            V ay = Norm(Cross(s.out, d));
            kitHide = "kit_cap";
            Kit("canteen", neck - d * (8.2f * KIT_K * 0.7f), d, ay, Norm(Cross(d, ay)), 0.7f, 1);
            kitHide = NULL;
        } else {
            Tube(base, top, 1.5f, 1.5f, 8, V {0.27f, 0.3f, 0.2f}, 0.1f);                  // (in its cover)
            Tube(top, neck, 0.6f, 0.5f, 6, V {0.35f, 0.35f, 0.33f}, 0.6f);
        }
        Hand r;
        r.fwd   = Norm(Cross(d, s.out) * -1.0f);
        r.back  = Norm(s.out + caRight * 0.5f);
        r.back  = Norm(r.back - r.fwd * Dot(r.back, r.fwd));
        r.wrist = (base + top) * 0.5f + r.back * (1.6f * HS) - r.fwd * (1.8f * HS);
        r.curl  = 0.75f;
        r.elbow = r.wrist + s.out * 6 + caRight * 4 - V {0, 0, 4};
        DrawHand(r);
    }
    // the left on his chest, below his chin, steadying him
    Hand l;
    l.left  = true;
    V hold  = s.centre + fwd * (s.radius * 0.8f) + V {0, 0, -6.5f} - caRight * 2.5f;
    l.fwd   = Norm(caRight * 0.75f + V {0, 0, 0.35f} - fwd * 0.2f);
    l.back  = Norm(fwd);
    l.back  = Norm(l.back - l.fwd * Dot(l.back, l.fwd));
    l.wrist = hold - l.fwd * 3.0f + fwd * 0.6f;
    l.curl  = 0.25f;
    l.flat  = 0.5f;
    DrawHand(l);
    (void)seed;
}

void Plasma(const Site &s, float t, int seed)
{
    // the bottle held up by the left hand, the tube down to the crook of his arm
    V     up    = {0, 0, 1};
    float raise = Phase(t, 0.0f, 0.15f);
    V     bot   = s.at + s.out * 6 + up * (-3.5f + 2 * raise) - caRight * 4.5f;
    V     top   = bot + up * 4.5f;
    float level = 1 - Phase(t, 0.35f, 1.0f) * 0.8f;
    V     stopper = bot - up * 0.6f;
    if (KitOn()) {
        // the Army-Navy bottle, hung mouth down, its label to you; the plasma in it going down
        V ay = Norm(s.out - up * Dot(s.out, up));
        V o  = bot + up * (6.9f * KIT_K * 0.75f);
        kitClipX = -5.0f + 10.5f * level;
        Kit("plasmaliquid", o, up, ay, Norm(Cross(up, ay)), 0.75f, 1);
        kitClipX = 1e9f;
        Kit("plasma", o, up, ay, Norm(Cross(up, ay)), 0.75f, 1);
        stopper = o - up * (8.6f * KIT_K * 0.75f);
    } else {
        Tube(bot, top, 1.2f, 1.2f, 8, V {0.75f, 0.8f, 0.85f}, 0.9f, true);
        Tube(bot + up * 0.15f, bot + up * (0.15f + 3.9f * level), 1.08f, 1.08f, 8, V {0.86f, 0.72f, 0.32f}, 0.3f, true); // (the plasma, going down)
        Tube(bot - up * 0.6f, bot, 0.35f, 0.6f, 6, V {0.5f, 0.3f, 0.25f});                                             // (its stopper, mouth down)
    }
    Hand l;
    l.left  = true;
    l.fwd   = Norm(caRight * 1.0f);
    l.back  = Norm(s.out);
    l.back  = Norm(l.back - l.fwd * Dot(l.back, l.fwd));
    l.wrist = (bot + top) * 0.5f - caRight * (2.6f * HS) + s.out * (0.9f * HS);
    l.curl  = 0.7f;
    l.elbow = l.wrist - caRight * 6 + s.out * 3 - up * 6;
    DrawHand(l);
    // the needle in: brought to the skin, then in along the vein
    float in   = Phase(t, 0.15f, 0.32f);
    V     dir  = Norm(s.along * (s.limb ? 1.0f : -1.0f) * 0.7f + s.out * -0.55f);
    V     tip  = s.at + s.out * (0.15f + 5 * (1 - in)) + caRight * (3 * (1 - in)) + dir * (0.5f * Phase(t, 0.3f, 0.36f));
    V     hub  = tip - dir * 1.1f;
    Tube(tip, hub, 0.03f, 0.05f, 3, STEEL, 0.9f, false);
    Tube(hub, hub - dir * 0.5f, 0.15f, 0.15f, 5, V {0.4f, 0.4f, 0.45f}, 0.5f);
    // the tube from the stopper down to it, hanging
    {
        V a = stopper, b = hub - dir * 0.5f;
        V prev = a;
        for (int i = 1; i <= 8; i++) {
            float f = i / 8.0f;
            V     p = Lerp(a, b, f) + V {0, 0, -2.5f * sinf(f * M_PI)};
            Tube(prev, p, 0.12f, 0.12f, 4, V {0.55f, 0.35f, 0.2f}, 0.4f, false);
            prev = p;
        }
    }
    if (t < 0.4f) {
        ToolHand(s, hub - dir * 0.3f, dir, 0.85f);
    } else {
        // taped down, the right hand smoothing the tape
        Pad(hub + s.out * 0.1f, s.along * 0.45f, s.side * 1.0f, 0.03f, V {0.95f, 0.95f, 0.92f});
        float sm = sinf(t * 12) * 0.5f;
        Hand  r;
        r.fwd   = Norm(s.side * -1.0f * 0.4f + dir * 0.2f - s.out * 0.3f + caRight * -0.6f);
        r.back  = s.out;
        r.back  = Norm(r.back - r.fwd * Dot(r.back, r.fwd));
        r.wrist = hub + s.out * (1.1f * HS) - r.fwd * (4.2f * HS) + s.side * sm;
        r.flat  = 0.8f;
        r.elbow = r.wrist + s.out * 6 + caRight * 4;
        DrawHand(r);
    }
    (void)seed;
}


// ----------------------------------------------------------------------------- the game's own arms
// The first-person arms you see holding your weapons (your player model's _fps one), posed here: each arm
// reaching where the step put its hand (two bones, the elbow out and down), the hand turned as the step
// has it, its fingers between the game's open hand (unarmed) and its grip on a rifle by how far they curl.
struct M3 {
    float m[9]; // (by rows, as the pose has it)
};
M3 MGet(const float *b)
{
    M3 r;
    memcpy(r.m, b, sizeof(r.m));
    return r;
}
M3 MMul(const M3 &a, const M3 &b)
{
    M3 r;
    for (int i = 0; i < 3; i++) {
        for (int j = 0; j < 3; j++) {
            r.m[i * 3 + j] = a.m[i * 3] * b.m[j] + a.m[i * 3 + 1] * b.m[3 + j] + a.m[i * 3 + 2] * b.m[6 + j];
        }
    }
    return r;
}
M3 MT(const M3 &a)
{
    M3 r;
    for (int i = 0; i < 3; i++) {
        for (int j = 0; j < 3; j++) {
            r.m[i * 3 + j] = a.m[j * 3 + i];
        }
    }
    return r;
}
V MV(const M3 &a, V v)
{
    return {a.m[0] * v.x + a.m[1] * v.y + a.m[2] * v.z, a.m[3] * v.x + a.m[4] * v.y + a.m[5] * v.z,
            a.m[6] * v.x + a.m[7] * v.y + a.m[8] * v.z};
}
// columns x, y, z
M3 MCols(V x, V y, V z)
{
    M3 r = {{x.x, y.x, z.x, x.y, y.y, z.y, x.z, y.z, z.z}};
    return r;
}
// the turn taking a onto b, the least one
M3 MFromTo(V a, V b)
{
    a = Norm(a), b = Norm(b);
    V     k = Cross(a, b);
    float sn = Len(k), c = Dot(a, b);
    if (sn < 1e-6f) {
        M3 id = {{1, 0, 0, 0, 1, 0, 0, 0, 1}};
        if (c > 0) {
            return id;
        }
        V e1, e2;
        Across(a, e1, e2);
        k = e1, sn = 0, c = -1;
    } else {
        k = k * (1.0f / sn);
    }
    const float t = 1 - c;
    M3          r = {{c + k.x * k.x * t, k.x * k.y * t - k.z * sn, k.x * k.z * t + k.y * sn, k.y * k.x * t + k.z * sn,
                      c + k.y * k.y * t, k.y * k.z * t - k.x * sn, k.z * k.x * t - k.y * sn, k.z * k.y * t + k.x * sn,
                      c + k.z * k.z * t}};
    return r;
}
M3 MOrtho(M3 a)
{
    V x = Norm(V {a.m[0], a.m[3], a.m[6]}), y = V {a.m[1], a.m[4], a.m[7]};
    y   = Norm(y - x * Dot(x, y));
    return MCols(x, y, Cross(x, y));
}
V    PT(const float *b) { return {b[9], b[10], b[11]}; }
void PSet(float *b, const M3 &m, V t)
{
    memcpy(b, m.m, sizeof(m.m));
    b[9] = t.x, b[10] = t.y, b[11] = t.z;
}

struct FpsSide {
    int ua = -1, fa = -1, hand = -1, tag = -1;
    int fing[15];  // Finger0, 01, 02, 1, 11, 12 ... 4, 41, 42 (-1: none)
};

void FpsArms(V camW)
{
    enum { MAXB = 128 };
    static dtiki_t   *was;
    static int        nb, parents[MAXB];
    static char       names[MAXB * 32];
    static FpsSide    side[2];
    static int        animOpen, animGrip;
    static float      A[MAXB * 12], G[MAXB * 12], P[MAXB * 12];
    static qhandle_t  own;
    dtiki_t          *tiki = cg.pPlayerFPSModel;
    qhandle_t         hModel = cg.hPlayerFPSModelHandle;

    if (!tiki || !hModel) {
        if (!own) {
            own = cgi.R_RegisterModel("models/player/american_army_fps.tik");
        }
        hModel = own;
        tiki   = own ? cgi.R_Model_GetHandle(own) : NULL;
    }
    if (!tiki || caHands.empty()) {
        return;
    }
    if (tiki != was) {
        was = tiki;
        nb  = cgi.TIKI_GetSkeleton(tiki, ENTITYNUM_NONE, 1.0f, MAXB, parents, names, 32, NULL);
        for (int k = 0; k < 2; k++) {
            const char *sd = k ? "L" : "R";
            side[k]        = FpsSide();
            for (int f = 0; f < 15; f++) {
                side[k].fing[f] = -1;
            }
            for (int i = 0; i < nb; i++) {
                const char *nm = names + i * 32;
                char        want[40];
                if (!Q_stricmp(nm, va("Bip01 %s UpperArm", sd))) {
                    side[k].ua = i;
                } else if (!Q_stricmp(nm, va("Bip01 %s Forearm", sd))) {
                    side[k].fa = i;
                } else if (!Q_stricmp(nm, va("Bip01 %s Hand", sd))) {
                    side[k].hand = i;
                } else if (!Q_stricmp(nm, k ? "tag_weapon_left" : "tag_weapon_right")) {
                    side[k].tag = i;
                }
                for (int f = 0; f < 5; f++) {
                    for (int j = 0; j < 3; j++) {
                        Com_sprintf(want, sizeof(want), j ? "Bip01 %s Finger%d%d" : "Bip01 %s Finger%d", sd, f, j);
                        if (!Q_stricmp(nm, want)) {
                            side[k].fing[f * 3 + j] = i;
                        }
                    }
                }
            }
        }
        if (cgi.Cvar_Get("cg_cureAnimDebug", "0", 0)->integer) {
            for (int i = 0; i < nb; i++) {
                cgi.Printf("cureanim fps bone %d %s parent %d\n", i, names + i * 32, parents[i]);
            }
        }
        animOpen = cgi.Anim_NumForName(tiki, "unarmed_idle");
        animGrip = cgi.Anim_NumForName(tiki, "garand_idle1");
    }
    if (nb <= 0 || nb > MAXB || side[0].hand < 0 || side[1].hand < 0 || side[0].ua < 0 || side[1].ua < 0) {
        return;
    }
    refEntity_t e;
    memset(&e, 0, sizeof(e));
    e.hModel       = hModel;
    e.tiki         = tiki;
    e.scale        = 1;
    e.entityNumber = ENTITYNUM_NONE;
    e.actionWeight = 1;
    e.frameInfo[0].weight = 1;
    e.frameInfo[0].index  = animOpen >= 0 ? animOpen : 0;
    if (cgi.Gore_GetPose(&e, A, MAXB) != nb) {
        return;
    }
    e.frameInfo[0].index = animGrip >= 0 ? animGrip : e.frameInfo[0].index;
    if (cgi.Gore_GetPose(&e, G, MAXB) != nb) {
        return;
    }
    e.frameInfo[0].index = animOpen >= 0 ? animOpen : 0;
    // (the arms from the rifle pose, where they are in sight as the game made them to be seen, the seams of the
    //  sleeves underneath: the open hand's pose only for the fingers)
    memcpy(P, G, sizeof(float) * 12 * nb);

    // where he is: facing the way you look, his shoulders short of the hands and below
    const V   at = caPivot, fwd = Norm(at - camW);
    const V   right = Norm(caRight - fwd * Dot(caRight, fwd)), up = Cross(right, fwd);
    const float s  = tiki->load_scale > 0 ? tiki->load_scale : 0.52f;
    V         ax[3] = {fwd, right * -1.0f, up};
    const V   lo    = FromVec(tiki->load_origin);
    auto      ToModel = [&](V w, V o) {
        V d = w - o;
        return V {Dot(d, ax[0]) / s - lo.x, Dot(d, ax[1]) / s - lo.y, Dot(d, ax[2]) / s - lo.z};
    };
    auto DirModel = [&](V d) { return V {Dot(d, ax[0]), Dot(d, ax[1]), Dot(d, ax[2])}; };
    const float reach = (Len(PT(G + side[0].fa * 12) - PT(G + side[0].ua * 12)) + Len(PT(G + side[0].hand * 12) - PT(G + side[0].fa * 12))) * s;
    V mid = {0, 0, 0};
    for (const HandRec &h : caHands) {
        mid = mid + (caPivot + (h.wrist - caPivot) * caPS);
    }
    mid = mid * (1.0f / caHands.size());
    V Sm = (PT(G + side[0].ua * 12) + PT(G + side[1].ua * 12)) * 0.5f, Sw = mid - fwd * (0.18f * reach) - up * (0.9f * reach);
    if (Dot(Sw - camW, fwd) < 6.0f) {
        Sw = Sw + fwd * (6.0f - Dot(Sw - camW, fwd));
    }
    V O = Sw - (ax[0] * (Sm.x + lo.x) + ax[1] * (Sm.y + lo.y) + ax[2] * (Sm.z + lo.z)) * s;
    VectorSet(e.origin, O.x, O.y, O.z);
    for (int k = 0; k < 3; k++) {
        VectorSet(e.axis[k], ax[k].x, ax[k].y, ax[k].z);
    }

    for (int k = 0; k < 2; k++) {
        const FpsSide &sd   = side[k];
        const bool     left = k == 1;
        const HandRec *h    = NULL;
        for (const HandRec &o : caHands) {
            if (o.left == left) {
                h = &o;
            }
        }
        const M3 hA = MGet(A + sd.hand * 12), hG = MGet(G + sd.hand * 12);
        const V  hAt = PT(A + sd.hand * 12), hGt = PT(G + sd.hand * 12);
        // the hand's own frame as the game has it: fingers, the thumb's side, its back
        V        f2 = sd.fing[6] >= 0 ? PT(A + sd.fing[6] * 12) : hAt + MV(hA, V {1, 0, 0});
        V        f1 = sd.fing[3] >= 0 ? PT(A + sd.fing[3] * 12) : hAt, f4 = sd.fing[12] >= 0 ? PT(A + sd.fing[12] * 12) : hAt;
        V        mx = Norm(f2 - hAt), th = f1 - f4;
        th          = Norm(th - mx * Dot(th, mx));
        V   mb      = left ? Cross(th, mx) : Cross(mx, th);
        M3  Bm      = MCols(mx, mb, Cross(mx, mb));
        // its fingers: from open to the grip, in the hand's own frame
        float grip  = h ? Clamp01(Q_max(h->curl * 1.1f, h->pinch * 0.85f) * (1 - h->flat)) : 0.3f;
        M3  Hn;
        V   W;
        if (h) {
            V tx = Norm(DirModel(h->fwd)), tb = DirModel(h->back);
            tb   = Norm(tb - tx * Dot(tb, tx));
            M3 Bt = MCols(tx, tb, Cross(tx, tb));
            Hn    = MOrtho(MMul(MMul(Bt, MT(Bm)), hA));
        } else {
            Hn = hA;
        }
        // (the fingers set first, with the hand where it is in the open pose, so as to know where its pinch is)
        float *hb = P + sd.hand * 12;
        PSet(hb, Hn, hAt);
        for (int i = 0; i < nb; i++) {
            bool mine = i == sd.tag;
            for (int f = 0; f < 15; f++) {
                mine |= sd.fing[f] == i;
            }
            if (!mine || parents[i] < 0) {
                continue;
            }
            const int p  = parents[i];
            // (its place on its parent, in the open pose and in the grip, blended)
            M3  pA = MGet(A + p * 12), pG = MGet(G + p * 12);
            M3  lA = MMul(MT(pA), MGet(A + i * 12)), lG = MMul(MT(pG), MGet(G + i * 12));
            V   tA = MV(MT(pA), PT(A + i * 12) - PT(A + p * 12)), tG = MV(MT(pG), PT(G + i * 12) - PT(G + p * 12));
            M3  l;
            for (int q = 0; q < 9; q++) {
                l.m[q] = lA.m[q] + (lG.m[q] - lA.m[q]) * grip;
            }
            l        = MOrtho(l);
            V   t    = tA + (tG - tA) * grip;
            M3  pn   = MGet(P + p * 12);
            PSet(P + i * 12, MMul(pn, l), PT(P + p * 12) + MV(pn, t));
        }
        if (h) {
            // the pinch (between thumb tip and the forefinger's) where the step holds its tool, or the wrist
            V thumb = sd.fing[2] >= 0 ? PT(P + sd.fing[2] * 12) : hAt, index = sd.fing[5] >= 0 ? PT(P + sd.fing[5] * 12) : hAt;
            V pinch = (thumb + index) * 0.5f;
            V gW = caPivot + (h->grip - caPivot) * caPS, wW = caPivot + (h->wrist - caPivot) * caPS;
            if (h->pinch > 0.3f) {
                W = ToModel(gW, O) - (pinch - hAt);
            } else {
                W = ToModel(wW, O);
            }
        } else {
            // (no hand wanted this side: the arm down, out of the picture)
            W = PT(G + sd.ua * 12) + DirModel(up * -0.9f + fwd * 0.3f) * (reach / s * 0.9f);
        }
        // the arm to it, as your own arms come into the picture from below: the forearm back from the wrist,
        // down and toward you, the elbow below the picture, the upper arm on from there out of sight (its
        // shoulder where that leaves it: the sleeve's shoulder end, never drawn to be seen, is never in view)
        const V     U0 = PT(G + sd.ua * 12), F = PT(G + sd.fa * 12);
        const float L1 = Len(F - U0), L2 = Len(hGt - F);
        const V     out = right * (left ? -1.0f : 1.0f);
        // (back along the hand, as a wrist bends only so far, and down toward you)
        V           back = h ? Norm(h->fwd * -1.0f) : V {0, 0, 0};
        V           fdir = Norm(DirModel(Norm(up * -0.78f - fwd * 0.42f + out * 0.32f) * 0.55f + back * 0.6f));
        V           udir = Norm(DirModel(up * -0.5f - fwd * 0.72f + out * 0.3f));
        if (!h) {
            fdir = Norm(DirModel(up * -0.9f - fwd * 0.3f + out * 0.2f)), udir = fdir;
        }
        const V E = W + fdir * L2, U = E + udir * L1;
        M3      R1 = MFromTo(F - U0, E - U);
        M3      uR = MMul(R1, MGet(G + sd.ua * 12));
        PSet(P + sd.ua * 12, uR, U);
        M3 R2 = MFromTo(MV(R1, hGt - F), W - E);
        PSet(P + sd.fa * 12, MMul(MMul(R2, R1), MGet(G + sd.fa * 12)), E);
        // and the hand and all it carries moved to the wrist's new place
        V   shift = W - hAt;
        for (int i = 0; i < nb; i++) {
            bool mine = i == sd.hand || i == sd.tag;
            for (int f = 0; f < 15; f++) {
                mine |= sd.fing[f] == i;
            }
            if (mine) {
                P[i * 12 + 9] += shift.x, P[i * 12 + 10] += shift.y, P[i * 12 + 11] += shift.z;
            }
        }
    }
    // (every other bone of his arms, the twist bones among them, carried along with its parent as it is in
    // the open pose: else the skin on them stays where the arms were)
    {
        static bool moved[MAXB];
        memset(moved, 0, sizeof(moved));
        for (int k = 0; k < 2; k++) {
            const FpsSide &sd = side[k];
            moved[sd.ua] = moved[sd.fa] = moved[sd.hand] = true;
            if (sd.tag >= 0) {
                moved[sd.tag] = true;
            }
            for (int f = 0; f < 15; f++) {
                if (sd.fing[f] >= 0) {
                    moved[sd.fing[f]] = true;
                }
            }
        }
        static bool follow[MAXB];
        memcpy(follow, moved, sizeof(follow));
        // (his helper bones go by what they help: the shoulder and elbow by the upper arm, the wrist by the
        //  hand, whatever their parent, as they come off the clavicle too)
        for (int i = 0; i < nb; i++) {
            const char *nm = names + i * 32;
            if (Q_stricmpn(nm, "helper", 6)) {
                continue;
            }
            const char *w  = nm + 6;
            while (*w == ' ') {
                w++;
            }
            int k = -1;
            for (int q = parents[i]; q >= 0 && q < nb && k < 0; q = parents[q]) {
                for (int j = 0; j < 2; j++) {
                    if (q == side[j].hand || q == side[j].fa || q == side[j].ua || q == parents[side[j].ua]) {
                        k = j;
                    }
                }
            }
            if (k < 0) {
                continue;
            }
            const int ref = Q_stristr(w, "wrist") ? side[k].hand : side[k].ua;
            if (ref < 0) {
                continue;
            }
            // (the hand's own base is the open pose's, the upper arm's the rifle's)
            const float *B0 = ref == side[k].hand ? A : G;
            M3 rA = MGet(B0 + ref * 12), rn = MGet(P + ref * 12);
            M3 l  = MMul(MT(rA), MGet(B0 + i * 12));
            V  t  = MV(MT(rA), PT(B0 + i * 12) - PT(B0 + ref * 12));
            PSet(P + i * 12, MMul(rn, l), PT(P + ref * 12) + MV(rn, t));
            moved[i] = follow[i] = true;
        }
        for (int i = 0; i < nb; i++) {
            const int p = parents[i];
            if (moved[i] || p < 0 || p >= nb || !follow[p]) {
                continue;
            }
            M3 pA = MGet(G + p * 12), pn = MGet(P + p * 12);
            M3 l  = MMul(MT(pA), MGet(G + i * 12));
            V  t  = MV(MT(pA), PT(G + i * 12) - PT(G + p * 12));
            PSet(P + i * 12, MMul(pn, l), PT(P + p * 12) + MV(pn, t));
            follow[i] = true;
        }
    }
    e.goreBones = P;
    int gs      = cgi.Surface_NameToNum(tiki, "garandhand");
    if (gs >= 0 && gs < MAX_MODEL_SURFACES) {
        e.surfaces[gs] |= MDL_SURFACE_NODRAW;
    }
    cgi.R_AddRefEntityToScene(&e, ENTITYNUM_NONE);
}

} // namespace

/*
=================
CG_CureAnim_View

Where the menu's camera goes for a step: close up on where it's done, facing it (zoom 0 to 1 between the
whole man and that). qfalse: nowhere to go.
=================
*/
namespace {
// where the camera ends up for a step, closed in on the spot
V NearEye(const Site &s, V cam, int step)
{
    V look = s.at + s.out * 0.5f;
    if (step == 11) {
        look = look + V {0, 0, 7};
    } else if (step == 10) {
        look = look + V {0, 0, -1.5f};
    }
    V right = Norm(Cross(V {0, 0, 1}, Norm(s.at - cam)) * -1.0f);
    return look + Norm(s.out * 1.0f + V {0, 0, 0.3f} + right * 0.2f) * (step == 11 ? 64.0f : 48.0f);
}
} // namespace

qboolean CG_CureAnim_View(const refEntity_t *body, int part, int step, const vec3_t camera, float zoom, vec3_t org, vec3_t axis[3])
{
    Site s;
    V    cam = FromVec(camera);
    if (step == 9) {
        part = 7;
    } else if (step == 10) {
        part = 0;
    } else if (step == 11) {
        part = 4;
    }
    if (!FindSite(body, part, cam, s)) {
        return qfalse;
    }
    // from in front of the spot, a little above and to your right, far enough to see both hands
    V look = s.at + s.out * 0.5f;
    if (step == 11) {
        look = look + V {0, 0, 7};      // (the bottle held up too)
    } else if (step == 10) {
        look = look + V {0, 0, -1.5f};
    }
    V near  = NearEye(s, cam, step);
    V eye  = Lerp(cam, near, Smooth(zoom));
    V whole = {cam.x - 1, cam.y, cam.z};        // (as the menu looks: along -x)
    V fwd  = Norm(Lerp(Norm(whole - cam), Norm(look - eye), Smooth(zoom)));
    V left = Norm(Cross(V {0, 0, 1}, fwd));
    V upv  = Cross(fwd, left);
    org[0] = eye.x, org[1] = eye.y, org[2] = eye.z;
    axis[0][0] = fwd.x, axis[0][1] = fwd.y, axis[0][2] = fwd.z;
    axis[1][0] = left.x, axis[1][1] = left.y, axis[1][2] = left.z;
    axis[2][0] = upv.x, axis[2][1] = upv.y, axis[2][2] = upv.z;
    return qtrue;
}

/*
=================
CG_CureAnim_Add

The hands and tools for step (1 to 11) on the wound in part (0 head ... 7 right leg), t of the way
through it (0 to 1), into the scene the menu's figure is drawn in. camera: where it is looked at from.
=================
*/
void CG_CureAnim_Add(const refEntity_t *body, int part, int step, float t, float secs, const vec3_t camera, int seed)
{
    Site s;
    V    cam = FromVec(camera);

    if (!caShader) {
        caShader = cgi.R_RegisterShader("brutalgore/xraybone");
    }
    if (step == 9) {
        part = 7;       // (morphine: into his thigh)
    } else if (step == 10) {
        part = 0;       // (tablets: at his mouth)
    } else if (step == 11) {
        part = 4;       // (plasma: the crook of his arm)
    }
    if (!FindSite(body, part, cam, s)) {
        return;
    }
    const V near = NearEye(s, cam, step);
    // (the scene's own size: hands, tools, wounds as big beside him as they'd be)
    caPS    = 1.6f;
    caPivot = s.at;
    s.centre = s.at + (s.centre - s.at) * (1.0f / caPS);
    s.radius = s.radius / caPS;
    caEye   = s.at + (cam - s.at) * (1.0f / caPS);
    caLight = Norm(V {0.55f, 0.35f, 0.75f});
    caRight = Norm(Cross(V {0, 0, 1}, Norm(s.at - cam)) * -1.0f);     // (the screen's right, from where you look)
    caRight = Norm(caRight - s.out * Dot(caRight, s.out));
    caOut   = s.out;
    caUp    = Norm(Cross(caRight, Norm(s.at - cam)));
    caPolys = 0;
    caSite  = &s;
    caHands.clear();
    caOwnHands = cgi.Cvar_Get("cg_cureAnimHands", "0", CVAR_ARCHIVE)->integer != 0;
    t       = Clamp01(t);
    (void)secs;
    switch (step) {
    case 1:
        Extract(s, t, seed);
        break;
    case 2:
        Iodine(s, t, seed);
        break;
    case 3:
        Sulfa(s, t, seed);
        break;
    case 4:
        StopBleeding(s, t, seed);
        break;
    case 5:
        Suture(s, t, seed);
        break;
    case 6:
        Dress(s, t, seed);
        break;
    case 7:
        Splint(s, t, seed);
        break;
    case 8:
        Burn(s, t, seed);
        break;
    case 9:
        Morphine(s, t, seed);
        break;
    case 10:
        Tablets(s, t, seed, body);
        break;
    case 11:
        Plasma(s, t, seed);
        break;
    default:
        break;
    }
    caSite = nullptr;
    if (!caOwnHands) {
        FpsArms(near);
    }
}
