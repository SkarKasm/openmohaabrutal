/*
===========================================================================
Copyright (C) 2026 Brutally MoHAA contributors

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

// cg_physworld.cpp -- Brutally MoHAA: the ragdolls' Jolt world
//
// The level is the map's own geometry: brushes, curved patches and LOD terrain, turned into
// triangles by the same loader the server's navigation mesh is made with (fgame/navigation_bsp*,
// built into cgame too). Brush models (lifts, doors, the
// collision models trucks and tanks drive about with) are movers in it, a convex hull a brush,
// carried along by their entities (PW_Movers).

#include "cg_local.h"
#include "cg_ragdoll.h"
#include "cg_xray.h"
#include "../fgame/navigation_bsp.h"
#include "../script/scriptexception.h"
#include "../hitreact/hitreact.h"

#include <vector>

/*
==============================================================================

The BSP loader's imports

The loader reads its map through a file handle with seeks; cgame can only read whole files,
so the map is read once and served from memory.

==============================================================================
*/

static struct {
    byte *data;
    long  length;
    long  pos;
    bool  open;
} pwFile;

static void *PW_Malloc(size_t size)
{
    return cgi.Malloc((int)size);
}

static void PW_Free(void *ptr)
{
    cgi.Free(ptr);
}

static long PW_FOpenFile(const char *qpath, fileHandle_t *file, qboolean uniqueFILE, qboolean quiet)
{
    void *buf = NULL;
    long  len;

    if (pwFile.open) {
        *file = 0;
        return -1;
    }

    len = cgi.FS_ReadFile(qpath, &buf, quiet);
    if (len <= 0 || !buf) {
        *file = 0;
        return -1;
    }

    pwFile.data   = (byte *)buf;
    pwFile.length = len;
    pwFile.pos    = 0;
    pwFile.open   = true;
    *file         = 1;
    return len;
}

static size_t PW_FS_Read(void *buffer, size_t len, fileHandle_t f)
{
    size_t left;

    if (!pwFile.open || f != 1) {
        return 0;
    }

    left = (size_t)(pwFile.length - pwFile.pos);
    if (len > left) {
        len = left;
    }

    memcpy(buffer, pwFile.data + pwFile.pos, len);
    pwFile.pos += (long)len;
    return len;
}

static int PW_FS_Seek(fileHandle_t f, long offset, int origin)
{
    long to;

    if (!pwFile.open || f != 1) {
        return -1;
    }

    switch (origin) {
    case FS_SEEK_CUR:
        to = pwFile.pos + offset;
        break;
    case FS_SEEK_END:
        to = pwFile.length + offset;
        break;
    default:
        to = offset;
        break;
    }

    if (to < 0 || to > pwFile.length) {
        return -1;
    }

    pwFile.pos = to;
    return 0;
}

static void PW_FCloseFile(fileHandle_t f)
{
    if (pwFile.open && f == 1) {
        cgi.FS_FreeFile(pwFile.data);
        pwFile.data   = NULL;
        pwFile.length = 0;
        pwFile.pos    = 0;
        pwFile.open   = false;
    }
}

navBspImport_t navbsp_gi = {PW_Malloc, PW_Free, PW_FOpenFile, PW_FS_Read, PW_FS_Seek, PW_FCloseFile};

/*
==============================================================================

The world

==============================================================================
*/

#define PW_STEP_MS  16 // a step (8 with cg_ragdollRealWeights 1)
#define PW_MAX_STEPS 6 // per frame, after a hitch the rest is dropped

static cvar_t *cg_ragdolls;
static cvar_t *cg_ragdollUnits;
static cvar_t *cg_ragdollGravity;
static cvar_t *cg_ragdollRealWeights;
static cvar_t *cg_ragdollBudget;
static cvar_t *cg_ragdollStats;

static bool  pwBuilt;   // tried this map
static bool  pwReady;   // and it worked
static int   pwSimTime; // physics time simulated up to
static float pwUnits;   // HR_SetHostSpace's units per inch, as the world was built
static char  pwMap[MAX_QPATH];
static int   pwLastFrame = -1; // cg.time of the last frame stepped

// the map's brush models: each brush's corners, in the model's own space
typedef std::vector<float>    pwHull_t;
static std::vector<std::vector<pwHull_t>> pwModels; // *1 is [0]

typedef struct {
    int    handle; // HRP_CreateMover's
    int    model;  // the brush model it was made from
    int    entityNum; // whose it is (-1: spare, for the next one with that model)
    bool   placed;
    int    lastSeen;
    vec3_t origin, angles;     // where the physics has it
    vec3_t toOrigin, toAngles; // and where it's going this frame
    bool   moving;
    int    lastMoved;
    int    lastDown;           // cg.time it was last on its way down
    float  radius;
    vec3_t mins, maxs;         // its own space
} pwMover_t;
static std::vector<pwMover_t> pwMovers;

#define PW_MOVER_GONE_MS  500    // not in the snapshots this long, with a body in sight beside it: it's gone
#define PW_MOVER_TELEPORT 160.0f // further than this in one frame: put there, not swept there

static void PW_Print(const char *msg)
{
    cgi.Printf("%s", msg);
}

static void PW_Cvars(void)
{
    if (cg_ragdolls) {
        return;
    }

    cg_ragdolls = cgi.Cvar_Get("cg_ragdolls", "1", CVAR_ARCHIVE);
    // MoHAA's units are smaller than an inch: a soldier's eyes are 82 units up, a man's about 65
    // inches. HitReact's tuning is in inches, so it's told how many of ours make one.
    cg_ragdollUnits       = cgi.Cvar_Get("cg_ragdollUnits", "1.25", CVAR_ARCHIVE | CVAR_LATCH);
    cg_ragdollGravity     = cgi.Cvar_Get("cg_ragdollGravity", "500", CVAR_ARCHIVE);
    cg_ragdollRealWeights = cgi.Cvar_Get("cg_ragdollRealWeights", "1", CVAR_ARCHIVE);
    cg_ragdollBudget      = cgi.Cvar_Get("cg_ragdollBudget", "4", CVAR_ARCHIVE);
    cg_ragdollStats       = cgi.Cvar_Get("cg_ragdollStats", "0", 0);
}

qboolean CG_Physics_Ready(void)
{
    return pwReady ? qtrue : qfalse;
}

float CG_Physics_UnitsPerInch(void)
{
    return pwUnits > 0 ? pwUnits : 1.0f;
}

/*
=================
PW_AddModel

Every triangle of a navigation model into the world
=================
*/
static int PW_AddModel(const navModel_t& model)
{
    int count = 0;

    for (int s = 1; s <= model.surfaces.NumObjects(); s++) {
        const navSurface_t& surf = model.surfaces.ObjectAt(s);
        int                 numIdx  = surf.indices.NumObjects();
        int                 numVert = surf.vertices.NumObjects();

        for (int i = 1; i + 2 <= numIdx; i += 3) {
            int a = surf.indices.ObjectAt(i);
            int b = surf.indices.ObjectAt(i + 1);
            int c = surf.indices.ObjectAt(i + 2);
            if (a < 0 || b < 0 || c < 0 || a >= numVert || b >= numVert || c >= numVert) {
                continue;
            }

            vec3_t va, vb, vc;
            surf.vertices.ObjectAt(a + 1).xyz.copyTo(va);
            surf.vertices.ObjectAt(b + 1).xyz.copyTo(vb);
            surf.vertices.ObjectAt(c + 1).xyz.copyTo(vc);
            // (the map's triangles are clockwise seen from outside; the physics wants them the
            // other way round and ignores back faces, so bodies fell through the level. The
            // navigation mesh turns them round too: navigation_recast_load.cpp)
            HRP_AddWorldTriangle(va, vc, vb);
            count++;
        }
    }

    return count;
}

/*
=================
PW_KeepModels

The brush models' brushes, for the movers
=================
*/
static void PW_KeepModels(const navMap_t& map)
{
    pwModels.clear();
    pwModels.resize(map.GetNumSubmodels());
    for (int m = 0; m < map.GetNumSubmodels(); m++) {
        const navModel_t& model = map.GetSubmodel(m);
        int               last  = -1;

        for (int s = 1; s <= model.surfaces.NumObjects(); s++) {
            const navSurface_t& surf = model.surfaces.ObjectAt(s);

            if (surf.brush < 0) {
                continue;
            }
            if (surf.brush != last) {
                pwModels[m].push_back(pwHull_t());
                last = surf.brush;
            }
            for (int v = 1; v <= surf.vertices.NumObjects(); v++) {
                const Vector& xyz = surf.vertices.ObjectAt(v).xyz;
                for (int k = 0; k < 3; k++) {
                    pwModels[m].back().push_back(xyz[k]);
                }
            }
        }
    }
}

// the mover for this entity, made (or a spare of its model taken) the first time
static pwMover_t *PW_MoverFor(int entityNum, int model)
{
    pwMover_t *spare = NULL;

    for (pwMover_t& m : pwMovers) {
        if (m.entityNum == entityNum) {
            if (m.model == model) {
                return &m;
            }
            HRP_MoverHide(m.handle);
            m.entityNum = -1;
            m.placed    = false;
        }
        if (m.entityNum < 0 && m.model == model) {
            spare = &m;
        }
    }
    if (!spare) {
        pwMover_t m;

        memset(&m, 0, sizeof(m));
        m.model  = model;
        m.handle = HRP_CreateMover();
        ClearBounds(m.mins, m.maxs);
        if (m.handle) {
            for (const pwHull_t& hull : pwModels[model - 1]) {
                HRP_MoverAddHull(m.handle, hull.data(), (int)hull.size() / 3);
                for (size_t v = 0; v + 2 < hull.size(); v += 3) {
                    float len = VectorLength(&hull[v]);
                    m.radius  = len > m.radius ? len : m.radius;
                    AddPointToBounds(&hull[v], m.mins, m.maxs);
                }
            }
            if (!HRP_MoverFinish(m.handle)) {
                m.handle = 0; // (nothing solid in it: remembered, not tried again)
            }
        }
        pwMovers.push_back(m);
        spare = &pwMovers.back();
    }
    spare->entityNum = entityNum;
    spare->placed    = false;
    return spare;
}

/*
=================
PW_Movers

Before the physics steps: where each brush model has got to. One out of sight stays where it was
last seen (a body may be lying on it), unless a body in sight is beside it and it still isn't
there: broken or taken away
=================
*/
static void PW_Movers(void)
{
    if (!cg.snap) {
        return;
    }
    for (int i = 0; i < cg.snap->numEntities; i++) {
        const int        num  = cg.snap->entities[i].number;
        centity_t       *cent = &cg_entities[num];
        const int        model = cent->currentState.modelindex;
        pwMover_t       *m;
        vec3_t           d;

        if (!cent->currentValid || cent->currentState.solid != SOLID_BMODEL || model < 1
            || model > (int)pwModels.size() || pwModels[model - 1].empty()) {
            continue;
        }
        m = PW_MoverFor(num, model);
        if (!m->handle) {
            continue;
        }
        CG_CalcEntityLerpPositions(cent); // (this frame's: the entities are only added after the physics)
        VectorCopy(cent->lerpOrigin, m->toOrigin);
        VectorCopy(cent->lerpAngles, m->toAngles);
        VectorSubtract(m->toOrigin, m->origin, d);
        if (!m->placed || VectorLength(d) > PW_MOVER_TELEPORT || cg.time < m->lastSeen
            || cg.time - m->lastSeen > PW_MOVER_GONE_MS) {
            vec3_t axis[3];

            AnglesToAxis(m->toAngles, axis);
            HRP_MoverPlace(m->handle, m->toOrigin, axis[0], 1);
            VectorCopy(m->toOrigin, m->origin);
            VectorCopy(m->toAngles, m->angles);
            m->placed = true;
        }
        m->lastSeen = cg.time;
        m->moving   = false;
        for (int k = 0; k < 3; k++) {
            if (fabs(m->toOrigin[k] - m->origin[k]) > 0.01f
                || fabs(AngleSubtract(m->toAngles[k], m->angles[k])) > 0.01f) {
                m->moving = true;
            }
        }
        if (m->moving) {
            m->lastMoved = cg.time;
            if (m->toOrigin[2] < m->origin[2] - 0.01f) {
                m->lastDown = cg.time;
            }
            CG_Ragdoll_MoverNear(m->toOrigin, m->radius, qtrue);
        }
    }
    for (pwMover_t& m : pwMovers) {
        if (m.entityNum < 0 || !m.placed || m.lastSeen == cg.time) {
            continue;
        }
        const centity_t *cent = &cg_entities[m.entityNum];
        const bool       here = cent->currentValid && cent->currentState.solid != SOLID_BMODEL;

        m.moving = false;
        if (cg.time < m.lastSeen || here
            || (cg.time - m.lastSeen > PW_MOVER_GONE_MS && CG_Ragdoll_MoverNear(m.origin, m.radius, qfalse))) {
            // not solid any more, or not there: what lay on it falls
            HRP_MoverHide(m.handle);
            CG_Ragdoll_MoverNear(m.origin, m.radius, qtrue);
            m.entityNum = -1;
            m.placed    = false;
        }
    }
}

qboolean CG_Physics_OnMover(const vec3_t point)
{
    for (const pwMover_t& m : pwMovers) {
        if (m.placed && m.lastMoved && cg.time - m.lastMoved < 300 && Distance(m.origin, point) < m.radius + 40) {
            return qtrue;
        }
    }
    return qfalse;
}

// (a lift: big enough to stand in, and level)
static bool PW_IsLiftDown(const pwMover_t& m)
{
    return m.placed && m.lastDown && cg.time >= m.lastDown && cg.time - m.lastDown < 100 && m.maxs[0] - m.mins[0] > 60
        && m.maxs[1] - m.mins[1] > 60 && m.maxs[2] - m.mins[2] > 60 && !m.angles[0] && !m.angles[2]
        && fmodf(fabs(m.angles[1]), 90.0f) < 0.1f;
}

static bool PW_InLift(const vec3_t mins, const vec3_t maxs, const vec3_t p)
{
    return p[0] > mins[0] && p[0] < maxs[0] && p[1] > mins[1] && p[1] < maxs[1];
}

static void PW_LiftBounds(const pwMover_t& m, vec3_t mins, vec3_t maxs)
{
    const int turn = (int)(fabs(m.angles[1]) / 90.0f + 0.5f) & 3; // (quarter turns: near enough what it covers)
    for (int k = 0; k < 3; k++) {
        const int from = k < 2 && (turn & 1) ? 1 - k : k;
        mins[k]        = m.origin[k] + m.mins[from];
        maxs[k]        = m.origin[k] + m.maxs[from];
    }
}

qboolean CG_Physics_LiftNear(const vec3_t point, float reach)
{
    for (const pwMover_t& m : pwMovers) {
        vec3_t mins, maxs;
        if (!PW_IsLiftDown(m)) {
            continue;
        }
        PW_LiftBounds(m, mins, maxs);
        if (point[0] > mins[0] - reach && point[0] < maxs[0] + reach && point[1] > mins[1] - reach && point[1] < maxs[1] + reach
            && point[2] > mins[2] - reach && point[2] < maxs[2] + reach) {
            return qtrue;
        }
    }
    return qfalse;
}

int CG_Physics_LiftShears(const vec3_t a, const vec3_t b, vec3_t at)
{
    const float over = CG_Physics_UnitsPerInch() * 9.0f; // (half as thick as he is, and a little)

    for (const pwMover_t& m : pwMovers) {
        vec3_t       mins, maxs, in, out, way;
        clipHandle_t model;
        float        lo = 0, hi = 1;

        if (!PW_IsLiftDown(m)) {
            continue;
        }
        PW_LiftBounds(m, mins, maxs);
        if (PW_InLift(mins, maxs, a) == PW_InLift(mins, maxs, b)) {
            continue;
        }
        VectorCopy(PW_InLift(mins, maxs, a) ? a : b, in);
        VectorCopy(PW_InLift(mins, maxs, a) ? b : a, out);
        for (int k = 0; k < 12; k++) {
            const float f = (lo + hi) * 0.5f;
            for (int q = 0; q < 3; q++) {
                at[q] = in[q] + (out[q] - in[q]) * f;
            }
            if (PW_InLift(mins, maxs, at)) {
                lo = f;
            } else {
                hi = f;
            }
        }
        if (at[2] < mins[2] || at[2] > maxs[2] + over || !(model = cgi.CM_InlineModel(m.model))) {
            continue;
        }
        // its side there, straight in: a door's top, a roof
        VectorSet(way, 0, 0, 0);
        {
            const float d[4] = {fabsf(at[0] - mins[0]), fabsf(at[0] - maxs[0]), fabsf(at[1] - mins[1]), fabsf(at[1] - maxs[1])};
            int         best = 0;
            for (int k = 1; k < 4; k++) {
                best = d[k] < d[best] ? k : best;
            }
            way[best / 2] = best & 1 ? -1.0f : 1.0f;
        }
        for (float deep = 2; deep < 13; deep += 5) {
            vec3_t  from, to, size = {1, 1, 1}, less = {-1, -1, -1};
            trace_t tr;
            VectorMA(at, deep, way, from);
            VectorCopy(from, to);
            to[2] += over;
            cgi.CM_TransformedBoxTrace(&tr, from, to, less, size, model, MASK_SOLID, m.origin, m.angles, qfalse);
            // (over him, not under or round him: from inside it, he's in its floor or against its wall)
            if (!tr.startsolid && !tr.allsolid && tr.fraction < 1) {
                return m.entityNum;
            }
        }
    }
    return 0;
}

// one physics step of the movers' way, with so many steps left this frame (this one too)
static void PW_StepMovers(int left)
{
    for (pwMover_t& m : pwMovers) {
        vec3_t axis[3];

        if (!m.moving || !m.placed) {
            continue;
        }
        for (int k = 0; k < 3; k++) {
            m.origin[k] += (m.toOrigin[k] - m.origin[k]) / left;
            m.angles[k] += AngleSubtract(m.toAngles[k], m.angles[k]) / left;
        }
        AnglesToAxis(m.angles, axis);
        HRP_MoverPlace(m.handle, m.origin, axis[0], 0);
        if (left <= 1) {
            m.moving = false;
        }
    }
}

/*
=================
PW_Build
=================
*/
static bool PW_Build(void)
{
    int tris;
    int t0 = cgi.Milliseconds();

    if (!cgs.mapname[0]) {
        return false;
    }

    pwUnits = cg_ragdollUnits->value;
    if (pwUnits < 0.1f || pwUnits > 10.0f) {
        pwUnits = 1.25f;
    }
    HR_SetHostSpace(pwUnits, 0);

    NavigationBSP *bsp = new NavigationBSP;
    try {
        bsp->ProcessBSPForNavigation(cgs.mapname);
    } catch (const ScriptException& e) {
        cgi.Printf("ragdolls: couldn't read %s for the physics (%s)\n", cgs.mapname, e.string.c_str());
        PW_FCloseFile(1);
        delete bsp;
        return false;
    }
    PW_FCloseFile(1);

    HRP_BeginWorld();
    tris = PW_AddModel(bsp->navMap.GetWorldMap());
    HRP_EndWorld();
    PW_KeepModels(bsp->navMap);

    delete bsp;

    if (!tris) {
        cgi.Printf("ragdolls: %s has no geometry for the physics\n", cgs.mapname);
        return false;
    }

    cgi.DPrintf("ragdolls: physics world for %s: %d triangles in %d ms\n", cgs.mapname, tris, cgi.Milliseconds() - t0);
    return true;
}

/*
=================
CG_Physics_Shutdown
=================
*/
void CG_Physics_Shutdown(void)
{
    if (pwBuilt) {
        CG_Ragdoll_FreeAll();
        if (pwReady) {
            HRP_Shutdown();
        }
    }
    pwMovers.clear();
    pwModels.clear();
    pwBuilt     = false;
    pwReady     = false;
    pwMap[0]    = 0;
    pwLastFrame = -1;
}

/*
=================
CG_Physics_Frame

Once each time the scene is drawn, before the entities are added
=================
*/
void CG_Physics_Frame(void)
{
    int steps = 0, stepMs, t0, budget;

    PW_Cvars();

    if (!cg_ragdolls->integer) {
        if (pwBuilt) {
            CG_Physics_Shutdown();
        }
        return;
    }

    if (pwBuilt && Q_stricmp(pwMap, cgs.mapname)) {
        CG_Physics_Shutdown(); // (a new map without a cgame restart)
    }

    if (!pwBuilt) {
        pwBuilt = true;
        Q_strncpyz(pwMap, cgs.mapname, sizeof(pwMap));
        pwReady = HRP_Init(PW_Print) && PW_Build();
        if (!pwReady) {
            cgi.Printf("ragdolls: the physics isn't available, the dead play their death animations\n");
        }
        pwSimTime = cg.time;
        CG_Ragdoll_Init();
    }

    if (!pwReady) {
        return;
    }

    // (in VR the scene is drawn once for each eye: the bodies move once a frame)
    if (cg.time == pwLastFrame) {
        return;
    }
    pwLastFrame = cg.time;

    CG_Ragdoll_Frame();

    if (pwSimTime > cg.time || cg.time - pwSimTime > 1000) {
        pwSimTime = cg.time; // time went backwards (map restart, a load) or a long pause
    }

    stepMs = cg_ragdollRealWeights->integer ? PW_STEP_MS / 2 : PW_STEP_MS;
    {
        // the kill cam's slow motion: shorter steps, or the bodies move only a few times a second
        float slow = CG_XRay_Rate();
        if (slow < 0.7f) {
            stepMs = slow < 0.25f ? 2 : slow < 0.4f ? 4 : 8;
        }
    }
    budget = cg_ragdollBudget->integer;
    t0     = cgi.Milliseconds();
    PW_Movers();
    // (the physics gets so many milliseconds a frame, and one step whatever it costs: a slow
    // frame owing more steps made the next slower still)
    while (pwSimTime + stepMs <= cg.time) {
        pwSimTime += stepMs;
        if (steps < PW_MAX_STEPS * PW_STEP_MS / stepMs
            && (!steps || budget <= 0 || cgi.Milliseconds() - t0 < budget)) {
            int left = (cg.time - pwSimTime) / stepMs + 1, most = PW_MAX_STEPS * PW_STEP_MS / stepMs - steps;
            PW_StepMovers(left < most ? left : most);
            HRP_Step(stepMs * 0.001f, cg_ragdollGravity->value);
            steps++;
        }
    }

    CG_Ragdoll_Think();
    CG_PhysItem_Frame();
    CG_BrutalGore_PhysicsTime(cgi.Milliseconds() - t0);

    if (cg_ragdollStats->integer && steps) {
        static int next;
        if (cg.time >= next || next - cg.time > 2000) {
            int bodies, active, hulls, worldTris;
            HRP_Stats(&bodies, &active, &hulls, &worldTris);
            cgi.Printf(
                "ragdolls: %d bodies (%d awake), %d fighting, %d steps in %d ms\n",
                bodies,
                active,
                HR_NumActive(),
                steps,
                cgi.Milliseconds() - t0
            );
            next = cg.time + 1000;
        }
    }
}
