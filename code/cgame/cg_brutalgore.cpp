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
#include "cg_brutalguts.h"
#include "cg_ragdoll.h"
#include "../hitreact/hitreact.h"
#include "../tiki/tiki_shared.h"

#include <string.h>
#include <stdlib.h>
#include <chrono>

#define BG_MAX_BONES        128
#define BG_MAX_MODELS       160             // (those of one shape share cg_gore.cpp's: bgModel_t sameAs)
#define BG_MAX_ENTS         64
#define BG_MAX_WOUNDED      48              // cg_gore.cpp's MAX_BODIES: bodies and pieces
#define BG_MAX_PIECES       12
#define BG_PIECE_LIFE       30000
#define BG_MAX_DROPS        256
#define BG_MAX_QUEUED       96              // bullet hits waiting for their frame (BG_ShotQueue)
#define BG_MAX_BLASTS       3
#define BG_MAX_WOUNDS       8               // wounds that keep bleeding, a body
#define BG_PUMP_MS          5000            // a fresh wound pumps this long, then seeps
#define BG_SEEP_MS          12000           // and stops
#define BG_PUMP_HARD_MS     14000           // (one the story gave him)
#define BG_SEEP_HARD_MS     40000
#define BG_PUMP_RANGE       2000            // further from the eye than this: no blood from his wounds
#define BG_PUMPS_A_FRAME    6               // wounds pumping at once (the rest seep: a shotgun's eight)

static cvar_t *cg_gore;             // 0: none of this
static cvar_t *cg_goreBlastLimbs; // a blast close enough also takes limbs off, beside the wounds it tears
static cvar_t *cg_goreGuts;         // organs and guts come out of the dead who are torn open (0: they stay in)
static cvar_t *cg_goreBlastRibs;    // a blast right at his chest breaks ribs away (0: never bone)
static cvar_t *cg_gorePlayer;       // the player's own body is wounded too (0: never)
static cvar_t *cg_goreUnit;         // a model unit in metres (MoHAA's characters are made in centimetres)
static cvar_t *cg_goreCell;         // voxel size, inches
static cvar_t *cg_goreDebug;
static cvar_t *cg_goreBloodRuns;
static cvar_t *cg_goreSever;
static cvar_t *cg_goreSpray;        // blood thrown off each bullet hit (0: none)
static cvar_t *cg_gorePool;         // marks in the pool under a wounded corpse (0: none)
static cvar_t *cg_goreShotsPerFrame; // wounds carved in one frame; the rest wait for the next
static cvar_t *cg_goreSkeleton;     // the gore skeleton's bones inside the bodies (0: rods)

static qhandle_t bgFleshShader, bgInsideShader, bgDropShader, bgSoakShader;
static qhandle_t bgXRayShader, bgXRayBackShader, bgXRayBoneShader; // the kill cam's (cg_xray.cpp)
static cvar_t   *cg_goreSlowLog;    // slow frames, and what they were spent on, into brutalgore_slow.txt
static float     bgUnitLoaded;      // the unit the models were made in (a change starts afresh)
static int       bgSkelLoads;       // how many times the skeleton and organs were read (BG_HaveTissues looks again)
static cvar_t   *cg_goreTissue;     // Z-Anatomy's muscles and vessels (Gore_Tissues)

typedef struct {
    dtiki_t *tiki;
    int      gore;                  // cg_gore.cpp's model, -1 when it can't be had, 0 being made (job)
    int      job;                   // Gore_LoadMeshBegin
    unsigned shape;                 // his meshes and skeleton: two of the same are one to cg_gore.cpp
    int      sameAs;                // the bgModels index + 1 that has it (0: it has its own)
    byte     hat[MAX_MODEL_SURFACES]; // the surfaces worn on the head
    int      numBones;
    char     names[BG_MAX_BONES][32];
    int      parents[BG_MAX_BONES];
    float    capR[BG_MAX_BONES];    // the capsule from this bone's parent to it, its radius (0: none)
    int      head, neck;            // (the head is a capsule of its own, on from the neck)
} bgModel_t;

typedef struct {
    vec3_t    restPoint, restHint;  // where it is and which way out of him (the rest pose)
    int       bone, born;
    float     rate;
    qboolean  artery;               // the neck, the head, a thigh, or where the round came out
    qboolean  dead;                 // made after he died: no heart to pump it, it only seeps
    qboolean  hard;                 // shot by the story (BG_HIT_SCRIPT): it runs long, dead or not
    bbWound_t pump;
} bgWound_t;

typedef struct {
    int    entityNum, damage, location, calibre;
    vec3_t point, dir;
    int    bone;                    // >= 0: point and dir kept on this bone (local), not the world
    int    since;                   // cg.time it began to wait for his voxel body to be made (0: it doesn't)
} bgQueued_t;

typedef struct {
    int         entityNum;
    int         lastSeen;           // cg.time it was last drawn (0: a free slot)
    dtiki_t    *tiki;
    int         model;              // bgModels index
    int         body;               // cg_gore.cpp body once it has a wound, 0 before
    qboolean    dead;
    int         deadAt;             // cg.time he was first seen dead (0: alive)
    qboolean    warCrime;           // the player has been charged for shooting him once already
    int         lastVessels;        // the last round's vessels and bones (BG_VesselsOn): its wound jets if an artery
    int         organsHit;          // BG_ORG_*: all that has been shot in him
    int         poolSteps, nextPool; // the pool under him: marks laid, when the next one grows it
    qboolean    severed;            // what was shot through has fallen off (once, after he died)
    qboolean    severDue;           // shot this frame: look once for what fell off (BG_SeverDue)
    vec3_t      severDir;
    refEntity_t ref;                // as it was last drawn
    int         parent;
    vec3_t      origin, axis[3];
    float       scale;              // tiki load scale times the entity's
    int         numBones;
    qboolean    posed;              // pose worked out for ref
    int         numWounds, nextWound;
    int         hardUntil;          // wounds made till then are the story's (bgWound_t hard)
    int         openedBody;         // the medic's patient: the body his belly was opened in (BG_Patient)
    int         openedNext, openedLeft;
    int         nextLand;           // blood landing on him starts a run no more often than this
    int         blastTime;          // the last blast that hurt him, how far he was from it, how hard it hit (0 to 1)
    float       blastDist, blastPower;
    qboolean    blastDirect;        // the rocket itself hit him, and killed him: his trunk goes (Gore_BlowTrunk)
    int         blastLimbs, blastHigh; // the limbs the last blast takes off (bits: bgCuts), and which of them high up
    int         blasts;             // how many have torn him: no more flesh off after BG_MAX_BLASTS
    int         edgeLeft, edgeNext; // blood still to be started from the edges of what a blast tore (BG_Edges)
    float       viewDist;           // from the eye, as last drawn (BG_Detail)
    int         detail;
    bgQueued_t  held[BG_MAX_WOUNDS]; // one of ours, alive: what has hit him, for if he dies of it (BG_Hold)
    int         numHeld;
    qboolean    heldBlast;
    struct {
        int  due;                   // since then (0: none)
        int  a, b, seg;
        float t;
    }           tears[4], tearing;  // taken in two by a lift, still to be cut; the one being cut (BG_TearDue)
    int         openDue;            // killed by the story's guns: his front still to be torn open, since then (BG_OpenDue)
    int         cutKind;            // being torn open on the other thread (BG_CUT_*, BG_CutsDone)
    vec3_t      cutDir;
    int         blastDue;           // its wounds still to be made: 1 the flesh, 2 the limbs (one body a frame)
    vec3_t      blastOrigin;
    bgWound_t   wounds[BG_MAX_WOUNDS];
    float       pose[BG_MAX_BONES * 12];
    struct {
        int   time, bone, calibre;
        float rest[3], dir[3];  // where it went in, in the rest pose by bone, and its way (the world's)
    } recent[8];                // the player's last rounds into him (the gun kill cam's, CG_BrutalGore_RecentHits)
    int         numRecent;
    float       realEnergy;         // the kill cam's round into him, as a real one (BG_RealRoundOn), and where it hit
    vec3_t      realAt;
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
    int         detail;
    int         ragEnt, ragSeg;     // half of a man a lift took in two: his ragdoll still moves it (0: it flies)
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



static bgQueued_t bgQueue[BG_MAX_QUEUED];
static int        bgQueueHead, bgQueueCount;
static int        bgShotsFrame, bgShotsThisFrame;

static const float bgWhite[3] = {255, 255, 255}, bgNone[3] = {0, 0, 0}, bgUp[3] = {0, 0, 1};

static qboolean BG_On(void)
{
    return cg_gore && cg_gore->integer && cgs.gametype == GT_SINGLE_PLAYER;
}

// the player himself: his body as he sees it, looking down (cg_playerbody.cpp), or from behind
static qboolean BG_IsPlayer(int entityNum)
{
    return cg.snap && entityNum == cg.snap->ps.clientNum ? qtrue : qfalse;
}

static qboolean BG_PlayerOn(void)
{
    return cg_gorePlayer && cg_gorePlayer->integer ? qtrue : qfalse;
}

static float  bgPlayerWhole[BG_MAX_BONES * 12]; // his pose with his head and arms where they are
static vec3_t bgPlayerShift;                    // from where the server has him to where he's drawn
static int    bgPlayerBones;                    // 0: seen from behind, his pose is the whole one
static int    bgPlayerHealth;

// while it lasts his pose is the whole one: what hits him, hits him there
struct bgWhole_t {
    bgEnt_t *e;
    float    drawn[BG_MAX_BONES * 12];
    bgWhole_t(bgEnt_t *ent) : e(NULL)
    {
        if (BG_IsPlayer(ent->entityNum) && bgPlayerBones && ent->posed && bgPlayerBones == ent->numBones) {
            e = ent;
            memcpy(drawn, e->pose, sizeof(float) * 12 * bgPlayerBones);
            memcpy(e->pose, bgPlayerWhole, sizeof(float) * 12 * bgPlayerBones);
        }
    }
    ~bgWhole_t()
    {
        if (e) {
            memcpy(e->pose, drawn, sizeof(float) * 12 * bgPlayerBones);
        }
    }
};

// is this bone of his folded away (his head, his arms): nothing to bleed from there
static qboolean BG_Folded(const bgEnt_t *e, int bone)
{
    const float *m = e->pose + bone * 12;
    int          k;

    if (bone < 0 || bone >= e->numBones || !BG_IsPlayer(e->entityNum) || !bgPlayerBones) {
        return qfalse;
    }
    for (k = 0; k < 9; k++) {
        if (m[k]) {
            return qfalse;
        }
    }
    return qtrue;
}

static float BG_Unit(void)
{
    float u = cg_goreUnit ? cg_goreUnit->value : 0.01f;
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
        Gore_RunsSettings((1.0f / lastUnit) / 70.0f, 40, 1.0f);
    }
    return qtrue;
}

// how big a wound is in TTWVR's measure (2.4 a normal bullet's)
static float BG_RunSize(int calibre, qboolean exit)
{
    return 2.4f * (calibre == BG_CALIBRE_HEAVY ? 1.4f : calibre == BG_CALIBRE_PELLET ? 0.7f : 1.0f) * (exit ? 1.15f : 1.0f);
}

/*
=================
CG_BrutalGore_Init / Clear / Shutdown
=================
*/
static void BG_FreeAll(void)
{
    Gore_Shutdown();
    CG_Guts_Clear();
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
    // (new names: cg_goreUnit 0.02 and cg_goreCell 0.6 are saved in players' configs, and wrong:
    // the men are modelled in centimetres, so they were taken for giants and the holes were half size)
    cg_goreUnit      = cgi.Cvar_Get("cg_goreMetres", "0.01", 0);
    cg_goreCell      = cgi.Cvar_Get("cg_goreVoxel", "0.4", CVAR_ARCHIVE);
    cg_goreDebug     = cgi.Cvar_Get("cg_goreDebug", "0", 0);
    cg_gorePlayer    = cgi.Cvar_Get("cg_gorePlayer", "1", CVAR_ARCHIVE);
    cg_goreSpray     = cgi.Cvar_Get("cg_goreSpray", "1", CVAR_ARCHIVE);
    cg_gorePool      = cgi.Cvar_Get("cg_gorePool", "7", CVAR_ARCHIVE);
    cg_goreShotsPerFrame = cgi.Cvar_Get("cg_goreShotsPerFrame", "3", CVAR_ARCHIVE);
    cg_goreSkeleton      = cgi.Cvar_Get("cg_goreSkeleton", "1", CVAR_ARCHIVE | CVAR_LATCH);
    cg_goreBloodRuns = cgi.Cvar_Get("cg_goreBloodRuns", "1", CVAR_ARCHIVE);
    cg_goreSever     = cgi.Cvar_Get("cg_goreSever", "1", CVAR_ARCHIVE);
    cg_goreGuts      = cgi.Cvar_Get("cg_goreGuts", "1", CVAR_ARCHIVE);
    cg_goreBlastRibs = cgi.Cvar_Get("cg_goreBlastRibs", "1", CVAR_ARCHIVE);
    cg_goreBlastLimbs = cgi.Cvar_Get("cg_goreBlastLimbs", "1", CVAR_ARCHIVE);
    // Z-Anatomy's muscles and big vessels in the bodies: torn where a round goes, named in the kill cam
    cg_goreTissue = cgi.Cvar_Get("cg_goreTissue", "1", CVAR_ARCHIVE);
    Gore_Tissues(cg_goreTissue->integer);

    CG_BB_Init();
    BG_FreeAll();
    bgUnitLoaded = BG_Unit();
    Gore_SetUnits(bgUnitLoaded);
    Gore_Async(cgi.Cvar_Get("cg_goreThread", "1", CVAR_ARCHIVE)->integer); // (0: every wound worked out in the frame it is made)
    // the bones inside: the gore skeleton (models/vr_gore/skeleton.obj, a whole skeleton bone by
    // bone, skull and jaw included), or without it bone rods and a skull shell
    Gore_SetSkeleton(NULL, 0);
    if (cg_goreSkeleton->integer) {
        // (Z-Anatomy's, cg_goreAnatomy 1; 0: the Brutally RealRTCW VR skeleton and the old organs)
        const qboolean za = cgi.Cvar_Get("cg_goreAnatomy", "1", CVAR_ARCHIVE | CVAR_LATCH)->integer != 0;
        void *buf = NULL;
        long  len = za ? cgi.FS_ReadFile("models/brutalgore/za_skeleton.obj", &buf, qtrue) : 0;
        qboolean zaIn = len > 0 && buf;
        if (!zaIn) {
            if (buf) {
                cgi.FS_FreeFile(buf);
            }
            buf = NULL;
            len = cgi.FS_ReadFile("models/vr_gore/skeleton.obj", &buf, qtrue);
        }
        if (len > 0 && buf) {
            int n = Gore_SetSkeleton((const char *)buf, (int)len);
            if (cg_goreDebug->integer) {
                cgi.Printf("brutal gore: skeleton: %d bones (%s)\n", n, zaIn ? "Z-Anatomy" : "the old one");
            }
        }
        if (buf) {
            cgi.FS_FreeFile(buf);
        }
        // and the organs round them (zz_brutalgore.pk3)
        buf = NULL;
        len = cgi.Cvar_Get("cg_goreOrgans", "1", CVAR_ARCHIVE | CVAR_LATCH)->integer
                ? cgi.FS_ReadFile(zaIn ? "models/brutalgore/za_organs.obj" : "models/brutalgore/organs.obj", &buf, qtrue)
                : 0;
        if (len > 0 && buf) {
            int n = Gore_SetOrgans((const char *)buf, (int)len);
            bgSkelLoads++;
            if (cg_goreDebug->integer) {
                cgi.Printf("brutal gore: %d organs\n", n);
            }
        }
        if (buf) {
            cgi.FS_FreeFile(buf);
        }
        // and the dogs' own, a dog's
        buf = NULL;
        len = cgi.FS_ReadFile("models/brutalgore/dog.obj", &buf, qtrue);
        if (len > 0 && buf) {
            int n = Gore_SetDog((const char *)buf, (int)len);
            if (cg_goreDebug->integer) {
                cgi.Printf("brutal gore: the dogs: %d bones and organs\n", n);
            }
        }
        if (buf) {
            cgi.FS_FreeFile(buf);
        }
    }
    // a round that goes through a skull leaves a hole in it (0: the skull is always whole)
    Gore_SkullOpens(cgi.Cvar_Get("cg_goreSkullOpens", "1", CVAR_ARCHIVE)->integer);

    // misc/brutalgore (zz_brutalgore.pk3)
    bgFleshShader  = cgi.R_RegisterShader("brutalgore/flesh");
    bgXRayShader     = cgi.R_RegisterShader("brutalgore/xray");
    bgXRayBackShader = cgi.R_RegisterShader("brutalgore/xrayback");
    bgXRayBoneShader = cgi.R_RegisterShader("brutalgore/xraybone");
    bgInsideShader = cgi.R_RegisterShader("brutalgore/inside");
    bgDropShader   = cgi.R_RegisterShader("brutalgore/blooddrop");
    bgSoakShader   = cgi.R_RegisterShader("brutalgore/soak");
    cg_goreSlowLog = cgi.Cvar_Get("cg_goreSlowLog", "1", CVAR_ARCHIVE);
}

void CG_BrutalGore_Clear(void)
{
    CG_XRay_Stop();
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

/*
=================
BG_Capsules

The body as capsules round its bones, for blood in the air to land on (cg_brutalblood.cpp
CG_BB_Body): from each bone's parent to it, as thick as the parent's part of him is (world
units: OpenMoHAA's characters are about 90 tall). Fingers, toes and tags have none.
=================
*/
static float BG_PartRadius(const char *name)
{
    static const struct {
        const char *part;
        float       r;
    } parts[] = {
        {"Pelvis",   7.0f},
        {"Spine",    7.5f},
        {"Neck",     3.0f},
        {"Clavicle", 3.5f},
        {"UpperArm", 2.8f},
        {"Forearm",  2.3f},
        {"Thigh",    4.2f},
        {"Calf",     3.0f},
    };
    int i;

    for (i = 0; i < (int)(sizeof(parts) / sizeof(parts[0])); i++) {
        if (Q_stristr(name, parts[i].part)) {
            return parts[i].r;
        }
    }
    return 0;
}

static void BG_Capsules(bgModel_t *m, const int *parents, const int *flags)
{
    int i;

    m->head = m->neck = -1;
    for (i = 0; i < m->numBones; i++) {
        const char *name = m->names[i];
        int         p    = parents[i];

        m->parents[i] = p;
        m->capR[i]    = 0;
        if (Q_stristr(name, "Head") && !Q_stristr(name, "tag") && m->head < 0) {
            m->head = i;
            m->neck = p;
        }
        if (p < 0 || flags[i] || Q_stristr(name, "Finger") || Q_stristr(name, "Toe") || Q_stristr(name, "helper")) {
            continue;
        }
        m->capR[i] = BG_PartRadius(m->names[p]);
    }
}

// is this mesh something he wears or carries, not him: helmets, hats, packs, belts, pouches
static qboolean BG_IsGear(int mesh, const char *surface)
{
    static const char *const paths[] = {"/gear/", "/equipment/", "/items/", "/weapons/"};
    static const char *const names[] = {"helmet", "holster", "clips", "loadout", "pack", "pouch", "canteen", "gasmask", "officer_hat"};
    const char              *path    = cgi.Gore_GetSkelPath(mesh);
    int                      i;

    for (i = 0; path && i < (int)ARRAY_LEN(paths); i++) {
        if (Q_stristr(path, paths[i])) {
            return qtrue;
        }
    }
    for (i = 0; i < (int)ARRAY_LEN(names); i++) {
        if (Q_stristr(surface, names[i])) {
            return qtrue;
        }
    }
    return qfalse;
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
    // standing, if he knows how: the first animation by name is whatever this map's happens to be
    {
        static const char *stands[] = {"american_salute", "idle"};
        for (i = 0; i < (int)(sizeof(stands) / sizeof(stands[0])); i++) {
            int a = cgi.Anim_NumForName(tiki, stands[i]);
            if (a >= 0) {
                re.frameInfo[0].index = a;
                break;
            }
        }
    }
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
            // (a bone's parent is a channel, the skeletor's global number for a bone name: the
            // TIKI's own number for it, as the skeletor's GetBoneParent has it)
            p = skel->pBones[i].parent < 0 ? -1 : cgi.Gore_GetLocalChannel(tiki, skel->pBones[i].parent);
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
            gs->gear         = BG_IsGear(tiki->mesh[mesh], sf->name);
            if (gs->gear && nw && numSurfs < MAX_MODEL_SURFACES) {
                int onHead = 0;
                for (j = 0; j < nw; j++) {
                    int bn = bufs[numSurfs].wts[j].bone;
                    onHead += bn >= 0 && bn < n && !Q_stricmp(names + bn * 32, "Bip01 Head");
                }
                m->hat[numSurfs] = onHead * 2 > nw;
            }
            numSurfs++;
        }
        if (numSurfs < 0) {
            break;
        }
    }

    BG_Capsules(m, parents, flags);
    Gore_SpreadRest(rest, n, parents, names); // no limb against another, or the body fills into one lump

    cell = (cg_goreCell->value < 0.3f ? 0.3f : (cg_goreCell->value > 2.0f ? 2.0f : cg_goreCell->value)) * 0.0254f
         / bgUnitLoaded;
    m->gore = m->job = m->sameAs = 0;
    // a level has dozens of men who differ by their faces' pictures alone: one voxel body does for all
    // of the same meshes, instead of a twentieth of a second's work and its memory for each
    {
        unsigned h = 2166136261u;
        auto     Mix = [&h](const void *p, size_t len) {
            for (size_t c = 0; c < len; c++) {
                h = (h ^ ((const byte *)p)[c]) * 16777619u;
            }
        };
        Mix(tiki->mesh, sizeof(tiki->mesh[0]) * tiki->numMeshes);
        Mix(rest, sizeof(float) * 12 * n);
        Mix(parents, sizeof(int) * n);
        Mix(names, 32 * n);
        for (i = 0; i < numSurfs; i++) {
            Mix(&surfs[i].numVerts, sizeof(int));
            Mix(&surfs[i].numTriangles, sizeof(int));
        }
        m->shape = h;
    }
    for (i = 0; i < BG_MAX_MODELS && numSurfs > 0; i++) {
        const bgModel_t *o = &bgModels[i];
        if (o != m && o->tiki && !o->sameAs && o->shape == m->shape && o->numBones == n && (o->gore > 0 || (!o->gore && o->job > 0))) {
            m->sameAs = i + 1;
            break;
        }
    }
    if (!m->sameAs) {
        m->job = numSurfs > 0 ? Gore_LoadMeshBegin(surfs, numSurfs, rest, n, parents, flags, names, cell) : 0;
    }

    for (i = 0; i < VRG_MAX_SURFS; i++) {
        free(bufs[i].tri);
        free(bufs[i].wFirst);
        free(bufs[i].nrm);
        free(bufs[i].wts);
    }
    if (cg_goreDebug->integer > 1) {
        for (i = 0; i < n; i++) {
            cgi.Printf("brutal gore: bone %d %s parent %d capsule %.1f\n", i, m->names[i], m->parents[i], m->capR[i]);
        }
    }
    if (cg_goreDebug->integer) {
        cgi.Printf(
            "brutal gore: %s: %d bones, %d surfaces, %s (%d ms)\n",
            tiki->a ? tiki->a->name : "?",
            n,
            numSurfs,
            m->sameAs ? "as another" : m->job > 0 ? "being made" : "FAILED",
            cgi.Milliseconds() - t0
        );
    }
    if (m->job <= 0 && !m->sameAs) {
        m->gore = -1;
    }
    return m->gore;
}

static void BG_ModelDone(bgModel_t *m, qboolean wait)
{
    bgModel_t *own = m->sameAs ? &bgModels[m->sameAs - 1] : m;

    if (!own->gore && own->job) {
        own->gore = Gore_LoadDone(own->job, wait);
    }
    m->gore = own->gore;
}

// load: 0 only if it is there, 1 begin it (ready some frames on), 2 now (the game waits for it: a
// fifteenth of a second, and for all those begun before it. Only what can't be put off)
static int BG_Model(dtiki_t *tiki, qhandle_t hModel, int load)
{
    int i;

    for (i = 0; i < BG_MAX_MODELS; i++) {
        bgModel_t *m = &bgModels[i];
        if (m->tiki == tiki) {
            if (!m->gore) {
                BG_ModelDone(m, load == 2 ? qtrue : qfalse);
            }
            return i;
        }
        if (!m->tiki) {
            if (!load) {
                return -1;
            }
            m->tiki = tiki;
            BG_LoadModel(m, tiki, hModel);
            if (!m->gore && load == 2) {
                BG_ModelDone(m, qtrue);
            }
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
        CG_Guts_Free(e->body);
        Gore_FreeBody(e->body);
    }
    memset(e, 0, sizeof(*e));
}

// a man treated by the player's medic (fgame g_cure.cpp, "cureheal"): every wound gone, a clean body again
void CG_BrutalGore_Heal(int entityNum)
{
    bgEnt_t *e = BG_Ent(entityNum);

    if (e) {
        BG_FreeEnt(e);
    }
}

// the medical menu's figure of him: his model as last drawn
qboolean CG_BrutalGore_Figure(int entityNum, refEntity_t *out)
{
    bgEnt_t *e = BG_Ent(entityNum);

    if (!e || !e->tiki || !e->ref.tiki || cg.time - e->lastSeen > 3000) {
        return qfalse;
    }
    *out = e->ref;
    return qtrue;
}

// the man who gave up is a stand-in, a new entity in his place (fgame HR_Surrender, "hrpose <stand-in> 2 <him>"):
// his wounds go with him onto it, the same body carved as it was. (He stood there whole)
void CG_BrutalGore_Transfer(int from, int to)
{
    bgEnt_t *f = BG_Ent(from), *t = BG_Ent(to);

    if (!f || from == to || to <= 0 || to >= MAX_GENTITIES) {
        return;
    }
    if (t && t != f) {
        BG_FreeEnt(t);
    }
    f->entityNum = to;
    f->dead      = qfalse;
    f->deadAt    = 0;
    f->lastSeen  = cg.time ? cg.time : 1;
    if (cg_goreDebug->integer) {
        cgi.Printf("brutal gore: %d's wounds go onto his stand-in %d\n", from, to);
    }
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
                    GORE_BLOOD_R * 1.2f,
                    GORE_BLOOD_G * 1.2f,
                    GORE_BLOOD_B * 1.2f,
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

    if (max <= 0 || (!e->deadAt && !e->openedBody) || e->poolSteps >= max || cg.time < e->nextPool || !bgDropShader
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
    if (CG_BB_IntoWater(start, 0.8f)) {
        e->poolSteps++;
        return; // (lying in water: it goes red round him)
    }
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
        GORE_BLOOD_R * 1.1f,
        GORE_BLOOD_G * 1.1f,
        GORE_BLOOD_B * 1.1f,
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
BG_BodyCaps

A body near blood in the air: its bones as capsules (world space), so what flies into him lands
on him.
=================
*/
static int BG_Caps(bgEnt_t *e, vec3_t a[24], vec3_t b[24], float r[24], int bone[24])
{
    bgModel_t *m;
    int        i, n = 0;

    if (e->model < 0 || e->model >= BG_MAX_MODELS || !BG_Pose(e)) {
        return 0;
    }
    m = &bgModels[e->model];
    for (i = 0; i < m->numBones && i < e->numBones && n < 24; i++) {
        int p = m->parents[i];
        if (m->capR[i] <= 0 || p < 0 || p >= e->numBones) {
            continue;
        }
        BG_ToWorld(e->origin, e->axis, e->scale, e->pose + p * 12 + 9, a[n], qfalse);
        BG_ToWorld(e->origin, e->axis, e->scale, e->pose + i * 12 + 9, b[n], qfalse);
        r[n]    = m->capR[i] * (e->scale > 0 ? e->scale / (e->tiki ? e->tiki->load_scale : 1.0f) : 1.0f);
        bone[n] = p;
        n++;
    }
    if (m->head >= 0 && m->neck >= 0 && m->head < e->numBones && m->neck < e->numBones && n < 24) {
        vec3_t up;
        BG_ToWorld(e->origin, e->axis, e->scale, e->pose + m->neck * 12 + 9, a[n], qfalse);
        BG_ToWorld(e->origin, e->axis, e->scale, e->pose + m->head * 12 + 9, b[n], qfalse);
        VectorSubtract(b[n], a[n], up);
        if (VectorNormalize(up) > 0.01f) {
            VectorCopy(b[n], a[n]);
            VectorMA(a[n], 6.0f, up, b[n]);
            r[n]    = 4.8f;
            bone[n] = m->head;
            n++;
        }
    }
    return n;
}

static void BG_BodyCaps(bgEnt_t *e)
{
    vec3_t a[24], b[24];
    float  r[24];
    int    bone[24], n = BG_Caps(e, a, b, r, bone);

    if (n) {
        CG_BB_Body(e->entityNum, n, a, b, r);
    }
}

/*
=================
BG_AddWound / BG_Pump

Each wound a round made keeps bleeding: for the first five seconds it pumps with his heartbeat
(a jet out of the neck, the head, a thigh or where the round came out; a weaker push out of the
chest or belly), then it seeps and drips until it stops, after Brutally RealRTCW VR's VRG_Drips.
=================
*/
static void BG_AddWound(bgEnt_t *e, const vec3_t restPoint, const vec3_t restHint, qboolean artery, float rate)
{
    bgWound_t *w;

    if (!cg_bloodFX_On() || !e->body) {
        return;
    }
    if (e->numWounds < BG_MAX_WOUNDS) {
        w = &e->wounds[e->numWounds++];
    } else {
        w             = &e->wounds[e->nextWound]; // (full: the oldest stops)
        e->nextWound = (e->nextWound + 1) % BG_MAX_WOUNDS;
    }
    memset(w, 0, sizeof(*w));
    VectorCopy(restPoint, w->restPoint);
    VectorCopy(restHint, w->restHint);
    VectorNormalize(w->restHint);
    w->bone       = Gore_RestBone(e->body, restPoint);
    w->born       = cg.time;
    w->rate       = rate;
    w->artery     = artery;
    w->dead       = e->dead;
    if (e->hardUntil && cg.time < e->hardUntil) {
        w->hard = w->artery = qtrue;
        w->rate = rate < 1 ? 1 : rate;
    }
    w->pump.owner = e->entityNum;
}

static void BG_Pump(bgEnt_t *e)
{
    static int pumpFrame, pumps;
    int        i, k;

    if (pumpFrame != cg.time) {
        pumpFrame = cg.time;
        pumps     = 0;
    }
    if (!e->numWounds || !e->body || !cg_bloodFX_On() || !BG_Pose(e)) {
        return;
    }
    if (Distance(e->origin, cg.refdef.vieworg) > BG_PUMP_RANGE) {
        return;
    }
    for (i = 0; i < e->numWounds; i++) {
        bgWound_t *w   = &e->wounds[i];
        int        age = cg.time - w->born;
        vec3_t     tip, p, q, wp, wq, n, down;

        const int  pumpMs = w->hard ? BG_PUMP_HARD_MS : BG_PUMP_MS, seepMs = w->hard ? BG_SEEP_HARD_MS : BG_SEEP_MS;

        if (age < 0 || age > seepMs || w->bone < 0 || BG_Folded(e, w->bone)) {
            continue;
        }
        Gore_RestToPose(e->body, e->pose, w->bone, w->restPoint, p);
        VectorAdd(w->restPoint, w->restHint, tip);
        Gore_RestToPose(e->body, e->pose, w->bone, tip, q);
        BG_ToWorld(e->origin, e->axis, e->scale, p, wp, qfalse);
        BG_ToWorld(e->origin, e->axis, e->scale, q, wq, qfalse);
        VectorSubtract(wq, wp, n);
        if (VectorNormalize(n) < 0.001f) {
            continue;
        }
        VectorSet(down, 0, 0, -1);
        VectorMA(down, -DotProduct(down, n), n, down);
        if (VectorNormalize(down) < 0.1f) {
            PerpendicularVector(down, n);
        }
        // (his own: no jets up into his eyes)
        if (age < pumpMs && (!w->dead || w->hard) && pumps < BG_PUMPS_A_FRAME && !BG_IsPlayer(e->entityNum)) {
            pumps++;
            CG_BB_Wound(
                &w->pump, wp, n, down, w->artery ? BB_ARTERY : BB_FLOW,
                (1.0f - age / (float)pumpMs) * (w->rate > 1 ? 1 : w->rate)
            );
        } else {
            CG_BB_Wound(&w->pump, wp, n, down, BB_SEEP, 0.6f * (1.0f - age / (float)seepMs));
        }
    }
    // (the oldest ones done with: their slots free)
    for (i = k = 0; i < e->numWounds; i++) {
        if (cg.time - e->wounds[i].born <= (e->wounds[i].hard ? BG_SEEP_HARD_MS : BG_SEEP_MS)) {
            e->wounds[k++] = e->wounds[i];
        }
    }
    if (k != e->numWounds) {
        e->numWounds = k;
        e->nextWound = 0;
    }
}

/*
=================
CG_BrutalGore_DropLanded

Blood that flew into someone (cg_brutalblood.cpp) lands where it hit him: a run or two of its
own down his clothes from there, after Brutally RealRTCW VR's CG_VRGore_DropLanded.
=================
*/
void CG_BrutalGore_DropLanded(int entityNum, const vec3_t point, const vec3_t normal, float amount)
{
    bgEnt_t   *e;
    bgModel_t *m;
    vec3_t     p, tip, n, rp, rtip, hint;

    if (amount < 0.2f || !BG_On() || !BG_Runs() || !cg.snap || entityNum < 0 || entityNum >= MAX_GENTITIES
        || entityNum == cg.snap->ps.clientNum) {
        return;
    }
    e = BG_Ent(entityNum);
    if (!e || cg.time - e->lastSeen > 500 || e->model < 0 || e->model >= BG_MAX_MODELS) {
        return;
    }
    m = &bgModels[e->model];
    if (m->tiki != e->tiki || m->gore <= 0 || cg.time < e->nextLand) {
        return;
    }
    e->nextLand = cg.time + 120; // (each run is the whole skin posed once: a jet's every drop would stall)
    e->numBones = m->numBones;
    if (!BG_Pose(e)) {
        return;
    }
    if (!e->body) {
        if (Gore_BodiesInUse() >= 16 || !(e->body = Gore_NewBody(m->gore))) {
            return; // (no room for one more: the blood is lost on him)
        }
    }
    BG_ToModel(e->origin, e->axis, e->scale, point, p, qfalse);
    VectorNormalize2(normal, n);
    BG_ToModel(e->origin, e->axis, e->scale, n, n, qtrue);
    VectorAdd(p, n, tip);
    if (!Gore_PoseToRest(e->body, e->pose, p, rp) || !Gore_PoseToRest(e->body, e->pose, tip, rtip)) {
        return;
    }
    VectorSubtract(rtip, rp, hint);
    Gore_Bleed(e->body, e->pose, rp, hint, 2.4f * sqrt(amount), 3, (unsigned)cg.time * 31u + rand());
}

/*
=================
BG_Sever

A dead body's parts shot clean off: each falls away as itself, in the pose it had.
=================
*/
#define BG_CUT_BLAST 1 // a blast's flesh
#define BG_CUT_LIMBS 2 // its limbs, or one shot nearly through
#define BG_CUT_OPEN  3 // his front, killed by the story's guns
#define BG_CUT_TEAR  4 // clean through, by a lift

static void BG_Parts(bgEnt_t *e, const vec3_t shot, int n, const int *pieces, const float centres[][3], const int *bones)
{
    int i, k;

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
static void BG_Round(int calibre, int damage, float *energy, float *rIn, float *rOut, qboolean *small)
{
    // how far it goes through flesh (metres; bone costs it six times that) and the hole it makes,
    // by what it is: 9 mm and .45 about a centimetre across, a rifle's no wider going in, but it
    // comes out as wide as a thumb is long. Pistols, submachine guns and shot stop at a bone and
    // stay in him; a rifle's can go right through.
    *small = qfalse;
    switch (calibre) {
    case BG_CALIBRE_PISTOL:
        *small  = qtrue;
        *energy = 0.30f;
        *rIn = *rOut = 0.0055f;
        break;
    case BG_CALIBRE_PELLET:
        *small  = qtrue;
        *energy = 0.18f;
        *rIn = *rOut = 0.0045f;
        break;
    case BG_CALIBRE_HEAVY:
        *energy = 1.5f;
        *rIn    = 0.011f;
        *rOut   = 0.028f;
        break;
    default:
        *energy = 0.50f + (damage > 120 ? 120 : damage < 0 ? 0 : damage) * 0.003f;
        *rIn    = 0.0065f;
        *rOut   = 0.0140f;
        break;
    }
}

// has he a helmet (or a cap) on: it hasn't been shot off him yet
static qboolean BG_HatOn(const bgEnt_t *e, const bgModel_t *m)
{
    int i;

    for (i = 0; i < MAX_MODEL_SURFACES; i++) {
        if (m->hat[i] && !(e->ref.surfaces[i] & MDL_SURFACE_NODRAW)) {
            return qtrue;
        }
    }
    return qfalse;
}

// blood and wounds only on a body the client has: made if he hasn't one yet
static qboolean BG_EnsureBody(bgEnt_t *e)
{
    bgEnt_t *old = NULL;
    int      i;

    if (e->body) {
        return qtrue;
    }
    // (a whole one, whatever number it gets: it can be the one the last had)
    e->openedBody = 0;
    if ((e->body = Gore_NewBody(bgModels[e->model].gore))) {
        return qtrue;
    }
    // out of room: the wounded body longest out of sight gives up its wounds, of those in sight the
    // furthest; the medic's patient last
    for (i = 0; i < BG_MAX_ENTS; i++) {
        bgEnt_t *o = &bgEnts[i];
        if (!o->body || o == e) {
            continue;
        }
        if (old) {
            const int kept = (o->openedBody ? 1 : 0) - (old->openedBody ? 1 : 0), ago = (old->lastSeen - o->lastSeen) / 500;
            if (kept > 0 || (!kept && (ago < 0 || (!ago && o->viewDist <= old->viewDist)))) {
                continue;
            }
        }
        old = o;
    }
    if (old) {
        CG_Guts_Free(old->body);
        Gore_FreeBody(old->body);
        old->body = old->openedBody = old->openedNext = 0;
    }
    e->body = Gore_NewBody(bgModels[e->model].gore);
    return e->body ? qtrue : qfalse;
}

static int   BG_AimAt(bgEnt_t *e, const vec3_t point, const vec3_t dir, vec3_t at);
static float BG_SegSeg(const vec3_t p0, const vec3_t p1, const vec3_t q0, const vec3_t q1, float *sOut);

static qboolean BG_ThroughHead(const bgEnt_t *e, const bgModel_t *m, const goreShot_t *r);

/*
=================
BG_Organs

g_organDamage: which of his organs the round went through as he's drawn (the voxel body's
organs, organs.obj), and his neck: the server decides what that does to him (g_hitreact.cpp
HR_OrganShot), the ragdolls show it (CG_Ragdoll_Organ).
=================
*/
#define BG_ORG_BRAIN  1
#define BG_ORG_HEART  2
#define BG_ORG_LUNG_L 4
#define BG_ORG_LUNG_R 8
#define BG_ORG_LIVER  16
#define BG_ORG_NECK   32
#define BG_ORG_SPINE  64
#define BG_ORG_KIDNEY_L 128
#define BG_ORG_KIDNEY_R 256
#define BG_ORG_SPLEEN 512
#define BG_ORG_GUT    1024 // the stomach or the intestines
#define BG_ORG_BALLS  2048
#define BG_ORG_BACK   4096 // the spine in his back

static qboolean BG_OrganDamage(void)
{
    static cvar_t *g_organDamage;

    if (!g_organDamage) {
        g_organDamage = cgi.Cvar_Get("g_organDamage", "1", CVAR_ARCHIVE);
    }
    return g_organDamage->integer ? qtrue : qfalse;
}

// the organs from one point to another in him as he is posed
static int BG_KindsOnWay(bgEnt_t *e, const vec3_t from, const vec3_t to)
{
    int mask = Gore_OrgansOnPath(e->body, e->pose, from, to), kinds = 0;

    for (int n = 1; n <= 30; n++) {
        const char *nm = Gore_OrganName(n);
        if (!nm || !(mask & (1 << (n - 1)))) {
            continue;
        }
        if (!Q_stricmp(nm, "brain")) {
            kinds |= BG_ORG_BRAIN;
        } else if (!Q_stricmp(nm, "heart")) {
            kinds |= BG_ORG_HEART;
        } else if (!Q_stricmp(nm, "lung_l")) {
            kinds |= BG_ORG_LUNG_L;
        } else if (!Q_stricmp(nm, "lung_r")) {
            kinds |= BG_ORG_LUNG_R;
        } else if (!Q_stricmp(nm, "liver")) {
            kinds |= BG_ORG_LIVER;
        } else if (!Q_stricmp(nm, "kidney_l")) {
            kinds |= BG_ORG_KIDNEY_L;
        } else if (!Q_stricmp(nm, "kidney_r")) {
            kinds |= BG_ORG_KIDNEY_R;
        } else if (!Q_stricmp(nm, "spleen")) {
            kinds |= BG_ORG_SPLEEN;
        } else if (Q_stristr(nm, "intestine") || !Q_stricmp(nm, "stomach") || !Q_stricmp(nm, "bladder")) {
            kinds |= BG_ORG_GUT;
        } else if (!Q_stricmp(nm, "testicles")) {
            kinds |= BG_ORG_BALLS;
        }
    }
    return kinds;
}

// from what is past his arm, or his leg, the backbone: a bone was hit, and no further from its line than it is thick
static qboolean BG_BackHit(bgEnt_t *e, bgModel_t *m, const vec3_t from, const vec3_t to)
{
    return Gore_FromSpine(e->body, e->pose, from, to, (const char *)m->names) < 2.5f ? qtrue : qfalse;
}

#define BG_NECK_THICK 2.6f // half as wide as a neck (units)
#define BG_NECK_SPINE 1.3f // ...and of it, his spine

static qboolean BG_LimbHit(int location)
{
    return location >= HITLOC_R_ARM_UPPER && location <= HITLOC_L_FOOT ? qtrue : qfalse;
}

/*
=================
What a round is about to go through (the kill cam has to know before it is shown whether he dies of it: with
g_organsOnly nobody else does), and does it kill or put him down for good (g_hitreact.cpp HR_OrganShot)
=================
*/
static int bgHeadOn; // BG_Shot: the round went on, past what it hit first, through his head
static int bgForeseen, bgForeseenEnt = -1;      // (it is what is told of it when its bullet gets there)

qboolean CG_BrutalGore_XRayFatal(int entityNum, const vec3_t point, const vec3_t dir, int location, int calibre)
{
    bgEnt_t   *e = BG_Ent(entityNum);
    vec3_t     p, d, a, b;
    bgModel_t *m;
    int        kinds;

    bgForeseenEnt = -1;
    if (!BG_OrganDamage() || !CG_BrutalGore_XRayReady(entityNum) || e->model < 0) {
        return qfalse;
    }
    m = &bgModels[e->model];
    BG_ToModel(e->origin, e->axis, e->scale, point, p, qfalse);
    VectorNormalize2(dir, d);
    BG_ToModel(e->origin, e->axis, e->scale, d, d, qtrue);
    VectorMA(p, -4, d, a);
    VectorMA(p, calibre == BG_CALIBRE_PISTOL ? 25 : 60, d, b);
    kinds = BG_KindsOnWay(e, a, b);
    if (location == HITLOC_NECK && !(kinds & BG_ORG_BRAIN)) {
        kinds |= BG_ORG_NECK;
    } else if (BG_LimbHit(location) && !(kinds & BG_ORG_BRAIN) && Gore_FromNeck(e->body, e->pose, a, b, (const char *)m->names) < BG_NECK_THICK) {
        kinds |= BG_ORG_NECK; // (through his hand, or his arm, and into his throat)
    }
    if (BG_BackHit(e, m, a, b)) {
        kinds |= BG_ORG_BACK;
    }
    bgForeseen    = kinds;
    bgForeseenEnt = entityNum;
    kinds |= e->organsHit;
    return (kinds & (BG_ORG_BRAIN | BG_ORG_HEART | BG_ORG_NECK | BG_ORG_SPINE | BG_ORG_BALLS | BG_ORG_BACK | BG_ORG_LIVER | BG_ORG_SPLEEN
                     | BG_ORG_KIDNEY_L | BG_ORG_KIDNEY_R))
                || (kinds & (BG_ORG_LUNG_L | BG_ORG_LUNG_R)) == (BG_ORG_LUNG_L | BG_ORG_LUNG_R)
             ? qtrue
             : qfalse;
}

/*
=================
The big blood vessels a round's path went through (g_hitreact.cpp's blood loss: HR_Vessels). There are no
vessels in his body to carve, so they are where anatomy puts them beside the bones: the subclavian and
axillary arteries under each collarbone, out from the root of the neck to the shoulder; the brachial artery
along the bone of the upper arm; the femoral artery down the upper two thirds of the thigh, and the popliteal
behind the knee; the smaller ones of the forearm and the calf. A path through the bone's line, or right beside
it, has gone through or torn the vessel more often than not (BG_VES_REACH: how far from the bone it runs).
=================
*/
#define BG_VES_GREAT   1  // subclavian, axillary, the vessels at the root of the neck
#define BG_VES_BRACHIAL 2 // the upper arm's artery
#define BG_VES_FEMORAL 4  // the thigh's, or the popliteal behind the knee
#define BG_VES_MINOR   8  // the forearm's or the calf's
#define BG_FRAC_FEMUR  16 // the thigh bone broken: he can't stand on that leg
#define BG_FRAC_HUMERUS 32 // the upper arm's: that arm is no use to him

static float BG_VesselNear(bgEnt_t *e, bgModel_t *m, const vec3_t a, const vec3_t b, const char *from, const char *to, float f0, float f1)
{
    return Gore_FromBone(e->body, e->pose, a, b, (const char *)m->names, from, to, f0, f1);
}

/*
=================
With Z-Anatomy's muscles and vessels in him (za_organs.obj's tissues, cg_goreAnatomy 1, cg_goreTissue 1) the vessels
are where they are, not guessed from the bones: a round tears the ones it goes through (Gore_TissuesOnPath), and
the muscles it goes through are torn too (BG_MUS_*: the server's, g_hitreact.cpp HR_Muscles).
=================
*/
#define BG_MUS_ARM_L  1  // the left arm's muscles: shoulder, chest, upper arm, forearm
#define BG_MUS_ARM_R  2
#define BG_MUS_LEG_L  4  // the left leg's: buttock, hip, thigh, calf, shin
#define BG_MUS_LEG_R  8
#define BG_MUS_TRUNK  16 // the belly's, the back's, the neck's
#define BG_MUS_BREATH 32 // the diaphragm, or the muscles between the ribs

static qboolean BG_HaveTissues(void)
{
    static int had = -1, at = -1;
    // (looked for again each time the skeleton is loaded: BG_FreeAll sets bgTissuesAt)
    if (at != bgSkelLoads) {
        at  = bgSkelLoads;
        had = 0;
        for (int n = 1; n < 256 && !had; n++) {
            had = Gore_OrganKind(n) != 0;
        }
    }
    return had && (!cg_goreTissue || cg_goreTissue->integer) ? qtrue : qfalse;
}

// the big vessels and the muscles the way from a to b goes through (in the model's units, as posed)
static int BG_TissuesOn(bgEnt_t *e, const vec3_t a, const vec3_t b, int *vessels, int *muscles)
{
    int organs[64], n;

    *vessels = *muscles = 0;
    n = Gore_TissuesOnPath(e->body, e->pose, a, b, organs, ARRAY_LEN(organs));
    for (int i = 0; i < n; i++) {
        const char *nm = Gore_OrganName(organs[i]);
        const int   left = nm && Q_stristr(nm, "_l") == nm + strlen(nm) - 2;
        if (!nm) {
            continue;
        }
        if (Gore_OrganKind(organs[i]) == 1) {
            if (!Q_stricmpn(nm, "aorta", 5) || !Q_stricmpn(nm, "vena_cava", 9) || !Q_stricmpn(nm, "carotid", 7)
                || !Q_stricmpn(nm, "jugular", 7) || !Q_stricmpn(nm, "subclavian", 10)) {
                *vessels |= BG_VES_GREAT;
            } else if (!Q_stricmpn(nm, "brachial", 8)) {
                *vessels |= BG_VES_BRACHIAL;
            } else if (!Q_stricmpn(nm, "iliac", 5) || !Q_stricmpn(nm, "femoral", 7) || !Q_stricmpn(nm, "popliteal", 9)) {
                *vessels |= BG_VES_FEMORAL;
            } else {
                *vessels |= BG_VES_MINOR;
            }
        } else if (!Q_stricmpn(nm, "deltoid", 7) || !Q_stricmpn(nm, "pectoral", 8) || !Q_stricmpn(nm, "biceps", 6)
                   || !Q_stricmpn(nm, "triceps", 7) || !Q_stricmpn(nm, "forearm", 7)) {
            *muscles |= left ? BG_MUS_ARM_L : BG_MUS_ARM_R;
        } else if (!Q_stricmpn(nm, "quadriceps", 10) || !Q_stricmpn(nm, "hamstrings", 10) || !Q_stricmpn(nm, "adductors", 9)
                   || !Q_stricmpn(nm, "gluteus", 7) || !Q_stricmpn(nm, "hip_flexors", 11) || !Q_stricmpn(nm, "calf", 4)
                   || !Q_stricmpn(nm, "shin", 4)) {
            *muscles |= left ? BG_MUS_LEG_L : BG_MUS_LEG_R;
        } else if (!Q_stricmp(nm, "diaphragm") || !Q_stricmp(nm, "intercostals")) {
            *muscles |= BG_MUS_BREATH;
        } else {
            *muscles |= BG_MUS_TRUNK;
        }
    }
    return n;
}

static int BG_VesselsNear(bgEnt_t *e, bgModel_t *m, const vec3_t a, const vec3_t b);

static int BG_VesselsOn(bgEnt_t *e, bgModel_t *m, const vec3_t a, const vec3_t b)
{
    int v, mus;

    if (!BG_HaveTissues()) {
        return BG_VesselsNear(e, m, a, b);
    }
    BG_TissuesOn(e, a, b, &v, &mus);
    return v;
}

// with no vessels in him: where anatomy puts them beside the bones
static int BG_VesselsNear(bgEnt_t *e, bgModel_t *m, const vec3_t a, const vec3_t b)
{
    static const char *side[2] = {"L", "R"};
    int                v = 0;

    for (int i = 0; i < 2; i++) {
        char ua[32], fa[32], hd[32], th[32], cf[32], ft[32];
        Com_sprintf(ua, sizeof(ua), "Bip01 %s UpperArm", side[i]);
        Com_sprintf(fa, sizeof(fa), "Bip01 %s Forearm", side[i]);
        Com_sprintf(hd, sizeof(hd), "Bip01 %s Hand", side[i]);
        Com_sprintf(th, sizeof(th), "Bip01 %s Thigh", side[i]);
        Com_sprintf(cf, sizeof(cf), "Bip01 %s Calf", side[i]);
        Com_sprintf(ft, sizeof(ft), "Bip01 %s Foot", side[i]);
        // (each reach scaled by chance: the vessel lies to one side of the bone, a near pass can miss it)
        if (BG_VesselNear(e, m, a, b, "Bip01 Neck", ua, 0.15f, 1.05f) < 1.5f * (0.6f + 0.4f * random())) {
            v |= BG_VES_GREAT;
        }
        if (BG_VesselNear(e, m, a, b, ua, fa, 0.1f, 0.95f) < 1.1f * (0.6f + 0.4f * random())) {
            v |= BG_VES_BRACHIAL;
        }
        if (BG_VesselNear(e, m, a, b, th, cf, 0.0f, 0.7f) < 1.5f * (0.6f + 0.4f * random())
            || BG_VesselNear(e, m, a, b, th, cf, 0.85f, 1.05f) < 1.2f * (0.6f + 0.4f * random())) {
            v |= BG_VES_FEMORAL;
        }
        if (BG_VesselNear(e, m, a, b, fa, hd, 0.1f, 0.9f) < 0.9f * (0.6f + 0.4f * random())
            || BG_VesselNear(e, m, a, b, cf, ft, 0.1f, 0.9f) < 1.0f * (0.6f + 0.4f * random())) {
            v |= BG_VES_MINOR;
        }
    }
    // the root of the neck, behind the top of the breastbone: the great vessels come up out of the chest there
    if (BG_VesselNear(e, m, a, b, "Bip01 Spine2", "Bip01 Neck", 0.7f, 1.2f) < 1.8f * (0.6f + 0.4f * random())) {
        v |= BG_VES_GREAT;
    }
    return v;
}

// the bone the round broke, if it broke one that matters: by the bone it went in through
static int BG_Fracture(bgModel_t *m, const goreShot_t *r)
{
    const char *n;
    if (!r || r->boneCells < 4 || r->bone < 0 || r->bone >= m->numBones) {
        return 0;
    }
    n = m->names[r->bone];
    if (Q_stristr(n, "Thigh")) {
        return BG_FRAC_FEMUR;
    }
    if (Q_stristr(n, "UpperArm")) {
        return BG_FRAC_HUMERUS;
    }
    return 0;
}

// on: the same round where it went on into another part of him (Gore_ShotOn), if it did
static void BG_Organs(int entityNum, bgEnt_t *e, bgModel_t *m, const goreShot_t *r, const goreShot_t *on, int location)
{
    int      kinds, bone;
    qboolean neck;

    if (!BG_OrganDamage()) {
        return;
    }
    kinds = BG_KindsOnWay(e, r->entry, r->exit);
    if (on) {
        kinds |= BG_KindsOnWay(e, r->entry, on->exit);
    }
    if ((r->boneCells > 0 && BG_BackHit(e, m, r->entry, r->exit)) || (on && on->boneCells > 0 && BG_BackHit(e, m, on->entry, on->exit))) {
        kinds |= BG_ORG_BACK;
    }
    if (bgHeadOn) {
        kinds |= BG_ORG_BRAIN;
    }
    if (bgForeseenEnt == entityNum) {
        kinds |= bgForeseen;
        bgForeseenEnt = -1;
    }
    // the neck: through its bone (the spine) or beside it (an artery)
    bone = Gore_NearBone(e->body, e->pose, r->entry);
    // (the server's word for it where there is one: the nearest bone to the top of his breastbone is his neck's)
    neck = location == HITLOC_NECK || (location < 0 && bone >= 0 && bone < m->numBones && Q_stristr(m->names[bone], "Neck"));
    if (!neck && !(kinds & (BG_ORG_BRAIN | BG_ORG_NECK | BG_ORG_SPINE)) && location != HITLOC_HEAD && location != HITLOC_HELMET) {
        // (or its path goes through his neck, whatever bone it met first: a round under the jaw, or one into the
        // collar, the server's word for it the head or the chest)
        float d = Gore_FromNeck(e->body, e->pose, r->entry, r->exit, (const char *)m->names);
        if (d < BG_NECK_THICK) {
            kinds |= r->boneCells > 0 && d < BG_NECK_SPINE ? BG_ORG_SPINE : BG_ORG_NECK;
        }
    }
    if (neck && !(kinds & BG_ORG_BRAIN)) {
        // (the spine only where the round went near the middle of it: one that clips the bone at the side of his
        // neck is through his arteries, not his spine)
        float d = Gore_FromNeck(e->body, e->pose, r->entry, r->exit, (const char *)m->names);
        kinds |= r->boneCells > 0 && (d < BG_NECK_SPINE || d > 50) ? BG_ORG_SPINE : BG_ORG_NECK;
    } else if (on && !(kinds & BG_ORG_BRAIN)) {
        // through his hand, or his arm, and into his throat (the server only knows of the hand)
        float d = Gore_FromNeck(e->body, e->pose, on->entry, on->exit, (const char *)m->names);
        if (d < BG_NECK_THICK) {
            kinds |= on->boneCells > 0 && d < BG_NECK_SPINE ? BG_ORG_SPINE : BG_ORG_NECK;
        }
    }
    if (cg_goreDebug->integer) {
        cgi.Printf("brutal gore: %d's organs hit: %s%s%s%s%s%s%s%s%s%s(%x)\n", entityNum,
            kinds & BG_ORG_BRAIN ? "brain " : "", kinds & BG_ORG_HEART ? "heart " : "", kinds & BG_ORG_LUNG_L ? "left lung " : "",
            kinds & BG_ORG_LUNG_R ? "right lung " : "", kinds & BG_ORG_LIVER ? "liver " : "", kinds & BG_ORG_NECK ? "neck artery " : "",
            kinds & BG_ORG_SPINE ? "neck spine " : "", kinds & (BG_ORG_KIDNEY_L | BG_ORG_KIDNEY_R) ? "kidney " : "",
            kinds & (BG_ORG_SPLEEN | BG_ORG_GUT) ? "spleen or gut " : "", kinds & BG_ORG_BACK ? "backbone " : "", kinds);
    }
    e->organsHit |= kinds;
    {
        // and the vessels, the bones it broke, and how much of him it tore through (the server's blood loss)
        int vessels = BG_VesselsOn(e, m, r->entry, r->exit) | BG_Fracture(m, r);
        int cells   = r->cells;
        if (on) {
            vessels |= BG_VesselsOn(e, m, on->entry, on->exit) | BG_Fracture(m, on);
            cells += on->cells;
        }
        if (cg_goreDebug->integer && vessels) {
            cgi.Printf("brutal gore: %d's vessels and bones: %s%s%s%s%s%s(%d voxels)\n", entityNum,
                vessels & BG_VES_GREAT ? "subclavian or root of the neck " : "", vessels & BG_VES_BRACHIAL ? "brachial artery " : "",
                vessels & BG_VES_FEMORAL ? "femoral artery " : "", vessels & BG_VES_MINOR ? "small artery " : "",
                vessels & BG_FRAC_FEMUR ? "thigh bone broken " : "", vessels & BG_FRAC_HUMERUS ? "upper arm bone broken " : "", cells);
        }
        // the muscles it tore (Z-Anatomy's, when they're in him)
        int muscles = 0, tv;
        if (BG_HaveTissues()) {
            int mus;
            BG_TissuesOn(e, r->entry, r->exit, &tv, &muscles);
            if (on) {
                BG_TissuesOn(e, on->entry, on->exit, &tv, &mus);
                muscles |= mus;
            }
            if (cg_goreDebug->integer && muscles) {
                cgi.Printf("brutal gore: %d's muscles torn: %s%s%s%s%s%s\n", entityNum, muscles & BG_MUS_ARM_L ? "left arm " : "",
                    muscles & BG_MUS_ARM_R ? "right arm " : "", muscles & BG_MUS_LEG_L ? "left leg " : "", muscles & BG_MUS_LEG_R ? "right leg " : "",
                    muscles & BG_MUS_TRUNK ? "trunk " : "", muscles & BG_MUS_BREATH ? "diaphragm or between the ribs " : "");
            }
        }
        // (said of every round, flesh alone too: the server waits for it, g_organsOnly)
        e->lastVessels = vessels;
        cgi.SendClientCommand(va("hrorgan %d %d %d %d %d", entityNum, kinds, vessels, cells, muscles));
    }
    if (kinds) {
        CG_Ragdoll_Organ(entityNum, kinds);
    }
}

// no body of his to carve it into: the server goes by his health for this one
static void BG_NotCarved(int entityNum)
{
    if (entityNum > 0 && entityNum < MAX_GENTITIES && cgs.gametype == GT_SINGLE_PLAYER && !BG_IsPlayer(entityNum)) {
        cgi.SendClientCommand(va("hrorgan %d -1", entityNum));
    }
}

static int bgShotSince; // the one from the queue has waited since then

static void BG_ShotLater(int entityNum, const vec3_t point, const vec3_t dir, int damage, int location, int calibre)
{
    bgQueued_t *q;

    if (bgQueueCount == BG_MAX_QUEUED) {
        BG_NotCarved(entityNum);
        return;
    }
    q            = &bgQueue[(bgQueueHead + bgQueueCount) % BG_MAX_QUEUED];
    q->entityNum = entityNum;
    q->damage    = damage;
    q->location  = location;
    q->calibre   = calibre;
    q->bone      = -1;
    q->since     = bgShotSince ? bgShotSince : cg.time ? cg.time : 1;
    VectorCopy(point, q->point);
    VectorCopy(dir, q->dir);
    bgQueueCount++;
}

// the kill cam's rifle round, as the real one goes (Gore_RealRound): its energy, in metres of flesh, set
// once for the shot so the kill cam's look ahead and the wound agree; 0 when it isn't one
static float bgRealEnergy;
// a look ahead only (CG_BrutalGore_XRayReach): where it would stop, nothing cut, shown or told
static qboolean   bgDry;
static goreShot_t bgDryR, bgDryR2;
static qboolean   bgDryOn, bgDryHit;

static void BG_Shot(int entityNum, const vec3_t where, const vec3_t dir, int damage, int location, int calibre)
{
    BgPerfTimer perf(BG_PERF_BALLISTICS);
    vec3_t     point;
    bgEnt_t   *e;
    bgModel_t *m;
    vec3_t     p, d, out;
    goreShot_t r, r2;
    float      energy, rIn, rOut;
    int        mi, bone, k;
    qboolean   small, on = qfalse;

    if (!BG_On() || !cg.snap || entityNum < 0 || entityNum >= MAX_GENTITIES
        || (BG_IsPlayer(entityNum) && !BG_PlayerOn())) {
        if (cg_goreDebug->integer) {
            cgi.Printf("brutal gore: shot at %d not taken (gore off or not single player)\n", entityNum);
        }
        BG_NotCarved(entityNum);
        return;
    }
    VectorCopy(where, point);
    if (BG_IsPlayer(entityNum) && bgPlayerBones) {
        VectorAdd(point, bgPlayerShift, point);
    }
    e = BG_Ent(entityNum);
    if (!e || cg.time - e->lastSeen > 500) {
        if (cg_goreDebug->integer) {
            cgi.Printf("brutal gore: shot at %d: not drawn lately\n", entityNum);
        }
        BG_NotCarved(entityNum);
        return; // not drawn lately: nothing to take the shot into
    }
    mi = BG_Model(e->tiki, e->ref.hModel, 1);
    if (!bgDry && mi >= 0 && !bgModels[mi].gore && (!bgShotSince || (cg.time >= bgShotSince && cg.time - bgShotSince < 2000))) {
        // (being made: a landing's worth of new men shot at once stopped the game for up to a third of a second)
        BG_ShotLater(entityNum, where, dir, damage, location, calibre);
        return;
    }
    if (mi < 0 || bgModels[mi].gore <= 0) {
        if (cg_goreDebug->integer) {
            cgi.Printf("brutal gore: shot at %d: no voxel body for %s\n", entityNum, e->tiki ? e->tiki->name : "?");
        }
        BG_NotCarved(entityNum);
        return;
    }
    m           = &bgModels[mi];
    e->model    = mi;
    e->numBones = m->numBones;
    if (!BG_Pose(e)) {
        if (cg_goreDebug->integer) {
            cgi.Printf("brutal gore: shot at %d: no pose\n", entityNum);
        }
        BG_NotCarved(entityNum);
        return;
    }
    if (!BG_EnsureBody(e)) {
        BG_NotCarved(entityNum);
        return;
    }
    bgWhole_t whole(e);
    BG_Round(calibre, damage, &energy, &rIn, &rOut, &small);
    if (bgRealEnergy > 0 && !small) {
        energy = bgRealEnergy;
    }
    if (bgDry) {
        // (no blood yet: it isn't there)
    } else if (cg_bloodFX_On()) {
        CG_BB_Impact(point, dir, entityNum, damage);
        // the neck, the head or a thigh: an artery, a spurt out of the exit
        // (not his own: it would be in his eyes)
        if (!BG_IsPlayer(entityNum)
            && (location == HITLOC_NECK || location == HITLOC_HEAD || location == HITLOC_R_LEG_UPPER
                || location == HITLOC_L_LEG_UPPER)) {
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
    // a small round does go through a hand, and a head with no helmet on it
    bone = Gore_NearBone(e->body, e->pose, p);
    if (small && bone >= 0 && bone < m->numBones && calibre == BG_CALIBRE_PISTOL) {
        const char *name = m->names[bone];
        if (Q_stristr(name, "Hand") || Q_stristr(name, "Finger")) {
            small = qfalse;
        } else if ((location == HITLOC_HEAD || location == HITLOC_HELMET || bone == m->head) && !BG_HatOn(e, m)) {
            small  = qfalse;
            energy = 0.8f;
            rOut   = 0.011f;
        }
    }
    k = bgDry ? Gore_ShotDry(e->body, e->pose, p, d, rIn, rOut, energy, small, &r)
        : small ? Gore_ShotSmall(e->body, e->pose, p, d, rIn, energy, &r)
              : Gore_Shot(e->body, e->pose, p, d, rIn, rOut, energy, &r);
    if (!k) {
        // (the server's point lies on his skin as it had him; a little before it, the round still finds him
        // where he is drawn now)
        vec3_t back;
        VectorNormalize2(dir, back);
        VectorMA(point, -8.0f, back, back);
        BG_ToModel(e->origin, e->axis, e->scale, back, p, qfalse);
        k = bgDry ? Gore_ShotDry(e->body, e->pose, p, d, rIn, rOut, energy, small, &r)
            : small ? Gore_ShotSmall(e->body, e->pose, p, d, rIn, energy, &r)
                  : Gore_Shot(e->body, e->pose, p, d, rIn, rOut, energy, &r);
    }
    if (!k && BG_AimAt(e, point, dir, point)) {
        // (the body drawn stands otherwise than the one the server shot at, his own, or a man far off or
        // running: into the nearest of it, so no round that hit him goes uncarved)
        BG_ToModel(e->origin, e->axis, e->scale, point, p, qfalse);
        k = bgDry ? Gore_ShotDry(e->body, e->pose, p, d, rIn, rOut, energy, small, &r)
            : small ? Gore_ShotSmall(e->body, e->pose, p, d, rIn, energy, &r)
                  : Gore_Shot(e->body, e->pose, p, d, rIn, rOut, energy, &r);
    }
    if (!k) {
        if (cg_goreDebug->integer) {
            cgi.Printf("brutal gore: shot at %d missed its body\n", entityNum);
        }
        if (!bgDry) {
            BG_NotCarved(entityNum);
        }
        return;
    }
    // through an arm or a leg and on into the rest of him, as far as such a round gets
    // (the bones of an arm are hardly in a pistol round's way, but its flesh is: it has most of its force left)
    {
        float reach = calibre == BG_CALIBRE_PISTOL ? 40.0f : calibre == BG_CALIBRE_PELLET ? 24.0f : calibre == BG_CALIBRE_HEAVY ? 100.0f : 75.0f;
        // (the real round: what it has left once out of the arm, and only if it did get out of it)
        float left = bgRealEnergy > 0 && !small ? (r.exited ? energy - r.spent : 0) : energy * (small ? 1.25f : 0.8f);
        on = left > 0.01f
               && (bgDry ? Gore_ShotOnDry(e->body, e->pose, &r, d, reach, rIn, rOut, left, small, &r2)
                         : Gore_ShotOn(e->body, e->pose, &r, d, reach, rIn, rOut, left, small, &r2))
               ? qtrue : qfalse;
    }
    if (bgDry) {
        bgDryR   = r;
        bgDryR2  = r2;
        bgDryOn  = on;
        bgDryHit = qtrue;
        return;
    }
    if (on && cg_goreDebug->integer) {
        cgi.Printf("brutal gore: %d: and on into bone %s, %d voxels, %.1f units deep\n", entityNum,
            r2.bone >= 0 && r2.bone < m->numBones ? m->names[r2.bone] : "?", r2.cells, r2.length);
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
    if (!BG_IsPlayer(entityNum) && cg.snap) {
        // the player's own round (its line runs back to his eyes): kept for the gun kill cam
        vec3_t back;
        VectorSubtract(where, cg.refdef.vieworg, back);
        if (VectorNormalize(back) > 1 && DotProduct(back, dir) > 0.99f && r.bone >= 0) {
            int slot = e->numRecent < 8 ? e->numRecent++ : 7;
            if (slot == 7 && e->numRecent == 8 && e->recent[7].time) {
                // (full: the oldest goes)
                memmove(&e->recent[0], &e->recent[1], sizeof(e->recent[0]) * 7);
            }
            e->recent[slot].time    = cg.time;
            e->recent[slot].bone    = r.bone;
            e->recent[slot].calibre = calibre & 7;
            VectorCopy(r.restEntry, e->recent[slot].rest);
            VectorNormalize2(dir, e->recent[slot].dir);
        }
    }
    if (BG_IsPlayer(entityNum)) {
        // the medical menu's: where it went in him, and where it stopped or came out (cg_cure.cpp)
        int kinds = BG_KindsOnWay(e, r.entry, r.exit) | (on ? BG_KindsOnWay(e, r2.entry, r2.exit) : 0);
        CG_HudBody_Hit(location, damage, kinds, (r.boneCells > 0 && !r.exited) || (on && r2.boneCells > 0 && !r2.exited));
        CG_Cure_PlayerShot(r.bone, r.restEntry, r.restExit, on ? r2.bone : -1, r2.restEntry, r2.restExit,
                           on ? r2.exited : r.exited, (r.boneCells > 0 && !r.exited) || (on && r2.boneCells > 0 && !r2.exited),
                           calibre, location, kinds);
    }
    // Through his hand or his arm, and on past it into his head: his head's voxels may not be his body's (it can be
    // a model of its own), so it goes by where his skull is, as he is posed, on the round's way past the arm
    bgHeadOn = 0;
    if (m->head >= 0 && !BG_ThroughHead(e, m, &r) && !(on && BG_ThroughHead(e, m, &r2))) {
        float reach = calibre == BG_CALIBRE_PISTOL ? 40.0f : calibre == BG_CALIBRE_PELLET ? 24.0f : calibre == BG_CALIBRE_HEAVY ? 100.0f : 75.0f;
        float near  = Gore_PassesBone(e->body, e->pose, r.exited ? r.exit : r.entry, d, reach, m->head);
        if (near < 4.0f) {
            bgHeadOn = 1;
            if (cg_goreDebug->integer) {
                cgi.Printf("brutal gore: %d: and on into his head (%.1f units from the middle of it)\n", entityNum, near);
            }
        }
    }
    if (!e->dead && !BG_IsPlayer(entityNum) && (bgHeadOn || BG_ThroughHead(e, m, &r) || (on && BG_ThroughHead(e, m, &r2)))) {
        cgi.SendClientCommand(va("hrhead %d", entityNum));
    }
    if (e->dead && !BG_IsPlayer(entityNum)) {
        // a man dying on the ground, still fighting it (cg_ragdollDyingFight): a round through his head or his
        // heart ends it there and then
        int k = BG_KindsOnWay(e, r.entry, r.exit) | (on ? BG_KindsOnWay(e, r2.entry, r2.exit) : 0);
        if (bgHeadOn || BG_ThroughHead(e, m, &r) || (on && BG_ThroughHead(e, m, &r2))) {
            k |= BG_ORG_BRAIN;
        }
        if (k & (BG_ORG_BRAIN | BG_ORG_HEART)) {
            if (cg_goreDebug->integer) {
                cgi.Printf("brutal gore: %d, dying, shot through the %s: still now\n", entityNum, k & BG_ORG_BRAIN ? "head" : "heart");
            }
            CG_Ragdoll_Organ(entityNum, k & (BG_ORG_BRAIN | BG_ORG_HEART));
        }
    }
    e->lastVessels = 0;
    if (!e->dead && !BG_IsPlayer(entityNum)) {
        BG_Organs(entityNum, e, m, &r, on ? &r2 : NULL, location);
    }
    bgHeadOn = 0;
    {
        // the wound keeps bleeding (a jet out of an artery, or where the round came out)
        qboolean artery = location == HITLOC_NECK || location == HITLOC_HEAD || location == HITLOC_R_LEG_UPPER
                       || location == HITLOC_L_LEG_UPPER
                       || (!e->dead && (e->lastVessels & (BG_VES_GREAT | BG_VES_BRACHIAL | BG_VES_FEMORAL)));
        VectorScale(r.restDir, -1, out);
        BG_AddWound(e, r.restEntry, out, artery, 0.6f + 0.7f * random());
        if (r.exited) {
            BG_AddWound(e, r.restExit, r.restDir, qtrue, 1.3f * (0.6f + 0.7f * random()));
        }
        if (on) {
            VectorScale(r2.restDir, -1, out);
            BG_AddWound(e, r2.restEntry, out, qfalse, 0.6f + 0.7f * random());
            if (r2.exited) {
                BG_AddWound(e, r2.restExit, r2.restDir, qtrue, 1.3f * (0.6f + 0.7f * random()));
            }
        }
    }
    if (BG_Runs()) {
        int kind = calibre == BG_CALIBRE_HEAVY ? 1 : 0;
        VectorScale(r.restDir, -1, out);
        Gore_Bleed(e->body, e->pose, r.restEntry, out, BG_RunSize(calibre, qfalse), kind, (unsigned)cg.time * 7919u + rand());
        if (r.exited) {
            Gore_Bleed(
                e->body, e->pose, r.restExit, r.restDir, BG_RunSize(calibre, qtrue), kind, (unsigned)cg.time * 104729u + rand()
            );
        }
        if (on) {
            VectorScale(r2.restDir, -1, out);
            Gore_Bleed(e->body, e->pose, r2.restEntry, out, BG_RunSize(calibre, qfalse), kind, (unsigned)cg.time * 6151u + rand());
            if (r2.exited) {
                Gore_Bleed(e->body, e->pose, r2.restExit, r2.restDir, BG_RunSize(calibre, qtrue), kind, (unsigned)cg.time * 3571u + rand());
            }
        }
    }
    // an exit wound sprays out of the back
    if (on ? r2.exited : r.exited) {
        int k;
        BG_ToWorld(e->origin, e->axis, e->scale, on ? r2.exit : r.exit, out, qfalse);
        for (k = 0; k < 3; k++) {
            vec3_t v;
            VectorScale(dir, 120 + random() * 80, v);
            v[0] += crandom() * 40;
            v[1] += crandom() * 40;
            v[2] += crandom() * 40;
            BG_Drop(out, v);
        }
    }
    // a limb shot through comes off, once he is dead (BG_SeverDue): looked for once a frame,
    // however many pellets went in
    e->severDue = qtrue;
    VectorCopy(dir, e->severDir);
}

/*
=================
BG_ThroughHead

The round went through his head as he's drawn. The server scores hits on its own copy of him, which
stands as his animation has it: reeling or falling, the head you see and shot through isn't where
the server's is, and it took the hit for his neck or shoulder. So it is told (g_hitreact.cpp hrhead).
=================
*/
static qboolean BG_ThroughHead(const bgEnt_t *e, const bgModel_t *m, const goreShot_t *r)
{
    int k;

    if (m->head < 0) {
        return qfalse;
    }
    for (k = 1; k <= 3; k++) {
        vec3_t p;
        int    i;
        for (i = 0; i < 3; i++) {
            p[i] = r->entry[i] + (r->exit[i] - r->entry[i]) * k * 0.25f;
        }
        if (Gore_NearBone(e->body, e->pose, p) == m->head) {
            return qtrue;
        }
    }
    return qfalse;
}

// the player's limb nearest a bullet's path: where to shoot from to go through the middle of it
static int BG_AimAt(bgEnt_t *e, const vec3_t point, const vec3_t dir, vec3_t at)
{
    vec3_t a[24], b[24], from, to, mid;
    float  r[24], best = 1e18f, s;
    int    bone[24], i, pick = -1, n = BG_Caps(e, a, b, r, bone);

    VectorMA(point, -40, dir, from);
    VectorMA(point, 80, dir, to);
    for (i = 0; i < n; i++) {
        float d2 = BG_SegSeg(from, to, a[i], b[i], &s);
        if (d2 < best) {
            best = d2;
            pick = i;
        }
    }
    if (pick < 0) {
        return 0;
    }
    VectorAdd(a[pick], b[pick], mid);
    VectorScale(mid, 0.5f, mid);
    VectorMA(mid, -(r[pick] + 4.0f), dir, at);
    return 1;
}

static qboolean BG_SeverDue(void)
{
    int i;

    for (i = 0; i < BG_MAX_ENTS; i++) {
        bgEnt_t *e = &bgEnts[i];
        if (!e->severDue || !e->dead || !e->body || e->cutKind || !cg_goreSever->integer) {
            continue;       // (alive, it is kept for when he dies: he can't walk about without it)
        }
        e->severDue = qfalse;
        if (Gore_HasWeakLimbs(e->body) && BG_Pose(e)
            && Gore_CutBegin(e->body, e->pose, [](int body, const float *pose, goreCut_t &cut) {
                   cut.limbs     = Gore_WeakLimbs(body);
                   cut.numPieces = Gore_Sever(body, cut.pieces, cut.centres, cut.bones, 4);
               })) {
            e->cutKind = BG_CUT_LIMBS;
            VectorCopy(e->severDir, e->cutDir);
            return qtrue; // (one body a frame)
        }
    }
    return qfalse;
}

/*
=================
BG_QueueShot / BG_ShotQueue

A shotgun's pellets, or a blast's, come at once, and each carves its wound into the voxels: at
most cg_goreShotsPerFrame (3) of them a frame, the rest the next frames, so the frame they
arrive in doesn't stall. A hit waits at most BG_MAX_QUEUED deep; past that the oldest is lost.
=================
*/
/*
A hit that waits a few frames (a shotgun's pellets) is kept on the bone nearest it, so it lands
where it hit him however he has moved since: staggered, falling, flung as a ragdoll.
*/
static int BG_ToBone(int entityNum, const vec3_t point, const vec3_t dir, vec3_t local, vec3_t localDir)
{
    bgEnt_t   *e = BG_Ent(entityNum);
    bgModel_t *m;
    vec3_t     p, d, rel;
    float      best = 1e9f;
    int        i, k, bone = -1;

    if (!e || cg.time - e->lastSeen > 500 || BG_IsPlayer(entityNum)) { // (himself: BG_Shot puts it where he is)
        return -1;
    }
    if ((i = BG_Model(e->tiki, e->ref.hModel, 1)) < 0 || bgModels[i].gore <= 0) {
        return -1;
    }
    e->model    = i;
    m           = &bgModels[e->model];
    e->numBones = m->numBones;
    if (!BG_Pose(e)) {
        return -1;
    }
    BG_ToModel(e->origin, e->axis, e->scale, point, p, qfalse);
    BG_ToModel(e->origin, e->axis, e->scale, dir, d, qtrue);
    for (i = 0; i < e->numBones; i++) {
        float dd;
        if (m->capR[i] <= 0 && i != m->head) {
            continue;
        }
        VectorSubtract(p, e->pose + i * 12 + 9, rel);
        dd = DotProduct(rel, rel);
        if (dd < best) {
            best = dd;
            bone = i;
        }
    }
    if (bone < 0) {
        return -1;
    }
    // into the bone's frame (its rotation's rows: p = m p' + t)
    {
        const float *b = e->pose + bone * 12;
        VectorSubtract(p, b + 9, rel);
        for (k = 0; k < 3; k++) {
            local[k]    = b[0 * 3 + k] * rel[0] + b[1 * 3 + k] * rel[1] + b[2 * 3 + k] * rel[2];
            localDir[k] = b[0 * 3 + k] * d[0] + b[1 * 3 + k] * d[1] + b[2 * 3 + k] * d[2];
        }
    }
    return bone;
}

static qboolean BG_FromBone(int entityNum, int bone, const vec3_t local, const vec3_t localDir, vec3_t point, vec3_t dir)
{
    bgEnt_t     *e = BG_Ent(entityNum);
    const float *b;
    vec3_t       p, d;
    int          k;

    if (!e || cg.time - e->lastSeen > 500 || bone >= e->numBones || !BG_Pose(e)) {
        return qfalse;
    }
    b = e->pose + bone * 12;
    for (k = 0; k < 3; k++) {
        p[k] = b[k * 3 + 0] * local[0] + b[k * 3 + 1] * local[1] + b[k * 3 + 2] * local[2] + b[9 + k];
        d[k] = b[k * 3 + 0] * localDir[0] + b[k * 3 + 1] * localDir[1] + b[k * 3 + 2] * localDir[2];
    }
    BG_ToWorld(e->origin, e->axis, e->scale, p, point, qfalse);
    BG_ToWorld(e->origin, e->axis, e->scale, d, dir, qtrue);
    VectorNormalize(dir);
    return qtrue;
}

static void BG_QueueShot(int entityNum, const vec3_t point, const vec3_t dir, int damage, int location, int calibre)
{
    bgQueued_t *q;

    if (bgShotsFrame != cg.time) {
        bgShotsFrame     = cg.time;
        bgShotsThisFrame = 0;
    }
    if (!bgQueueCount && bgShotsThisFrame < (cg_goreShotsPerFrame ? cg_goreShotsPerFrame->integer : 3)) {
        bgShotsThisFrame++;
        BG_Shot(entityNum, point, dir, damage, location, calibre);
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
    q->calibre   = calibre;
    q->since     = 0;
    q->bone      = BG_ToBone(entityNum, point, dir, q->point, q->dir);
    if (q->bone < 0) {
        VectorCopy(point, q->point);
        VectorCopy(dir, q->dir);
    }
    bgQueueCount++;
}

/*
=================
BG_Hold / BG_Release

One of ours who is alive isn't cut open: the story needs many of them, whatever hits them, and
they walked on with half a face. He bleeds from it, and what hit him is remembered on the bone it
hit: if he does die, of this or later or because the script says so, it is all there on him then.
=================
*/
static void BG_Hold(int entityNum, const vec3_t point, const vec3_t dir, int damage, int location, int calibre)
{
    bgEnt_t   *e = BG_Ent(entityNum);
    bgQueued_t q;

    if (!e) {
        return;
    }
    if (cg_bloodFX_On()) {
        CG_BB_Impact(point, dir, entityNum, damage);
    } else {
        BG_Spray(point, dir, damage);
    }
    memset(&q, 0, sizeof(q));
    q.entityNum = entityNum;
    q.damage    = damage;
    q.location  = location;
    q.calibre   = calibre;
    q.bone      = BG_ToBone(entityNum, point, dir, q.point, q.dir);
    if (q.bone < 0) {
        return;
    }
    if (e->numHeld == BG_MAX_WOUNDS) {
        memmove(&e->held[0], &e->held[1], sizeof(e->held[0]) * (BG_MAX_WOUNDS - 1));
        e->numHeld--;
    }
    e->held[e->numHeld++] = q;
}

static void BG_Release(bgEnt_t *e)
{
    int i;

    for (i = 0; i < e->numHeld && bgQueueCount < BG_MAX_QUEUED; i++) {
        bgQueue[(bgQueueHead + bgQueueCount) % BG_MAX_QUEUED] = e->held[i];
        bgQueueCount++;
    }
    e->numHeld = 0;
    if (e->heldBlast) {
        e->heldBlast = qfalse;
        if (!e->blastDue) {
            e->blastTime = cg.time ? cg.time : 1;
            e->blastDue  = 1;
        }
    }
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
        bgShotSince = q.since;
        if (q.bone >= 0) {
            vec3_t point, dir;
            if (!BG_FromBone(q.entityNum, q.bone, q.point, q.dir, point, dir)) {
                continue;
            }
            BG_Shot(q.entityNum, point, dir, q.damage, q.location, q.calibre);
        } else {
            BG_Shot(q.entityNum, q.point, q.dir, q.damage, q.location, q.calibre);
        }
    }
    bgShotSince = 0;
}

/*
=================
Blasts

CGM_BRUTAL_GORE_BLAST (fgame weaputils.cpp RadiusDamage): the server tells of each blast that does
damage, and of each one it hurt. The flesh is torn off him round the one place it
caught him, down to the bones, which stay; if it killed him a limb by that place goes too, cut
through the body itself; and his ragdoll is thrown (cg_ragdoll.cpp). One body a frame.
=================
*/
static int BG_BoneIndex(const bgModel_t *m, const char *name)
{
    int i;

    for (i = 0; i < m->numBones; i++) {
        if (Q_stristr(m->names[i], name) && !Q_stristr(m->names[i], "tag")) {
            return i;
        }
    }
    return -1;
}

static const struct {
    const char *high[2], *low[2];
    float       tHigh, tLow, radius; // (metres)
} bgCuts[4] = {
    {{"L UpperArm", "L Forearm"}, {"L Forearm", "L Hand"}, 0.35f, 0.35f, 0.10f},
    {{"R UpperArm", "R Forearm"}, {"R Forearm", "R Hand"}, 0.35f, 0.35f, 0.10f},
    {{"L Thigh", "L Calf"},       {"L Calf", "L Foot"},    0.45f, 0.3f,  0.15f},
    {{"R Thigh", "R Calf"},       {"R Calf", "R Foot"},    0.45f, 0.3f,  0.15f},
};

/*
=================
BG_PickLimbs

Which limbs a blast takes off him if he's dead of it: those right by where it caught him (at, in his
pose), through the part it caught. One hit square in the belly by a small one keeps them all.
=================
*/
static void BG_PickLimbs(bgEnt_t *e, const vec3_t at)
{
    const bgModel_t *m = &bgModels[e->model];
    float            dist[4], reach = (0.22f + 0.33f * e->blastPower) / bgUnitLoaded;
    int              k, want;

    e->blastLimbs = e->blastHigh = 0;
    for (k = 0; k < 4; k++) {
        int seg;
        dist[k] = 1e9f;
        for (seg = 0; seg < 2; seg++) {
            const char *const *pair = seg ? bgCuts[k].high : bgCuts[k].low;
            int                a    = BG_BoneIndex(m, pair[0]), b = BG_BoneIndex(m, pair[1]);
            vec3_t             p, d, to;
            float              t, len2;
            if (a < 0 || b < 0) {
                continue;
            }
            VectorCopy(e->pose + a * 12 + 9, p);
            VectorSubtract(e->pose + b * 12 + 9, p, d);
            VectorSubtract(at, p, to);
            len2 = DotProduct(d, d);
            t    = len2 > 0 ? DotProduct(to, d) / len2 : 0;
            t    = t < 0 ? 0 : t > 1 ? 1 : t;
            VectorMA(p, t, d, p);
            t = Distance(p, at);
            if (t < dist[k]) {
                dist[k] = t;
                if (seg) {
                    e->blastHigh |= 1 << k;
                } else {
                    e->blastHigh &= ~(1 << k);
                }
            }
        }
        if (random() < e->blastPower - 0.7f) {
            e->blastHigh |= 1 << k;
        }
    }
    want = 1 + (random() < (e->blastPower - 0.6f) * 1.5f);
    for (; want > 0; want--) {
        int best = -1;
        for (k = 0; k < 4; k++) {
            if (!(e->blastLimbs & (1 << k)) && dist[k] < reach && (best < 0 || dist[k] < dist[best])) {
                best = k;
            }
        }
        if (best >= 0) {
            e->blastLimbs |= 1 << best;
        }
    }
}

static void BG_Limbs(bgEnt_t *e)
{
    bgModel_t *m = &bgModels[e->model];
    vec3_t     d;
    int        k, cut = 0;

    struct { int a, b; float t, radius; } chop[4];
    for (k = 0; k < 4; k++) {
        const qboolean     high = (e->blastHigh & (1 << k)) != 0;
        const char *const *pair = high ? bgCuts[k].high : bgCuts[k].low;
        int                a, b;
        if (!(e->blastLimbs & (1 << k))) {
            continue;
        }
        a = BG_BoneIndex(m, pair[0]);
        b = BG_BoneIndex(m, pair[1]);
        if (a >= 0 && b >= 0) {
            chop[cut].a        = a;
            chop[cut].b        = b;
            chop[cut].t        = high ? bgCuts[k].tHigh : bgCuts[k].tLow;
            chop[cut++].radius = bgCuts[k].radius / bgUnitLoaded;
        }
    }
    e->blastLimbs = 0;
    if (cg_goreDebug->integer) {
        cgi.Printf("brutal gore: %d killed by a blast %.0f away: %d limbs off\n", e->entityNum, e->blastDist, cut);
    }
    if (cut) {
        VectorSubtract(e->origin, e->blastOrigin, d);
        d[2] += 20;
        VectorNormalize(d);
        VectorScale(d, 1.5f + 1.5f * e->blastPower, d);
        if (Gore_CutBegin(e->body, e->pose, [chop, cut](int body, const float *pose, goreCut_t &c) {
                for (int i = 0; i < cut; i++) {
                    c.limbs += Gore_Chop(body, chop[i].a, chop[i].b, chop[i].t, chop[i].radius) > 0;
                }
                if (c.limbs) {
                    c.numPieces = Gore_Sever(body, c.pieces, c.centres, c.bones, 4);
                }
            })) {
            e->cutKind = BG_CUT_LIMBS;
            VectorCopy(d, e->cutDir);
        }
    }
}

static void BG_BlastDue(void)
{
    int i;

    for (i = 0; i < BG_MAX_ENTS; i++) {
        bgEnt_t *e = &bgEnts[i];
        int      mi, k, cells;
        vec3_t   from, dir, at;

        if (!e->blastDue || e->cutKind) {
            continue;
        }
        if (cg.time - e->blastTime > 3000 || cg.time < e->blastTime) {
            e->blastDue = 0;
            continue;
        }
        if (cg.time - e->lastSeen > 300) {
            continue;
        }
        mi = BG_Model(e->tiki, e->ref.hModel, 1);
        if (mi < 0 || bgModels[mi].gore < 0) {
            e->blastDue = 0;
            continue;
        }
        if (!bgModels[mi].gore) {
            continue; // (being made: in a moment)
        }
        e->model    = mi;
        e->numBones = bgModels[mi].numBones;
        if (!BG_Pose(e) || !BG_EnsureBody(e)) {
            e->blastDue = 0;
            continue;
        }
        if ((e->blastDue & 1) && e->blastDirect && cg_goreSever->integer) {
            // the rocket itself: his trunk is gone, his head, arms and legs thrown off it
            vec3_t         d;
            const unsigned seed = (unsigned)rand();
            e->blastDue  = 0;
            e->blastDirect = qfalse;
            e->blasts++;
            VectorSubtract(e->origin, e->blastOrigin, d);
            d[2] += 30;
            VectorNormalize(d);
            VectorScale(d, 3.0f, d);
            if (Gore_CutBegin(e->body, e->pose, [seed](int body, const float *pose, goreCut_t &c) {
                    c.cells = Gore_BlowTrunk(body, pose, seed);
                    if (c.cells) {
                        c.numPieces = Gore_Sever(body, c.pieces, c.centres, c.bones, 6);
                    }
                })) {
                e->cutKind = BG_CUT_LIMBS;
                VectorCopy(d, e->cutDir);
                if (cg_goreDebug->integer) {
                    cgi.Printf("brutal gore: %d hit by the rocket itself: his trunk blown apart\n", e->entityNum);
                }
                if (cg_bloodFX_On()) {
                    vec3_t at, dir;
                    VectorCopy(e->origin, at);
                    at[2] += 40;
                    for (k = 0; k < 10; k++) {
                        VectorSet(dir, crandom(), crandom(), 0.3f + random());
                        VectorNormalize(dir);
                        CG_BB_Impact(at, dir, e->entityNum, 80);
                    }
                }
            }
            return;
        }
        if (e->blastDue & 1) {
            bgWhole_t whole(e);
            e->blastDue &= ~1;
            // (from the ground it can come from right under him: seen from a little above it)
            VectorCopy(e->blastOrigin, at);
            at[2] += 16;
            BG_ToModel(e->origin, e->axis, e->scale, at, from, qfalse);
            e->blasts++;
            {
                // (only one that kills him, and from close by: further off his ribs hold)
                // (one who lives through it loses less: half his flesh torn off, and him fighting on, was a lie)
                const float    power = e->blastPower, depth = e->dead || (e->blastDue & 2) ? 0.010f + 0.045f * power : 0.006f + 0.022f * power;
                const bool     ribs  = cg_goreBlastRibs->integer && (e->blastDue & 2) && power > 0.6f;
                const unsigned seed = (unsigned)rand(), seed2 = (unsigned)rand();
                const float    at0 = from[0], at1 = from[1], at2 = from[2];
                if (Gore_CutBegin(e->body, e->pose, [=](int body, const float *pose, goreCut_t &cut) {
                        const float o[3] = {at0, at1, at2};
                        VectorCopy(o, cut.at);
                        cut.cells = Gore_BlastAt(body, pose, o, depth, seed, cut.at);
                        if (ribs) {
                            cut.ribs = Gore_BreakRibs(body, pose, cut.at, 0.055f + 0.07f * (power - 0.6f), seed2);
                        }
                    })) {
                    e->cutKind = BG_CUT_BLAST;
                }
            }
            return;
        }
        if (!e->dead) {
            continue; // (the limbs, once he's seen to be dead)
        }
        e->blastDue = 0;
        if (cg_goreSever->integer && cg_goreBlastLimbs->integer) {
            BG_Limbs(e);
        }
        return;
    }
}

static void BG_Blasted(bgEnt_t *e, const vec3_t origin, float power, qboolean killed)
{
    vec3_t mid;

    // (an explosion that hurts every frame: once)
    if (e->blastTime && cg.time >= e->blastTime && cg.time - e->blastTime < 600 && !killed) {
        return;
    }
    if (BG_IsPlayer(e->entityNum) && e->blasts >= BG_MAX_BLASTS) {
        return; // (he lives through many: until he is patched up, no more off him than this)
    }
    if (e->dead && (e->blasts >= BG_MAX_BLASTS || (e->blastTime && cg.time >= e->blastTime && cg.time - e->blastTime < 600))) {
        return; // (barrels going off one after another: the dead were cut up again by each)
    }
    VectorCopy(e->origin, mid);
    mid[2] += 40;
    e->blastTime  = cg.time ? cg.time : 1;
    e->blastDist  = Distance(mid, origin);
    e->blastPower = power < 0 ? 0 : power > 1 ? 1 : power;
    e->blastDue   = killed ? 3 : 1;
    VectorCopy(origin, e->blastOrigin);
}

static void BG_Blast(int entityNum, const vec3_t origin, float radius, int damage, int killed);

// what a rocket's blast does waits while the kill cam still shows it on its way
#define BG_MAX_HELD_BLASTS 48
static struct {
    int    entityNum, damage, killed;
    vec3_t origin;
    float  radius;
} bgHeldBlasts[BG_MAX_HELD_BLASTS];
static int bgNumHeldBlasts;

void CG_BrutalGore_BlastsHeld(qboolean forget)
{
    int i, n = bgNumHeldBlasts;

    bgNumHeldBlasts = 0;
    for (i = 0; i < n && !forget; i++) {
        BG_Blast(bgHeldBlasts[i].entityNum, bgHeldBlasts[i].origin, bgHeldBlasts[i].radius, bgHeldBlasts[i].damage, bgHeldBlasts[i].killed);
    }
}

void CG_BrutalGore_ParseBlast(void)
{
    vec3_t origin, start;
    float  radius;
    int    entityNum, damage, killed, flags, rocket = ENTITYNUM_NONE, model = 0;

    entityNum = cgi.MSG_ReadShort();
    origin[0] = cgi.MSG_ReadFloat();
    origin[1] = cgi.MSG_ReadFloat();
    origin[2] = cgi.MSG_ReadFloat();
    radius    = cgi.MSG_ReadFloat();
    damage    = cgi.MSG_ReadShort();
    flags     = cgi.MSG_ReadByte();
    killed    = flags & 3;
    VectorCopy(origin, start);
    if (flags & BG_BLAST_DIRECT) {
        rocket   = cgi.MSG_ReadShort();
        model    = cgi.MSG_ReadShort();
        start[0] = cgi.MSG_ReadFloat();
        start[1] = cgi.MSG_ReadFloat();
        start[2] = cgi.MSG_ReadFloat();
    }

    if (cg_goreDebug && cg_goreDebug->integer) {
        cgi.Printf("brutal gore: blast message: %d, %d damage, radius %.0f%s%s\n", entityNum, damage, radius,
            killed ? ", killed" : "", flags & BG_BLAST_DIRECT ? ", hit by the rocket itself" : "");
    }
    if (killed == 1 && (flags & (BG_BLAST_CAM | BG_BLAST_CAM_GRENADE))) {
        // the player's doing: the kill cam
        if (!(flags & BG_BLAST_DIRECT) || !CG_XRay_Rocket(entityNum, start, origin, rocket, model)) {
            CG_XRay_Blast(entityNum, origin, damage, flags & BG_BLAST_CAM ? qfalse : qtrue,
                flags & BG_BLAST_DIRECT ? Distance(start, origin) : 0);
        }
    }
    if (flags & BG_BLAST_DIRECT) {
        killed |= 4; // (BG_Blast: the rocket itself hit this one)
    }
    if (CG_XRay_RocketFlies() && bgNumHeldBlasts < BG_MAX_HELD_BLASTS) {
        bgHeldBlasts[bgNumHeldBlasts].entityNum = entityNum;
        bgHeldBlasts[bgNumHeldBlasts].damage    = damage;
        bgHeldBlasts[bgNumHeldBlasts].killed    = killed;
        bgHeldBlasts[bgNumHeldBlasts].radius    = radius;
        VectorCopy(origin, bgHeldBlasts[bgNumHeldBlasts].origin);
        bgNumHeldBlasts++;
        return;
    }
    BG_Blast(entityNum, origin, radius, damage, killed);
}

static void BG_Blast(int entityNum, const vec3_t origin, float radius, int damage, int killed)
{
    float speed;
    int   i;

    // the throw: 15 to 23 metres a second right by it, less further off
    speed  = 600.0f + (damage > 150 ? 150 : damage) * 2.0f;
    radius = (radius < 200 ? 200 : radius > 450 ? 450 : radius) * 1.3f;

    if (entityNum != ENTITYNUM_NONE) {
        bgEnt_t *e;
        CG_Ragdoll_Blasted(entityNum, origin, radius, speed);
        // (not the player's own body: grenades and shells don't tear him; what's left in him is the
        // medical menu's, fgame g_cure.cpp)
        if (BG_On() && cg.snap && !BG_IsPlayer(entityNum) && (e = BG_Ent(entityNum)) != NULL
            && cg.time - e->lastSeen <= 1000) {
            if (killed & 2) {
                // one of ours, and he lives: kept for if he doesn't (BG_Hold)
                if (!e->heldBlast || cg.time - e->blastTime > 600) {
                    vec3_t at, dir;
                    e->heldBlast  = qtrue;
                    e->blastTime  = cg.time ? cg.time : 1;
                    e->blastPower = damage / 250.0f > 1 ? 1 : damage / 250.0f;
                    VectorCopy(origin, e->blastOrigin);
                    VectorCopy(e->origin, at);
                    at[2] += 45;
                    VectorSubtract(at, origin, dir);
                    VectorNormalize(dir);
                    if (cg_bloodFX_On()) {
                        CG_BB_Impact(at, dir, entityNum, 40);
                    }
                }
                return;
            }
            {
                qboolean direct = (killed & 4) && (killed & 3) == 1;
                killed &= 3;
                BG_Blasted(e, origin, killed ? 0.45f + damage / 200.0f : damage / 250.0f, killed ? qtrue : qfalse);
                e->blastDirect = direct;
            }
        }
        return;
    }

    // the blast itself: the bodies lying about, which take no damage on the server
    {
        static int    lastTime;
        static vec3_t lastAt;
        if (lastTime && cg.time >= lastTime && cg.time - lastTime < 400 && Distance(lastAt, origin) < 8) {
            return;
        }
        lastTime = cg.time ? cg.time : 1;
        VectorCopy(origin, lastAt);
    }
    CG_Ragdoll_Explosion(origin, radius, speed * CG_Physics_UnitsPerInch());
    if (!BG_On() || !cg.snap) {
        return;
    }
    for (i = 0; i < BG_MAX_ENTS; i++) {
        bgEnt_t *e = &bgEnts[i];
        float    dist;
        if (!e->lastSeen || !e->dead || cg.time - e->lastSeen > 300 || BG_IsPlayer(e->entityNum)) {
            continue;
        }
        dist = Distance(e->ref.lightingOrigin, origin); // (where his ragdoll lies, not where he died)
        if (dist < radius * 0.45f) {
            BG_Blasted(e, origin, 1.1f - dist / (radius * 0.45f), dist < 150 ? qtrue : qfalse);
        }
    }
}

// a test: a round into himself from in front, as an enemy's would come ("goretestme <location> <calibre> <damage>";
// cheats only)
void CG_BrutalGore_TestMe_f(void)
{
    vec3_t fwd, point, dir;
    int    loc = atoi(cgi.Argv(1)), cal = atoi(cgi.Argv(2)), dmg = atoi(cgi.Argv(3));
    float  z;

    if (!cg.snap || !cg_cheats || !cg_cheats->integer) {
        cgi.Printf("goretestme needs cheats\n");
        return;
    }
    vec3_t ang = {0, cg.snap->ps.viewangles[1], 0};
    AngleVectors(ang, fwd, NULL, NULL);
    z = loc == HITLOC_HEAD || loc == HITLOC_HELMET ? 62 : loc == HITLOC_NECK ? 56 : loc == HITLOC_TORSO_UPPER ? 48
      : loc == HITLOC_TORSO_MID ? 40 : loc == HITLOC_TORSO_LOWER || loc == HITLOC_PELVIS ? 34 : loc >= HITLOC_R_LEG_UPPER ? 22 : 44;
    VectorMA(cg.snap->ps.origin, 10, fwd, point);
    point[2] += z;
    VectorScale(fwd, -1, dir);
    BG_Shot(cg.snap->ps.clientNum, point, dir, dmg ? dmg : 30, loc, cal ? cal : BG_CALIBRE_RIFLE);
}

static void BG_AddCopy(const refEntity_t *body, int parent, qhandle_t shader, int mode);

// the plain words for an organ or a bone, and how grave a round through it is
static const char *BG_PlainOrgan(const char *nm, int *grave)
{
    static const struct {
        const char *name, *says;
        int         grave;
    } organs[] = {
        {"brain", "BRAIN", 3}, {"heart", "HEART", 3}, {"lung_l", "LEFT LUNG", 2}, {"lung_r", "RIGHT LUNG", 2},
        {"liver", "LIVER", 2}, {"spleen", "SPLEEN", 2}, {"kidney_l", "LEFT KIDNEY", 2}, {"kidney_r", "RIGHT KIDNEY", 2},
        {"stomach", "STOMACH", 1}, {"bladder", "BLADDER", 1}, {"testicles", "TESTICLES", 1},
    };
    for (int i = 0; i < (int)ARRAY_LEN(organs); i++) {
        if (!Q_stricmp(nm, organs[i].name)) {
            *grave = organs[i].grave;
            return organs[i].says;
        }
    }
    if (Q_stristr(nm, "intestine")) {
        *grave = 1;
        return Q_stristr(nm, "large") ? "LARGE INTESTINE" : "SMALL INTESTINE";
    }
    if (!Q_stricmpn(nm, "eye", 3)) {
        *grave = 3;
        return "EYE";
    }
    {
        // Z-Anatomy's vessels and muscles ("femoral_l", "quadriceps_r", "aorta")
        static const struct {
            const char *name, *says;
            int         grave;
        } tissues[] = {
            {"aorta", "AORTA", 3},
            {"vena_cava", "VENA CAVA", 3},
            {"carotid", "CAROTID ARTERY", 3},
            {"jugular", "JUGULAR VEIN", 2},
            {"subclavian", "SUBCLAVIAN ARTERY", 2},
            {"brachial", "BRACHIAL ARTERY", 2},
            {"forearm_vessels", "FOREARM ARTERIES", 1},
            {"iliac", "ILIAC ARTERY", 2},
            {"femoral", "FEMORAL ARTERY", 2},
            {"popliteal", "POPLITEAL ARTERY", 2},
            {"shin_vessels", "TIBIAL ARTERIES", 1},
            {"deltoid", "SHOULDER MUSCLES", 0},
            {"pectoral", "PECTORAL MUSCLE", 0},
            {"biceps", "BICEPS", 0},
            {"triceps", "TRICEPS", 0},
            {"forearm_muscles", "FOREARM MUSCLES", 0},
            {"quadriceps", "QUADRICEPS", 1},
            {"hamstrings", "HAMSTRINGS", 1},
            {"adductors", "ADDUCTORS", 0},
            {"gluteus", "GLUTEAL MUSCLES", 0},
            {"hip_flexors", "PSOAS", 1},
            {"calf", "CALF MUSCLES", 0},
            {"shin_muscles", "SHIN MUSCLES", 0},
            {"abdominals", "ABDOMINAL MUSCLES", 0},
            {"back_muscles", "BACK MUSCLES", 0},
            {"neck_muscles", "NECK MUSCLES", 1},
            {"intercostals", "INTERCOSTAL MUSCLES", 1},
            {"diaphragm", "DIAPHRAGM", 2},
        };
        static char says[40];
        const size_t len = strlen(nm);
        const qboolean sided = len > 2 && nm[len - 2] == '_' && (nm[len - 1] == 'l' || nm[len - 1] == 'r');
        for (int i = 0; i < (int)ARRAY_LEN(tissues); i++) {
            const size_t k = strlen(tissues[i].name);
            if (!Q_stricmpn(nm, tissues[i].name, (int)k) && (nm[k] == 0 || (sided && k == len - 2))) {
                *grave = tissues[i].grave;
                Com_sprintf(says, sizeof(says), "%s%s", sided ? (nm[len - 1] == 'l' ? "LEFT " : "RIGHT ") : "", tissues[i].says);
                return says;
            }
        }
    }
    *grave = 1;
    return nm;
}

static const char *BG_PlainBone(const char *nm, int *grave)
{
    static const struct {
        const char *part, *says;
        int         grave;
    } bones[] = {
        {"Head", "SKULL", 3},          {"Neck", "NECK VERTEBRAE", 3}, {"Spine2", "RIBS", 1},
        {"Spine1", "RIBS", 1},         {"Spine", "SPINE", 2},         {"Pelvis", "PELVIS", 2},
        {"Clavicle", "COLLARBONE", 1}, {"UpperArm", "UPPER ARM BONE", 1}, {"Forearm", "FOREARM BONES", 1},
        {"Hand", "HAND BONES", 0},     {"Finger", "FINGER", 0},       {"Thigh", "THIGH BONE", 2},
        {"Calf", "SHIN BONES", 1},     {"Foot", "FOOT BONES", 0},
    };
    for (int i = 0; i < (int)ARRAY_LEN(bones); i++) {
        if (Q_stristr(nm, bones[i].part)) {
            *grave = bones[i].grave;
            return bones[i].says;
        }
    }
    *grave = 1;
    return "BONE";
}

/*
=================
CG_BrutalGore_XRayStructures

What a round from there, going dir, meets in him for len (units), as he is posed: the organs and the bones,
nearest first, each once, with how grave a round through it is. The kill cam's anatomy inspection: it slows
at each one and names it. Taken from his own voxel body and its organs, the same the wound is cut into.
=================
*/
int CG_BrutalGore_XRayStructures(int entityNum, const vec3_t from, const vec3_t dir, float len, xrStruct_t *out, int max)
{
    bgEnt_t            *e = BG_Ent(entityNum);
    const vrGoreDraw_t *glass;
    goreXHit_t          hits[24];
    vec3_t              f, d, light = {0, 0, 1}, eye, p;
    bgModel_t          *m;
    int                 n = 0, num = 0, grave;

    if (!e || !e->body || e->model < 0 || !BG_Pose(e)) {
        return 0;
    }
    m = &bgModels[e->model];
    BG_ToModel(e->origin, e->axis, e->scale, from, f, qfalse);
    BG_ToModel(e->origin, e->axis, e->scale, dir, d, qtrue);
    VectorCopy(f, eye);
    if (!Gore_XRay(e->body, e->pose, f, d, len / e->scale, light, eye, hits, ARRAY_LEN(hits), &n, &glass)) {
        return 0;
    }
    for (int i = 0; i < n && num < max; i++) {
        const char *says;
        if (hits[i].organ) {
            const char *nm = Gore_OrganName(hits[i].organ);
            if (!nm) {
                continue;
            }
            says = BG_PlainOrgan(nm, &grave);
        } else {
            int bone;
            VectorMA(f, hits[i].t, d, p);
            bone = Gore_NearBone(e->body, e->pose, p);
            says = BG_PlainBone(bone >= 0 && bone < m->numBones ? m->names[bone] : "", &grave);
        }
        // (each once: a rib is met again and again)
        int seen = 0;
        for (int k = 0; k < num; k++) {
            seen |= !Q_stricmp(out[k].name, says);
        }
        if (seen) {
            continue;
        }
        out[num].along = hits[i].t * e->scale;
        Q_strncpyz(out[num].name, says, sizeof(out[num].name));
        out[num].organ = hits[i].organ;
        out[num].grave = grave;
        num++;
    }
    return num;
}

// the player's rounds into him since then (ms of the game's clock), where they went in as he lies now,
// oldest first: the gun kill cam's train of them (cg_xray.cpp XP_*)
int CG_BrutalGore_RecentHits(int entityNum, int since, vec3_t points[], vec3_t dirs[], int calibres[], int times[], int max)
{
    bgEnt_t *e = BG_Ent(entityNum);
    int      n = 0;
    float    p[3];

    if (!e || !e->body || !BG_Pose(e)) {
        return 0;
    }
    for (int i = 0; i < e->numRecent && n < max; i++) {
        if (e->recent[i].time < since || e->recent[i].bone < 0 || e->recent[i].bone >= e->numBones) {
            continue;
        }
        Gore_RestToPose(e->body, e->pose, e->recent[i].bone, e->recent[i].rest, p);
        BG_ToWorld(e->origin, e->axis, e->scale, p, points[n], qfalse);
        VectorCopy(e->recent[i].dir, dirs[n]);
        calibres[n] = e->recent[i].calibre;
        times[n]    = e->recent[i].time;
        n++;
    }
    return n;
}

// the medical menu's figure of him seen through: his skin as glass, his bones and organs inside it, as the kill
// cam shows an enemy's (BG_XRay), with no round going through. The copies go into the scene; qfalse: no body yet
qboolean CG_BrutalGore_PlayerXRay(refEntity_t *fig, const vec3_t camera)
{
    bgEnt_t            *e = cg.snap ? BG_Ent(cg.snap->ps.clientNum) : NULL;
    const vrGoreDraw_t *d, *glass = NULL;
    goreXHit_t          hits[4];
    vec3_t              from, dir, light, eye, l = {0.5f, 0.3f, 0.8f};
    int                 n = 0;

    if (!e || !e->body || !bgXRayShader || !BG_Pose(e)) {
        return qfalse;
    }
    BG_ToModel(fig->origin, fig->axis, e->scale, camera, eye, qfalse);
    VectorCopy(eye, from);
    VectorNormalize2(eye, dir);
    VectorScale(dir, -1, dir);
    VectorNormalize2(l, light);
    d = Gore_XRay(e->body, e->pose, from, dir, 0, light, eye, hits, ARRAY_LEN(hits), &n, &glass);
    if (!d) {
        return qfalse;
    }
    fig->goreDraw = d;
    fig->renderfx &= ~(RF_CUSTOMSHADERPASS | RF_SHADOW | RF_SHADOW_PRECISE);
    BG_AddCopy(fig, ENTITYNUM_NONE, bgXRayBackShader, GORE_DRAW_SKIN);
    BG_AddCopy(fig, ENTITYNUM_NONE, bgXRayBoneShader, GORE_DRAW_FLESH);
    if (glass && glass->numFleshIndexes) {
        fig->goreDraw = glass;
        BG_AddCopy(fig, ENTITYNUM_NONE, bgXRayBackShader, GORE_DRAW_FLESH);
        BG_AddCopy(fig, ENTITYNUM_NONE, bgXRayShader, GORE_DRAW_FLESH);
        fig->goreDraw = d;
    }
    BG_AddCopy(fig, ENTITYNUM_NONE, bgXRayShader, GORE_DRAW_SKIN);
    return qtrue;
}

// a point in the player's body, as it was shot (rest pose, by bone), where it is on a body drawn at
// origin and axis in his pose now (the medical menu's figure)
qboolean CG_BrutalGore_PlayerPoint(int bone, const float *rest, const vec3_t origin, vec3_t axis[3], vec3_t out)
{
    bgEnt_t *e = cg.snap ? BG_Ent(cg.snap->ps.clientNum) : NULL;
    float    p[3];

    if (!e || !e->body || bone < 0 || bone >= e->numBones) {
        return qfalse;
    }
    Gore_RestToPose(e->body, e->pose, bone, rest, p);
    BG_ToWorld(origin, axis, e->scale, p, out, qfalse);
    return qtrue;
}

static void BG_WarCrime(bgEnt_t *e, const vec3_t start);

// war crimes are once for each man: those the server charged (by number, till that number's body
// is gone) and those we did
static int bgCharged[MAX_GENTITIES];
qboolean CG_BrutalGore_WarCrimeMark(int entityNum)
{
    bgEnt_t *e = BG_Ent(entityNum);
    if (entityNum <= 0 || entityNum >= MAX_GENTITIES || (e && e->warCrime)
        || (bgCharged[entityNum] && cg.time >= bgCharged[entityNum] && cg.time - bgCharged[entityNum] < 120000)) {
        return qfalse;
    }
    bgCharged[entityNum] = cg.time ? cg.time : 1;
    if (e) {
        e->warCrime = qtrue;
    }
    return qtrue;
}

/*
=================
The kill cam (cg_xray.cpp): can he be seen through, his wound when the bullet gets to him, and
what it hit
=================
*/
qboolean CG_BrutalGore_XRayReady(int entityNum)
{
    bgEnt_t *e = BG_Ent(entityNum);
    int      mi;

    if (!BG_On() || !cg.snap || !e || !e->tiki || BG_IsPlayer(entityNum) || cg.time - e->lastSeen > 500) {
        return qfalse;
    }
    mi = BG_Model(e->tiki, e->ref.hModel, 2);
    if (mi < 0 || bgModels[mi].gore <= 0) {
        return qfalse;
    }
    e->model    = mi;
    e->numBones = bgModels[mi].numBones;
    return BG_Pose(e) && BG_EnsureBody(e) ? qtrue : qfalse;
}

// his head and the way his neck points it, as he was last drawn (a dog's too: no ragdoll of a man has him)
qboolean CG_BrutalGore_Head(int entityNum, vec3_t at, vec3_t fwd)
{
    bgEnt_t         *e = BG_Ent(entityNum);
    const bgModel_t *m;
    vec3_t           a, b;
    int              i, head = -1, neck = -1;

    if (!BG_On() || !e || !e->lastSeen || cg.time - e->lastSeen > 500 || !CG_BrutalGore_XRayReady(entityNum)) {
        return qfalse;
    }
    m = &bgModels[e->model];
    for (i = 0; i < m->numBones; i++) {
        if (!Q_stricmp(m->names[i], "Bip01 Head")) {
            head = i;
        } else if (!Q_stricmp(m->names[i], "Bip01 Neck")) {
            neck = i;
        }
    }
    if (head < 0 || neck < 0) {
        return qfalse;
    }
    for (i = 0; i < 3; i++) {
        a[i] = e->pose[head * 12 + 9 + i];
        b[i] = e->pose[neck * 12 + 9 + i];
    }
    BG_ToWorld(e->origin, e->axis, e->scale, a, at, qfalse);
    BG_ToWorld(e->origin, e->axis, e->scale, b, b, qfalse);
    VectorSubtract(at, b, fwd);
    return VectorNormalize(fwd) > 0.1f ? qtrue : qfalse;
}

// where he is now, his ragdoll if he's down (the kill cam follows him)
qboolean CG_BrutalGore_Where(int entityNum, vec3_t at)
{
    const bgEnt_t *e = BG_Ent(entityNum);

    if (!BG_On() || !e || BG_IsPlayer(entityNum) || !e->lastSeen || cg.time - e->lastSeen > 500) {
        return qfalse;
    }
    VectorCopy(e->ref.lightingOrigin, at);
    return qtrue;
}

// A scoped rifle's round, as the real one goes: a 7.92 mm ball round (12.8 g at 760 m/s, about 3,700 J at the
// muzzle) goes through some 0.8 m of flesh before it stops (ballistic gelatin), less as it slows over the
// range; each shot differs a little (how it meets him, how it turns). Set once for the shot, so the kill
// cam's look ahead and the wound it cuts agree.
static cvar_t *cg_xrayRealRound;

static void BG_RealRoundOn(bgEnt_t *e, const vec3_t point, int calibre)
{
    vec3_t d;
    float  metres;

    if (!cg_xrayRealRound) {
        cg_xrayRealRound = cgi.Cvar_Get("cg_xrayRealRound", "1", CVAR_ARCHIVE);
    }
    if (!cg_xrayRealRound->integer) {
        return;
    }
    if ((calibre & 7) != BG_CALIBRE_RIFLE && (calibre & 7) != BG_CALIBRE_HEAVY) {
        return;
    }
    VectorSubtract(point, e->realAt, d);
    if (!e->realEnergy || VectorLength(d) > 0.5f) {
        VectorSubtract(point, cg.refdef.vieworg, d);
        metres = VectorLength(d) * 0.0254f * 0.75f;
        // (a mounted gun's heavier round goes further)
        e->realEnergy = ((calibre & 7) == BG_CALIBRE_HEAVY ? 1.15f : 0.80f) * (1.0f - Q_min(metres * 0.0003f, 0.25f))
                      * (0.9f + 0.2f * random());
        VectorCopy(point, e->realAt);
    }
    bgRealEnergy = e->realEnergy;
    Gore_RealRound(1);
}

static void BG_RealRoundOff(void)
{
    if (bgRealEnergy > 0) {
        bgRealEnergy = 0;
        Gore_RealRound(0);
    }
}

void CG_BrutalGore_XRayWound(int entityNum, const vec3_t point, const vec3_t dir, int damage, int location, int calibre)
{
    bgEnt_t *e = BG_Ent(entityNum);
    qboolean dead;

    if (!e) {
        return;
    }
    // (the clock stood still since it killed him: he was alive when it hit)
    dead    = e->dead;
    e->dead = qfalse;
    BG_RealRoundOn(e, point, calibre);
    BG_Shot(entityNum, point, dir, damage, location, calibre);
    BG_RealRoundOff();
    e->dead = dead;
}

/*
=================
CG_BrutalGore_XRayReach

The kill cam's look ahead at the round it follows into him, before it gets there: does it stop in him,
and how far past where it hit him (units, along its way). Rifle rounds go as the real ones do
(BG_RealRoundOn): through flesh, but every bone it breaks into costs it, and it turns side on.
=================
*/
qboolean CG_BrutalGore_XRayReach(int entityNum, const vec3_t point, const vec3_t dir, int damage, int location, int calibre,
                                 float *stopAlong, int *bones, int *vessels)
{
    bgEnt_t *e = BG_Ent(entityNum);
    qboolean dead, stops;
    vec3_t   at, d;

    *stopAlong = 0;
    *bones     = 0;
    *vessels   = 0;
    if (!e || !CG_BrutalGore_XRayReady(entityNum)) {
        return qfalse;
    }
    dead     = e->dead;
    e->dead  = qfalse;
    bgDryHit = bgDryOn = qfalse;
    bgDry    = qtrue;
    BG_RealRoundOn(e, point, calibre);
    BG_Shot(entityNum, point, dir, damage, location, calibre);
    BG_RealRoundOff();
    bgDry   = qfalse;
    e->dead = dead;
    if (!bgDryHit) {
        return qfalse;
    }
    {
        const goreShot_t *last = bgDryOn ? &bgDryR2 : &bgDryR;
        stops                  = last->exited ? qfalse : qtrue;
        BG_ToWorld(e->origin, e->axis, e->scale, last->exit, at, qfalse);
        VectorNormalize2(dir, d);
        VectorSubtract(at, point, at);
        *stopAlong = DotProduct(at, d);
        *bones     = bgDryR.bonesBroken + (bgDryOn ? bgDryR2.bonesBroken : 0);
        if (e->model >= 0) {
            *vessels = BG_VesselsOn(e, &bgModels[e->model], bgDryR.entry, bgDryR.exit)
                     | (bgDryOn ? BG_VesselsOn(e, &bgModels[e->model], bgDryR2.entry, bgDryR2.exit) : 0);
            *vessels &= BG_VES_GREAT | BG_VES_BRACHIAL | BG_VES_FEMORAL | BG_VES_MINOR;
        }
    }
    if (cg_goreDebug->integer) {
        cgi.Printf("brutal gore: kill cam round into %d: %s %.1f units in, %d bones broken, energy %.2f, spent %.2f%s\n", entityNum,
                   stops ? "stops" : "goes through,", *stopAlong, *bones, e->realEnergy, bgDryR.spent + (bgDryOn ? bgDryR2.spent : 0),
                   bgDryOn ? " (two parts)" : "");
    }
    return stops;
}

void CG_BrutalGore_XRayCaption(int entityNum, const vec3_t hit, const vec3_t dir, int location, qboolean lives, char *out, int size)
{
    static const struct {
        const char *organ, *says;
    } organs[] = {
        {"testicles", "TESTICLE SHOT"},
        {"brain",     "HEADSHOT"   },
        {"heart",     "HEART SHOT" },
        {"liver",     "LIVER SHOT" },
        {"kidney",    "KIDNEY SHOT"},
        {"lung",      "LUNG SHOT"  },
        {"spleen",    "SPLEEN SHOT"},
        {"bladder",   "BLADDER SHOT"},
        {"stomach",   "GUT SHOT"   },
        {"intestine", "GUT SHOT"   },
    };
    bgEnt_t    *e    = BG_Ent(entityNum);
    const char *says = lives ? "WOUNDED" : "KILL", *limb = NULL;
    static char both[64];
    vec3_t      a, b;
    int         i, n, mask;

    if (location == HITLOC_HEAD || location == HITLOC_HELMET) {
        says = "HEADSHOT";
    } else if (location == HITLOC_NECK) {
        says = "NECK SHOT";
    } else {
        switch (location) {
        case HITLOC_R_ARM_UPPER:
        case HITLOC_L_ARM_UPPER:
        case HITLOC_R_ARM_LOWER:
        case HITLOC_L_ARM_LOWER:
            says = lives ? "ARM SHOT   DISARMED" : "ARM SHOT";
            limb = "ARM";
            break;
        case HITLOC_R_HAND:
        case HITLOC_L_HAND:
            says = lives ? "HAND SHOT   DISARMED" : "HAND SHOT";
            limb = "HAND";
            break;
        case HITLOC_R_LEG_UPPER:
        case HITLOC_L_LEG_UPPER:
        case HITLOC_R_LEG_LOWER:
        case HITLOC_L_LEG_LOWER:
        case HITLOC_R_FOOT:
        case HITLOC_L_FOOT:
            says = lives ? "LEG SHOT   CRIPPLED" : "LEG SHOT";
            limb = "LEG";
            break;
        default:
            break;
        }
    }
    if ((location == HITLOC_HEAD || location == HITLOC_HELMET) && e && e->body && BG_Pose(e)) {
        VectorMA(hit, -3, dir, a);
        VectorMA(hit, 12, dir, b);
        BG_ToModel(e->origin, e->axis, e->scale, a, a, qfalse);
        BG_ToModel(e->origin, e->axis, e->scale, b, b, qfalse);
        mask = Gore_OrgansOnPath(e->body, e->pose, a, b);
        for (n = 1; n <= 30; n++) {
            const char *nm = Gore_OrganName(n);
            if (nm && (mask & (1 << (n - 1))) && !Q_stricmpn(nm, "eye", 3)) {
                says = "HEADSHOT   THROUGH THE EYE";
            }
        }
    }
    // (or what it went on into: an arm shot from the side is often a lung as well)
    if (location != HITLOC_HEAD && location != HITLOC_HELMET && location != HITLOC_NECK && e && e->body && BG_Pose(e)) {
        VectorMA(hit, -6, dir, a);
        VectorMA(hit, limb ? 34 : 24, dir, b);
        BG_ToModel(e->origin, e->axis, e->scale, a, a, qfalse);
        BG_ToModel(e->origin, e->axis, e->scale, b, b, qfalse);
        mask = Gore_OrgansOnPath(e->body, e->pose, a, b);
        for (i = 0; mask && i < (int)ARRAY_LEN(organs); i++) {
            for (n = 1; n <= 30; n++) {
                const char *nm = Gore_OrganName(n);
                if (nm && (mask & (1 << (n - 1))) && Q_stristr(nm, organs[i].organ)) {
                    says = organs[i].says;
                    if (limb) {
                        // (both of them: through his arm and into his lung)
                        Com_sprintf(both, sizeof(both), "%s + %s", limb, says);
                        says = both;
                    }
                    mask = 0;
                    break;
                }
            }
        }
        if (limb && e->model >= 0 && says != both
            && Gore_FromNeck(e->body, e->pose, a, b, (const char *)bgModels[e->model].names) < BG_NECK_THICK) {
            Com_sprintf(both, sizeof(both), "%s + THROAT SHOT", limb);
            says = both;
        }
        if (!Q_stricmp(says, "KILL") && e->model >= 0 && BG_BackHit(e, &bgModels[e->model], a, b)) {
            says = "SPINE SHOT";
        }
    }
    Q_strncpyz(out, says, size);
}

static void BG_AddCopy(const refEntity_t *body, int parent, qhandle_t shader, int mode);

// him seen through: his skin as dark glass, his bones and organs in it, the hole as far as it goes
static qboolean BG_XRay(bgEnt_t *e, refEntity_t *model, int parent)
{
    const vrGoreDraw_t *d, *glass;
    goreXHit_t          hits[24];
    vec3_t              from, dir, light, eye;
    float               len;
    int                 n = 0, i;

    if (!CG_XRay_Body(e->entityNum, from, dir, &len, light) || !bgXRayShader || !CG_BrutalGore_XRayReady(e->entityNum)) {
        return qfalse;
    }
    BG_ToModel(e->origin, e->axis, e->scale, from, from, qfalse);
    BG_ToModel(e->origin, e->axis, e->scale, dir, dir, qtrue);
    BG_ToModel(e->origin, e->axis, e->scale, light, light, qtrue);
    BG_ToModel(e->origin, e->axis, e->scale, cg.refdef.vieworg, eye, qfalse);
    d = Gore_XRay(e->body, e->pose, from, dir, len / e->scale, light, eye, hits, ARRAY_LEN(hits), &n, &glass);
    if (!d) {
        return qfalse;
    }
    for (i = 0; i < n; i++) {
        CG_XRay_Struck(hits[i].t * e->scale, hits[i].organ ? qfalse : qtrue);
    }
    CG_XRay_BodyDone(len);
    // (his skin with the hole in it, and by itself the skin round the hole, as the bullet bends and bursts it)
    model->goreDraw = d;
    BG_AddCopy(model, parent, bgXRayBackShader, GORE_DRAW_SKIN);
    BG_AddCopy(model, parent, bgXRayBoneShader, GORE_DRAW_FLESH);
    if (glass && glass->numFleshIndexes) {
        model->goreDraw = glass;
        BG_AddCopy(model, parent, bgXRayBackShader, GORE_DRAW_FLESH);
        BG_AddCopy(model, parent, bgXRayShader, GORE_DRAW_FLESH);
        model->goreDraw = d;
    }
    model->goreMode     = GORE_DRAW_SKIN;
    model->customShader = bgXRayShader;
    model->customSkin   = 0;
    model->renderfx &= ~(RF_CUSTOMSHADERPASS | RF_SHADOW | RF_SHADOW_PRECISE);
    return qtrue;
}

/*
=================
BG_OpenFront

Torn open in front, so high above the small of his back (0.13 his belly, 0.30 his chest): no deeper
than depth and no further round it than reach (metres), and the rest of him left alone. How much came off, -1 if it can't be done now.
=================
*/
static qboolean BG_FrontPoint(bgEnt_t *e, bgModel_t *m, float height, vec3_t from)
{
    vec3_t up, left, front, spine;
    int    k, b[4];

    b[0] = BG_BoneIndex(m, "Spine");
    b[1] = BG_BoneIndex(m, "Spine2");
    b[2] = BG_BoneIndex(m, "L UpperArm");
    b[3] = BG_BoneIndex(m, "R UpperArm");
    if (b[0] < 0 || b[1] < 0 || b[2] < 0 || b[3] < 0 || !BG_Pose(e) || !BG_EnsureBody(e)) {
        return qfalse;
    }
    VectorCopy(e->pose + b[0] * 12 + 9, spine);
    VectorSubtract(e->pose + b[1] * 12 + 9, spine, up);
    VectorSubtract(e->pose + b[2] * 12 + 9, e->pose + b[3] * 12 + 9, left);
    VectorNormalize(up);
    CrossProduct(left, up, front);
    if (VectorNormalize(front) < 0.001f) {
        return qfalse;
    }
    for (k = 0; k < 3; k++) {
        from[k] = spine[k] + (front[k] * 0.45f + up[k] * height) / bgUnitLoaded;
    }
    return qtrue;
}

/*
=================
CG_BrutalGore_Tear / BG_TearDue

Taken in two by a lift: cut through between two of his bones. Unlike a limb shot off, neither half
goes to a piece of its own: his ragdoll has come apart there too (RD_LiftOn), and each half goes on
with its own bones.
=================
*/
qboolean CG_BrutalGore_Tear(int entityNum, const char *a, const char *b, float t, const vec3_t at, int seg)
{
    bgEnt_t *e  = BG_On() ? BG_Ent(entityNum) : NULL;
    int      mi = e ? BG_Model(e->tiki, e->ref.hModel, 1) : -1, k, ba, bb;

    if (mi < 0 || bgModels[mi].gore <= 0 || cg.time - e->lastSeen > 300) {
        return qfalse;
    }
    e->model    = mi;
    e->numBones = bgModels[mi].numBones;
    ba          = BG_BoneIndex(&bgModels[mi], a);
    bb          = BG_BoneIndex(&bgModels[mi], b);
    for (k = 0; k < 4 && e->tears[k].due; k++) {
    }
    if (k >= 4 || ba < 0 || bb < 0 || !BG_EnsureBody(e)) {
        return qfalse;
    }
    e->tears[k].due = cg.time ? cg.time : 1;
    e->tears[k].a   = ba;
    e->tears[k].b   = bb;
    e->tears[k].t   = t;
    e->tears[k].seg = seg;
    if (cg_bloodFX_On()) {
        vec3_t up = {0, 0, 1}, side = {crandom(), crandom(), 0.3f};
        for (k = 0; k < 14; k++) {
            vec3_t v = {crandom() * 140, crandom() * 140, 30 + random() * 120};
            BG_Drop(at, v);
        }
        CG_BB_Impact(at, up, entityNum, 90);
        VectorNormalize(side);
        CG_BB_Impact(at, side, entityNum, 90);
    }
    return qtrue;
}

static qboolean BG_TearDue(void)
{
    for (int i = 0; i < BG_MAX_ENTS; i++) {
        bgEnt_t *e = &bgEnts[i];

        if (!e->tears[0].due || e->cutKind) {
            continue;
        }
        e->tearing = e->tears[0];
        for (int k = 0; k < 3; k++) {
            e->tears[k] = e->tears[k + 1];
        }
        e->tears[3].due = 0;
        const int   a = e->tearing.a, b = e->tearing.b, seg = e->tearing.seg;
        const float t = e->tearing.t, wide = 0.34f / bgUnitLoaded;
        if (!e->body || !BG_Pose(e) || !Gore_CutBegin(e->body, e->pose, [=](int body, const float *pose, goreCut_t &cut) {
                cut.cells     = Gore_Part(body, a, b, t, 0.02f, wide, seg == HR_S_CHEST);
                cut.numPieces = Gore_Sever(body, cut.pieces, cut.centres, cut.bones, 4);
            })) {
            CG_Ragdoll_TornMain(e->entityNum, -1);
            continue;
        }
        e->cutKind = BG_CUT_TEAR;
        return qtrue;
    }
    return qfalse;
}

// cut: each half goes on with its own half of the ragdoll
static void BG_Torn(bgEnt_t *e, goreCut_t& cut)
{
    const bgModel_t *m    = &bgModels[e->model];
    const int        from = bgPieceNext;

    if (!e->body) {
        return;
    }
    // (a leg is always the smaller part; of the rest, which half is still his body?)
    CG_Ragdoll_TornMain(e->entityNum, !cut.numPieces || e->tearing.seg != HR_S_CHEST ? -1 : Gore_BoneLost(e->body, e->tearing.b) ? HR_S_TORSO : HR_S_CHEST);
    BG_Parts(e, NULL, cut.numPieces, cut.pieces, cut.centres, cut.bones);
    for (int i = 0; i < cut.numPieces; i++) {
        bgPiece_t *p      = &bgPieces[(from + i) % BG_MAX_PIECES];
        int        beyond = cut.bones[i];
        while (beyond >= 0 && beyond != e->tearing.b) {
            beyond = m->parents[beyond];
        }
        p->ragEnt = e->entityNum;
        p->ragSeg = beyond >= 0 ? e->tearing.seg : 0;
    }
}

/*
=================
BG_ScriptShot

A script's bullet (BG_HIT_SCRIPT) has no place on him: it goes in at his breastbone or his belly, a
hand's breadth either way, from where the guns are. False if he hasn't been drawn: nothing to see.
=================
*/
static qboolean BG_ScriptShot(int entityNum, const vec3_t dir, qboolean chest, vec3_t point)
{
    bgEnt_t   *e = BG_Ent(entityNum);
    bgModel_t *m;
    vec3_t     p, side, up, start;
    int        mi, bone;

    if (!BG_On() || !e || cg.time - e->lastSeen > 500 || (mi = BG_Model(e->tiki, e->ref.hModel, 1)) < 0 || bgModels[mi].gore < 0) {
        return qfalse;
    }
    if (!bgModels[mi].gore) {
        // (his voxel body is being made: about where it is, for when it's there)
        VectorCopy(e->origin, p);
        p[2] += chest ? 50 : 40;
    } else {
        m           = &bgModels[mi];
        e->model    = mi;
        e->numBones = m->numBones;
        bone        = BG_BoneIndex(m, chest ? "Spine2" : "Spine");
        if (bone < 0 || !BG_Pose(e)) {
            return qfalse;
        }
        BG_ToWorld(e->origin, e->axis, e->scale, e->pose + bone * 12 + 9, p, qfalse);
    }
    PerpendicularVector(side, dir);
    CrossProduct(dir, side, up);
    VectorMA(p, crandom() * 3.5f, side, p);
    VectorMA(p, crandom() * 3.5f, up, p);
    VectorMA(p, -11, dir, point);
    e->hardUntil = cg.time + (bgModels[mi].gore ? 400 : 1500); // (the shot may wait its turn a frame or two)
    // and it is seen to come
    VectorMA(point, -1400, dir, start);
    CG_BrutalGore_Tracer(start, point);
    return qtrue;
}

// the front of a man the story's guns killed, torn open: one of them a frame, once his voxel body is there
static qboolean BG_OpenDue(void)
{
    int i;

    for (i = 0; i < BG_MAX_ENTS; i++) {
        bgEnt_t *e = &bgEnts[i];
        int      mi;

        if (!e->openDue || e->cutKind) {
            continue;
        }
        if (cg.time < e->openDue || cg.time - e->openDue > 3000 || (mi = BG_Model(e->tiki, e->ref.hModel, 1)) < 0 || bgModels[mi].gore < 0) {
            e->openDue = 0;
            continue;
        }
        if (!bgModels[mi].gore || cg.time - e->lastSeen > 300) {
            continue;
        }
        e->openDue  = 0;
        e->model    = mi;
        e->numBones = bgModels[mi].numBones;
        vec3_t belly, chest;
        if (BG_FrontPoint(e, &bgModels[mi], 0.11f, belly) && BG_FrontPoint(e, &bgModels[mi], 0.30f, chest)) {
            const float    b0 = belly[0], b1 = belly[1], b2 = belly[2], c0 = chest[0], c1 = chest[1], c2 = chest[2];
            const float    r1 = 0.14f + 0.04f * random(), r2 = 0.12f + 0.05f * random();
            const unsigned s1 = (unsigned)rand(), s2 = (unsigned)rand();
            if (Gore_CutBegin(e->body, e->pose, [=](int body, const float *pose, goreCut_t &cut) {
                    const float a[3] = {b0, b1, b2}, c[3] = {c0, c1, c2};
                    cut.cells = Gore_Open(body, pose, a, 0.055f, r1, s1);
                    if (cut.cells > 0) {
                        cut.cells += Gore_Open(body, pose, c, 0.045f, r2, s2);
                    }
                })) {
                e->cutKind = BG_CUT_OPEN;
            }
        }
        return qtrue;
    }
    return qfalse;
}

void CG_BrutalGore_ParseHit(void)
{
    vec3_t point, dir;
    int    entityNum, location, damage, calibre, maybe;

    entityNum = cgi.MSG_ReadShort();
    point[0]  = cgi.MSG_ReadFloat();
    point[1]  = cgi.MSG_ReadFloat();
    point[2]  = cgi.MSG_ReadFloat();
    dir[0]    = cgi.MSG_ReadFloat();
    dir[1]    = cgi.MSG_ReadFloat();
    dir[2]    = cgi.MSG_ReadFloat();
    location  = cgi.MSG_ReadByte() - 1;
    damage    = cgi.MSG_ReadShort();
    calibre   = cgi.MSG_ReadByte();
    maybe     = cgi.MSG_ReadByte();
    {
        // where on which bone it met him: there he is hit, wherever he is by now
        int      bone = cgi.MSG_ReadShort();
        float    at[3];
        vec3_t   p, moved;
        bgEnt_t *e;

        if (bone >= 0) {
            at[0] = cgi.MSG_ReadFloat();
            at[1] = cgi.MSG_ReadFloat();
            at[2] = cgi.MSG_ReadFloat();
            e     = BG_Ent(entityNum);
            if (e && cg.time - e->lastSeen < 300 && e->model >= 0 && e->model < BG_MAX_MODELS && bgModels[e->model].tiki == e->tiki
                && bone < bgModels[e->model].numBones) {
                e->numBones = bgModels[e->model].numBones;
                if (BG_Pose(e)) {
                    const float *b = e->pose + bone * 12;
                    for (int k = 0; k < 3; k++) {
                        p[k] = b[9 + k] + b[k * 3] * at[0] + b[k * 3 + 1] * at[1] + b[k * 3 + 2] * at[2];
                    }
                    BG_ToWorld(e->origin, e->axis, e->scale, p, p, qfalse);
                    VectorSubtract(p, point, moved);
                    if (VectorLength(moved) < 64) {
                        VectorCopy(p, point);
                    }
                }
            }
        }
    }
    if ((maybe & BG_HIT_SCRIPT) && !BG_ScriptShot(entityNum, dir, location == HITLOC_TORSO_UPPER ? qtrue : qfalse, point)) {
        return;
    }
    if ((maybe & BG_HIT_MAYBE) && CG_BrutalGore_XRayFatal(entityNum, point, dir, location, calibre & 7)) {
        // (still on his feet as the server has it, but he won't live through this)
        calibre = (calibre & ~BG_CALIBRE_LIVES) | BG_CALIBRE_XRAY | (maybe & BG_HIT_MAYBELAST ? BG_CALIBRE_LAST : 0);
    }

    if (cg_goreDebug && cg_goreDebug->integer) {
        cgi.Printf("brutal gore: hit message: %d, %d damage, location %d\n", entityNum, damage, location);
    }
    {
        // a round of the player's (its line runs back to his eyes) into a man down and dying
        vec3_t back;
        float  along;
        VectorSubtract(point, cg.refdef.vieworg, back);
        along = VectorNormalize(back);
        if (along > 1 && DotProduct(back, dir) > 0.995f) {
            BG_WarCrime(BG_Ent(entityNum), cg.refdef.vieworg);
        }
    }
    if (calibre & BG_CALIBRE_XRAY) {
        // his killing shot through a scope: the kill cam, and the wound when its bullet gets there
        calibre &= ~BG_CALIBRE_XRAY;
        if (CG_XRay_Begin(entityNum, point, dir, damage, location, calibre)) {
            CG_Ragdoll_BulletHit(entityNum, point, dir, damage);
            return;
        }
    }
    calibre &= ~(BG_CALIBRE_LIVES | BG_CALIBRE_LAST);
    if (calibre & BG_CALIBRE_SPARED) {
        BG_Hold(entityNum, point, dir, damage, location, calibre & ~BG_CALIBRE_SPARED);
    } else {
        BG_QueueShot(entityNum, point, dir, damage, location, calibre);
        bgEnt_t *e = (maybe & BG_HIT_SCRIPTKILL) ? BG_Ent(entityNum) : NULL;
        if (e) {
            e->openDue = cg.time ? cg.time : 1;
        }
    }

    // Brutally MoHAA: the same bullet pushes the body, alive (HitReact stagger) or dead (ragdoll)
    CG_Ragdoll_BulletHit(entityNum, point, dir, damage);
}


/*
=================
CG_BrutalGore_ParsePath

CGM_BRUTAL_GORE_PATH (fgame weaputils.cpp BulletAttack): a bullet's whole path. The dead bodies
we keep aren't solid on the server, so it can't say when one is hit: where the path passes
through a corpse's limbs as the ragdoll has them now, it's shot there (the first two it meets),
the way Brutally RealRTCW VR's bodies take shots dead or alive.
=================
*/
static float BG_SegSeg(const vec3_t p0, const vec3_t p1, const vec3_t q0, const vec3_t q1, float *sOut)
{
    vec3_t d1, d2, r, cp, cq, e;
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
    *sOut = s;
    return DotProduct(e, e);
}

static void BG_Path(const vec3_t start, const vec3_t end, int damage, int calibre);

void CG_BrutalGore_ParsePath(void)
{
    vec3_t start, end;
    int    damage, calibre;

    start[0] = cgi.MSG_ReadFloat();
    start[1] = cgi.MSG_ReadFloat();
    start[2] = cgi.MSG_ReadFloat();
    end[0]   = cgi.MSG_ReadFloat();
    end[1]   = cgi.MSG_ReadFloat();
    end[2]   = cgi.MSG_ReadFloat();
    damage   = cgi.MSG_ReadShort();
    calibre  = cgi.MSG_ReadByte();
    BG_Path(start, end, damage, calibre);
}


/*
=================
BG_WarCrime

cg_warCrimes: the player's round into an enemy who is dead, or down and dying (once for each body,
not before cg_warCrimeGrace seconds since he went down: the rest of the burst that killed him isn't one)
=================
*/
static void BG_WarCrime(bgEnt_t *e, const vec3_t start)
{
    static cvar_t *on, *grace;
    int            since, down;

    if (!on) {
        on    = cgi.Cvar_Get("cg_warCrimes", "1", CVAR_ARCHIVE);
        grace = cgi.Cvar_Get("cg_warCrimeGrace", "2", CVAR_ARCHIVE);
    }
    if (!on->integer || !e || e->warCrime || BG_IsPlayer(e->entityNum) || !e->tiki || !cg.snap) {
        if (cg_goreDebug->integer && e && !e->warCrime) {
            cgi.Printf("brutal gore: war crimes: %d not looked at (on %d, tiki %d)\n", e->entityNum, on->integer, e->tiki ? 1 : 0);
        }
        return;
    }
    // (an enemy: the other side's men)
    if (!Q_stristr(e->tiki->name, "german") && !Q_stristr(e->tiki->name, "italian") && !Q_stristr(e->tiki->name, "axis")) {
        return;
    }
    // (the player's round: it starts at his eyes)
    if (Distance(start, cg.refdef.vieworg) > 96) {
        return;
    }
    down  = CG_Ragdoll_DownedSince(e->entityNum);
    since = e->dead && e->deadAt ? cg.time - e->deadAt : (down ? cg.time - down : -1);
    if (down && e->dead) {
        since = cg.time - down; // (counted from when he went down, not when the game let him die)
    }
    if (cg_goreDebug->integer) {
        cgi.Printf("brutal gore: %d shot by the player %d ms after he went down%s\n", e->entityNum, since,
                   since >= (int)(grace->value * 1000) ? ": a war crime" : " (too soon to count)");
    }
    if (since < 0 || since < (int)(grace->value * 1000)) {
        return;
    }
    e->warCrime = qtrue;
    if (e->entityNum > 0 && e->entityNum < MAX_GENTITIES) {
        if (bgCharged[e->entityNum] && cg.time - bgCharged[e->entityNum] < 120000) {
            return; // (charged already: the server's word)
        }
        bgCharged[e->entityNum] = cg.time ? cg.time : 1;
    }
    CG_WarCrime_Add(e->dead && !down ? "shooting a dead enemy" : "shooting a dying enemy");
}

static void BG_Path(const vec3_t start, const vec3_t end, int damage, int calibre)
{
    vec3_t dir;
    float  len;
    int    i, j, hits = 0;
    struct {
        int    ent;
        float  s;
        vec3_t at;
        int    location;
    } found[8], tmp;

    if (!BG_On() || !cg.snap) {
        return;
    }
    if (cg_goreDebug->integer > 1) {
        cgi.Printf("brutal gore: bullet path %.0f %.0f %.0f to %.0f %.0f %.0f\n", start[0], start[1], start[2], end[0], end[1], end[2]);
    }
    VectorSubtract(end, start, dir);
    len = VectorNormalize(dir);
    if (len < 1) {
        return;
    }
    for (i = 0; i < BG_MAX_ENTS; i++) {
        bgEnt_t   *e = &bgEnts[i];
        vec3_t     a[24], b[24], mid, off;
        float      r[24], best = 2, bestD2 = 0, bestR = 0;
        int        bone[24], n, mi, bj = -1;
        bgModel_t *m;

        if (!e->lastSeen || !e->dead || cg.time - e->lastSeen > 300) {
            continue;
        }
        if (cg_goreDebug->integer > 1) {
            cgi.Printf("brutal gore: corpse %d at %.0f %.0f %.0f\n", e->entityNum, e->origin[0], e->origin[1], e->origin[2]);
        }
        // (far off the path: not worked out)
        VectorSubtract(e->origin, start, off);
        {
            float t = DotProduct(off, dir);
            // (the server's origin: where he died; his ragdoll can lie well away from it)
            if (t < -320 || t > len + 320) {
                continue;
            }
            VectorMA(start, t, dir, mid);
            if (Distance(mid, e->origin) > 320) {
                continue;
            }
        }
        mi = BG_Model(e->tiki, e->ref.hModel, 1);
        if (mi < 0 || bgModels[mi].gore <= 0) {
            continue;
        }
        m           = &bgModels[mi];
        e->model    = mi;
        e->numBones = m->numBones;
        n           = BG_Caps(e, a, b, r, bone);
        for (j = 0; j < n; j++) {
            float sp, d2 = BG_SegSeg(start, end, a[j], b[j], &sp);
            if (d2 < r[j] * r[j] && sp < best) {
                best   = sp;
                bj     = j;
                bestD2 = d2;
                bestR  = r[j];
            }
        }
        if (bj < 0) {
            continue;
        }
        {
            // where the path goes into that limb: back from its closest point by the rest of the radius
            float back = sqrt(bestR * bestR - bestD2) + 2.0f, at = best * len - back;
            int   k    = hits;
            if (hits >= 8) {
                continue;
            }
            hits++;
            found[k].ent = e->entityNum;
            found[k].s   = best;
            VectorMA(start, at < 0 ? 0 : at, dir, found[k].at);
            found[k].location = Q_stristr(m->names[bone[bj]], "Head") ? HITLOC_HEAD
                              : Q_stristr(m->names[bone[bj]], "Neck") ? HITLOC_NECK
                                                                     : -1;
        }
    }
    // the nearest first: the first two it meets
    for (i = 0; i < hits; i++) {
        for (j = i + 1; j < hits; j++) {
            if (found[j].s < found[i].s) {
                tmp      = found[i];
                found[i] = found[j];
                found[j] = tmp;
            }
        }
    }
    for (i = 0; i < hits && i < 2; i++) {
        if (cg_goreDebug->integer) {
            cgi.Printf("brutal gore: bullet path through corpse %d\n", found[i].ent);
        }
        BG_WarCrime(BG_Ent(found[i].ent), start);
        BG_QueueShot(found[i].ent, found[i].at, dir, damage, found[i].location, calibre);
        CG_Ragdoll_BulletHit(found[i].ent, found[i].at, dir, damage);
    }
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

/*
=================
BG_PlayerHeals

Patched up to full health again, the player's own body is whole again (he is hit so many times in
a level that there would be little left of it to look down at).
=================
*/
static void BG_PlayerHeals(void)
{
    int      health = cg.snap->ps.stats[STAT_HEALTH], full = cg.snap->ps.stats[STAT_MAXHEALTH];
    bgEnt_t *e;

    if (full > 0 && health >= full && bgPlayerHealth > 0 && bgPlayerHealth < full && (e = BG_Ent(cg.snap->ps.clientNum)) != NULL) {
        BG_FreeEnt(e);
    }
    bgPlayerHealth = health;
}

/*
=================
BG_Detail

How finely a body is drawn (cg_gore.h Gore_SetDetail): all of it within five metres, the three
nearest of the wounded; the others and those further off coarser. A body torn by a blast
is twenty times the triangles of a whole one, and the renderer lights each every frame.
=================
*/
static int BG_Detail(int was, float dist, int rank)
{
    static const float reach[GORE_DETAILS - 1] = {200, 520, 1100};   // game units
    static const int   most[GORE_DETAILS - 1]  = {2, 5, 12};         // drawn so finely or better, the nearest of them
    int                d;

    for (d = 0; d < GORE_DETAILS - 1; d++) {
        if (rank < most[d] && dist < reach[d] * (was <= d ? 1.15f : 1.0f)) {     // (no flicking to and fro at the edge)
            break;
        }
    }
    return d;
}

static float BG_ViewDist(const vec3_t at)
{
    // (as large as he looks: through a scope he is near)
    return Distance(at, cg.refdef.vieworg) * tan(DEG2RAD(cg.refdef.fov_x) * 0.5f) / 0.84f;
}

static int BG_Rank(const bgEnt_t *me, float dist)
{
    int i, n = 0;

    for (i = 0; i < BG_MAX_ENTS; i++) {
        const bgEnt_t *e = &bgEnts[i];
        n += e != me && e->body && cg.time - e->lastSeen < 200 && e->viewDist < dist;
    }
    return n;
}

/*
=================
BG_Edges

Blood runs down from what a blast has torn as it does from a bullet's hole: a few runs from places
round the edges of the wounds, some at once, more as he comes to rest (and what was the upper edge
is the lower one).
=================
*/
static void BG_Guts(bgEnt_t *e);
static void BG_Patient(bgEnt_t *e, refEntity_t *model);

static void BG_Edges(bgEnt_t *e)
{
    float  at[8][3], out[8][3];
    vec3_t down;
    int    k, n;

    if (!e->edgeLeft || cg.time < e->edgeNext || !BG_Runs()) {
        return;
    }
    e->edgeLeft--;
    e->edgeNext = cg.time + 1500;
    for (k = 0; k < 3; k++) {
        down[k] = -e->axis[k][2];
    }
    bgWhole_t whole(e);
    n = Gore_WoundEdges(e->body, e->pose, down, at, out, 8, (unsigned)rand());
    for (k = 0; k < n; k++) {
        Gore_Bleed(e->body, e->pose, at[k], out[k], 2.4f, 4, (unsigned)cg.time * 31u + rand());
        if (k < 2) {
            BG_AddWound(e, at[k], out[k], qfalse, 0.7f);
        }
    }
}

/*
=================
BG_Slow

A frame that took long, and what of it was ours, into brutalgore_slow.txt in the game's settings
folder (cg_goreSlowLog 0: not): so a stutter seen in play can be told from its numbers.
=================
*/
enum { SLOW_PHYSICS, SLOW_POSE, SLOW_RUNS, SLOW_BLOOD, SLOW_WOUNDS, SLOW_PIECES, SLOW_NEWMEN, SLOW_CGAME, SLOW_NUM };
static double bgSlow[SLOW_NUM];
static int    bgSlowTris, bgSlowBodies;

static double BG_Now(void)
{
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

struct bgTimer_t {
    int    what;
    double from;
    bgTimer_t(int w) : what(w), from(BG_Now()) {}
    ~bgTimer_t() { bgSlow[what] += BG_Now() - from; }
};

static void BG_SlowFrame(void);
static double bgWoundPart[3];  // cutting wounds: what came back from the other thread, the shots, what is sent there
static double bgCutMs;         // how long the other thread was at those that came back
static int    bgCuts_n;
static double bgSlowPart[5]; // the whole of the cgame's frame, by what it was doing

void CG_BrutalGore_PhysicsTime(double ms)
{
    bgSlow[SLOW_PHYSICS] += ms;
}

// the whole of the last CG_DrawActiveFrame (what is left of a slow frame then is the game's own:
// the server, the drawing itself, a file being read)
void CG_BrutalGore_FrameTime(int done)
{
    // (done: 2 the snapshots, 3 the view, 4 people and things, 5 effects, then 1 drawing it)
    static double from, part;

    if (done) {
        double now = BG_Now();
        bgSlowPart[done == 1 ? 4 : done - 2] += now - part;
        part = now;
        if (done == 1) {
            bgSlow[SLOW_CGAME] += now - from;
        }
    } else {
        BG_SlowFrame();
        from = part = BG_Now();
    }
}

// cg_perfLog 1: once a second, the frame time and what the mod's newer parts took of it, into the console
static double bgPerf[BG_PERF_N];
static const char *bgPerfNames[BG_PERF_N] = {"killcam", "killcam-draw", "silhouette", "medical", "ballistics"};

void CG_BrutalGore_Perf(int which, double ms)
{
    if (which >= 0 && which < BG_PERF_N) {
        bgPerf[which] += ms;
    }
}

double CG_BrutalGore_Now(void)
{
    return BG_Now();
}

static void BG_PerfFrame(double frame)
{
    static double sum[BG_PERF_N], frames, total, worst, since;
    static cvar_t *log;
    double         now = BG_Now();

    if (!log) {
        log = cgi.Cvar_Get("cg_perfLog", "0", 0);
    }
    if (!log->integer || frame <= 0 || frame > 2000) {
        memset(bgPerf, 0, sizeof(bgPerf));
        return;
    }
    for (int i = 0; i < BG_PERF_N; i++) {
        sum[i] += bgPerf[i];
    }
    memset(bgPerf, 0, sizeof(bgPerf));
    frames++;
    total += frame;
    worst = Q_max(worst, frame);
    if (now - since >= 1000 && frames) {
        char line[512];
        int  len = Com_sprintf(line, sizeof(line), "PERF %.1fs frames %d avg %.2f ms worst %.1f ms |", cg.time * 0.001f, (int)frames,
                               total / frames, worst);
        for (int i = 0; i < BG_PERF_N; i++) {
            len += Com_sprintf(line + len, sizeof(line) - len, " %s %.3f", bgPerfNames[i], sum[i] / frames);
        }
        Com_Printf("%s ms/frame%s\n", line, CG_XRay_Active() ? " [kill cam]" : "");
        memset(sum, 0, sizeof(sum));
        frames = total = worst = 0;
        since  = now;
    }
}

static void BG_SlowFrame(void)
{
    static char   text[32768];
    static int    len, written, lines;
    static double last, nextWrite, worst;
    double        now = BG_Now(), frame = last > 0 ? now - last : 0, fileMs = 0;
    int           files = 0;
    char          fileName[MAX_QPATH] = "";
    int           engine[5] = {0};

    last = now;
    BG_PerfFrame(frame);
    cgi.FS_WaitStats(&fileMs, &files, fileName, sizeof(fileName));
    cgi.Com_SlowTimes(engine);
    if (cg_goreSlowLog && cg_goreSlowLog->integer && frame > 25 && frame < 2000 && len < (int)sizeof(text) - 400) {
        // (the first of each quarter of a second, and any worse than that)
        if (now > nextWrite || frame > worst * 1.5) {
            if (!lines++) {
                len += Com_sprintf(text + len, sizeof(text) - len,
                    "frames over 25 ms: whole frame | ragdoll physics, posing flesh, blood runs, blood in the air, cutting wounds, loose limbs, new men | all of cgame (ms) = snapshots, view, people, effects, drawing | wounded bodies, triangles | files opened, waited for them (ms), the slowest | the engine: commands, the server, the client with the cgame in it, sending the picture, sound (ms) | cutting wounds: cuts back, shots, cuts begun (ms), how many back, their time on the other thread (ms)\n");
            }
            len += Com_sprintf(
                text + len, sizeof(text) - len, "%s %7.1fs  %6.1f | %5.1f %5.1f %5.1f %5.1f %5.1f %5.1f %5.1f | %5.1f = %5.1f %5.1f %5.1f %5.1f %5.1f | %d bodies %d tris | %d files %.1f %s | %d %d %d %d %d | %.1f %.1f %.1f %d %.1f\n", cgs.mapname,
                cg.time * 0.001f, frame, bgSlow[SLOW_PHYSICS], bgSlow[SLOW_POSE], bgSlow[SLOW_RUNS], bgSlow[SLOW_BLOOD],
                bgSlow[SLOW_WOUNDS], bgSlow[SLOW_PIECES], bgSlow[SLOW_NEWMEN], bgSlow[SLOW_CGAME], bgSlowPart[0], bgSlowPart[1],
                bgSlowPart[2], bgSlowPart[3], bgSlowPart[4], bgSlowBodies, bgSlowTris,
                files, fileMs, fileName, engine[0], engine[1], engine[2], engine[3], engine[4],
                bgWoundPart[0], bgWoundPart[1], bgWoundPart[2], bgCuts_n, bgCutMs
            );
            nextWrite = now + 250;
            worst     = frame;
        }
    }
    if (len != written) {
        static double nextFile;
        if (now > nextFile) {
            cgi.FS_WriteFile("brutalgore_slow.txt", text, len);
            written  = len;
            nextFile = now + 5000;
        }
    }
    memset(bgSlow, 0, sizeof(bgSlow));
    memset(bgSlowPart, 0, sizeof(bgSlowPart));
    memset(bgWoundPart, 0, sizeof(bgWoundPart));
    bgCutMs  = 0;
    bgCuts_n = 0;
    bgSlowTris = bgSlowBodies = 0;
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
    if (!BG_On() || !cg.snap || !model->tiki || !model->tiki->a || !model->tiki->a->bIsCharacter
        || (num == cg.snap->ps.clientNum && (!cg.renderingThirdPerson || !BG_PlayerOn()))
        || (model->renderfx & (RF_FIRST_PERSON | RF_DEPTHHACK))) {
        return;
    }
    if (bgUnitLoaded != BG_Unit()) {
        CG_BrutalGore_Init(); // cg_goreUnit changed: the models are made again
    }
    if (num == cg.snap->ps.clientNum) {
        bgPlayerBones = 0;
        BG_PlayerHeals();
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

    // his voxel body made as he comes into view (on another thread): the first shot at each new
    // soldier used to stop the game for a third of a second
    {
        bgTimer_t t(SLOW_NEWMEN);
        BG_Model(e->tiki, model->hModel, 1);
    }

    // it just died: what was shot through falls off (once; a blast's wounds can come a frame or
    // two after he died, so for a moment after that too)
    if (dead && e->body && !e->severed && !e->dead && cg_goreSever->integer) {
        if (!e->severDue) {
            VectorClear(e->severDir);
        }
        e->severDue = qtrue; // (BG_SeverDue: several can die in one frame)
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
    if (dead && (e->numHeld || e->heldBlast)) {
        BG_Release(e);
    }
    if (dead && e->body) {
        BG_Pool(e, model);
    }
    // blood in the air near him: it can land on him
    if (cg_bloodFX_On() && CG_BB_Near(e->origin, 64)) {
        int mi = BG_Model(e->tiki, model->hModel, 0);
        if (mi >= 0 && bgModels[mi].gore > 0) {
            e->model    = mi;
            e->numBones = bgModels[mi].numBones;
            BG_BodyCaps(e);
        }
    }

    if (BG_XRay(e, model, parent)) {
        return;
    }

    BG_Patient(e, model);

    if (!e->body || !BG_Pose(e)) {
        return;
    }
    Gore_SetTime(cg.time);
    BG_Pump(e);
    {
        bgTimer_t t(SLOW_RUNS);
        BG_Edges(e);
        BG_RunsFrame(e->body, e->pose, e->origin, e->axis, e->scale);
    }
    {
        bgTimer_t t(SLOW_POSE);
        e->viewDist = BG_ViewDist(model->lightingOrigin);
        e->detail   = BG_Detail(e->detail, e->viewDist, BG_Rank(e, e->viewDist));
        if (CG_XRay_IsTarget(e->entityNum)) {
            e->detail = 0;
        } else if (CG_FrustumCullSphere(model->lightingOrigin, 130)) {
            e->detail = GORE_DETAILS - 1; // (behind him, or off to the side: the least there is)
        }
        Gore_SetDetail(e->body, e->detail);
        if (dead || (e->openedBody && e->openedBody == e->body)) {
            BG_Guts(e);
        }
        d = Gore_Draw(e->body, e->pose, bgWhite, bgNone, bgUp);
    }
    if (!d) {
        return;
    }
    bgSlowBodies++;
    bgSlowTris += Gore_DrawnTris(e->body);
    model->goreDraw = d;
    model->goreMode = GORE_DRAW_SKIN;

    // the wound walls (and the blood running down him), then the inside of his skin wherever
    // the holes show more than the walls cover
    if (d->numFleshIndexes > 0 && bgFleshShader) {
        BG_AddCopy(model, parent, bgFleshShader, GORE_DRAW_FLESH);
    }
    if (d->numSoakIndexes > 0 && bgSoakShader) {
        BG_AddCopy(model, parent, bgSoakShader, GORE_DRAW_SOAK);
    }
    if (bgInsideShader && e->detail < GORE_DETAILS - 1) {
        BG_AddCopy(model, parent, bgInsideShader, GORE_DRAW_SKIN);
    }
}

/*
=================
BG_Patient

The man the medics work on at Omaha says his guts have been torn out, and lay there whole. His belly is
opened as a shell splinter would, once, as he comes into view, and BG_Guts does the rest. It keeps
bleeding a while.
=================
*/
static void BG_Patient(bgEnt_t *e, refEntity_t *model)
{
    bgModel_t *m;
    vec3_t     from;
    int        mi, k;

    if (!e->tiki || !Q_stristr(e->tiki->name, "_patient") || !cg_goreGuts->integer) {
        return;
    }
    if (e->openedBody && e->openedBody == e->body) {
        if (e->openedLeft > 0 && cg.time >= e->openedNext) {
            e->openedLeft--;
            e->openedNext = cg.time + 9000;
            e->edgeLeft   = 1;
            e->edgeNext   = cg.time;
        }
        BG_Pool(e, model);
        return;
    }
    mi = BG_Model(e->tiki, model->hModel, 1);
    if (mi < 0 || bgModels[mi].gore <= 0) {
        return; // (being made: in a moment)
    }
    m           = &bgModels[mi];
    e->model    = mi;
    e->numBones = m->numBones;
    if (cg.time < e->openedNext && e->openedNext - cg.time < 5000) {
        return;
    }
    // (his belly, no bigger a hole than his guts need to come out of)
    k = BG_FrontPoint(e, m, 0.13f, from) ? Gore_Open(e->body, e->pose, from, 0.055f, 0.095f, 29) : 0;
    if (k <= 0) {
        e->openedNext = cg.time + 1000; // (not to be had just now: again in a moment)
        return;
    }
    if (cg_goreDebug->integer) {
        cgi.Printf("brutal gore: %d, a medic's patient, opened: %d voxels\n", e->entityNum, k);
    }
    e->openedBody = e->body;
    e->openedLeft = 8;
    e->openedNext = cg.time + 6000;
    e->edgeLeft   = 3;
    e->edgeNext   = cg.time;
    e->poolSteps  = 0;
    e->nextPool   = cg.time;
}

// what comes out of him where he is torn open (cg_brutalguts.cpp)
static void BG_Guts(bgEnt_t *e)
{
    gutsBody_t b;
    int        bone[24], k;

    if (!cg_goreGuts->integer || e->blastDue || BG_IsPlayer(e->entityNum)) {
        return; // (what a blast does to him comes first)
    }
    b.body   = e->body;
    b.pose   = e->pose;
    b.scale  = e->scale;
    b.metres = bgUnitLoaded;
    b.plenty = e->openedBody && e->openedBody == e->body ? qtrue : qfalse;
    VectorCopy(e->origin, b.origin);
    for (k = 0; k < 3; k++) {
        VectorCopy(e->axis[k], b.axis[k]);
    }
    b.numCaps = BG_Caps(e, b.a, b.b, b.r, bone);
    CG_Guts_Body(&b);
}

/*
=================
CG_BrutalGore_Player

The player's own body as he sees it looking down (cg_playerbody.cpp), about to be drawn: wounded as
anyone else is. drawn: its pose with his head and arms folded away, whole: with them where they
are (what hits him is cut into him there). hidden: he looks through a scope, nothing is drawn.
=================
*/
void CG_BrutalGore_Player(centity_t *cent, refEntity_t *body, float *drawn, const float *whole, int numBones, qboolean hidden)
{
    int                 num = cent->currentState.number, mi, k;
    const vrGoreDraw_t *d;
    bgEnt_t            *e;

    if (!BG_On() || !BG_PlayerOn() || !cg.snap || !body->tiki || !body->tiki->a || !body->tiki->a->bIsCharacter
        || numBones > BG_MAX_BONES) {
        bgPlayerBones = 0;
        return;
    }
    if (bgUnitLoaded != BG_Unit()) {
        CG_BrutalGore_Init();
    }
    BG_PlayerHeals();
    e = BG_Ent(num);
    if (e && (e->tiki != body->tiki || e->dead || cg.time < e->lastSeen || cg.time - e->lastSeen > 30000)) {
        BG_FreeEnt(e);
        e = NULL;
    }
    if (!e) {
        e       = BG_NewEnt(num);
        e->tiki = body->tiki;
    }
    e->lastSeen  = cg.time ? cg.time : 1;
    e->ref       = *body;
    e->parent    = ENTITYNUM_NONE;
    e->numBones  = numBones;
    e->posed     = qtrue;
    e->dead      = qfalse;
    e->scale     = body->tiki->load_scale * (body->scale > 0 ? body->scale : 1.0f);
    bgPlayerBones = numBones;
    memcpy(e->pose, drawn, sizeof(float) * 12 * numBones);
    memcpy(bgPlayerWhole, whole, sizeof(float) * 12 * numBones);
    VectorCopy(body->origin, e->origin);
    VectorSubtract(body->origin, cent->lerpOrigin, bgPlayerShift);
    for (k = 0; k < 3; k++) {
        VectorCopy(body->axis[k], e->axis[k]);
    }
    {
        bgTimer_t t(SLOW_NEWMEN);
        mi = BG_Model(e->tiki, body->hModel, 1);
    }
    if (!e->body) {
        return;
    }
    if (mi < 0 || bgModels[mi].gore <= 0 || bgModels[mi].numBones != numBones) {
        return;
    }
    Gore_SetTime(cg.time);
    BG_Pump(e);
    {
        bgTimer_t t(SLOW_RUNS);
        BG_Edges(e);
        BG_RunsFrame(e->body, e->pose, e->origin, e->axis, e->scale);
    }
    if (hidden) {
        return;
    }
    {
        bgTimer_t t(SLOW_POSE);
        e->viewDist = 0;
        // (looking ahead, none of him is in sight)
        e->detail = cg.refdefViewAngles[PITCH] > 8 || CG_XRay_ShowsPlayer() ? 0 : GORE_DETAILS - 1;
        Gore_SetDetail(e->body, e->detail);
        d = Gore_Draw(e->body, e->pose, bgWhite, bgNone, bgUp);
    }
    if (!d) {
        return;
    }
    bgSlowBodies++;
    bgSlowTris += Gore_DrawnTris(e->body);
    body->goreDraw = d;
    body->goreMode = GORE_DRAW_SKIN;
    if (d->numFleshIndexes > 0 && bgFleshShader) {
        BG_AddCopy(body, ENTITYNUM_NONE, bgFleshShader, GORE_DRAW_FLESH);
    }
    if (d->numSoakIndexes > 0 && bgSoakShader) {
        BG_AddCopy(body, ENTITYNUM_NONE, bgSoakShader, GORE_DRAW_SOAK);
    }
    if (bgInsideShader) {
        BG_AddCopy(body, ENTITYNUM_NONE, bgInsideShader, GORE_DRAW_SKIN);
    }
}

// is it our blood that flies out of whoever is hit (cg_parsemsg.cpp CG_FleshImpact)
qboolean CG_BrutalGore_Sprays(void)
{
    return BG_On() && cg_bloodFX_On() ? qtrue : qfalse;
}

/*
=================
BG_CutsDone

The bodies torn open on the other thread since the last frame: what they lost is theirs now, and
the blood and the parts fly.
=================
*/
static void BG_CutsDone(void)
{
    int i, k;

    for (i = 0; i < BG_MAX_ENTS; i++) {
        bgEnt_t  *e = &bgEnts[i];
        goreCut_t cut;
        vec3_t    at, dir;
        int       kind = e->cutKind, done;

        if (!kind) {
            continue;
        }
        done = e->body ? Gore_CutDone(e->body, &cut) : 0;
        if (done < 0) {
            continue;
        }
        e->cutKind = 0;
        if (!done) {
            continue; // (his body went to someone else)
        }
        bgCutMs += cut.ms;
        bgCuts_n++;
        if (kind == BG_CUT_LIMBS) {
            BG_Parts(e, e->cutDir, cut.numPieces, cut.pieces, cut.centres, cut.bones);
        } else if (kind == BG_CUT_OPEN || kind == BG_CUT_TEAR) {
            if (kind == BG_CUT_TEAR) {
                BG_Torn(e, cut);
            }
            if (cut.cells > 0) {
                e->edgeLeft = 4; // (and it pours out of what is torn)
                e->edgeNext = cg.time;
            }
        } else if (kind == BG_CUT_BLAST) {
            if (!e->dead && !BG_IsPlayer(e->entityNum) && cut.cells > 0) {
                // he lives through it: what it tore off him bleeds (the server's blood loss)
                cgi.SendClientCommand(va("hrblastwound %d %d", e->entityNum, cut.cells));
            }
            e->edgeLeft = 3;
            e->edgeNext = cg.time + 60;
            BG_PickLimbs(e, cut.at);
            BG_ToWorld(e->origin, e->axis, e->scale, cut.at, at, qfalse);
            if (cg_goreDebug->integer) {
                cgi.Printf("brutal gore: %d torn by a blast: power %.2f, %d voxels, %d of ribs\n", e->entityNum, e->blastPower, cut.cells, cut.ribs);
            }
            VectorSubtract(at, e->blastOrigin, dir);
            VectorNormalize(dir);
            for (k = 0; k < 2 + (int)(e->blastPower * 4); k++) {
                vec3_t p, v;
                VectorCopy(at, p);
                p[2] += crandom() * 8;
                if (cg_bloodFX_On()) {
                    CG_BB_Impact(p, dir, e->entityNum, 60);
                }
                VectorScale(dir, 150 + random() * 150, v);
                v[0] += crandom() * 90;
                v[1] += crandom() * 90;
                v[2] += 60 + random() * 120;
                BG_Drop(p, v);
            }
        }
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

    {
        bgTimer_t t(SLOW_BLOOD);
        CG_BB_Frame(); // the blood in the air, its stains and the runs down the walls
    }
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
    {
        bgTimer_t t(SLOW_WOUNDS);
        double    was = BG_Now(), now;
        {
            BG_CutsDone();
            now = BG_Now();
            bgWoundPart[0] += now - was;
            was = now;
            BG_ShotQueue();
            now = BG_Now();
            bgWoundPart[1] += now - was;
            was = now;
            if (!BG_TearDue() && !BG_SeverDue() && !BG_OpenDue()) {
                BG_BlastDue();
            }
            bgWoundPart[2] += BG_Now() - was;
        }
    }
    BG_Drops(dt);

    bgTimer_t piecesTime(SLOW_PIECES);

    for (i = 0; i < BG_MAX_PIECES; i++) {
        bgPiece_t          *p = &bgPieces[i];
        const vrGoreDraw_t *d;

        if (!p->start) {
            continue;
        }
        if (p->ragEnt) {
            if (CG_Ragdoll_TornPose(p->ragEnt, p->ragSeg, p->scale, p->pose, BG_MAX_BONES, p->pos)) {
                AxisClear(p->axis);
                VectorClear(p->center);
                VectorClear(p->vel);
                p->spin    = 0;
                p->resting = qtrue;
            } else {
                p->ragEnt = 0; // (his ragdoll's gone: it lies as it was)
                p->start  = cg.time ? cg.time : 1;
            }
        }
        if ((cg.time - p->start > BG_PIECE_LIFE && !p->ragEnt) || cg.time < p->start) {
            Gore_FreeBody(p->body);
            memset(p, 0, sizeof(*p));
            continue;
        }
        if (p->resting && !p->ragEnt && CG_Physics_OnMover(p->pos)) {
            p->resting = qfalse; // (what it lay on may have gone from under it)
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
                        GORE_BLOOD_R * 1.2f,
                        GORE_BLOOD_G * 1.2f,
                        GORE_BLOOD_B * 1.2f,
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

        p->detail = BG_Detail(p->detail, BG_ViewDist(p->pos), 2); // (never as fine as a whole man close up)
        Gore_SetDetail(p->body, p->detail);
        d = Gore_Draw(p->body, p->pose, bgWhite, bgNone, bgUp);
        if (!d) {
            continue;
        }
        bgSlowTris += Gore_DrawnTris(p->body);
        p->ref.goreDraw  = d;
        p->ref.goreMode  = GORE_DRAW_SKIN;
        p->ref.goreBones = p->pose;
        cgi.R_AddRefEntityToScene(&p->ref, ENTITYNUM_NONE);
        if (d->numFleshIndexes > 0 && bgFleshShader) {
            BG_AddCopy(&p->ref, ENTITYNUM_NONE, bgFleshShader, GORE_DRAW_FLESH);
        }
        if (d->numSoakIndexes > 0 && bgSoakShader) {
            BG_AddCopy(&p->ref, ENTITYNUM_NONE, bgSoakShader, GORE_DRAW_SOAK);
        }
        if (bgInsideShader && p->detail < GORE_DETAILS - 1) {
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
// "staggertest <entity> [chest|gut|leg|arm|none]" (cg_ragdollDebug only): as if the player had just
// shot a living soldier there with a pistol: the server stuns him (fgame "hrstuntest"), the round's
// path goes through him as a real one's would (BG_Path), so his ragdoll staggers from that wound
void CG_Ragdoll_StaggerTest_f(void)
{
    int         n    = cgi.Argc() > 1 ? atoi(cgi.Argv(1)) : 0;
    const char *part = cgi.Argc() > 2 ? cgi.Argv(2) : "chest";
    centity_t  *c;
    vec3_t      at, dir, far, side;

    if (n <= 0 || n >= MAX_GENTITIES || !(c = &cg_entities[n])->currentValid) {
        cgi.Printf("staggertest <entity> [chest|gut|leg|arm|none]\n");
        return;
    }
    cgi.SendClientCommand(va("hrstuntest %d", n));
    if (!Q_stricmp(part, "none")) {
        return;
    }
    VectorCopy(c->lerpOrigin, at);
    VectorSubtract(at, cg.refdef.vieworg, dir);
    dir[2] = 0;
    VectorNormalize(dir);
    VectorSet(side, -dir[1], dir[0], 0);
    if (!Q_stricmp(part, "gut")) {
        at[2] += 36;
    } else if (!Q_stricmp(part, "leg")) {
        at[2] += 16;
        VectorMA(at, 5, side, at);
    } else if (!Q_stricmp(part, "arm")) {
        at[2] += 46;
        VectorMA(at, 9, side, at);
    } else {
        at[2] += 48;
        VectorMA(at, -3, side, at);
    }
    VectorSubtract(at, cg.refdef.vieworg, dir);
    VectorNormalize(dir);
    VectorMA(at, 60, dir, far);
    BG_Path(cg.refdef.vieworg, far, 30, BG_CALIBRE_PISTOL);
}

void CG_BrutalGore_Test_f(void)
{
    vec3_t  start, end, dir;
    trace_t tr;
    int     n = cgi.Argc() > 1 ? atoi(cgi.Argv(1)) : 1, i;

    // "goretest along <ent> <boneA> <boneB> [offset]": a rifle round into that living man, through bone A and on
    // along the way to bone B (as he is posed now), its hit as from the server: a hand into his head, an arm
    // into his neck (g_hitreact_debug, cg_goreDebug)
    if (cgi.Argc() > 4 && !Q_stricmp(cgi.Argv(1), "along")) {
        int        num = atoi(cgi.Argv(2)), ia = -1, ib = -1, j;
        float      off = cgi.Argc() > 5 ? atof(cgi.Argv(5)) : 0;
        bgEnt_t   *e   = BG_Ent(num);
        bgModel_t *m;
        vec3_t     a, b, u, pw, dw;
        if (!e || e->model < 0 || !BG_Pose(e)) {
            cgi.Printf("goretest along: %d not drawn, or no body yet (shoot him once first)\n", num);
            return;
        }
        m = &bgModels[e->model];
        {
            char na[64], nb[64], *c;
            Q_strncpyz(na, cgi.Argv(3), sizeof(na));
            Q_strncpyz(nb, cgi.Argv(4), sizeof(nb));
            for (c = na; *c; c++) {
                if (*c == '_') {
                    *c = ' ';
                }
            }
            for (c = nb; *c; c++) {
                if (*c == '_') {
                    *c = ' ';
                }
            }
            for (j = 0; j < m->numBones; j++) {
                if (!Q_stricmp(m->names[j], na)) {
                    ia = j;
                }
                if (!Q_stricmp(m->names[j], nb)) {
                    ib = j;
                }
            }
        }
        if (ia < 0 || ib < 0) {
            cgi.Printf("goretest along: no such bones\n");
            return;
        }
        VectorCopy(e->pose + ia * 12 + 9, a);
        VectorCopy(e->pose + ib * 12 + 9, b);
        b[2] += off;
        VectorSubtract(b, a, u);
        VectorNormalize(u);
        VectorMA(a, -3, u, a);
        BG_ToWorld(e->origin, e->axis, e->scale, a, pw, qfalse);
        BG_ToWorld(e->origin, e->axis, e->scale, u, dw, qtrue);
        VectorNormalize(dw);
        cgi.Printf("goretest along: %d through %s towards %s\n", num, cgi.Argv(3), cgi.Argv(4));
        BG_Shot(num, pw, dw, 75, Q_stristr(cgi.Argv(3), "Hand") ? HITLOC_L_HAND : HITLOC_L_ARM_LOWER, BG_CALIBRE_RIFLE);
        return;
    }
    // "goretest corpse [n]": n rounds from the eye into the nearest dead body's middle, the way
    // a bullet's path from the server is taken (BG_Path)
    if (cgi.Argc() > 1 && !Q_stricmp(cgi.Argv(1), "corpse")) {
        bgEnt_t *best = NULL;
        vec3_t   a[24], b[24], mid, far;
        float    r[24];
        int      bone[24], k;
        n = cgi.Argc() > 2 ? atoi(cgi.Argv(2)) : 1;
        for (i = 0; i < BG_MAX_ENTS; i++) {
            if (bgEnts[i].lastSeen && bgEnts[i].dead && cg.time - bgEnts[i].lastSeen < 300
                && (!best || Distance(bgEnts[i].origin, cg.refdef.vieworg) < Distance(best->origin, cg.refdef.vieworg))) {
                best = &bgEnts[i];
            }
        }
        if (!best || (best->model = BG_Model(best->tiki, best->ref.hModel, 2)) < 0
            || !(k = BG_Caps(best, a, b, r, bone))) {
            cgi.Printf("goretest: no dead body in sight\n");
            return;
        }
        best->numBones = bgModels[best->model].numBones;
        for (i = 0; i < (n < 1 ? 1 : n); i++) {
            static int next;
            int        j = (next++ * 5) % k;
            VectorAdd(a[j], b[j], mid);
            VectorScale(mid, 0.5f, mid);
            VectorSubtract(mid, cg.refdef.vieworg, dir);
            VectorNormalize(dir);
            VectorMA(mid, 200, dir, far);
            BG_Path(cg.refdef.vieworg, far, 100, BG_CALIBRE_RIFLE);
        }
        return;
    }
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
        BG_Shot(tr.entityNum, tr.endpos, dir, 100, -1, BG_CALIBRE_RIFLE);
    }
}
