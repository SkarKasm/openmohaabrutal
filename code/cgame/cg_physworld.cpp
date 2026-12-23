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
// built into cgame too). Brush models (doors, lifts) aren't in it yet.

#include "cg_local.h"
#include "cg_ragdoll.h"
#include "../fgame/navigation_bsp.h"
#include "../script/scriptexception.h"
#include "../hitreact/hitreact.h"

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
    budget = cg_ragdollBudget->integer;
    t0     = cgi.Milliseconds();
    // (the physics gets so many milliseconds a frame, and one step whatever it costs: a slow
    // frame owing more steps made the next slower still)
    while (pwSimTime + stepMs <= cg.time) {
        pwSimTime += stepMs;
        if (steps < PW_MAX_STEPS * PW_STEP_MS / stepMs
            && (!steps || budget <= 0 || cgi.Milliseconds() - t0 < budget)) {
            HRP_Step(stepMs * 0.001f, cg_ragdollGravity->value);
            steps++;
        }
    }

    CG_Ragdoll_Think();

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
