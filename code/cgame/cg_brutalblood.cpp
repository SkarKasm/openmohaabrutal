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

// cg_brutalblood.cpp -- Brutally MoHAA: blood as droplets, stains and runs down the walls
//
// Ported from Brutally RealRTCW VR's cgame/cg_vrblood.c (vr_bloodFX, vr_bloodRuns):
//
// - a hit (CG_BB_Impact): a cloud of blood bursting out of the hole and out behind him
//   (cg_bloodSpray: how much, 1; 0 none), a fine mist sprayed out of the exit side and a little back towards
//   the shooter, and a few heavier drops that splash on the floor and the wall behind him;
// - drops off a wound (CG_BB_Drip) and spurts (CG_BB_Spurt), a spurt drawn as one rope of blood
//   that breaks into drops as it flies;
// - where a drop lands it leaves a stain shaped by bloodstain physics (as TTWVR does it,
//   KUPOkinz's Dynamic Blood System): long at a shallow angle, round square on, spread by how
//   hard it hit, with satellite drops round a hard one; a drop that only grazes a wall skids
//   along it;
// - blood that gathers on a wall runs down it, wandering a little, slowing as the wall soaks it
//   up, and stops, drips off an overhang, falls off an edge, or pools where the wall becomes a
//   floor.
//
// RealRTCW's numbers are kept, its units scaled to OpenMoHAA's (BB_U: 1.25 units an inch, as
// cg_ragdollUnits; RealRTCW's are about an inch). Not ported: blood landing on bodies and
// staining their clothes (RealRTCW's cg_vrextras body stains).
//
// cg_bloodFX 0 turns it off (the stock blood stays), cg_bloodRuns 0 the wall runs and the
// shaped stains, cg_bloodTime how long stains stay (seconds), cg_bloodRound 0 draws all of it
// flat (cheaper), cg_bloodDebug 1 counts the drops once a second.

#include "cg_local.h"
#include "cg_gore.h"

#include <math.h>
#include <string.h>

#define BB_U          1.25f       // OpenMoHAA units for one of RealRTCW's
#define BB_MAX        2048
#define BB_GRAVITY    (800.0f * BB_U)
#define BB_TRACE_MS   40          // each drop checks for the world this often
#define BB_MAX_MARKS  160         // stains a second at most (the marks share one pool)
#define BB_BREAK      (7.0f * BB_U) // a stream's drops further apart than this: it has broken up
#define BB_ROPE_SIDES 6
#define BB_POLY_BUDGET 1600       // round blood polygons a frame; past it, flat

enum {
    BB_MIST,
    BB_GLOB,
    BB_STREAM,
    BB_DRIP,
    BB_PUFF                         // a wisp of the puff, swelling and thinning
};

typedef struct {
    vec3_t   pos, vel, traced, last;
    int      born, life, lastTrace;
    float    size, stretch, drag, alpha, amount;
    int      kind;
    qboolean mark;
    int      owner;
    qboolean glanced;
    qboolean clear;                 // well away from whoever it came out of: it can land on him
    int      prev, prevBorn;
} bbDrop_t;

// the bodies drawn this frame, as capsules round their bones (CG_BB_Body): blood that flies
// into one lands on him
#define BB_MAX_BODIES 16
#define BB_MAX_CAPS   24

typedef struct {
    int    entityNum, time, num;
    vec3_t a[BB_MAX_CAPS], b[BB_MAX_CAPS], mid[BB_MAX_CAPS];
    float  r[BB_MAX_CAPS], reach[BB_MAX_CAPS];
    vec3_t mins, maxs;
} bbBody_t;

static bbBody_t bbBodies[BB_MAX_BODIES];
static vec3_t   bbDropMins, bbDropMaxs;     // round every drop in the air last frame (CG_BB_Near)
static int      bbDropsLive, bbOnBodies;

static bbDrop_t  bbDrops[BB_MAX];
static int       bbNext, bbLastUpdate, bbMarkSecond, bbMarksThisSecond;
static qhandle_t bbDotShader, bbRopeShader, bbPoolShader, bbMistShader;
static qhandle_t bbWaterShader;
static cvar_t   *cg_bloodFX, *cg_bloodRuns, *cg_bloodTime, *cg_bloodRound, *cg_bloodDebug, *cg_bloodSpray;
static int       bbOnWorld, bbDebugSecond, bbPolys;
static float     bbPixel;

// blood's own colour on the white stains and ribbons (the marks light it as the wall is lit)
static const float bbRed[3] = {GORE_BLOOD_R * 1.2f, GORE_BLOOD_G * 1.2f, GORE_BLOOD_B * 1.2f}; // (the one blood: cg_gore.h)

static qboolean BB_On(void)
{
    return cg_bloodFX && cg_bloodFX->integer && cgs.gametype == GT_SINGLE_PLAYER;
}

static qboolean BB_RunsOn(void)
{
    return BB_On() && cg_bloodRuns->integer && bbPoolShader;
}

static int BB_StainLife(void)
{
    return cg_bloodTime->integer > 0 ? cg_bloodTime->integer * 1000 : 60000;
}

void CG_BB_Init(void)
{
    cg_bloodFX    = cgi.Cvar_Get("cg_bloodFX", "1", CVAR_ARCHIVE);
    cg_bloodRuns  = cgi.Cvar_Get("cg_bloodRuns", "1", CVAR_ARCHIVE);
    cg_bloodTime  = cgi.Cvar_Get("cg_bloodTime", "120", CVAR_ARCHIVE);
    cg_bloodRound = cgi.Cvar_Get("cg_bloodRound", "1", CVAR_ARCHIVE);
    cg_bloodDebug = cgi.Cvar_Get("cg_bloodDebug", "0", 0);
    cg_bloodSpray = cgi.Cvar_Get("cg_bloodSpray", "1", CVAR_ARCHIVE);

    bbDotShader  = cgi.R_RegisterShader("brutalgore/blooddrop");
    bbRopeShader = cgi.R_RegisterShader("brutalgore/bloodrope");
    bbPoolShader = cgi.R_RegisterShader("brutalgore/bloodpool");
    bbMistShader = cgi.R_RegisterShader("brutalgore/bloodmist");
    bbWaterShader = cgi.R_RegisterShader("brutalgore/bloodwater");
    CG_BB_Clear();
}

/*
=================
Blood in water

A drop that falls into water, and a wound under it, colour it: patches that spread on it the more
blood comes, join up, and thin out in cg_bloodTime. They lie where the water is drawn (the
renderer's R_WaterHeight), and go up and down with it.
=================
*/
#define BB_MAX_WATER 48

typedef struct {
    float x, y, z;
    float amount, r;                // the blood in it, and how far it has spread
    int   last, seed;               // when some last came (0: a free one)
} bbWater_t;

static bbWater_t bbWater[BB_MAX_WATER];

// is it in water, and how high is that water's top there
static qboolean BB_InWater(const vec3_t p, float *top)
{
    vec3_t q;
    int    i;

    if (!(cgi.CM_PointContents(p, 0) & CONTENTS_WATER)) {
        return qfalse;
    }
    if (cgi.R_WaterHeight && cgi.R_WaterHeight(p, cg.time, top)) {
        return p[2] <= *top;
    }
    VectorCopy(p, q);
    for (i = 0; i < 64; i++) {
        q[2] += 4;
        if (!(cgi.CM_PointContents(q, 0) & CONTENTS_WATER)) {
            *top = q[2] - 2;
            return qtrue;
        }
    }
    return qfalse;
}

static void BB_IntoWater(const vec3_t p, float top, float amount)
{
    bbWater_t *w = NULL, *spare = &bbWater[0];
    float      best = 1e9f;
    int        i;

    if (!bbWaterShader || amount <= 0) {
        return;
    }
    for (i = 0; i < BB_MAX_WATER; i++) {
        bbWater_t *o = &bbWater[i];
        float      d;
        if (!o->last) {
            spare = o;
            continue;
        }
        if (spare->last && o->last < spare->last) {
            spare = o;
        }
        d = sqrt((o->x - p[0]) * (o->x - p[0]) + (o->y - p[1]) * (o->y - p[1])) - o->r * 0.6f;
        if (d < 14 * BB_U && d < best && fabs(o->z - top) < 32) {
            best = d;
            w    = o;
        }
    }
    if (!w) {
        w = spare;
        memset(w, 0, sizeof(*w));
        w->x    = p[0];
        w->y    = p[1];
        w->r    = 5 * BB_U;
        w->seed = rand();
    } else {
        // (it drifts after the blood that comes)
        float f = amount / (w->amount + amount) * 0.5f;
        w->x += (p[0] - w->x) * f;
        w->y += (p[1] - w->y) * f;
    }
    w->z = top;
    w->amount += amount * 3;
    w->amount = w->amount > 40 ? 40 : w->amount;
    w->last   = cg.time ? cg.time : 1;
}

// blood let out here, if here is in water (or a hand's breadth into it, over the bottom): it is in the water, not on the ground
qboolean CG_BB_IntoWater(const vec3_t p, float amount)
{
    float top;
    if (!BB_On() || !bbWaterShader || !BB_InWater(p, &top) || top - p[2] < 3) {
        return qfalse;
    }
    BB_IntoWater(p, top, amount);
    return qtrue;
}

static void BB_DrawWater(float sec)
{
    int i, k, n;

    for (i = 0; i < BB_MAX_WATER; i++) {
        bbWater_t *w = &bbWater[i];
        vec3_t     at, by;
        float      want, age, alpha, top, dx = 0, dy = 0, z;

        if (!w->last) {
            continue;
        }
        age = (cg.time - w->last) / (float)BB_StainLife();
        if (age < 0 || age >= 1) {
            w->last = 0;
            continue;
        }
        // it goes on spreading as it thins
        want = (8 + 17 * sqrt(w->amount)) * (1 + 0.5f * age) * BB_U;
        w->r += (want - w->r) * (sec * 0.6f > 1 ? 1 : sec * 0.6f);
        VectorSet(at, w->x, w->y, w->z);
        if (cgi.R_WaterHeight) {
            if (!cgi.R_WaterHeight(at, cg.time, &top)) {
                continue;
            }
            // (which way it slopes: the sea does towards a beach)
            VectorCopy(at, by);
            by[0] += 32;
            if (cgi.R_WaterHeight(by, cg.time, &z)) {
                dx = (z - top) / 32;
            }
            VectorCopy(at, by);
            by[1] += 32;
            if (cgi.R_WaterHeight(by, cg.time, &z)) {
                dy = (z - top) / 32;
            }
            dx = dx > 0.5f ? 0.5f : dx < -0.5f ? -0.5f : dx;
            dy = dy > 0.5f ? 0.5f : dy < -0.5f ? -0.5f : dy;
        } else {
            top = w->z;
        }
        alpha = w->amount * 0.7f + 0.15f;
        alpha = (alpha > 1 ? 1 : alpha) * (age < 0.4f ? 1 : (1 - age) / 0.6f) * 0.8f;
        // a cloud in the middle and four about it, stirred by the water
        for (n = 0; n < 5; n++) {
            polyVert_t verts[4];
            float      t = cg.time * 0.00012f * (n & 1 ? 1 : -1), a = (w->seed % 628) * 0.01f + n * 1.571f + t * 0.5f;
            float      off = n ? w->r * (0.38f + 0.07f * sin(t * 5 + n)) : 0, r = w->r * (n ? 0.62f : 0.8f);
            float      cx = w->x + cos(a) * off, cy = w->y + sin(a) * off, c = cos(a * 1.7f + t), s = sin(a * 1.7f + t);
            for (k = 0; k < 4; k++) {
                float x = (k == 0 || k == 3 ? -r : r), y = (k < 2 ? -r : r);
                verts[k].xyz[0] = cx + x * c - y * s;
                verts[k].xyz[1] = cy + x * s + y * c;
                verts[k].xyz[2] = top + dx * (verts[k].xyz[0] - w->x) + dy * (verts[k].xyz[1] - w->y) + 1.0f + n * 0.04f;
                verts[k].st[0]  = x > 0 ? 1 : 0;
                verts[k].st[1]  = y > 0 ? 1 : 0;
                // (thinned by the water, light comes through it: redder than on the ground)
                verts[k].modulate[0] = (byte)(GORE_BLOOD_R * 2.1f * 255);
                verts[k].modulate[1] = (byte)(GORE_BLOOD_G * 2.1f * 255);
                verts[k].modulate[2] = (byte)(GORE_BLOOD_B * 2.1f * 255);
                verts[k].modulate[3] = (byte)(255 * alpha);
            }
            cgi.R_AddPolyToScene(bbWaterShader, 4, verts, 0);
        }
    }
}

static bbDrop_t *BB_New(int kind, const vec3_t pos, const vec3_t vel, float size, int life, int owner)
{
    bbDrop_t *d = &bbDrops[bbNext];

    bbNext = (bbNext + 1) % BB_MAX; // (full: the oldest goes)
    memset(d, 0, sizeof(*d));
    d->kind = kind;
    VectorCopy(pos, d->pos);
    VectorCopy(pos, d->traced);
    VectorCopy(pos, d->last);
    VectorCopy(vel, d->vel);
    d->born = d->lastTrace = cg.time;
    d->life                = life;
    d->size                = size * BB_U;
    d->alpha               = 1.0f;
    d->owner               = owner;
    d->prev                = -1;
    switch (kind) {
    case BB_MIST:
        d->stretch = 0.02f;
        d->drag    = 3.0f;
        d->alpha   = 0.8f;
        d->amount  = 0.6f * size * size;
        break;
    case BB_PUFF:
        d->drag  = 5.0f;
        d->alpha = 0.6f; // (several over each other: the puff is thick in the middle)
        break;
    case BB_GLOB:
        d->stretch = 0.025f;
        d->drag    = 0.6f;
        d->mark    = qtrue;
        d->amount  = size * size;
        break;
    case BB_STREAM:
        d->stretch = 0.03f;
        d->drag    = 0.3f;
        d->mark    = (rand() % 5) == 0;
        d->amount  = 0.5f * size * size;
        break;
    default:
        d->stretch = 0.035f;
        d->drag    = 0.2f;
        d->mark    = qtrue;
        d->amount  = size * size;
        break;
    }
    return d;
}

static void BB_Spread(const vec3_t dir, float spread, vec3_t out)
{
    out[0] = dir[0] + crandom() * spread;
    out[1] = dir[1] + crandom() * spread;
    out[2] = dir[2] + crandom() * spread;
    VectorNormalize(out);
}

/*
=================
BB_Spray

What is seen of a hit: a small red puff out of the hole back at whoever fired (the side of him he
sees), another out behind him, and a few drops thrown through both. In place of the grey dust
the game had there (cg_parsemsg.cpp CG_FleshImpact).
=================
*/
static void BB_Spray(const vec3_t point, const vec3_t dir, const vec3_t back, int entityNum, float scale, int nth)
{
    float  much = cg_bloodSpray ? cg_bloodSpray->value : 1.0f;
    vec3_t v, at;
    int    i, n;

    if (much <= 0 || !bbMistShader || nth > 7) {
        return;
    }
    much = much > 3 ? 3 : much;
    if (cg.snap && entityNum == cg.snap->ps.clientNum) {
        return; // (himself: it would only be a red screen)
    }
    // (a shotgun's pellets, a blast's fragments: a cloud each would be a wall of it)
    n = nth ? 2 : (int)(6 * much + 0.5f);
    for (i = 0; i < n; i++) {
        bbDrop_t *d;
        BB_Spread(back, 0.45f, v);
        VectorScale(v, (12 + random() * 35) * scale * BB_U, v);
        v[2] += 15 * BB_U;
        VectorMA(point, 1.5f * BB_U, back, at);
        d = BB_New(BB_PUFF, at, v, (3.0f + random() * 3.0f) * scale, 300 + rand() % 200, entityNum);
        d->stretch = random() * 360;
    }
    n = nth ? 2 : (int)(6 * much + 0.5f);
    for (i = 0; i < n; i++) {
        bbDrop_t *d;
        BB_Spread(dir, 0.35f, v);
        VectorScale(v, (20 + random() * 60) * scale * BB_U, v);
        v[2] += 15 * BB_U;
        VectorMA(point, (4 + random() * 8) * BB_U, dir, at);
        d = BB_New(BB_PUFF, at, v, (4.0f + random() * 3.5f) * scale, 350 + rand() % 250, entityNum);
        d->stretch = random() * 360;
    }
    // a few drops in it
    n = (int)((nth ? 2 : 6) * scale * much);
    for (i = 0; i < n; i++) {
        qboolean front = i % 2 == 0;
        BB_Spread(front ? back : dir, front ? 0.55f : 0.4f, v);
        v[2] += 0.3f;
        VectorScale(v, (90 + random() * 200) * BB_U, v);
        BB_New(BB_GLOB, point, v, 0.4f + random() * 0.5f, 1300, entityNum);
    }
}

/*
=================
CG_BB_Impact

A bullet into flesh at point, flying along dir. damage scales it a little (RealRTCW's counts are
a rifle's).
=================
*/
void CG_BB_Impact(const vec3_t point, const vec3_t dir, int entityNum, int damage)
{
    static int burstEnt = -1, burstTime, burst;
    vec3_t     d, back, v;
    float      scale = damage > 0 ? 0.6f + damage / 160.0f : 1.0f, mist = 1.0f;
    int        i, n;

    if (!BB_On()) {
        return;
    }
    if (scale > 1.4f) {
        scale = 1.4f;
    }
    // a shotgun's pellets (or a blast's fragments) into one body together: more heavy drops
    // that fall round him and mark the ground, each with its full mist (cutting the mist past
    // the third pellet saved no frame time on the PC and left fewer splashes)
    if (entityNum == burstEnt && cg.time - burstTime < 250) {
        burst++;
    } else {
        burst = 0;
    }
    burstEnt  = entityNum;
    burstTime = cg.time;
    VectorNormalize2(dir, d);
    VectorNegate(d, back);
    if (burst >= 1) {
        n = 2 + rand() % 3;
        for (i = 0; i < n; i++) {
            BB_Spread(d, 0.9f, v);
            v[2] = 0.1f + 0.3f * random();
            VectorScale(v, (60 + random() * 120) * BB_U, v);
            BB_New(BB_GLOB, point, v, 0.6f + random() * 0.6f, 2000, entityNum);
        }
    }
    BB_Spray(point, d, back, entityNum, scale, burst);
    n = (int)((34 + rand() % 14) * scale * mist);
    for (i = 0; i < n; i++) {
        // most out of the far side, some back out of the hole
        qboolean out = i < n * 0.65f;
        BB_Spread(out ? d : back, out ? 0.35f : 0.65f, v);
        v[2] += 0.15f;
        VectorScale(v, (out ? 140 + random() * 260 : 50 + random() * 150) * BB_U, v);
        BB_New(BB_MIST, point, v, 0.14f + random() * 0.26f, 250 + rand() % 450, entityNum);
    }
    n = (int)((4 + rand() % 4) * scale);
    for (i = 0; i < n; i++) {
        BB_Spread(d, 0.45f, v);
        v[2] += 0.25f;
        VectorScale(v, (70 + random() * 200) * BB_U, v);
        BB_New(BB_GLOB, point, v, 0.5f + random() * 0.5f, 1500, entityNum);
    }
}

/*
=================
CG_BB_Spurt

A spurt of blood thrown from origin along dir: one thin rope of it, its front going faster than
its tail so it draws out as it flies, then breaks into drops.
=================
*/
void CG_BB_Spurt(const vec3_t origin, const vec3_t dir, float speed, int count, float spread)
{
    vec3_t d, v;
    int    i, n, last = -1, lastBorn = 0;

    if (!BB_On()) {
        return;
    }
    BB_Spread(dir, spread * 0.5f, d);
    n = 5 + count * 2;
    n = n > 18 ? 18 : n;
    for (i = 0; i < n; i++) {
        bbDrop_t *dr;
        float     f = 1.0f - 0.55f * i / (float)n; // (the tail slower)
        BB_Spread(d, 0.04f, v);
        VectorScale(v, speed * f, v);
        dr       = BB_New(BB_STREAM, origin, v, 0.38f + 0.12f * random(), 1100 + rand() % 500, -1);
        dr->mark = (i % 3) == 0;
        if (last >= 0) {
            dr->prev     = last;
            dr->prevBorn = lastBorn;
        }
        last     = dr - bbDrops;
        lastBorn = dr->born;
    }
}

// a drop falling off a wound: it stains the floor where it lands
void CG_BB_Drip(const vec3_t pos, const vec3_t vel, int owner)
{
    if (!BB_On()) {
        return;
    }
    BB_New(BB_DRIP, pos, vel, 0.3f + random() * 0.3f, 2500, owner);
}

/*
=================
Stains

OpenMoHAA's marks take an orientation round the surface's normal and a half size along each
of the texture's two axes (cg_marks.c CG_ImpactMark): a stain drawn out along "along".
=================
*/
static void BB_Stain(qhandle_t shader, const vec3_t at, const vec3_t n, const vec3_t along, float halfLen, float halfWid, float alpha)
{
    vec3_t side, perp, test, nn;
    float  orient;

    if (!shader || !cg_addMarks->integer) {
        return;
    }
    VectorNormalize2(n, nn);
    // the mark's axes: axis[2] is PerpendicularVector(n) turned orient degrees round n, and
    // halfWid lies along it; halfLen along n x axis[2]
    CrossProduct(nn, along, side);
    if (VectorNormalize(side) < 0.01f) {
        orient = random() * 360;
    } else {
        PerpendicularVector(perp, nn);
        CrossProduct(perp, side, test);
        orient = RAD2DEG(atan2(DotProduct(nn, test), DotProduct(perp, side)));
        RotatePointAroundVector(test, nn, perp, orient);
        if (DotProduct(test, side) < 0.9f) {
            orient = -orient; // (the other way round)
        }
        if (fabs(orient) < 0.01f) {
            orient = 0.01f; // (0 means "no orientation" to the marks)
        }
    }
    CG_ImpactMark(
        shader, at, nn, orient, halfLen, halfWid, bbRed[0], bbRed[1], bbRed[2], alpha, qfalse, qfalse, qtrue, qfalse, 0.5f, 0.5f
    );
}

/*
=================
BB_Splat

The stain a drop leaves where it hits, from bloodstain physics, as TTWVR does it: blood 1060
kg/m3, viscosity 0.004 Pa s, surface tension 0.055 N/m. The impact angle (snapped to 84, 66,
52, 41, 31, 22 or 13 degrees) draws it out along the way it was going, from round square on to
four times as long as wide at a shallow angle; how hard it hit (its Reynolds and Weber numbers)
sets how far it spreads (1.1 to 5.5 times the drop); a hard hit throws a few satellite drops.
=================
*/
static void BB_Splat(bbDrop_t *d, const vec3_t at, const vec3_t n)
{
    static const float snaps[7] = {84, 66, 52, 41, 31, 22, 13};
    vec3_t             vdir, along, side, p;
    float speed, c, theta, best = 999, snapped = 84, elong, D, vn, Re, We, spread, r, lo, hi, sz = d->size / BB_U;
    int   i, k, sats;

    speed = VectorNormalize2(d->vel, vdir);
    if (speed < 1) {
        VectorSet(vdir, 0, 0, -1);
        speed = 1;
    }
    c     = -DotProduct(n, vdir);
    c     = c < 0.05f ? 0.05f : c;
    theta = RAD2DEG(asin(c > 1 ? 1 : c));
    for (i = 0; i < 7; i++) {
        if (fabs(snaps[i] - theta) < best) {
            best    = fabs(snaps[i] - theta);
            snapped = snaps[i];
        }
    }
    elong = sin(DEG2RAD(84)) / sin(DEG2RAD(snapped > 2 ? snapped : 2));
    elong = elong < 1 ? 1 : (elong > 4 ? 4 : elong);
    // the drop: its size in metres, how fast it hit (into the wall), RealRTCW's 40 units a metre
    D      = sz * 0.008f;
    vn     = speed / BB_U * c / 40.0f;
    Re     = 1060.0f * vn * D / 0.004f;
    We     = 1060.0f * vn * vn * D / 0.055f;
    spread = 0.61f * pow(Re * sqrt(We) + 1, 1.0f / 6.0f);
    spread = spread < 1.1f ? 1.1f : (spread > 5.5f ? 5.5f : spread);
    r      = D * spread * 40.0f * 0.5f;
    lo     = d->kind == BB_MIST ? 0.25f : d->kind == BB_GLOB ? 0.9f : 0.5f;
    hi     = d->kind == BB_MIST ? 1.2f : d->kind == BB_GLOB ? 3.5f : 1.8f;
    r      = (r < lo ? lo : (r > hi ? hi : r)) * BB_U;
    {
        // (cg_bloodStainScale: stains as big as the drops' physics makes them were small against the
        // game's walls, whose texels are an inch or more)
        static cvar_t *scale;
        if (!scale) {
            scale = cgi.Cvar_Get("cg_bloodStainScale", "1.8", CVAR_ARCHIVE);
        }
        r *= scale->value > 0.1f ? scale->value : 0.1f;
    }
    VectorMA(vdir, c, n, along); // the way it was going, along the wall
    if (VectorNormalize(along) < 0.01f) {
        PerpendicularVector(along, n);
    }
    CrossProduct(n, along, side);
    VectorMA(at, r * (elong - 1) * 0.5f, along, p);
    BB_Stain(bbDotShader, p, n, along, r * elong, r, 0.9f);
    if (We > 200 && spread > 2) {
        sats = We > 600 ? 3 + rand() % 4 : 2 + rand() % 3;
        for (k = 0; k < sats; k++) {
            float ahead = r * elong * (1.2f + random() * 1.8f), off = crandom() * r * 1.6f, sr = r * (0.15f + random() * 0.2f);
            VectorMA(at, ahead, along, p);
            VectorMA(p, off, side, p);
            BB_Stain(bbDotShader, p, n, along, sr * (1 + (elong - 1) * 0.6f), sr, 0.9f);
        }
    }
}

/*
=================
Wall runs

Blood that lands on a wall collects, and once enough has gathered in one place it runs down the
wall (TTWVR's world runs, its lengths and speeds scaled from its 70 units a metre: BB_W). Drawn
as a ribbon of the pool texture laid on the wall.
=================
*/
#define BB_W          (40.0f / 70.0f * BB_U)
#define BB_CELLS      64
#define BB_RUNS       64
#define BB_LIVE_RUNS  32
#define BB_PTS        48
#define BB_CELL       (2.0f * BB_U)
#define BB_START      0.08f
#define BB_PER_DROP   0.25f

typedef struct {
    vec3_t pos, n;
    float  vol;
    int    time;
} bbCell_t;

typedef struct {
    vec3_t p, n;
    float  w;
} bbPt_t;

typedef struct {
    int      born;
    qboolean live;
    vec3_t   pos, n;
    float    vol, age, phase, mspeed, thick, bend, f16, f17, f18, absorb;
    float    dist, paint, bead;
    int      numPts;
    bbPt_t   pts[BB_PTS];
} bbRun_t;

static bbCell_t bbCells[BB_CELLS];
static bbRun_t  bbRuns[BB_RUNS];
static int      bbNextRun;
static float    bbRunAcc;

static float BB_Gauss(void)
{
    return (random() + random() + random() + random() - 2.0f) * 1.732f;
}

static float BB_Width(float vol)
{
    float w = sqrt(vol > 0 ? vol : 0) * 14.0f + 3.5f;
    return w < 3.5f ? 3.5f : (w > 10.0f ? 10.0f : w);
}

static void BB_StartRun(const vec3_t pos, const vec3_t n, float vol)
{
    bbRun_t *r = NULL;
    int      i, live = 0;

    for (i = 0; i < BB_RUNS; i++) {
        live += bbRuns[i].born && bbRuns[i].live;
    }
    if (live >= BB_LIVE_RUNS) {
        return;
    }
    for (i = 0; i < BB_RUNS && !r; i++) {
        if (!bbRuns[i].born) {
            r = &bbRuns[i];
        }
    }
    for (i = 0; i < BB_RUNS && !r; i++) {
        bbRun_t *k = &bbRuns[(bbNextRun + i) % BB_RUNS];
        if (!k->live) {
            r         = k;
            bbNextRun = (bbNextRun + i + 1) % BB_RUNS;
        }
    }
    if (!r) {
        return;
    }
    memset(r, 0, sizeof(*r));
    r->born = cg.time ? cg.time : 1;
    r->live = qtrue;
    VectorCopy(pos, r->pos);
    VectorCopy(n, r->n);
    r->vol    = vol;
    r->phase  = random() * 6.28f;
    r->mspeed = 0.6f + random() * 1.6f;
    r->thick  = exp(BB_Gauss() * 0.42f);
    r->thick  = r->thick < 0.5f ? 0.5f : (r->thick > 2.2f ? 2.2f : r->thick);
    r->bend   = BB_Gauss() * 0.06f;
    r->f16    = 0.25f + random() * 0.45f;
    r->f17    = 0.9f + random() * 0.9f;
    r->f18    = random() * 6.28f;
    r->absorb = random() < 0.3f ? 3.0f + random() * 3.0f : 0.55f + random() * 1.15f;
}

// a drop landed on the world: on a wall, its blood collects (cells that forget after 30 s)
static void BB_Land(const vec3_t pos, const vec3_t n, float amount)
{
    bbCell_t *c = NULL, *oldest = &bbCells[0];
    int       i;

    if (fabs(n[2]) >= 0.6f || !BB_RunsOn()) {
        return;
    }
    for (i = 0; i < BB_CELLS; i++) {
        bbCell_t *k = &bbCells[i];
        if (k->time && cg.time - k->time > 30000) {
            k->time = 0;
        }
        if (k->time && fabs(k->pos[0] - pos[0]) < BB_CELL && fabs(k->pos[1] - pos[1]) < BB_CELL
            && fabs(k->pos[2] - pos[2]) < BB_CELL && DotProduct(k->n, n) > 0.7f) {
            c = k;
            break;
        }
        if (!k->time || k->time < oldest->time) {
            oldest = k;
        }
    }
    if (!c) {
        c = oldest;
        memset(c, 0, sizeof(*c));
        VectorCopy(pos, c->pos);
        VectorCopy(n, c->n);
    }
    c->vol += amount * BB_PER_DROP;
    c->time = cg.time ? cg.time : 1;
    if (c->vol >= BB_START) {
        BB_StartRun(c->pos, c->n, c->vol);
        c->vol = 0;
    }
}

static void BB_Paint(bbRun_t *r)
{
    float   w, painted;
    bbPt_t *p;

    if (r->numPts >= BB_PTS) {
        return;
    }
    w       = sqrt(r->vol > 0 ? r->vol : 0) * 12.0f + 2.5f;
    painted = (w > 3 ? w : 3) * (1 + 0.22f * sin(r->dist * r->f16 + r->phase) + 0.12f * sin(r->dist * r->f17 + r->f18))
            * (1 + 0.9f * exp(-r->dist / 1.2f)) * r->thick * (r->bead > 0 ? 1.6f : 1.0f);
    painted = painted > 10 ? 10 : painted;
    p       = &r->pts[r->numPts++];
    VectorCopy(r->pos, p->p);
    VectorCopy(r->n, p->n);
    p->w = painted * 0.06999f * BB_W; // mm to units
}

static void BB_StopRun(bbRun_t *r, qboolean drip)
{
    r->live = qfalse;
    BB_Paint(r);
    if (drip) {
        vec3_t v = {0, 0, 0};
        CG_BB_Drip(r->pos, v, -1);
    }
}

// one fixed 60 Hz step of a run
static void BB_StepRun(bbRun_t *r, float dt)
{
    vec3_t  d, side, next, a, b;
    float   dl, theta, speed, step, k;
    trace_t tr;

    r->age += dt;
    VectorSet(d, 0, 0, -1);
    VectorMA(d, -DotProduct(d, r->n), r->n, d);
    if (r->n[2] > 0.6f) {
        // it has reached a floor: a little pool
        float pr = (1.5f + sqrt(r->vol) * 12.0f) * BB_U;
        CG_ImpactMarkSimple(
            bbPoolShader, r->pos, r->n, random() * 360, pr, bbRed[0], bbRed[1], bbRed[2], 0.9f, qfalse, qfalse, qtrue, qfalse
        );
        BB_StopRun(r, qfalse);
        return;
    }
    dl = VectorNormalize(d);
    if (dl < 0.3f || r->age > 20 || r->vol <= 0.008f) {
        BB_StopRun(r, r->n[2] < -0.3f && r->vol > 0.003f);
        return;
    }
    // it wanders
    r->phase += 2 * r->mspeed * dt;
    theta = sin(r->phase) * 0.07f + r->bend + BB_Gauss() * 0.03f;
    CrossProduct(r->n, d, side);
    VectorScale(d, cos(theta), d);
    VectorMA(d, sin(theta), side, d);
    speed = r->vol * 30 + 1;
    speed = (speed < 1 ? 1 : (speed > 9 ? 9 : speed)) * 0.7f; // TTWVR units a second
    step  = speed * dt;
    VectorMA(r->pos, step * BB_W, d, next);
    // the wall under where it goes next
    VectorMA(next, 0.6f * BB_W, r->n, a);
    VectorMA(next, -0.8f * BB_W, r->n, b);
    CG_Trace(&tr, a, vec3_origin, vec3_origin, b, ENTITYNUM_NONE, MASK_SOLID, qfalse, qfalse, "BrutalBlood run");
    if (tr.startsolid || tr.fraction >= 1.0f) {
        // off an edge: it falls
        vec3_t v;
        VectorScale(d, speed * BB_W * 0.5f, v);
        r->live = qfalse;
        BB_Paint(r);
        CG_BB_Drip(next, v, -1);
        return;
    }
    if (DotProduct(tr.plane.normal, r->n) < 0.3f) {
        BB_StopRun(r, qfalse); // a sharp crease
        return;
    }
    VectorCopy(tr.endpos, r->pos);
    VectorCopy(tr.plane.normal, r->n);
    r->vol -= BB_Width(r->vol) * 0.0012f * step * r->absorb;
    r->dist += step;
    if (r->bead > 0) {
        r->bead -= step;
    } else if (random() < dt * 0.36f) {
        r->bead = 0.3f + random() * 0.4f;
    }
    r->paint -= step;
    if (r->paint <= 0) {
        BB_Paint(r);
        k        = BB_Width(r->vol) * 0.001f * 69.99f * 0.9f;
        r->paint = k < 0.9f ? 0.9f : k;
    }
}

static void BB_UpdateRuns(float sec)
{
    int i;

    if (!BB_RunsOn()) {
        return;
    }
    bbRunAcc += sec > 0.25f ? 0.25f : sec;
    while (bbRunAcc >= 1.0f / 60) {
        bbRunAcc -= 1.0f / 60;
        for (i = 0; i < BB_RUNS; i++) {
            bbRun_t *r = &bbRuns[i];
            if (r->born && r->live) {
                if (!r->numPts) {
                    BB_Paint(r);
                }
                BB_StepRun(r, 1.0f / 60);
            }
        }
    }
}

static void BB_DrawRuns(void)
{
    int i, j, k, life = BB_StainLife();

    if (!BB_RunsOn()) {
        return;
    }
    for (i = 0; i < BB_RUNS; i++) {
        bbRun_t *r = &bbRuns[i];
        int      n;
        if (!r->born) {
            continue;
        }
        if (cg.time - r->born > life + 20000 || cg.time < r->born) {
            r->born = 0;
            continue;
        }
        n = r->numPts + (r->live ? 1 : 0);
        for (j = 1; j < n; j++) {
            const bbPt_t *p0 = &r->pts[j - 1];
            bbPt_t        live;
            const bbPt_t *p1;
            polyVert_t    verts[4];
            vec3_t        along, side, c0, c1;
            if (j == r->numPts) {
                VectorCopy(r->pos, live.p);
                VectorCopy(r->n, live.n);
                live.w = p0->w * 0.8f;
                p1     = &live;
            } else {
                p1 = &r->pts[j];
            }
            VectorSubtract(p1->p, p0->p, along);
            if (VectorNormalize(along) < 0.01f || Distance(p0->p, p1->p) > 6.0f * BB_U) {
                continue;
            }
            CrossProduct(p0->n, along, side);
            if (VectorNormalize(side) < 0.1f) {
                continue;
            }
            VectorMA(p0->p, 0.05f * BB_U, p0->n, c0);
            VectorMA(p1->p, 0.05f * BB_U, p1->n, c1);
            for (k = 0; k < 4; k++) {
                const float *c  = k < 2 ? c0 : c1;
                float        hw = 0.5f * (k < 2 ? p0->w : p1->w) * (j == n - 1 && k >= 2 ? 0.4f : 1.0f);
                float        s  = (k == 0 || k == 3) ? -1.0f : 1.0f;
                VectorMA(c, s * hw, side, verts[k].xyz);
                verts[k].st[0]       = 0.5f + 0.42f * s;
                verts[k].st[1]       = 0.5f + 0.04f * sin(j * 1.7f + i);
                verts[k].modulate[0] = (byte)(GORE_BLOOD_R * 230);
                verts[k].modulate[1] = (byte)(GORE_BLOOD_G * 230);
                verts[k].modulate[2] = (byte)(GORE_BLOOD_B * 230);
                verts[k].modulate[3] = 235;
            }
            cgi.R_AddPolyToScene(bbPoolShader, 4, verts, 0);
        }
    }
}

/*
=================
Drawing the blood in the air

A stream is lengths of round rope whose thickness changes from drop to drop, a bead at each
drop; a loose drop is a bead drawn out along its flight. All of it dark, wet blood: nearly
black in its own shadow, a small bright glint where it faces the eye. Too thin to show as
round (or past the frame's budget), one flat polygon of the colour its sides come to.
=================
*/
static void BB_Shade(polyVert_t *v, const vec3_t nrm, const vec3_t toEye, float alpha)
{
    float up = nrm[2] * 0.5f + 0.5f, face = -DotProduct(nrm, toEye);
    float lit   = 0.28f + 0.5f * up + 0.22f * (face > 0 ? face : 0);
    float glint = face > 0.86f ? (face - 0.86f) * 5.0f : 0;
    // (the one blood's red: cg_gore.h)
    float r = lit * GORE_BLOOD_R * 163 + glint * 84, g = lit * GORE_BLOOD_G * 163 + glint * 36, b2 = lit * GORE_BLOOD_B * 163 + glint * 32;
    v->st[0] = v->st[1] = 0.5f;
    v->modulate[0]      = (byte)(r > 255 ? 255 : r);
    v->modulate[1]      = (byte)(g > 255 ? 255 : g);
    v->modulate[2]      = (byte)(b2 > 255 ? 255 : b2);
    v->modulate[3]      = (byte)(255 * alpha);
}

static float BB_Least(const vec3_t at, float r, float *alpha, vec3_t toEye, qboolean *thin)
{
    float least, dist;
    VectorSubtract(at, cg.refdef.vieworg, toEye);
    dist  = VectorNormalize(toEye);
    least = dist * 0.0012f;
    if (r < least) {
        *alpha *= r / least;
        r = least;
    }
    if (*alpha > 1) {
        *alpha = 1;
    }
    *thin = r < 1.3f * least || r < 1.5f * bbPixel * dist || !cg_bloodRound->integer || bbPolys > BB_POLY_BUDGET;
    return r;
}

static void BB_Round(const vec3_t axis, vec3_t nrm[BB_ROPE_SIDES + 1])
{
    vec3_t u, v;
    int    i;

    PerpendicularVector(u, axis);
    CrossProduct(axis, u, v);
    for (i = 0; i <= BB_ROPE_SIDES; i++) {
        float ang = i * 2.0f * M_PI / BB_ROPE_SIDES;
        VectorScale(u, cos(ang), nrm[i]);
        VectorMA(nrm[i], sin(ang), v, nrm[i]);
    }
}

static void BB_Flat(const vec3_t axis, const vec3_t toEye, float alpha, polyVert_t *verts, int numVerts, vec3_t side)
{
    vec3_t     nrm[BB_ROPE_SIDES + 1];
    polyVert_t one;
    int        i, k, sum[3] = {0, 0, 0};

    BB_Round(axis, nrm);
    for (i = 0; i < BB_ROPE_SIDES; i++) {
        BB_Shade(&one, nrm[i], toEye, alpha);
        for (k = 0; k < 3; k++) {
            sum[k] += one.modulate[k];
        }
    }
    for (i = 0; i < numVerts; i++) {
        verts[i].st[0] = verts[i].st[1] = 0.5f;
        for (k = 0; k < 3; k++) {
            verts[i].modulate[k] = (byte)(sum[k] / BB_ROPE_SIDES);
        }
        verts[i].modulate[3] = (byte)(255 * (1.0f - (1.0f - alpha) * (1.0f - alpha)));
    }
    CrossProduct(axis, toEye, side);
    if (VectorNormalize(side) < 0.0001f) {
        PerpendicularVector(side, axis);
    }
}

static void BB_Poly(int numVerts, const polyVert_t *verts)
{
    cgi.R_AddPolyToScene(bbRopeShader, numVerts, verts, 0);
    bbPolys++;
}

static void BB_Rope(const vec3_t a, const vec3_t b, float ra, float rb, float alpha)
{
    polyVert_t verts[4];
    vec3_t     along, to, mid, nrm[BB_ROPE_SIDES + 1];
    float      scale;
    qboolean   thin;
    int        i, k;

    VectorSubtract(b, a, along);
    if (VectorNormalize(along) < 0.0001f) {
        return;
    }
    VectorAdd(a, b, mid);
    VectorScale(mid, 0.5f, mid);
    scale = BB_Least(mid, (ra + rb) * 0.5f, &alpha, to, &thin) / ((ra + rb) * 0.5f);
    ra *= scale;
    rb *= scale;
    if (thin) {
        vec3_t side;
        BB_Flat(along, to, alpha, verts, 4, side);
        VectorMA(a, -ra, side, verts[0].xyz);
        VectorMA(a, ra, side, verts[1].xyz);
        VectorMA(b, rb, side, verts[2].xyz);
        VectorMA(b, -rb, side, verts[3].xyz);
        BB_Poly(4, verts);
        return;
    }
    BB_Round(along, nrm);
    for (i = 0; i < BB_ROPE_SIDES; i++) {
        for (k = 0; k < 4; k++) {
            int j = (k == 0 || k == 3) ? i : i + 1;
            VectorMA(k < 2 ? a : b, k < 2 ? ra : rb, nrm[j], verts[k].xyz);
            BB_Shade(&verts[k], nrm[j], to, alpha);
        }
        BB_Poly(4, verts);
    }
}

static void BB_Bead(const vec3_t p, const vec3_t dir, float r, float len, float alpha)
{
    polyVert_t verts[4];
    vec3_t     to, nrm[BB_ROPE_SIDES + 1], tip[2];
    qboolean   thin;
    int        i, e;

    r   = BB_Least(p, r, &alpha, to, &thin);
    len = len < r ? r : len;
    VectorMA(p, len, dir, tip[0]);
    VectorMA(p, -len, dir, tip[1]);
    if (thin) {
        vec3_t side;
        BB_Flat(dir, to, alpha, verts, 4, side);
        VectorCopy(tip[0], verts[0].xyz);
        VectorMA(p, r, side, verts[1].xyz);
        VectorCopy(tip[1], verts[2].xyz);
        VectorMA(p, -r, side, verts[3].xyz);
        BB_Poly(4, verts);
        return;
    }
    BB_Round(dir, nrm);
    for (e = 0; e < 2; e++) {
        vec3_t tn;
        VectorScale(dir, e ? -1 : 1, tn);
        for (i = 0; i < BB_ROPE_SIDES; i++) {
            vec3_t n0, n1;
            VectorMA(nrm[i], 0.5f, tn, n0);
            VectorMA(nrm[i + 1], 0.5f, tn, n1);
            VectorNormalize(n0);
            VectorNormalize(n1);
            VectorMA(p, r, nrm[i], verts[0].xyz);
            VectorMA(p, r, nrm[i + 1], verts[1].xyz);
            VectorCopy(tip[e], verts[2].xyz);
            BB_Shade(&verts[0], n0, to, alpha);
            BB_Shade(&verts[1], n1, to, alpha);
            BB_Shade(&verts[2], tn, to, alpha);
            BB_Poly(3, verts);
        }
    }
}

// a puff of the cloud (BB_Spray): turned to the eye, swelling fast and then slower as it thins
static void BB_Puff(const bbDrop_t *d, float f)
{
    polyVert_t verts[4];
    vec3_t     to, right, up;
    float      dist, r, alpha, ang = DEG2RAD(d->stretch + f * 25.0f), c = cos(ang), s = sin(ang);
    int        i, k;

    VectorSubtract(d->pos, cg.refdef.vieworg, to);
    dist  = VectorLength(to);
    r     = d->size * (0.25f + 0.75f * (1.0f - (1.0f - f) * (1.0f - f)));
    alpha = d->alpha * (1.0f - f * f) * (f < 0.06f ? f / 0.06f : 1.0f);
    // (right in his face it would blind him)
    alpha *= dist < 16 ? 0 : dist < 56 ? (dist - 16) / 40.0f : 1.0f;
    if (alpha < 0.01f || DotProduct(to, cg.refdef.viewaxis[0]) < 0) {
        return;
    }
    for (k = 0; k < 3; k++) {
        right[k] = c * cg.refdef.viewaxis[1][k] + s * cg.refdef.viewaxis[2][k];
        up[k]    = -s * cg.refdef.viewaxis[1][k] + c * cg.refdef.viewaxis[2][k];
    }
    for (i = 0; i < 4; i++) {
        float x = i == 0 || i == 3 ? -1 : 1, y = i < 2 ? -1 : 1;
        VectorMA(d->pos, x * r, right, verts[i].xyz);
        VectorMA(verts[i].xyz, y * r, up, verts[i].xyz);
        verts[i].st[0] = x * 0.5f + 0.5f;
        verts[i].st[1] = y * 0.5f + 0.5f;
        // (blood in fine drops lets light through: a little redder than what lies on the ground)
        verts[i].modulate[0] = (byte)(GORE_BLOOD_R * 1.7f * 255);
        verts[i].modulate[1] = (byte)(GORE_BLOOD_G * 1.7f * 255);
        verts[i].modulate[2] = (byte)(GORE_BLOOD_B * 1.7f * 255);
        verts[i].modulate[3] = (byte)(255 * alpha);
    }
    cgi.R_AddPolyToScene(bbMistShader, 4, verts, 0);
}

static float BB_Thick(const bbDrop_t *d)
{
    unsigned h = (unsigned)(d - bbDrops) * 2654435761u + (unsigned)d->born * 40503u;
    float    f = ((h >> 8) & 1023) / 1023.0f;
    return d->size * (0.16f + 0.34f * f * f);
}

// a drop that only grazes a surface skids off along it, leaving a thin streak where it touched
static qboolean BB_Glance(bbDrop_t *d, const trace_t *tr)
{
    float speed = VectorLength(d->vel), vn = -DotProduct(d->vel, tr->plane.normal);

    if (d->glanced || speed < 60 * BB_U || vn < 0 || vn >= 0.34f * speed || !BB_RunsOn()) {
        return qfalse;
    }
    d->glanced = qtrue;
    if (d->kind != BB_MIST || (rand() & 1)) {
        BB_Splat(d, tr->endpos, tr->plane.normal);
    }
    VectorMA(d->vel, vn, tr->plane.normal, d->vel);
    VectorScale(d->vel, 0.6f, d->vel);
    VectorMA(tr->endpos, 0.3f * BB_U, tr->plane.normal, d->pos);
    VectorCopy(d->pos, d->traced);
    return qtrue;
}

static void BB_Mark(bbDrop_t *d, const trace_t *tr)
{
    int   sec = cg.time / 1000;
    float r;

    if (sec != bbMarkSecond) {
        bbMarkSecond      = sec;
        bbMarksThisSecond = 0;
    }
    if (bbMarksThisSecond >= BB_MAX_MARKS) {
        return;
    }
    bbMarksThisSecond++;
    if (BB_RunsOn()) {
        BB_Splat(d, tr->endpos, tr->plane.normal);
        return;
    }
    r = (d->kind == BB_GLOB ? 2.0f + random() * 3.5f : d->kind == BB_DRIP ? 1.0f + random() * 1.5f : 1.5f + random() * 2.0f)
      * BB_U;
    CG_ImpactMarkSimple(
        bbDotShader, tr->endpos, tr->plane.normal, random() * 360, r, bbRed[0], bbRed[1], bbRed[2], 0.9f, qfalse, qfalse,
        qtrue, qfalse
    );
}

/*
=================
CG_BB_Near / CG_BB_Body

Bodies drawn near blood in the air give their bones as capsules (a to b, radius r): blood that
flies into one lands on him (CG_BrutalGore_DropLanded: a run or two down his clothes from where
it hit). After Brutally RealRTCW VR's CG_VRB_Body.
=================
*/
qboolean CG_BB_Near(const vec3_t org, float radius)
{
    int k;

    if (!BB_On() || !bbDropsLive) {
        return qfalse;
    }
    for (k = 0; k < 3; k++) {
        if (org[k] + radius < bbDropMins[k] || org[k] - radius > bbDropMaxs[k]) {
            return qfalse;
        }
    }
    return qtrue;
}

void CG_BB_Body(int entityNum, int numCaps, vec3_t a[], vec3_t b[], const float *r)
{
    bbBody_t *bd = NULL, *old = &bbBodies[0];
    int       i, k;

    for (i = 0; i < BB_MAX_BODIES; i++) {
        if (bbBodies[i].time && bbBodies[i].entityNum == entityNum) {
            bd = &bbBodies[i];
            break;
        }
        if (bbBodies[i].time < old->time) {
            old = &bbBodies[i];
        }
    }
    if (!bd) {
        bd = old;
    }
    bd->entityNum = entityNum;
    bd->time      = cg.time ? cg.time : 1;
    bd->num       = numCaps > BB_MAX_CAPS ? BB_MAX_CAPS : numCaps;
    ClearBounds(bd->mins, bd->maxs);
    for (i = 0; i < bd->num; i++) {
        VectorCopy(a[i], bd->a[i]);
        VectorCopy(b[i], bd->b[i]);
        bd->r[i] = r[i];
        VectorAdd(a[i], b[i], bd->mid[i]);
        VectorScale(bd->mid[i], 0.5f, bd->mid[i]);
        bd->reach[i] = 0.5f * Distance(a[i], b[i]) + r[i];
        for (k = 0; k < 3; k++) {
            float lo = (a[i][k] < b[i][k] ? a[i][k] : b[i][k]) - r[i];
            float hi = (a[i][k] > b[i][k] ? a[i][k] : b[i][k]) + r[i];
            bd->mins[k] = lo < bd->mins[k] ? lo : bd->mins[k];
            bd->maxs[k] = hi > bd->maxs[k] ? hi : bd->maxs[k];
        }
    }
}

// the closest two points of segments p0-p1 and q0-q1; the squared distance between them
static float BB_SegSeg(const vec3_t p0, const vec3_t p1, const vec3_t q0, const vec3_t q1, vec3_t cp, vec3_t cq)
{
    vec3_t d1, d2, r, e;
    float  a, b, c, f, ee, den, s, t;

    VectorSubtract(p1, p0, d1);
    VectorSubtract(q1, q0, d2);
    VectorSubtract(p0, q0, r);
    a   = DotProduct(d1, d1);
    ee  = DotProduct(d2, d2);
    f   = DotProduct(d2, r);
    c   = DotProduct(d1, r);
    b   = DotProduct(d1, d2);
    den = a * ee - b * b;
    s   = den > 1e-6f ? (b * f - c * ee) / den : 0;
    s   = s < 0 ? 0 : s > 1 ? 1 : s;
    t   = ee > 1e-6f ? (b * s + f) / ee : 0;
    if (t < 0) {
        t = 0;
        s = a > 1e-6f ? -c / a : 0;
    } else if (t > 1) {
        t = 1;
        s = a > 1e-6f ? (b - c) / a : 0;
    }
    s = s < 0 ? 0 : s > 1 ? 1 : s;
    VectorMA(p0, s, d1, cp);
    VectorMA(q0, t, d2, cq);
    VectorSubtract(cp, cq, e);
    return DotProduct(e, e);
}

// did this drop, moving from d->last to d->pos, land on anyone drawn this frame?
static qboolean BB_HitBodies(bbDrop_t *d)
{
    vec3_t lo, hi, mid;
    float  reach;
    int    i, j, k;

    for (k = 0; k < 3; k++) {
        lo[k]  = d->last[k] < d->pos[k] ? d->last[k] : d->pos[k];
        hi[k]  = d->last[k] > d->pos[k] ? d->last[k] : d->pos[k];
        mid[k] = 0.5f * (lo[k] + hi[k]);
    }
    reach = 0.5f * Distance(d->last, d->pos);
    for (i = 0; i < BB_MAX_BODIES; i++) {
        bbBody_t *bd   = &bbBodies[i];
        float     best = 1e9f;
        int       bj   = -1;
        vec3_t    bp = {0, 0, 0}, bq = {0, 0, 0};
        qboolean  own;

        if (!bd->time || cg.time - bd->time > 100 || !bd->num) {
            continue;
        }
        if (hi[0] < bd->mins[0] || lo[0] > bd->maxs[0] || hi[1] < bd->mins[1] || lo[1] > bd->maxs[1]
            || hi[2] < bd->mins[2] || lo[2] > bd->maxs[2]) {
            if (bd->entityNum == d->owner) {
                d->clear = qtrue; // well away from him
            }
            continue;
        }
        own = bd->entityNum == d->owner;
        for (j = 0; j < bd->num; j++) {
            vec3_t cp, cq, off;
            float  d2, rr = bd->r[j];
            VectorSubtract(mid, bd->mid[j], off);
            if (DotProduct(off, off) > (reach + bd->reach[j]) * (reach + bd->reach[j])) {
                continue;
            }
            d2 = BB_SegSeg(d->last, d->pos, bd->a[j], bd->b[j], cp, cq);
            if (d2 < rr * rr && d2 - rr * rr < best) {
                best = d2 - rr * rr;
                bj   = j;
                VectorCopy(cp, bp);
                VectorCopy(cq, bq);
            }
        }
        if (own && !d->clear) {
            // still coming out of him: it can land on him once it has left him (with the runs
            // on, once it has flown a moment, so a shot's spray spatters his own shoulders)
            if (bj < 0 || (cg.time - d->born > 90 && BB_RunsOn())) {
                d->clear = qtrue;
            }
            continue;
        }
        if (bj >= 0) {
            vec3_t nrm, at;
            VectorSubtract(bp, bq, nrm);
            if (VectorNormalize(nrm) < 0.01f) {
                VectorSubtract(d->last, bq, nrm);
                if (VectorNormalize(nrm) < 0.01f) {
                    VectorNegate(d->vel, nrm);
                    VectorNormalize(nrm);
                }
            }
            VectorMA(bq, bd->r[bj], nrm, at);
            CG_BrutalGore_DropLanded(bd->entityNum, at, nrm, d->amount);
            bbOnBodies++;
            return qtrue;
        }
    }
    return qfalse;
}

/*
=================
CG_BB_Wound

Called once a frame for a bleeding wound (cg_brutalgore.cpp). p: the wound, n: out of it, down:
the way blood runs on the skin there. kind: BB_ARTERY (a jet with his heartbeat), BB_FLOW (the
chest, the belly: a weaker push) or BB_SEEP (drips only). strength 0..1. After Brutally RealRTCW
VR's CG_VRB_Wound.
=================
*/
void CG_BB_Wound(bbWound_t *b, const vec3_t p, const vec3_t n, const vec3_t down, int kind, float strength)
{
    int    dt, i, count;
    float  t, beat, speed;
    vec3_t v, side, at;

    if (!BB_On() || strength <= 0.01f) {
        return;
    }
    dt      = b->last ? cg.time - b->last : 16;
    b->last = cg.time;
    if (dt <= 0) {
        return;
    }
    dt = dt > 100 ? 100 : dt;
    if (!b->phase) {
        b->phase = 1 + rand() % 1000;
    }
    t = (cg.time + b->phase) * 0.001f;
    {
        // under water: no jets and no drops, the water takes it
        float top;
        if (BB_InWater(p, &top)) {
            BB_IntoWater(p, top, (kind == BB_ARTERY ? 0.8f : kind == BB_FLOW ? 0.55f : 0.2f) * strength * dt * 0.001f);
            if (cg.time >= b->nextDrip) {
                if (cgi.CM_PointContents(cg.refdef.vieworg, 0) & CONTENTS_WATER) {
                    // (and seen from in there, it comes out of him as smoke)
                    VectorScale(n, 14 * BB_U, v);
                    v[2] += 14 * BB_U;
                    BB_New(BB_PUFF, p, v, 5 + 5 * random(), 1400 + rand() % 600, b->owner)->stretch = random() * 360;
                }
                b->nextDrip = cg.time + 140 + rand() % 120;
            }
            return;
        }
    }
    CrossProduct(n, down, side);

    if (kind == BB_ARTERY || kind == BB_FLOW) {
        // his heartbeat: a strong push, then a weak one, about 80 a minute
        float ph = fmod(t * 1.35f, 1.0f);
        beat     = ph < 0.18f ? sin(ph / 0.18f * M_PI) : ph < 0.38f ? 0.45f * sin((ph - 0.18f) / 0.2f * M_PI) : 0;
        if (kind == BB_ARTERY) {
            // (a drop every frame or so: the rope through them is the stream)
            speed = (35 + 120 * beat) * (0.4f + 0.6f * strength) * BB_U;
            b->acc += dt * 0.001f * (45 + 50 * beat) * (0.3f + 0.7f * strength);
        } else {
            speed = (12 + 45 * beat) * (0.5f + 0.5f * strength) * BB_U;
            b->acc += dt * 0.001f * 40 * beat * strength;
        }
        count = (int)b->acc;
        b->acc -= count;
        for (i = 0; i < count && i < 8; i++) {
            float     wob = sin(t * 7.0f) * 0.15f; // the jet wavers
            bbDrop_t *d;
            VectorMA(n, wob, side, v);
            VectorMA(v, 0.25f + 0.04f * crandom(), down, v);
            VectorNormalize(v);
            VectorScale(v, speed * (0.97f + 0.06f * random()), v);
            VectorMA(p, 0.4f * BB_U, n, at);
            d = BB_New(
                BB_STREAM, at, v, (kind == BB_ARTERY ? 0.4f + 0.25f * beat : 0.5f) + random() * 0.08f, 1800, b->owner
            );
            // joined on to the drop before (one stream until it gives out between beats)
            if (b->lastDropBorn && cg.time - b->lastDropBorn <= 90) {
                d->prev     = b->lastDrop;
                d->prevBorn = b->lastDropBorn;
            }
            b->lastDrop     = d - bbDrops;
            b->lastDropBorn = d->born;
        }
    }
    // and it runs and drips off him
    if (cg.time >= b->nextDrip) {
        VectorMA(p, (0.6f + random() * 1.2f) * BB_U, down, at);
        VectorScale(down, 8 * BB_U, v);
        v[2] -= 15 * BB_U;
        BB_New(BB_DRIP, at, v, 0.5f + random() * 0.3f, 3000, b->owner);
        b->nextDrip = cg.time + (int)((kind == BB_SEEP ? 450 : 220) / (0.3f + strength)) + rand() % 250;
    }
}

/*
=================
CG_BB_Frame

Once a frame, after the entities: the drops moved on and drawn, the runs moved on and drawn.
=================
*/
void CG_BB_Frame(void)
{
    int   i, dt;
    float sec;

    if (!cg_bloodFX) {
        return;
    }
    if (!BB_On()) {
        bbLastUpdate = cg.time;
        return;
    }
    bbPolys = 0;
    bbPixel = cg.refdef.width > 0 ? 2.0f * tan(DEG2RAD(cg.refdef.fov_x) * 0.5f) / cg.refdef.width : 0.001f;
    dt      = cg.time - bbLastUpdate;
    if (dt < 0 || dt > 200) {
        dt = 0;
    }
    bbLastUpdate = cg.time;
    sec          = dt * 0.001f;

    if (cg_bloodDebug->integer && cg.time / 1000 != bbDebugSecond) {
        int live = 0, k;
        for (k = 0; k < BB_MAX; k++) {
            live += bbDrops[k].life != 0;
        }
        cgi.Printf(
            "brutal blood: %d drops in the air, %d landed on the world and %d on bodies this second\n", live, bbOnWorld,
            bbOnBodies
        );
        bbOnWorld     = 0;
        bbOnBodies    = 0;
        bbDebugSecond = cg.time / 1000;
    }

    if (sec > 0) {
        vec3_t   newMins, newMaxs;
        int      newLive = 0, k, traces = 0;
        qboolean bbAnyBodies = qfalse;

        ClearBounds(newMins, newMaxs);
        for (i = 0; i < BB_MAX_BODIES; i++) {
            bbAnyBodies |= bbBodies[i].time && cg.time - bbBodies[i].time <= 100;
        }
        for (i = 0; i < BB_MAX; i++) {
            bbDrop_t *d = &bbDrops[i];
            float     k2, age;

            if (!d->life) {
                continue;
            }
            age = cg.time - d->born;
            if (age >= d->life || age < 0) {
                d->life = 0;
                continue;
            }
            k2 = 1.0f - d->drag * sec;
            k2 = k2 < 0 ? 0 : k2;
            VectorScale(d->vel, k2, d->vel);
            d->vel[2] -= (d->kind == BB_PUFF ? 0.15f : 1.0f) * BB_GRAVITY * sec;
            VectorCopy(d->pos, d->last);
            VectorMA(d->pos, sec, d->vel, d->pos);
            if (d->kind == BB_PUFF) {
                continue; // (thin air: it lands on nothing, the drops in it do)
            }
            if (d->kind != BB_MIST && bbAnyBodies && BB_HitBodies(d)) {
                d->life = 0;
                continue;
            }
            for (k = 0; k < 3; k++) {
                newMins[k] = d->pos[k] < newMins[k] ? d->pos[k] : newMins[k];
                newMaxs[k] = d->pos[k] > newMaxs[k] ? d->pos[k] : newMaxs[k];
            }
            newLive++;
            // (with the runs on, the mist lands too: a cone of fine streaks on the wall behind)
            if ((d->kind != BB_MIST || BB_RunsOn()) && cg.time - d->lastTrace >= BB_TRACE_MS
                && traces++ < 256) { // (more of them than that: the rest the next frame)
                trace_t tr;
                CG_Trace(&tr, d->traced, vec3_origin, vec3_origin, d->pos, ENTITYNUM_NONE, MASK_SOLID, qfalse, qfalse, "BrutalBlood drop");
                d->lastTrace = cg.time;
                if (!tr.startsolid && tr.fraction < 1.0f && BB_Glance(d, &tr)) {
                    continue;
                }
                if ((tr.fraction < 1.0f || tr.startsolid) && CG_BB_IntoWater(tr.startsolid ? d->traced : tr.endpos, 0.15f * d->amount)) {
                    d->life = 0; // (through the water to the bottom in one step)
                    continue;
                }
                if (tr.fraction < 1.0f || tr.startsolid) {
                    if ((d->mark || d->kind == BB_MIST) && !tr.startsolid) {
                        bbOnWorld++;
                        BB_Mark(d, &tr);
                        BB_Land(tr.endpos, tr.plane.normal, d->amount);
                    }
                    d->life = 0;
                    continue;
                }
                if (d->kind != BB_MIST) {
                    float top;
                    if (BB_InWater(d->pos, &top)) {
                        BB_IntoWater(d->pos, top, 0.15f * d->amount);
                        d->life = 0;
                        continue;
                    }
                }
                VectorCopy(d->pos, d->traced);
            }
        }
        VectorCopy(newMins, bbDropMins);
        VectorCopy(newMaxs, bbDropMaxs);
        bbDropsLive = newLive;
        BB_UpdateRuns(sec);
    }
    BB_DrawRuns();
    BB_DrawWater(sec);

    for (i = 0; i < BB_MAX; i++) {
        bbDrop_t *d = &bbDrops[i], *p = NULL;
        vec3_t    fwd;
        float     speed, len, age, alpha;

        if (!d->life) {
            continue;
        }
        age = cg.time - d->born;
        if (age >= d->life || age < 0) {
            continue;
        }
        alpha = d->alpha;
        if (d->kind == BB_PUFF) {
            BB_Puff(d, age / d->life);
            continue;
        }
        if (d->kind == BB_MIST) {
            alpha *= 1.0f - age / d->life;
        } else if (d->life - age < 200) {
            alpha *= (d->life - age) / 200.0f;
        }
        if (d->kind == BB_STREAM && d->prev >= 0) {
            p = &bbDrops[d->prev];
            if (!p->life || p->born != d->prevBorn || p->kind != BB_STREAM || Distance(p->pos, d->pos) > BB_BREAK) {
                p = NULL;
            }
        }
        if (p) {
            vec3_t along;
            float  ra = BB_Thick(d), rb = BB_Thick(p);
            BB_Rope(d->pos, p->pos, ra, rb, alpha);
            VectorSubtract(p->pos, d->pos, along);
            if (VectorNormalize(along) > 0.001f) {
                BB_Bead(d->pos, along, ra * 1.25f, ra * 2.2f, alpha);
            }
            continue;
        }
        speed = VectorNormalize2(d->vel, fwd);
        if (speed < 1.0f) {
            VectorSet(fwd, 0, 0, 1);
        }
        len = d->size + speed * d->stretch;
        BB_Bead(d->pos, fwd, (d->kind == BB_MIST ? d->size * 0.3f : BB_Thick(d) * 1.3f), len * 0.5f, alpha);
    }
}

void CG_BB_Clear(void)
{
    memset(bbDrops, 0, sizeof(bbDrops));
    memset(bbCells, 0, sizeof(bbCells));
    memset(bbRuns, 0, sizeof(bbRuns));
    memset(bbWater, 0, sizeof(bbWater));
    memset(bbBodies, 0, sizeof(bbBodies));
    bbDropsLive = 0;
    bbNext = bbNextRun = 0;
    bbRunAcc           = 0;
    bbLastUpdate       = cg.time;
}
