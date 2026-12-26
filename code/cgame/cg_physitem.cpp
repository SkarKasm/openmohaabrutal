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

// cg_physitem.cpp -- Brutally MoHAA: dropped weapons, items and helmets are loose things
//
// The game dropped them as an upright 24 unit box that stopped dead on the first floor it touched:
// rifles hung in the air off ledges, over bodies and level on slopes. In single player the server
// marks what is dropped (EF_LOOSE_ITEM) and here each is one rigid box, the size of its model, in
// the ragdolls' Jolt world. It leaves the hands where it was last drawn in them, with their speed,
// lies as it falls, on the ground, stairs, bodies and lifts, and blasts throw it. The server is told
// where it has got to ("hritem"), so it's picked up where it lies.
//
// Cvar: cg_itemPhysics 1 (0: as the game had it)

#include "cg_local.h"
#include "cg_ragdoll.h"
#include "../hitreact/hitreact.h"
#include "../tiki/tiki_shared.h"

#include <algorithm>
#include <vector>

#define PI_MAX_ITEMS  48
#define PI_MAX_BONES  128
#define PI_GONE_MS    500  // not in the snapshots so long: gone, or out of sight
#define PI_REPORT_MS  200  // the server is told where a moving one is this often
#define PI_MAX_SPEED  260.0f
#define PI_FALLEN     4000.0f

typedef struct {
    bool   inUse;
    int    entityNum;
    int    modelindex;
    int    phys;
    vec3_t centre;     // its box's middle from its origin, along its axes (game units)
    float  startZ;
    int    lastSeen;
    int    nextReport;
    int    lastBlast;
    bool   atRest;     // the server has been told where it came to rest
    vec3_t origin;
    vec3_t axis[3];
} physItem_t;

// where each thing in someone's hands was last drawn
typedef struct {
    int    time, prevTime;
    int    parent;
    int    modelindex;
    vec3_t origin, prevOrigin;
    vec3_t axis[3];
} piTrack_t;

typedef struct {
    dtiki_t *tiki;
    vec3_t   mins, maxs; // model space
    bool     ok;
} piBox_t;

static physItem_t           piItems[PI_MAX_ITEMS];
static piTrack_t            piTrack[MAX_GENTITIES];
static int                  piFirst[MAX_GENTITIES]; // first seen lying about, 0: not
static std::vector<piBox_t> piBoxes;

static void PI_Free(physItem_t *it)
{
    if (it->inUse && it->phys) {
        HRP_DestroyRagdoll(it->phys);
    }
    memset(it, 0, sizeof(*it));
}

static physItem_t *PI_Find(int entityNum)
{
    for (int i = 0; i < PI_MAX_ITEMS; i++) {
        if (piItems[i].inUse && piItems[i].entityNum == entityNum) {
            return &piItems[i];
        }
    }
    return NULL;
}

/*
=================
PI_Box

The model's box, from its vertices as it's drawn. Its thinnest way is measured without the few
vertices that stick out furthest (a bolt handle, a sling), or a rifle would lie on them, off the ground.
=================
*/
static const piBox_t *PI_Box(const refEntity_t *model, const byte *surfaces)
{
    static float       pose[PI_MAX_BONES * 12];
    dtiki_t           *tiki = model->tiki;
    std::vector<float> v[3];
    refEntity_t        re;
    piBox_t            box;
    int                n, surf = 0, thin = 0;

    for (const piBox_t& b : piBoxes) {
        if (b.tiki == tiki) {
            return b.ok ? &b : NULL;
        }
    }

    memset(&box, 0, sizeof(box));
    box.tiki = tiki;

    re              = *model;
    re.entityNumber = ENTITYNUM_NONE;
    re.scale        = 1;
    AxisClear(re.axis);
    n = cgi.Gore_GetPose(&re, pose, PI_MAX_BONES);

    for (int mesh = 0; n > 0 && mesh < tiki->numMeshes; mesh++) {
        skelHeaderGame_t  *skel = cgi.Gore_GetSkel(tiki->mesh[mesh]);
        skelSurfaceGame_t *sf   = skel ? skel->pSurfaces : NULL;

        for (int s = 0; skel && s < skel->numSurfaces && sf; s++, sf = sf->pNext, surf++) {
            const byte *p = (const byte *)sf->pVerts;

            if (surf < MAX_MODEL_SURFACES && (surfaces[surf] & MDL_SURFACE_NODRAW)) {
                continue;
            }
            for (int j = 0; j < sf->numVerts; j++) {
                const skeletorVertex_t *sv = (const skeletorVertex_t *)p;
                const skelWeight_t     *w =
                    (const skelWeight_t *)(p + sizeof(skeletorVertex_t) + sizeof(skeletorMorph_t) * sv->numMorphs);
                float at[3] = {0, 0, 0}, sum = 0;

                for (int k = 0; k < sv->numWeights; k++, w++) {
                    int bone = w->boneIndex;
                    if (bone < 0 || bone >= skel->numBones) {
                        continue;
                    }
                    if (mesh) {
                        bone = cgi.Gore_GetLocalChannel(tiki, skel->pBones[bone].channel);
                    }
                    if (bone < 0 || bone >= n) {
                        continue;
                    }
                    const float *b = pose + bone * 12;
                    for (int i = 0; i < 3; i++) {
                        at[i] += w->boneWeight
                               * (b[i * 3] * w->offset[0] + b[i * 3 + 1] * w->offset[1] + b[i * 3 + 2] * w->offset[2] + b[9 + i]);
                    }
                    sum += w->boneWeight;
                }
                if (sum > 0.5f) {
                    for (int i = 0; i < 3; i++) {
                        v[i].push_back(at[i] / sum + tiki->load_origin[i]);
                    }
                }
                p += sizeof(skeletorVertex_t) + sizeof(skeletorMorph_t) * sv->numMorphs
                   + sizeof(skelWeight_t) * sv->numWeights;
            }
        }
    }

    if (v[0].size() >= 3) {
        for (int i = 0; i < 3; i++) {
            std::sort(v[i].begin(), v[i].end());
            box.mins[i] = v[i].front();
            box.maxs[i] = v[i].back();
            if (box.maxs[i] - box.mins[i] < box.maxs[thin] - box.mins[thin]) {
                thin = i;
            }
        }
        {
            size_t cut     = v[thin].size() / 14;
            box.mins[thin] = v[thin][cut];
            box.maxs[thin] = v[thin][v[thin].size() - 1 - cut];
        }
        box.ok = true;
    }
    piBoxes.push_back(box);
    if (!box.ok) {
        cgi.DPrintf("loose items: no box for %s\n", tiki->name);
        return NULL;
    }
    return &piBoxes.back();
}

static void PI_Centre(const vec3_t origin, const vec3_t axis[3], const vec3_t centre, float sign, vec3_t out)
{
    VectorCopy(origin, out);
    for (int k = 0; k < 3; k++) {
        VectorMA(out, centre[k] * sign, axis[k], out);
    }
}

static bool PI_Create(physItem_t *it, centity_t *cent, const refEntity_t *model)
{
    const int        num   = cent->currentState.number;
    const piTrack_t *t     = &piTrack[num];
    const piBox_t   *box   = PI_Box(model, cent->currentState.surfaces);
    const float      scale = model->tiki->load_scale * (model->scale > 0 ? model->scale : 1.0f);
    unsigned char    nc[1] = {0};
    vec3_t           centre, vel, from, spin;
    hrpPart_t        part;
    bool             thrown;

    if (!box) {
        return false;
    }

    memset(it, 0, sizeof(*it));
    VectorClear(vel);
    if (cent->interpolate && cg.nextSnap && cg.nextSnap->serverTime > cg.snap->serverTime) {
        VectorSubtract(cent->nextState.origin, cent->currentState.origin, vel);
        VectorScale(vel, 1000.0f / (cg.nextSnap->serverTime - cg.snap->serverTime), vel);
    }
    thrown = VectorLength(vel) > 5;
    VectorCopy(model->origin, it->origin);
    AxisCopy(model->axis, it->axis);
    VectorCopy(cent->lerpOrigin, from);

    // out of the hands it was just drawn in, with their speed
    if (t->time && cg.time >= t->time && cg.time - t->time <= 250 && t->modelindex == cent->currentState.modelindex
        && Distance(t->origin, cent->lerpOrigin) < 160) {
        VectorCopy(t->origin, it->origin);
        AxisCopy(t->axis, it->axis);
        if (t->parent != cg.snap->ps.clientNum && t->prevTime && t->time > t->prevTime && t->time - t->prevTime < 200) {
            VectorSubtract(t->origin, t->prevOrigin, vel);
            VectorScale(vel, 1000.0f / (t->time - t->prevTime), vel);
        }
        if (cg_entities[t->parent].currentValid) {
            VectorCopy(cg_entities[t->parent].lerpOrigin, from);
            from[2] += 40;
        }
        thrown = true;
    }
    if (VectorLength(vel) > PI_MAX_SPEED) {
        VectorNormalize(vel);
        VectorScale(vel, PI_MAX_SPEED, vel);
    }

    memset(&part, 0, sizeof(part));
    for (int k = 0; k < 3; k++) {
        float half     = (box->maxs[k] - box->mins[k]) * 0.5f * scale;
        it->centre[k]  = (box->maxs[k] + box->mins[k]) * 0.5f * scale;
        part.boxHalf[k] = HR_LenToLib(half < 0.6f ? 0.6f : half);
    }
    PI_Centre(it->origin, it->axis, it->centre, 1, centre);
    {
        // hands reach through walls: not from the other side of one
        float  fraction = 1;
        vec3_t end, back;
        if (!HRP_RayCast(from, centre, &fraction, end) && fraction < 1) {
            VectorSubtract(from, centre, back);
            VectorNormalize(back);
            VectorMA(end, 5, back, centre);
        }
    }

    part.parent = -1;
    part.shape  = HRP_SHAPE_BOX;
    part.mass   = 3.5f;
    HR_PointToLib(centre, part.a);
    VectorCopy(part.a, part.b);
    HR_AxisToLib(it->axis[0], part.boxAxis);
    HR_PointToLib(vel, part.vel);
    it->phys = HRP_CreateRagdoll(&part, 1, nc);
    if (!it->phys) {
        return false;
    }
    for (int k = 0; k < 3; k++) {
        spin[k] = thrown ? crandom() * 2.5f : 0;
    }
    HRP_RagdollLoose(it->phys, 0.7f, 0.18f, 0.35f, spin);

    it->inUse      = true;
    it->entityNum  = num;
    it->modelindex = cent->currentState.modelindex;
    it->startZ     = centre[2];
    it->lastSeen   = cg.time;
    it->nextReport = cg.time;
    return true;
}

// where the physics has it now
static void PI_Pose(physItem_t *it)
{
    float  pos[3], axis[9];
    vec3_t centre;

    HRP_RagdollPose(it->phys, pos, axis);
    HR_PointToHost(pos, centre);
    HR_AxisToHost(axis, it->axis[0]);
    PI_Centre(centre, it->axis, it->centre, -1, it->origin);
}

void CG_PhysItem_Attached(centity_t *cent, const refEntity_t *model)
{
    piTrack_t *t = &piTrack[cent->currentState.number];

    piFirst[cent->currentState.number] = 0;
    if (t->time == cg.time) {
        return;
    }
    if (t->parent == cent->currentState.parent && t->modelindex == cent->currentState.modelindex && t->time < cg.time) {
        t->prevTime = t->time;
        VectorCopy(t->origin, t->prevOrigin);
    } else {
        t->prevTime = 0;
    }
    t->time       = cg.time;
    t->parent     = cent->currentState.parent;
    t->modelindex = cent->currentState.modelindex;
    VectorCopy(model->origin, t->origin);
    AxisCopy(model->axis, t->axis);
}

void CG_PhysItem_Apply(centity_t *cent, refEntity_t *model)
{
    const entityState_t *s1 = &cent->currentState;
    physItem_t          *it;

    if (!(s1->eFlags & EF_LOOSE_ITEM) || (s1->eType != ET_ITEM && s1->eType != ET_MODELANIM)
        || s1->parent != ENTITYNUM_NONE || (s1->renderfx & RF_DONTDRAW) || cgs.gametype != GT_SINGLE_PLAYER
        || !CG_Physics_Ready() || !model->tiki) {
        return;
    }

    it = PI_Find(s1->number);
    if (it && it->modelindex != s1->modelindex) {
        PI_Free(it);
        it = NULL;
    }
    if (!it) {
        // (its speed is in the next snapshot: a moment's wait for it, if it wasn't in anyone's hands)
        if (!piFirst[s1->number] || cg.time < piFirst[s1->number] || cg.time - piFirst[s1->number] > 1000) {
            piFirst[s1->number] = cg.time;
        }
        if (!cent->interpolate && cg.time - piTrack[s1->number].time > 250 && cg.time - piFirst[s1->number] < 120) {
            return;
        }
        for (int i = 0; i < PI_MAX_ITEMS && !it; i++) {
            if (!piItems[i].inUse) {
                it = &piItems[i];
            }
        }
        if (!it || !PI_Create(it, cent, model)) {
            return; // (as the server has it)
        }
    }

    it->lastSeen = cg.time;
    PI_Pose(it);
    VectorCopy(it->origin, model->origin);
    VectorCopy(it->origin, model->oldorigin);
    AxisCopy(it->axis, model->axis);
    PI_Centre(it->origin, it->axis, it->centre, 1, model->lightingOrigin);
    model->lightingOrigin[2] += 8;
}

void CG_PhysItem_Frame(void)
{
    for (int i = 0; i < PI_MAX_ITEMS; i++) {
        physItem_t      *it = &piItems[i];
        const centity_t *cent;
        bool             awake;

        if (!it->inUse) {
            continue;
        }
        cent = &cg_entities[it->entityNum];
        if (cg.time < it->lastSeen || cg.time - it->lastSeen > PI_GONE_MS
            || (cent->currentValid
                && (!(cent->currentState.eFlags & EF_LOOSE_ITEM) || cent->currentState.parent != ENTITYNUM_NONE))) {
            PI_Free(it); // picked up, gone, or out of sight (it lies where the server was last told)
            continue;
        }
        PI_Pose(it);
        if (it->origin[2] < it->startZ - PI_FALLEN) {
            PI_Free(it);
            continue;
        }

        awake = HRP_RagdollAwake(it->phys) != 0;
        if (awake) {
            it->atRest = false;
        }
        if (it->atRest || (awake && cg.time < it->nextReport)) {
            continue;
        }
        {
            vec3_t angles;
            MatrixToEulerAngles(it->axis, angles);
            cgi.SendClientCommand(va(
                "hritem %d %.1f %.1f %.1f %.1f %.1f %.1f",
                it->entityNum,
                it->origin[0],
                it->origin[1],
                it->origin[2],
                angles[0],
                angles[1],
                angles[2]
            ));
        }
        it->nextReport = cg.time + PI_REPORT_MS;
        it->atRest     = !awake;
    }
}

void CG_PhysItem_FreeAll(void)
{
    for (int i = 0; i < PI_MAX_ITEMS; i++) {
        PI_Free(&piItems[i]);
    }
    memset(piTrack, 0, sizeof(piTrack));
    memset(piFirst, 0, sizeof(piFirst));
    piBoxes.clear();
}

void CG_PhysItem_Explosion(const vec3_t origin, float radius, float strength)
{
    for (int i = 0; i < PI_MAX_ITEMS; i++) {
        physItem_t *it = &piItems[i];
        vec3_t      centre, dir, at, vel, libVel, libAt;
        float       dist;

        // (a blast is told of twice, by its effect and by its damage)
        if (!it->inUse || (it->lastBlast && cg.time - it->lastBlast < 200)) {
            continue;
        }
        PI_Pose(it);
        PI_Centre(it->origin, it->axis, it->centre, 1, centre);
        VectorSubtract(centre, origin, dir);
        dist = VectorNormalize(dir);
        if (dist > radius || radius <= 0) {
            continue;
        }
        it->lastBlast = cg.time ? cg.time : 1;
        dir[2] += 0.5f;
        VectorNormalize(dir);
        VectorScale(dir, strength * (1.0f - dist / radius), vel);
        // off its middle, so it tumbles
        for (int k = 0; k < 3; k++) {
            at[k] = centre[k] + crandom() * 2.0f;
        }
        HR_PointToLib(vel, libVel);
        HR_PointToLib(at, libAt);
        HRP_RagdollWake(it->phys);
        HRP_RagdollAddVelocityAt(it->phys, 0, libVel, libAt);
    }
}

qboolean CG_PhysItem_MoverNear(const vec3_t origin, float radius, qboolean wake)
{
    qboolean found = qfalse;

    for (int i = 0; i < PI_MAX_ITEMS; i++) {
        physItem_t *it = &piItems[i];

        if (!it->inUse || (!wake && cg.time - it->lastSeen > 100) || Distance(it->origin, origin) > radius + 40) {
            continue;
        }
        found = qtrue;
        if (wake) {
            HRP_RagdollWake(it->phys);
        }
    }
    return found;
}
