/*
===========================================================================
Brutal gore for OpenMoHAA
Copyright (C) 2026 Brutally RealRTCW VR contributors

This file is free software: you can redistribute it and/or modify it under
the terms of the GNU General Public License as published by the Free
Software Foundation, either version 3 of the License, or (at your option)
any later version.
===========================================================================
*/

// cg_brutalgore.cpp -- voxel gore and blood runs on OpenMoHAA's characters
//
// Ported from Brutally RealRTCW VR (cgame/cg_vrgore.c), flatscreen first. The gore itself
// (cg_gore.cpp, gore/gorecore.cpp, gore/bloodruns.cpp) is the same code; this is the glue:
//
//   - a character's TIKI is read once into a voxel body (all its SKD meshes, in the order the
//     renderer draws their surfaces), posed as the first frame of its first animation
//   - the server tells us of each bullet into someone (fgame weaputils.cpp, CGM_BRUTAL_GORE_HIT,
//     single player only); the shot is carved into that entity's own copy of the voxel body,
//     through the bone it went in by, so the wound stays put however the body moves
//   - each frame a wounded body is drawn with its holes cut (refEntity_t.goreDraw, goreMode
//     GORE_DRAW_SKIN), again as its wound walls (GORE_DRAW_FLESH, the flesh shader), and again
//     as the inside of its skin (back faces only, so through a hole you see meat and never the
//     world behind)
//   - blood runs down the wounded body after TTWVR by KUPOkinz (the Dynamic Blood System, used
//     with his permission; credit him), drawn with the wound walls, and the drops that fall off
//     it leave marks where they land
//   - once it is dead, parts shot clean off come off and fall, drawn in the pose they had
//
// Not ported yet (see docs/BRUTAL-GORE.md): wall runs and pools (cg_vrblood.c), knife cuts,
// explosions taking limbs off, a living character losing a limb, the gore skeleton mesh.

#include "cg_local.h"
#include "cg_gore.h"
#include "../tiki/tiki_shared.h"

#include <string.h>
#include <stdlib.h>

#define BG_MAX_BONES        128
#define BG_MAX_MODELS       32
#define BG_MAX_ENTS         64
#define BG_MAX_WOUNDED      24              // cg_gore.cpp's MAX_BODIES: bodies and pieces
#define BG_MAX_PIECES       8
#define BG_PIECE_LIFE       30000
#define BG_MAX_DROPS        256
#define BG_MAX_QUEUED       96              // bullet hits waiting for their frame (BG_ShotQueue)

static cvar_t *cg_gore;             // 0: none of this
static cvar_t *cg_goreUnit;         // a model unit in metres (OpenMoHAA's characters: about 0.02)
static cvar_t *cg_goreCell;         // voxel size, inches
static cvar_t *cg_goreDebug;
static cvar_t *cg_goreBloodRuns;
static cvar_t *cg_goreSever;
static cvar_t *cg_goreSpray;        // blood thrown off each bullet hit (0: none)
static cvar_t *cg_gorePool;         // marks in the pool under a wounded corpse (0: none)
static cvar_t *cg_goreShotsPerFrame; // wounds carved in one frame; the rest wait for the next

static qhandle_t bgFleshShader, bgInsideShader, bgDropShader;
static float     bgUnitLoaded;      // the unit the models were made in (a change starts afresh)

typedef struct {
    dtiki_t *tiki;
    int      gore;                  // cg_gore.cpp's model, -1 when it can't be had
    int      numBones;
    char     names[BG_MAX_BONES][32];
} bgModel_t;

typedef struct {
    int         entityNum;
    int         lastSeen;           // cg.time it was last drawn (0: a free slot)
    dtiki_t    *tiki;
    int         model;              // bgModels index
    int         body;               // cg_gore.cpp body once it has a wound, 0 before
    qboolean    dead;
    int         deadAt;             // cg.time he was first seen dead (0: alive)
    int         poolSteps, nextPool; // the pool under him: marks laid, when the next one grows it
    qboolean    severed;            // what was shot through has fallen off (once, after he died)
    refEntity_t ref;                // as it was last drawn
    int         parent;
    vec3_t      origin, axis[3];
    float       scale;              // tiki load scale times the entity's
    int         numBones;
    qboolean    posed;              // pose worked out for ref
    float       pose[BG_MAX_BONES * 12];
} bgEnt_t;

typedef struct {
    int         body;
    int         start;
    qboolean    resting;
    refEntity_t ref;
    int         numBones;
    float       pose[BG_MAX_BONES * 12];
    vec3_t      center;             // its middle, model space
    vec3_t      pos, vel, axis[3], spinAxis;
    float       spin, scale;
    int         nextDrip;
} bgPiece_t;

typedef struct {
    vec3_t pos, vel;
    int    start;
} bgDrop_t;

static bgModel_t bgModels[BG_MAX_MODELS];
static bgEnt_t   bgEnts[BG_MAX_ENTS];
static bgPiece_t bgPieces[BG_MAX_PIECES];
static int       bgPieceNext;
static bgDrop_t  bgDrops[BG_MAX_DROPS];
static int       bgDropNext;

typedef struct {
    int    entityNum, damage, location;
    vec3_t point, dir;
} bgQueued_t;

static bgQueued_t bgQueue[BG_MAX_QUEUED];
static int        bgQueueHead, bgQueueCount;
static int        bgShotsFrame, bgShotsThisFrame;

static const float bgWhite[3] = {255, 255, 255}, bgNone[3] = {0, 0, 0}, bgUp[3] = {0, 0, 1};

static qboolean BG_On(void)
{
    return cg_gore && cg_gore->integer && cgs.gametype == GT_SINGLE_PLAYER;
}

static float BG_Unit(void)
{
    float u = cg_goreUnit ? cg_goreUnit->value : 0.02f;
    return u < 0.005f ? 0.005f : (u > 0.1f ? 0.1f : u);
}

/*
=================
BG_Runs

Blood runs down a wounded body the way TTWVR's does (KUPOkinz's Dynamic Blood System,
gore/bloodruns.cpp): each wound starts 3 to 24 thin runs that walk the skin itself down the
way gravity pulls now, and drip off where they end up hanging under him.
=================
*/
static qboolean BG_Runs(void)
{
    static float lastUnit = -1;

    if (!cg_goreBloodRuns || !cg_goreBloodRuns->integer) {
        return qfalse;
    }
    if (lastUnit != BG_Unit()) {
        lastUnit = BG_Unit();
        // game units to one of TTWVR's (70 a metre)
        Gore_RunsSettings((1.0f / lastUnit) / 70.0f, 24, 1.0f);
    }
    return qtrue;
}

// how big a wound is in TTWVR's measure (2.4 a normal bullet's): the hole's radius (metres)
static float BG_RunSize(float radius, qboolean exit)
{
    return 2.4f * radius / (exit ? 0.0198f : 0.011f) * (exit ? 1.15f : 1.0f);
}

/*
=================
CG_BrutalGore_Init / Clear / Shutdown
=================
*/
static void BG_FreeAll(void)
{
    Gore_Shutdown();
    memset(bgModels, 0, sizeof(bgModels));
    memset(bgEnts, 0, sizeof(bgEnts));
    memset(bgPieces, 0, sizeof(bgPieces));
    memset(bgDrops, 0, sizeof(bgDrops));
    bgPieceNext = bgDropNext = 0;
    bgQueueHead = bgQueueCount = 0;
}

void CG_BrutalGore_Init(void)
{
    cg_gore          = cgi.Cvar_Get("cg_gore", "1", CVAR_ARCHIVE);
    cg_goreUnit      = cgi.Cvar_Get("cg_goreUnit", "0.02", CVAR_ARCHIVE);
    cg_goreCell      = cgi.Cvar_Get("cg_goreCell", "0.6", CVAR_ARCHIVE);
    cg_goreDebug     = cgi.Cvar_Get("cg_goreDebug", "0", 0);
    cg_goreSpray     = cgi.Cvar_Get("cg_goreSpray", "1", CVAR_ARCHIVE);
    cg_gorePool      = cgi.Cvar_Get("cg_gorePool", "7", CVAR_ARCHIVE);
    cg_goreShotsPerFrame = cgi.Cvar_Get("cg_goreShotsPerFrame", "3", CVAR_ARCHIVE);
    cg_goreBloodRuns = cgi.Cvar_Get("cg_goreBloodRuns", "1", CVAR_ARCHIVE);
    cg_goreSever     = cgi.Cvar_Get("cg_goreSever", "1", CVAR_ARCHIVE);

    CG_BB_Init();
    BG_FreeAll();
    bgUnitLoaded = BG_Unit();
    Gore_SetUnits(bgUnitLoaded);
    Gore_SetSkeleton(NULL, 0); // bone rods and a skull shell (a gore skeleton mesh could go here)

    // misc/brutalgore (zz_brutalgore.pk3)
    bgFleshShader  = cgi.R_RegisterShader("brutalgore/flesh");
    bgInsideShader = cgi.R_RegisterShader("brutalgore/inside");
    bgDropShader   = cgi.R_RegisterShader("brutalgore/blooddrop");
}

void CG_BrutalGore_Clear(void)
{
    BG_FreeAll();
    CG_BB_Clear();
}

void CG_BrutalGore_Shutdown(void)
{
    BG_FreeAll();
}

/*
=================
BG_Model

A character's voxel body: read from the SKD meshes its TIKI holds and made in the pose of the
first frame of its first animation, the first time one of it is shot.
=================
*/
static int BG_MapBone(dtiki_t *tiki, skelHeaderGame_t *skel, int mesh, int bone)
{
    // as tr_model.cpp RB_SkelMesh: the first mesh's bones are the TIKI's own, the others'
    // go through their channels
    if (bone < 0 || bone >= skel->numBones) {
        return -1;
    }
    if (!mesh) {
        return bone;
    }
    return cgi.Gore_GetLocalChannel(tiki, skel->pBones[bone].channel);
}

static int BG_LoadModel(bgModel_t *m, dtiki_t *tiki, qhandle_t hModel)
{
    static float  rest[BG_MAX_BONES * 12];
    static int    parents[BG_MAX_BONES], flags[BG_MAX_BONES];
    static char   names[BG_MAX_BONES * 32];
    refEntity_t   re;
    goreSurface_t surfs[VRG_MAX_SURFS];
    int           numSurfs = 0, n, i, mesh, s;
    int           t0 = cgi.Milliseconds();
    float         cell;

    // each surface's arrays (kept until Gore_LoadMesh has made its own copies)
    struct {
        int          *tri;
        int          *wFirst;
        float        *nrm;
        goreWeight_t *wts;
    } bufs[VRG_MAX_SURFS];

    memset(&re, 0, sizeof(re));
    re.reType               = RT_MODEL;
    re.hModel               = hModel;
    re.tiki                 = tiki;
    re.entityNumber         = ENTITYNUM_NONE;
    re.scale                = 1;
    re.actionWeight         = 1;
    re.frameInfo[0].index   = 0;
    re.frameInfo[0].time    = 0;
    re.frameInfo[0].weight  = 1;
    AxisClear(re.axis);
    n = cgi.Gore_GetPose(&re, rest, BG_MAX_BONES);
    if (n <= 0) {
        return -1;
    }
    m->numBones = n;
    for (i = 0; i < n; i++) {
        const char *name = cgi.Tag_NameForNum(tiki, i);
        Q_strncpyz(names + i * 32, name ? name : "", 32);
        Q_strncpyz(m->names[i], names + i * 32, sizeof(m->names[i]));
        parents[i] = -1;
        // tags (weapon hands, the eyes) are no bones: no rods for them
        flags[i] = (!Q_stricmpn(names + i * 32, "tag", 3) || strstr(names + i * 32, " tag")) ? 1 : 0;
    }

    memset(bufs, 0, sizeof(bufs));
    for (mesh = 0; mesh < tiki->numMeshes; mesh++) {
        skelHeaderGame_t  *skel = cgi.Gore_GetSkel(tiki->mesh[mesh]);
        skelSurfaceGame_t *sf;

        if (!skel) {
            numSurfs = -1;
            break;
        }
        for (i = 0; i < skel->numBones; i++) {
            int b = BG_MapBone(tiki, skel, mesh, i), p;
            if (b < 0 || b >= n || parents[b] >= 0) {
                continue;
            }
            p = BG_MapBone(tiki, skel, mesh, skel->pBones[i].parent);
            if (p >= 0 && p < n && p != b) {
                parents[b] = p;
            }
        }
        sf = skel->pSurfaces;
        for (s = 0; s < skel->numSurfaces && sf; s++, sf = sf->pNext) {
            goreSurface_t *gs = &surfs[numSurfs];
            byte          *v;
            int            j, k, nw = 0;

            if (numSurfs >= VRG_MAX_SURFS) {
                numSurfs = -1;
                break;
            }
            // count the weights first
            v = (byte *)sf->pVerts;
            for (j = 0; j < sf->numVerts; j++) {
                skeletorVertex_t *sv = (skeletorVertex_t *)v;
                nw += sv->numWeights;
                v += sizeof(skeletorVertex_t) + sizeof(skeletorMorph_t) * sv->numMorphs
                   + sizeof(skelWeight_t) * sv->numWeights;
            }
            bufs[numSurfs].tri    = (int *)malloc(sizeof(int) * (sf->numTriangles * 3 + 1));
            bufs[numSurfs].wFirst = (int *)malloc(sizeof(int) * (sf->numVerts + 1));
            bufs[numSurfs].nrm    = (float *)malloc(sizeof(float) * (sf->numVerts * 3 + 1));
            bufs[numSurfs].wts    = (goreWeight_t *)malloc(sizeof(goreWeight_t) * (nw + 1));
            if (!bufs[numSurfs].tri || !bufs[numSurfs].wFirst || !bufs[numSurfs].nrm || !bufs[numSurfs].wts) {
                numSurfs = -1;
                break;
            }
            for (j = 0; j < sf->numTriangles * 3; j++) {
                bufs[numSurfs].tri[j] = sf->pTriangles[j];
            }
            nw = 0;
            v  = (byte *)sf->pVerts;
            for (j = 0; j < sf->numVerts; j++) {
                skeletorVertex_t *sv = (skeletorVertex_t *)v;
                skelWeight_t     *w =
                    (skelWeight_t *)(v + sizeof(skeletorVertex_t) + sizeof(skeletorMorph_t) * sv->numMorphs);

                bufs[numSurfs].wFirst[j] = nw;
                VectorCopy(sv->normal, bufs[numSurfs].nrm + j * 3);
                for (k = 0; k < sv->numWeights; k++, w++) {
                    goreWeight_t *gw = &bufs[numSurfs].wts[nw++];
                    gw->bone         = BG_MapBone(tiki, skel, mesh, w->boneIndex);
                    gw->weight       = w->boneWeight;
                    VectorCopy(w->offset, gw->offset);
                }
                v += sizeof(skeletorVertex_t) + sizeof(skeletorMorph_t) * sv->numMorphs
                   + sizeof(skelWeight_t) * sv->numWeights;
            }
            bufs[numSurfs].wFirst[sf->numVerts] = nw;

            gs->numVerts     = sf->numVerts;
            gs->numTriangles = sf->numTriangles;
            gs->triangles    = bufs[numSurfs].tri;
            gs->normals      = bufs[numSurfs].nrm;
            gs->weightFirst  = bufs[numSurfs].wFirst;
            gs->weights      = bufs[numSurfs].wts;
            numSurfs++;
        }
        if (numSurfs < 0) {
            break;
        }
    }

    cell = (cg_goreCell->value < 0.3f ? 0.3f : (cg_goreCell->value > 2.0f ? 2.0f : cg_goreCell->value)) * 0.0254f
         / bgUnitLoaded;
    m->gore = numSurfs > 0 ? Gore_LoadMesh(surfs, numSurfs, rest, n, parents, flags, names, cell) : 0;

    for (i = 0; i < VRG_MAX_SURFS; i++) {
        free(bufs[i].tri);
        free(bufs[i].wFirst);
        free(bufs[i].nrm);
        free(bufs[i].wts);
    }
    if (cg_goreDebug->integer) {
        cgi.Printf(
            "brutal gore: %s: %d bones, %d surfaces, %s (%d ms)\n",
            tiki->a ? tiki->a->name : "?",
            n,
            numSurfs,
            m->gore > 0 ? "ready" : "FAILED",
            cgi.Milliseconds() - t0
        );
    }
    if (m->gore <= 0) {
        m->gore = -1;
    }
    return m->gore;
}

static int BG_Model(dtiki_t *tiki, qhandle_t hModel, qboolean load)
{
    int i;

    for (i = 0; i < BG_MAX_MODELS; i++) {
        bgModel_t *m = &bgModels[i];
        if (m->tiki == tiki) {
            return i;
        }
        if (!m->tiki) {
            if (!load) {
                return -1;
            }
            m->tiki = tiki;
            BG_LoadModel(m, tiki, hModel);
            return i;
        }
    }
    return -1;
}

/*
=================
Entities
=================
*/
static bgEnt_t *BG_Ent(int entityNum)
{
    int i;

    for (i = 0; i < BG_MAX_ENTS; i++) {
        if (bgEnts[i].lastSeen && bgEnts[i].entityNum == entityNum) {
            return &bgEnts[i];
        }
    }
    return NULL;
}

static void BG_FreeEnt(bgEnt_t *e)
{
    if (e->body) {
        Gore_FreeBody(e->body);
    }
    memset(e, 0, sizeof(*e));
}

// a slot for a body seen now: a free one, else the one longest out of sight
static bgEnt_t *BG_NewEnt(int entityNum)
{
    bgEnt_t *best = NULL;
    int      i;

    for (i = 0; i < BG_MAX_ENTS; i++) {
        bgEnt_t *e = &bgEnts[i];
        if (!e->lastSeen) {
            best = e;
            break;
        }
        if (!best || e->lastSeen < best->lastSeen) {
            best = e;
        }
    }
    BG_FreeEnt(best);
    best->entityNum = entityNum;
    return best;
}

// world to the model's space (before the TIKI's scale) of a body drawn at origin with axis
static void BG_ToModel(const vec3_t origin, vec3_t axis[3], float scale, const vec3_t world, vec3_t out, qboolean isDir)
{
    vec3_t d;
    int    k;

    if (isDir) {
        VectorCopy(world, d);
    } else {
        VectorSubtract(world, origin, d);
    }
    for (k = 0; k < 3; k++) {
        out[k] = DotProduct(d, axis[k]) / (isDir ? 1.0f : scale);
    }
}

static void BG_ToWorld(const vec3_t origin, vec3_t axis[3], float scale, const vec3_t local, vec3_t out, qboolean isDir)
{
    int k;

    if (isDir) {
        VectorClear(out);
    } else {
        VectorCopy(origin, out);
    }
    for (k = 0; k < 3; k++) {
        VectorMA(out, local[k] * (isDir ? 1.0f : scale), axis[k], out);
    }
}

static qboolean BG_Pose(bgEnt_t *e)
{
    if (!e->posed) {
        if (cgi.Gore_GetPose(&e->ref, e->pose, BG_MAX_BONES) != e->numBones) {
            return qfalse;
        }
        e->posed = qtrue;
    }
    return qtrue;
}

/*
=================
Drops of blood off a body: they fall, and mark what they land on
=================
*/
static qboolean cg_bloodFX_On(void)
{
    static cvar_t *fx;
    if (!fx) {
        fx = cgi.Cvar_Get("cg_bloodFX", "1", CVAR_ARCHIVE);
    }
    return fx->integer != 0;
}

static void BG_Drop(const vec3_t pos, const vec3_t vel)
{
    bgDrop_t *d = &bgDrops[bgDropNext];

    if (cg_bloodFX_On()) {
        CG_BB_Drip(pos, vel, -1); // (cg_brutalblood.cpp: shaped stains, and runs on the walls)
        return;
    }

    bgDropNext = (bgDropNext + 1) % BG_MAX_DROPS;
    VectorCopy(pos, d->pos);
    VectorCopy(vel, d->vel);
    d->start = cg.time ? cg.time : 1;
}

static void BG_Drops(float dt)
{
    trace_t tr;
    vec3_t  end;
    int     i;

    for (i = 0; i < BG_MAX_DROPS; i++) {
        bgDrop_t *d = &bgDrops[i];
        if (!d->start) {
            continue;
        }
        if (cg.time - d->start > 4000 || cg.time < d->start) {
            d->start = 0;
            continue;
        }
        d->vel[2] -= 512 * dt; // (MoHAA's gravity)
        VectorMA(d->pos, dt, d->vel, end);
        CG_Trace(&tr, d->pos, vec3_origin, vec3_origin, end, ENTITYNUM_NONE, MASK_SOLID, qfalse, qfalse, "BrutalGore drop");
        if (tr.fraction < 1.0f && !tr.startsolid) {
            if (bgDropShader && cg_addMarks->integer) {
                CG_ImpactMarkSimple(
                    bgDropShader,
                    tr.endpos,
                    tr.plane.normal,
                    random() * 360,
                    2.5f + random() * 3.0f,
                    0.45f,
                    0.02f,
                    0.02f,
                    0.9f,
                    qfalse,
                    qfalse,
                    qtrue,
                    qfalse
                );
            }
            d->start = 0;
            continue;
        }
        VectorCopy(end, d->pos);
    }
}

/*
=================
BG_Spray

A bullet into someone throws blood on: a few drops out along its path (more for a heavier
round) and one or two back towards the shooter. They fall and mark what they land on.
=================
*/
static void BG_Spray(const vec3_t point, const vec3_t dir, int damage)
{
    vec3_t d, v;
    int    n, i;

    if (!cg_goreSpray || cg_goreSpray->integer <= 0) {
        return;
    }
    VectorNormalize2(dir, d);
    n = 3 + (damage > 0 ? damage : 30) / 25;
    if (n > 9) {
        n = 9;
    }
    for (i = 0; i < n; i++) {
        float speed = 90 + random() * 160;
        v[0]        = d[0] * speed + crandom() * 45;
        v[1]        = d[1] * speed + crandom() * 45;
        v[2]        = d[2] * speed + 40 + random() * 60;
        BG_Drop(point, v);
    }
    for (i = 0; i < 2; i++) {
        float speed = 40 + random() * 60;
        v[0]        = -d[0] * speed + crandom() * 25;
        v[1]        = -d[1] * speed + crandom() * 25;
        v[2]        = 20 + random() * 40;
        BG_Drop(point, v);
    }
}

/*
=================
BG_Pool

A wounded body lying dead bleeds into a pool under him: from a second after he falls, a
mark every 0.6 s, each a little wider, up to cg_gorePool of them (0: none).
=================
*/
static void BG_Pool(bgEnt_t *e, const refEntity_t *model)
{
    trace_t tr;
    vec3_t  start, end;
    int     max = cg_gorePool ? cg_gorePool->integer : 0;

    if (max <= 0 || !e->deadAt || e->poolSteps >= max || cg.time < e->nextPool || !bgDropShader
        || !cg_addMarks->integer) {
        return;
    }
    // under his middle: his lighting origin (the middle of his box, or where his ragdoll lies,
    // cg_ragdoll.cpp)
    VectorCopy(model->lightingOrigin, start);
    start[2] += 8;
    VectorCopy(start, end);
    end[2] -= 96;
    CG_Trace(&tr, start, vec3_origin, vec3_origin, end, e->entityNum, MASK_SOLID, qfalse, qfalse, "BrutalGore pool");
    e->nextPool = cg.time + 600;
    if (tr.fraction >= 1.0f || tr.startsolid || tr.plane.normal[2] < 0.6f) {
        return; // (nothing level under him yet: still falling, or on a slope it would run off)
    }
    e->poolSteps++;
    CG_ImpactMarkSimple(
        bgDropShader,
        tr.endpos,
        tr.plane.normal,
        random() * 360,
        6.0f + e->poolSteps * 3.5f,
        0.35f,
        0.01f,
        0.01f,
        0.85f,
        qfalse,
        qfalse,
        qtrue,
        qfalse
    );
}

/*
=================
BG_RunsFrame

Once a frame for a wounded body: its runs move on, and what drips off them falls
=================
*/
static void BG_RunsFrame(int body, const float *pose, const vec3_t origin, vec3_t axis[3], float scale)
{
    float  drips[8 * 6];
    vec3_t down, w, v;
    int    k, j, n;

    if (!body || !BG_Runs()) {
        return;
    }
    for (k = 0; k < 3; k++) {
        down[k] = -axis[k][2]; // the world's down in the model's space
    }
    if (VectorNormalize(down) < 0.01f) {
        return;
    }
    n = Gore_RunsFrame(body, pose, down, cg.time, drips, 8);
    for (j = 0; j < n; j++) {
        BG_ToWorld(origin, axis, scale, drips + j * 6, w, qfalse);
        BG_ToWorld(origin, axis, scale, drips + j * 6 + 3, v, qtrue);
        VectorScale(v, scale, v);
        BG_Drop(w, v);
    }
}

/*
=================
BG_Sever

A dead body's parts shot clean off: each falls away as itself, in the pose it had.
=================
*/
static void BG_Sever(bgEnt_t *e, const vec3_t shot)
{
    int   pieces[4], bones[4], n, i, k;
    float centres[4][3];

    if (!e->body || !cg_goreSever->integer) {
        return;
    }
    n = Gore_Sever(e->body, pieces, centres, bones, 4);
    for (i = 0; i < n; i++) {
        bgPiece_t *p = &bgPieces[bgPieceNext];
        bgPieceNext  = (bgPieceNext + 1) % BG_MAX_PIECES;
        if (p->body) {
            Gore_FreeBody(p->body);
        }
        memset(p, 0, sizeof(*p));
        p->body     = pieces[i];
        p->numBones = e->numBones;
        p->scale    = e->scale;
        memcpy(p->pose, e->pose, sizeof(float) * 12 * e->numBones);
        Gore_RestToPose(p->body, p->pose, bones[i], centres[i], p->center);
        for (k = 0; k < 3; k++) {
            VectorCopy(e->axis[k], p->axis[k]);
        }
        BG_ToWorld(e->origin, e->axis, e->scale, p->center, p->pos, qfalse);
        p->ref = e->ref;
        p->ref.entityNumber = ENTITYNUM_NONE;
        p->ref.renderfx &= ~(RF_THIRD_PERSON | RF_FIRST_PERSON | RF_DEPTHHACK);
        if (shot) {
            VectorScale(shot, 120, p->vel);
        }
        p->vel[0] += crandom() * 50;
        p->vel[1] += crandom() * 50;
        p->vel[2] += 100 + random() * 100;
        VectorSet(p->spinAxis, crandom(), crandom(), crandom());
        if (VectorNormalize(p->spinAxis) < 0.1f) {
            VectorSet(p->spinAxis, 0, 0, 1);
        }
        p->spin  = 300 + random() * 400;
        p->start = cg.time ? cg.time : 1;
        if (cg_goreDebug->integer) {
            cgi.Printf("brutal gore: %d lost a piece (bone %d)\n", e->entityNum, bones[i]);
        }
    }
}

/*
=================
CG_BrutalGore_ParseHit

CGM_BRUTAL_GORE_HIT (fgame weaputils.cpp BulletAttack): a bullet into someone.
=================
*/
static void BG_Round(int damage, float *energy, float *rIn, float *rOut)
{
    // how far it goes through flesh (metres) and how wide it cuts, by its damage (as RTCW's:
    // a pistol's 30 or so a small hole, a rifle's 100 one that goes through)
    float dmg = damage > 0 ? (float)damage : 30.0f;

    if (dmg > 150) {
        dmg = 150;
    }
    *energy = 0.25f + dmg * 0.012f;
    *rIn    = 0.009f + dmg * 0.00007f;
    if (*rIn > 0.02f) {
        *rIn = 0.02f;
    }
    *rOut = *rIn * 1.8f > 0.035f ? 0.035f : *rIn * 1.8f;
}

static void BG_Shot(int entityNum, const vec3_t point, const vec3_t dir, int damage, int location)
{
    bgEnt_t   *e;
    bgModel_t *m;
    vec3_t     p, d, out;
    goreShot_t r;
    float      energy, rIn, rOut;
    int        mi;

    if (!BG_On() || !cg.snap || entityNum < 0 || entityNum >= MAX_GENTITIES || entityNum == cg.snap->ps.clientNum) {
        return;
    }
    e = BG_Ent(entityNum);
    if (!e || cg.time - e->lastSeen > 500) {
        return; // not drawn lately: nothing to take the shot into
    }
    mi = BG_Model(e->tiki, e->ref.hModel, qtrue);
    if (mi < 0 || bgModels[mi].gore <= 0) {
        return;
    }
    m           = &bgModels[mi];
    e->model    = mi;
    e->numBones = m->numBones;
    if (!BG_Pose(e)) {
        return;
    }
    if (!e->body) {
        e->body = Gore_NewBody(m->gore);
        if (!e->body) {
            // out of room: the wounded body longest out of sight gives up its wounds
            bgEnt_t *old = NULL;
            int      i;
            for (i = 0; i < BG_MAX_ENTS; i++) {
                if (bgEnts[i].body && &bgEnts[i] != e && (!old || bgEnts[i].lastSeen < old->lastSeen)) {
                    old = &bgEnts[i];
                }
            }
            if (old) {
                Gore_FreeBody(old->body);
                old->body = 0;
            }
            e->body = Gore_NewBody(m->gore);
            if (!e->body) {
                return;
            }
        }
    }
    BG_Round(damage, &energy, &rIn, &rOut);
    if (cg_bloodFX_On()) {
        CG_BB_Impact(point, dir, entityNum, damage);
        // the neck, the head or a thigh: an artery, a spurt out of the exit
        if (location == HITLOC_NECK || location == HITLOC_HEAD || location == HITLOC_R_LEG_UPPER
            || location == HITLOC_L_LEG_UPPER) {
            vec3_t d;
            VectorNormalize2(dir, d);
            d[2] += 0.2f;
            CG_BB_Spurt(point, d, 190.0f + random() * 90.0f, 4 + rand() % 3, 0.3f);
        }
    } else {
        BG_Spray(point, dir, damage);
    }
    BG_ToModel(e->origin, e->axis, e->scale, point, p, qfalse);
    VectorNormalize2(dir, d);
    BG_ToModel(e->origin, e->axis, e->scale, d, d, qtrue);
    if (!Gore_Shot(e->body, e->pose, p, d, rIn, rOut, energy, &r)) {
        if (cg_goreDebug->integer) {
            cgi.Printf("brutal gore: shot at %d missed its body\n", entityNum);
        }
        return;
    }
    if (cg_goreDebug->integer) {
        cgi.Printf(
            "brutal gore: %d shot (%d damage, location %d): %d voxels, %d bone, %.1f units deep, %s\n",
            entityNum,
            damage,
            location,
            r.cells,
            r.boneCells,
            r.length,
            r.exited ? "out the back" : "stayed in"
        );
    }
    if (BG_Runs()) {
        int kind = rIn >= 0.0135f ? 1 : 0; // a heavy round
        VectorScale(r.restDir, -1, out);
        Gore_Bleed(e->body, e->pose, r.restEntry, out, BG_RunSize(rIn, qfalse), kind, (unsigned)cg.time * 7919u + rand());
        if (r.exited) {
            Gore_Bleed(
                e->body, e->pose, r.restExit, r.restDir, BG_RunSize(rOut, qtrue), kind, (unsigned)cg.time * 104729u + rand()
            );
        }
    }
    // an exit wound sprays out of the back
    if (r.exited) {
        int k;
        BG_ToWorld(e->origin, e->axis, e->scale, r.exit, out, qfalse);
        for (k = 0; k < 3; k++) {
            vec3_t v;
            VectorScale(dir, 120 + random() * 80, v);
            v[0] += crandom() * 40;
            v[1] += crandom() * 40;
            v[2] += crandom() * 40;
            BG_Drop(out, v);
        }
    }
    if (e->dead) {
        BG_Sever(e, dir); // what's shot clean off a dead body comes off
    }
}

/*
=================
BG_QueueShot / BG_ShotQueue

A shotgun's pellets, or a blast's, come at once, and each carves its wound into the voxels: at
most cg_goreShotsPerFrame (3) of them a frame, the rest the next frames, so the frame they
arrive in doesn't stall. A hit waits at most BG_MAX_QUEUED deep; past that the oldest is lost.
=================
*/
static void BG_QueueShot(int entityNum, const vec3_t point, const vec3_t dir, int damage, int location)
{
    bgQueued_t *q;

    if (bgShotsFrame != cg.time) {
        bgShotsFrame     = cg.time;
        bgShotsThisFrame = 0;
    }
    if (!bgQueueCount && bgShotsThisFrame < (cg_goreShotsPerFrame ? cg_goreShotsPerFrame->integer : 3)) {
        bgShotsThisFrame++;
        BG_Shot(entityNum, point, dir, damage, location);
        return;
    }
    if (bgQueueCount == BG_MAX_QUEUED) {
        bgQueueHead = (bgQueueHead + 1) % BG_MAX_QUEUED;
        bgQueueCount--;
    }
    q            = &bgQueue[(bgQueueHead + bgQueueCount) % BG_MAX_QUEUED];
    q->entityNum = entityNum;
    q->damage    = damage;
    q->location  = location;
    VectorCopy(point, q->point);
    VectorCopy(dir, q->dir);
    bgQueueCount++;
}

static void BG_ShotQueue(void)
{
    int max = cg_goreShotsPerFrame ? cg_goreShotsPerFrame->integer : 3;

    if (bgShotsFrame != cg.time) {
        bgShotsFrame     = cg.time;
        bgShotsThisFrame = 0;
    }
    while (bgQueueCount > 0 && bgShotsThisFrame < max) {
        bgQueued_t q = bgQueue[bgQueueHead];
        bgQueueHead  = (bgQueueHead + 1) % BG_MAX_QUEUED;
        bgQueueCount--;
        bgShotsThisFrame++;
        BG_Shot(q.entityNum, q.point, q.dir, q.damage, q.location);
    }
}

/*
=================
CG_BrutalGore_Explosion

A blast (CG_MakeExplosionEffect) wounds the bodies near it: no bullet message comes for them,
so a bazooka kill left no blood. Fragments from the centre into each one drawn lately within
the radius, more and heavier the nearer he is. kind as CG_Ragdoll_ExplosionEffect's.
=================
*/
void CG_BrutalGore_Explosion(const vec3_t origin, int kind)
{
    static const float radius[4] = {256.0f, 300.0f, 380.0f, 380.0f};
    int                i, k;

    if (!BG_On() || !cg.snap) {
        return;
    }
    if (kind < 0 || kind > 3) {
        kind = 0;
    }
    for (i = 0; i < BG_MAX_ENTS; i++) {
        bgEnt_t *e = &bgEnts[i];
        vec3_t   mid, target, dir, point;
        float    dist, near;
        int      n, damage;

        if (!e->lastSeen || cg.time - e->lastSeen > 300 || e->entityNum == cg.snap->ps.clientNum) {
            continue;
        }
        VectorCopy(e->origin, mid);
        mid[2] += 40;
        dist = Distance(mid, origin);
        if (dist > radius[kind]) {
            continue;
        }
        near   = 1.0f - dist / radius[kind];
        n      = 2 + (int)(near * 6);
        damage = 40 + (int)(near * 110);
        for (k = 0; k < n; k++) {
            target[0] = e->origin[0] + crandom() * 10;
            target[1] = e->origin[1] + crandom() * 10;
            target[2] = e->origin[2] + 8 + random() * 60;
            VectorSubtract(target, origin, dir);
            if (VectorNormalize(dir) < 1) {
                VectorSet(dir, 0, 0, 1);
            }
            VectorMA(target, -4, dir, point); // (at him: the carve starts outside on its own, Gore_Shot)
            BG_QueueShot(e->entityNum, point, dir, damage, -1);
        }
    }
}

void CG_BrutalGore_ParseHit(void)
{
    vec3_t point, dir;
    int    entityNum, location, damage;

    entityNum = cgi.MSG_ReadShort();
    point[0]  = cgi.MSG_ReadFloat();
    point[1]  = cgi.MSG_ReadFloat();
    point[2]  = cgi.MSG_ReadFloat();
    dir[0]    = cgi.MSG_ReadFloat();
    dir[1]    = cgi.MSG_ReadFloat();
    dir[2]    = cgi.MSG_ReadFloat();
    location  = cgi.MSG_ReadByte() - 1;
    damage    = cgi.MSG_ReadShort();
    cgi.MSG_ReadByte(); // means of death

    BG_QueueShot(entityNum, point, dir, damage, location);

    // Brutally MoHAA: the same bullet pushes the body, alive (HitReact stagger) or dead (ragdoll)
    CG_Ragdoll_BulletHit(entityNum, point, dir, damage);
}

/*
=================
CG_BrutalGore_Body

A character about to be drawn (cg_modelanim.c CG_ModelAnim, the pose final): remembered for
the shots that come, and when it's wounded, drawn with its holes, its flesh and its blood.
=================
*/
static void BG_AddCopy(const refEntity_t *body, int parent, qhandle_t shader, int mode)
{
    refEntity_t c = *body;

    c.customShader = shader;
    c.customSkin   = 0;
    c.renderfx &= ~RF_CUSTOMSHADERPASS;
    c.goreMode = mode;
    cgi.R_AddRefEntityToScene(&c, parent);
}

void CG_BrutalGore_Body(centity_t *cent, refEntity_t *model, int parent)
{
    int                 num  = cent->currentState.number;
    qboolean            dead = (cent->currentState.eFlags & EF_DEAD) != 0;
    const vrGoreDraw_t *d;
    bgEnt_t            *e;
    int                 k;

    model->goreDraw  = NULL;
    model->goreMode  = GORE_DRAW_NONE;
    model->goreBones = NULL;
    if (!BG_On() || !cg.snap || !model->tiki || !model->tiki->a || !model->tiki->a->bIsCharacter || num == cg.snap->ps.clientNum
        || (model->renderfx & (RF_FIRST_PERSON | RF_DEPTHHACK))) {
        return;
    }
    if (bgUnitLoaded != BG_Unit()) {
        CG_BrutalGore_Init(); // cg_goreUnit changed: the models are made again
    }
    e = BG_Ent(num);
    // someone new in that entity (another character, back to life, long gone): a clean body
    if (e && (e->tiki != model->tiki || (e->dead && !dead) || cg.time - e->lastSeen > 30000)) {
        BG_FreeEnt(e);
        e = NULL;
    }
    if (!e) {
        e       = BG_NewEnt(num);
        e->tiki = model->tiki;
    }
    e->lastSeen = cg.time ? cg.time : 1;
    e->ref      = *model;
    e->parent   = parent;
    e->posed    = qfalse;
    e->scale    = model->tiki->load_scale * (model->scale > 0 ? model->scale : 1.0f);
    VectorCopy(model->origin, e->origin);
    for (k = 0; k < 3; k++) {
        VectorCopy(model->axis[k], e->axis[k]);
    }

    // it just died: what was shot through falls off (once; a blast's wounds can come a frame or
    // two after he died, so for a moment after that too)
    if (dead && e->body && !e->severed && (!e->dead || cg.time - e->deadAt < 1500) && BG_Pose(e)) {
        BG_Sever(e, NULL);
        e->severed = qtrue;
    }
    if (dead && !e->dead) {
        e->deadAt    = cg.time ? cg.time : 1;
        e->poolSteps = 0;
        e->nextPool  = cg.time + 1000;
        e->severed   = qfalse;
    } else if (!dead) {
        e->deadAt = 0;
    }
    e->dead = dead;
    if (dead && e->body) {
        BG_Pool(e, model);
    }

    if (!e->body || !BG_Pose(e)) {
        return;
    }
    BG_RunsFrame(e->body, e->pose, e->origin, e->axis, e->scale);
    d = Gore_Draw(e->body, e->pose, bgWhite, bgNone, bgUp);
    if (!d) {
        return;
    }
    model->goreDraw = d;
    model->goreMode = GORE_DRAW_SKIN;

    // the wound walls (and the blood running down him), then the inside of his skin wherever
    // the holes show more than the walls cover
    if (d->numFleshIndexes > 0 && bgFleshShader) {
        BG_AddCopy(model, parent, bgFleshShader, GORE_DRAW_FLESH);
    }
    if (bgInsideShader) {
        BG_AddCopy(model, parent, bgInsideShader, GORE_DRAW_SKIN);
    }
}

/*
=================
CG_BrutalGore_AddFrame

Every frame, after the entities: the parts shot off, falling, bouncing and lying where they
land, and the drops of blood in the air.
=================
*/
void CG_BrutalGore_AddFrame(void)
{
    vec3_t  mins = {-2, -2, -2}, maxs = {2, 2, 2}, end, dir;
    trace_t tr;
    float   dt = cg.frametime * 0.001f;
    int     i, k;

    CG_BB_Frame(); // the blood in the air, its stains and the runs down the walls
    if (!BG_On()) {
        return;
    }
    if (dt > 0.1f) {
        dt = 0.1f;
    }
    if (dt < 0) {
        dt = 0;
    }
    Gore_NewFrame();
    BG_ShotQueue();
    BG_Drops(dt);

    for (i = 0; i < BG_MAX_PIECES; i++) {
        bgPiece_t          *p = &bgPieces[i];
        const vrGoreDraw_t *d;

        if (!p->start) {
            continue;
        }
        if (cg.time - p->start > BG_PIECE_LIFE || cg.time < p->start) {
            Gore_FreeBody(p->body);
            memset(p, 0, sizeof(*p));
            continue;
        }
        if (!p->resting && dt > 0) {
            p->vel[2] -= 512 * dt;
            VectorMA(p->pos, dt, p->vel, end);
            CG_Trace(&tr, p->pos, mins, maxs, end, ENTITYNUM_NONE, MASK_SOLID, qfalse, qfalse, "BrutalGore piece");
            VectorCopy(tr.endpos, p->pos);
            if (tr.fraction < 1) {
                float into = DotProduct(p->vel, tr.plane.normal);
                VectorMA(p->vel, -1.6f * into, tr.plane.normal, p->vel);
                VectorScale(p->vel, 0.4f, p->vel);
                p->spin *= 0.4f;
                if (into < -40 && bgDropShader && cg_addMarks->integer) {
                    CG_ImpactMarkSimple(
                        bgDropShader,
                        tr.endpos,
                        tr.plane.normal,
                        random() * 360,
                        4 + random() * 3,
                        0.45f,
                        0.02f,
                        0.02f,
                        0.9f,
                        qfalse,
                        qfalse,
                        qtrue,
                        qfalse
                    );
                }
                if (tr.plane.normal[2] > 0.7f && VectorLength(p->vel) < 40) {
                    p->resting = qtrue;
                    p->spin    = 0;
                }
            }
            if (p->spin > 0) {
                for (k = 0; k < 3; k++) {
                    RotatePointAroundVector(dir, p->spinAxis, p->axis[k], p->spin * dt);
                    VectorCopy(dir, p->axis[k]);
                }
            }
        }
        if (cg.time - p->start < 3000 && cg.time >= p->nextDrip) {
            vec3_t v = {crandom() * 20, crandom() * 20, -20};
            BG_Drop(p->pos, v);
            p->nextDrip = cg.time + 150 + rand() % 200;
        }

        // the model's origin, from where its middle is
        VectorCopy(p->pos, p->ref.origin);
        for (k = 0; k < 3; k++) {
            VectorMA(p->ref.origin, -p->center[k] * p->scale, p->axis[k], p->ref.origin);
            VectorCopy(p->axis[k], p->ref.axis[k]);
        }
        VectorCopy(p->ref.origin, p->ref.oldorigin);
        VectorCopy(p->pos, p->ref.lightingOrigin);
        p->ref.renderfx |= RF_LIGHTING_ORIGIN;

        d = Gore_Draw(p->body, p->pose, bgWhite, bgNone, bgUp);
        if (!d) {
            continue;
        }
        p->ref.goreDraw  = d;
        p->ref.goreMode  = GORE_DRAW_SKIN;
        p->ref.goreBones = p->pose;
        cgi.R_AddRefEntityToScene(&p->ref, ENTITYNUM_NONE);
        if (d->numFleshIndexes > 0 && bgFleshShader) {
            BG_AddCopy(&p->ref, ENTITYNUM_NONE, bgFleshShader, GORE_DRAW_FLESH);
        }
        if (bgInsideShader) {
            BG_AddCopy(&p->ref, ENTITYNUM_NONE, bgInsideShader, GORE_DRAW_SKIN);
        }
    }
}

/*
=================
CG_BrutalGore_Test_f

"goretest [n]" (test aid): n rifle shots from the eye along the view, into whatever character
they meet first, as if the server had sent them.
=================
*/
void CG_BrutalGore_Test_f(void)
{
    vec3_t  start, end, dir;
    trace_t tr;
    int     n = cgi.Argc() > 1 ? atoi(cgi.Argv(1)) : 1, i;

    if (n < 1) {
        n = 1;
    }
    VectorCopy(cg.refdef.vieworg, start);
    VectorCopy(cg.refdef.viewaxis[0], dir);
    VectorMA(start, 4096, dir, end);
    CG_Trace(&tr, start, vec3_origin, vec3_origin, end, cg.snap->ps.clientNum, MASK_SHOT, qfalse, qtrue, "goretest");
    if (tr.entityNum < 0 || tr.entityNum >= ENTITYNUM_WORLD) {
        cgi.Printf("goretest: no one there\n");
        return;
    }
    for (i = 0; i < n; i++) {
        BG_Shot(tr.entityNum, tr.endpos, dir, 100, -1);
    }
}
