/*
===========================================================================
Copyright (C) 2026 the OpenMoHAA team, Brutally MoHAA contributors

This file is part of OpenMoHAA source code.

OpenMoHAA source code is free software; you can redistribute it
and/or modify it under the terms of the GNU General Public License as
published by the Free Software Foundation; either version 2 of the License,
or (at your option) any later version.

OpenMoHAA source code is distributed in the hope that it will be
useful, but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with OpenMoHAA source code; if not, write to the Free Software
Foundation, Inc., 51 Franklin St, Fifth Floor, Boston, MA  02110-1301  USA
===========================================================================
*/


// cg_brutalguts.cpp -- Brutally MoHAA: guts spilling out of the dead
//
// A dead man whose belly is torn open, or whose ribs are broken away (cg_gore.cpp Gore_Openings),
// doesn't keep what is in him: the organs push out through the hole (cg_gore.cpp), and from his belly
// loops of gut slide out too. Each is a chain of points held at both ends inside him, that falls,
// lies on him, on the other loops and on the ground, and goes to sleep once it lies still. Drawn with
// his flesh (Gore_SetStrands), so lit as he is.

#include "cg_local.h"
#include "cg_gore.h"
#include "cg_brutalguts.h"

#define GUTS_MAX     10                     // bodies with their guts out
#define GUTS_LOOPS   3
#define GUTS_POINTS  14
#define GUTS_STEP    (1.0f / 90)
#define GUTS_PER     (1.0f / 52.5f)         // metres to a game unit
#define GUTS_THICK   0.0135f                // metres, half across

typedef struct {
    float  length, now;                     // all of it that comes out, and what is out by now (game units)
    float  slideMs;
    vec3_t rest[2];                         // its ends, inside him (rest pose)
    int    bone[2];
    vec3_t p[GUTS_POINTS], was[GUTS_POINTS];
    vec3_t floorAt[GUTS_POINTS], floorUp[GUTS_POINTS];
    qboolean floor[GUTS_POINTS];
    unsigned seed;
} gutsLoop_t;

typedef struct {
    int        body;                        // cg_gore.cpp's (0: a free slot)
    int        born, time, frame, calmSince, nextDrip;
    int        numLoops;
    float      acc;
    vec3_t     out;                         // out of the hole, rest pose
    vec3_t     held;                        // where the first end was when it went to sleep
    qboolean   asleep;
    int        detail;                      // what it was last drawn as
    vec3_t     origin, axis[3];
    gutsLoop_t loops[GUTS_LOOPS];
} guts_t;

static guts_t guts[GUTS_MAX];

static void Guts_Between(const vec3_t a, float f, const vec3_t b, vec3_t out)
{
    int k;

    for (k = 0; k < 3; k++) {
        out[k] = a[k] + (b[k] - a[k]) * f;
    }
}

void CG_Guts_Clear(void)
{
    memset(guts, 0, sizeof(guts));
}

void CG_Guts_Free(int body)
{
    int i;

    for (i = 0; i < GUTS_MAX; i++) {
        if (body && guts[i].body == body) {
            guts[i].body = 0;
        }
    }
}

static void Guts_World(const gutsBody_t *b, const vec3_t in, vec3_t out)
{
    int k;

    VectorCopy(b->origin, out);
    for (k = 0; k < 3; k++) {
        VectorMA(out, in[k] * b->scale, b->axis[k], out);
    }
}

static void Guts_End(const gutsBody_t *b, const gutsLoop_t *l, int end, vec3_t out)
{
    vec3_t p;

    Gore_RestToPose(b->body, b->pose, l->bone[end], l->rest[end], p);
    Guts_World(b, p, out);
}

// the way out of the hole, as he lies now
static void Guts_Out(const gutsBody_t *b, const guts_t *g, vec3_t out)
{
    const gutsLoop_t *l = &g->loops[0];
    vec3_t            tip, a, c;

    VectorAdd(l->rest[0], g->out, tip);
    Gore_RestToPose(b->body, b->pose, l->bone[0], tip, a);
    Guts_World(b, a, c);
    Guts_End(b, l, 0, a);
    VectorSubtract(c, a, out);
    VectorNormalize(out);
}

static void Guts_Start(const gutsBody_t *b, const goreOpening_t *o)
{
    guts_t *g = NULL;
    vec3_t  u, v, end[2];
    float   perMetre = b->scale / b->metres; // game units
    int     i, k, e;

    for (i = 0; i < GUTS_MAX; i++) {
        if (guts[i].body == b->body) {
            return; // (they are out already)
        }
        if (!guts[i].body) {
            g = g && !g->body ? g : &guts[i];
        } else if (!g || (g->body && guts[i].born < g->born)) {
            g = &guts[i];
        }
    }
    if (g->body) {
        Gore_SetStrands(g->body, 0, NULL); // (one body's too many: the oldest's are gone)
    }
    memset(g, 0, sizeof(*g));
    g->body   = b->body;
    g->born   = cg.time;
    g->time   = cg.time;
    g->detail = -1;
    VectorCopy(o->out, g->out);
    PerpendicularVector(u, o->out);
    CrossProduct(o->out, u, v);
    // a small hole lets one loop through, a wide one all of them
    g->numLoops = b->plenty || o->radius * b->metres > 0.045f ? 3 : o->radius * b->metres > 0.03f ? 2 : 1;
    for (i = 0; i < g->numLoops; i++) {
        gutsLoop_t *l = &g->loops[i];
        float       a = i * 2.1f + random() * 1.2f;

        l->seed    = (unsigned)rand() + i * 7919u;
        l->length  = (b->plenty ? 0.28f + 0.14f * random() : 0.24f + 0.26f * random()) * perMetre;
        l->slideMs = 1500 + random() * 1800;
        for (e = 0; e < 2; e++) {
            const float w = a + e * (2.2f + random());
            for (k = 0; k < 3; k++) {
                l->rest[e][k] = o->at[k] + (u[k] * cos(w) + v[k] * sin(w)) * o->radius * 0.5f - o->out[k] * 0.022f / b->metres;
            }
            l->bone[e] = Gore_RestBone(b->body, l->rest[e]);
            Guts_End(b, l, e, end[e]);
        }
        l->now = Distance(end[0], end[1]) * 1.05f;
        for (k = 0; k < GUTS_POINTS; k++) {
            Guts_Between(end[0], k / (float)(GUTS_POINTS - 1), end[1], l->p[k]);
            VectorCopy(l->p[k], l->was[k]);
        }
    }
}

// out of a capsule of his (world space)
static void Guts_OffBody(vec3_t p, const vec3_t a, const vec3_t b, float r)
{
    vec3_t ab, d;
    float  t, len;

    VectorSubtract(b, a, ab);
    VectorSubtract(p, a, d);
    len = DotProduct(ab, ab);
    t   = len > 0 ? DotProduct(d, ab) / len : 0;
    t   = t < 0 ? 0 : t > 1 ? 1 : t;
    VectorMA(a, t, ab, ab);
    VectorSubtract(p, ab, d);
    len = VectorLength(d);
    if (len < r && len > 0.01f) {
        VectorMA(p, (r - len) / len, d, p);
    }
}

static void Guts_Step(const gutsBody_t *b, guts_t *g, const vec3_t out, float thick)
{
    int i, j, k, n, pass, c;

    for (i = 0; i < g->numLoops; i++) {
        gutsLoop_t *l   = &g->loops[i];
        float       age = (cg.time - g->born) / l->slideMs, least, seg, ends;
        vec3_t      end[2];

        Guts_End(b, l, 0, end[0]);
        Guts_End(b, l, 1, end[1]);
        ends  = Distance(end[0], end[1]);
        least = ends * 1.05f;
        age   = age > 1 ? 1 : age;
        // (slow to start, then it comes)
        l->now = l->length * age * age * (3 - 2 * age);
        l->now = l->now < least ? least : l->now;
        seg    = l->now / (GUTS_POINTS - 1);
        for (k = 1; k < GUTS_POINTS - 1; k++) {
            vec3_t v;
            VectorSubtract(l->p[k], l->was[k], v);
            VectorCopy(l->p[k], l->was[k]);
            VectorMA(l->p[k], 0.975f, v, l->p[k]);
            l->p[k][2] -= 9.81f / GUTS_PER * GUTS_STEP * GUTS_STEP;
            if (age < 1) { // pushed out by what is behind it
                VectorMA(l->p[k], 14.0f / GUTS_PER * GUTS_STEP * GUTS_STEP * (1 - age), out, l->p[k]);
            }
        }
        for (pass = 0; pass < 10; pass++) {
            VectorCopy(end[0], l->p[0]);
            VectorCopy(end[1], l->p[GUTS_POINTS - 1]);
            for (k = 0; k + 1 < GUTS_POINTS; k++) {
                vec3_t d;
                float  len, wa = k ? 0.5f : 0, wb = k + 2 < GUTS_POINTS ? 0.5f : 0;
                VectorSubtract(l->p[k + 1], l->p[k], d);
                len = VectorLength(d);
                if (len < 0.001f || !(wa + wb)) {
                    continue;
                }
                len = (len - seg) / len / (wa + wb);
                VectorMA(l->p[k], len * wa, d, l->p[k]);
                VectorMA(l->p[k + 1], -len * wb, d, l->p[k + 1]);
            }
            for (k = 0; k + 2 < GUTS_POINTS; k++) { // it bends, it doesn't fold flat
                vec3_t d;
                float  len, most = seg * 1.45f;
                VectorSubtract(l->p[k + 2], l->p[k], d);
                len = VectorLength(d);
                if (len < most && len > 0.001f) {
                    len = (most - len) / len * 0.18f;
                    if (k) {
                        VectorMA(l->p[k], -len, d, l->p[k]);
                    }
                    if (k + 3 < GUTS_POINTS) {
                        VectorMA(l->p[k + 2], len, d, l->p[k + 2]);
                    }
                }
            }
        }
    }
    // off one another: they lie in a heap
    for (i = 0; i < g->numLoops; i++) {
        for (j = i; j < g->numLoops; j++) {
            for (k = 2; k < GUTS_POINTS - 2; k++) {
                for (n = i == j ? k + 3 : 2; n < GUTS_POINTS - 2; n++) {
                    float *p = g->loops[i].p[k], *q = g->loops[j].p[n];
                    vec3_t d;
                    float  len;
                    VectorSubtract(q, p, d);
                    len = DotProduct(d, d);
                    if (len < thick * thick * 3.6f && len > 0.0001f) {
                        len = sqrt(len);
                        len = (thick * 1.9f - len) / len * 0.35f;
                        VectorMA(p, -len, d, p);
                        VectorMA(q, len, d, q);
                    }
                }
            }
        }
    }
    // and off him and the ground, where they stick
    for (i = 0; i < g->numLoops; i++) {
        gutsLoop_t *l = &g->loops[i];
        for (k = 2; k < GUTS_POINTS - 2; k++) {
            vec3_t   from;
            qboolean touch;
            VectorCopy(l->p[k], from);
            for (c = 0; c < b->numCaps; c++) {
                Guts_OffBody(l->p[k], b->a[c], b->b[c], b->r[c] - 0.3f + thick * 0.8f);
            }
            touch = !VectorCompare(from, l->p[k]);
            if (l->floor[k]) {
                vec3_t d;
                float  up;
                VectorSubtract(l->p[k], l->floorAt[k], d);
                up = DotProduct(d, l->floorUp[k]);
                if (up < thick * 0.9f) {
                    VectorMA(l->p[k], thick * 0.9f - up, l->floorUp[k], l->p[k]);
                    touch = qtrue;
                }
            }
            if (touch) {
                Guts_Between(l->was[k], 0.35f, l->p[k], l->was[k]);
            }
        }
    }
}

static void Guts_Floor(guts_t *g)
{
    int i, k;

    // a quarter of the points each frame
    for (i = 0; i < g->numLoops; i++) {
        gutsLoop_t *l = &g->loops[i];
        for (k = 2; k < GUTS_POINTS - 2; k++) {
            trace_t tr;
            vec3_t  start, end;
            if ((k + g->frame) & 3) {
                continue;
            }
            VectorCopy(l->p[k], start);
            VectorCopy(start, end);
            start[2] += 8;
            end[2] -= 40;
            CG_Trace(&tr, start, vec3_origin, vec3_origin, end, ENTITYNUM_NONE, MASK_SOLID, qfalse, qfalse, "BrutalGore guts");
            if (tr.startsolid) {
                continue;
            }
            l->floor[k] = tr.fraction < 1 ? qtrue : qfalse;
            VectorCopy(tr.endpos, l->floorAt[k]);
            VectorCopy(tr.plane.normal, l->floorUp[k]);
        }
    }
}

static void Guts_Draw(const gutsBody_t *b, guts_t *g, float thick)
{
    goreStrand_t s[GUTS_LOOPS];
    vec3_t       pts[GUTS_LOOPS][GUTS_POINTS], d;
    int          i, k, j;

    for (i = 0; i < g->numLoops; i++) {
        for (k = 0; k < GUTS_POINTS; k++) {
            VectorSubtract(g->loops[i].p[k], b->origin, d);
            for (j = 0; j < 3; j++) {
                pts[i][k][j] = DotProduct(d, b->axis[j]) / b->scale;
            }
        }
        s[i].num    = GUTS_POINTS;
        s[i].pts    = pts[i];
        s[i].radius = thick / b->scale * (1.0f + 0.12f * (float)((int)(g->loops[i].seed % 5) - 2) * 0.5f);
        s[i].seed   = g->loops[i].seed;
    }
    Gore_SetStrands(b->body, g->numLoops, s);
    g->detail = Gore_Detail(b->body);
    VectorCopy(b->origin, g->origin);
    for (k = 0; k < 3; k++) {
        VectorCopy(b->axis[k], g->axis[k]);
    }
}

/*
=================
CG_Guts_Body

A dead, wounded body about to be drawn, its pose final (cg_brutalgore.cpp; in VR once for each eye).
=================
*/
void CG_Guts_Body(const gutsBody_t *b)
{
    goreOpening_t open[2];
    guts_t       *g = NULL;
    int           i, n, k;
    float         thick = GUTS_THICK * b->scale / b->metres, fast = 0;
    vec3_t        end, out;

    n = Gore_Openings(b->body, open);
    for (i = 0; i < n; i++) {
        if (!open[i].chest) {
            Guts_Start(b, &open[i]);
        }
    }
    for (i = 0; i < GUTS_MAX; i++) {
        if (guts[i].body == b->body) {
            g = &guts[i];
        }
    }
    if (!g) {
        return;
    }
    if (cg.time != g->time) {
        float dt = (cg.time - g->time) * 0.001f;
        g->time  = cg.time;
        dt       = dt < 0 ? 0 : dt > 0.05f ? 0.05f : dt;
        Guts_End(b, &g->loops[0], 0, end);
        if (g->asleep && Distance(end, g->held) > 0.6f) {
            g->asleep = qfalse; // (he has been moved)
            g->calmSince = cg.time;
        }
        if (!g->asleep) {
            g->frame++;
            Guts_Floor(g);
            Guts_Out(b, g, out);
            for (g->acc += dt; g->acc >= GUTS_STEP; g->acc -= GUTS_STEP) {
                Guts_Step(b, g, out, thick);
            }
            for (i = 0; i < g->numLoops; i++) {
                for (k = 1; k < GUTS_POINTS - 1; k++) {
                    float v = Distance(g->loops[i].p[k], g->loops[i].was[k]) / GUTS_STEP;
                    fast    = v > fast ? v : fast;
                }
            }
            if (fast > 7 || cg.time - g->born < 3500 || !g->calmSince) {
                g->calmSince = cg.time;
            } else if (cg.time - g->calmSince > 600 || cg.time - g->born > 15000) {
                g->asleep = qtrue;
                VectorCopy(end, g->held);
            }
            if (cg.time - g->born < 6000 && cg.time >= g->nextDrip) {
                gutsLoop_t *l = &g->loops[rand() % g->numLoops];
                vec3_t      v = {(float)crandom() * 12, (float)crandom() * 12, -10};
                CG_BB_Drip(l->p[4 + rand() % (GUTS_POINTS - 8)], v, -1);
                g->nextDrip = cg.time + 120 + rand() % 200;
            }
            Guts_Draw(b, g, thick);
            return;
        }
    }
    if (g->detail != Gore_Detail(b->body) || !VectorCompare(g->origin, b->origin) || !VectorCompare(g->axis[0], b->axis[0])
        || !VectorCompare(g->axis[2], b->axis[2])) {
        Guts_Draw(b, g, thick);
    }
}
