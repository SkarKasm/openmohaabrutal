/*
===========================================================================
Copyright (C) 2015 the OpenMoHAA team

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

#include "cm_local.h"
#include "../server/server.h"
#include "../client/client.h"
#include "../corepp/tiki.h"
#include "../skeletor/skeletor.h"
#include "cm_bodypart.h"

#include <vector>

#define LOCATION_FAIL    -2
#define MAX_HITLOCATIONS 19

const char *szLocArray[] = {
    "Bip01 Head",
    "Bip01 Head",
    "Bip01 Neck",
    "Bip01 Spine2",
    "Bip01 Spine1",
    "Bip01 Spine",
    "Bip01 Pelvis",
    "Bip01 R UpperArm",
    "Bip01 L UpperArm",
    "Bip01 R Thigh",
    "Bip01 L Thigh",
    "Bip01 R Forearm",
    "Bip01 L Forearm",
    "Bip01 R Calf",
    "Bip01 L Calf",
    "Bip01 R Hand",
    "Bip01 L Hand",
    "Bip01 R Foot",
    "Bip01 L Foot"
};

float fLocRadius[] = {
    5.0, 5.5, 4.0, 9.0, 8.0, 9.0, 9.0, 7.0, 7.0, 8.0, 8.0, 5.5, 5.5, 7.5, 7.5, 6.0, 6.0, 6.0, 6.0,
};

vec3_t vLocOffset[] = {
    {2.5,  3.5,  0.0},
    {8.5,  1.0,  0.0},
    {3.5,  -1.0, 0.0},
    {5.0,  1.0,  3.0},
    {2.0,  1.0,  3.0},
    {1.0,  1.0,  3.0},
    {-3.0, 1.0,  4.0},
    {4.0,  0.0,  0.0},
    {4.0,  0.0,  0.0},
    {12.0, 0.0,  0.0},
    {12.0, 0.0,  0.0},
    {5.0,  1.0,  0.0},
    {5.0,  1.0,  0.0},
    {8.0,  0.0,  0.0},
    {8.0,  0.0,  0.0},
    {5.0,  1.0,  0.0},
    {5.0,  1.0,  0.0},
    {3.0,  2.0,  0.0},
    {3.0,  2.0,  0.0},
};

float fLocRadius_Secondary[] = {
    0.0, 5.5, 4.0, 9.0, 8.0, 9.0, 9.0, 6.0, 6.0, 8.0, 8.0, 5.0, 5.0, 6.5, 6.5, 0.0, 0.0, 5.0, 5.0,
};

vec3_t vLocOffset_Secondary[] = {
    {0.0,  0.0,  0.0 },
    {7.0,  -2.5, 0.0 },
    {2.0,  2.0,  0.0 },
    {5.0,  1.0,  -3.0},
    {2.0,  1.0,  -3.0},
    {1.0,  1.0,  -3.0},
    {-3.0, 1.0,  -4.0},
    {11.5, 0.0,  0.0 },
    {11.5, 0.0,  0.0 },
    {22.0, 0.0,  0.0 },
    {22.0, 0.0,  0.0 },
    {11.5, 0.0,  0.0 },
    {11.5, 0.0,  0.0 },
    {19.0, 0.0,  0.0 },
    {19.0, 0.0,  0.0 },
    {0.0,  0.0,  0.0 },
    {0.0,  0.0,  0.0 },
    {4.0,  9.0,  0.0 },
    {4.0,  9.0,  0.0 },
};

/*
==================
LineSegmentToSphereIntersect
==================
*/
static qboolean
LineSegmentToSphereIntersect(trace_t *pTrace, float fRadius, const vec3_t vCntr, const vec3_t vStart, const vec3_t vEnd)
{
    vec3_t vDiff, vDir;
    float  fDist;
    float  fLSqrd;
    float  fRSqrd;
    float  fDSqrd;
    float  fLength;
    float  fOfs;
    float  fAngSin;
    vec3_t vProject, vOfs;

    fRSqrd = fRadius * fRadius;

    VectorSubtract(vEnd, vStart, vDir);
    fLength = VectorNormalize(vDir);

    VectorSubtract(vCntr, vStart, vDiff);
    fDSqrd = DotProduct(vDiff, vDir);
    fDist  = VectorLengthSquared(vDiff);

    if (fDSqrd < 0 && fDist > fRSqrd) {
        return qfalse;
    }

    fLSqrd = fDist - fDSqrd * fDSqrd;
    if (fLSqrd > fRSqrd || fDSqrd > fLength && fDSqrd - fLength > fRadius) {
        return qfalse;
    }

    vOfs[0] = vStart[0] + vDir[0] * fDSqrd;
    vOfs[1] = vStart[1] + vDir[1] * fDSqrd;
    vOfs[2] = vStart[2] + vDir[2] * fDSqrd;
    VectorSubtract(vCntr, vOfs, vProject);

    fOfs = VectorLength(vProject) / fRadius;

    if (fOfs >= -0.5) {
        if (fOfs <= 0.5) {
            fAngSin = fOfs * (-0.531387674508458 * fOfs - 2.11e-14) + 1.00086138065435;
        } else {
            fAngSin = fOfs
                        * (((((-1507.55394345521 * fOfs + 6580.58002318442) * fOfs - 11860.0735285953) * fOfs
                             + 11290.7510782536)
                                * fOfs
                            - 5986.89654545347)
                               * fOfs
                           + 1675.66417006387)
                    - 192.426950291139;
        }
    } else {
        fAngSin = fOfs
                * (((((-337.31875783205 * fOfs - 1237.54375255107) * fOfs - 1802.11467325687) * fOfs - 1303.19904613494)
                        * fOfs
                    - 471.347871690988)
                       * fOfs
                   - 70.0883838161826);
    }

    pTrace->fraction = (fDSqrd - fRadius * fAngSin) / fLength;
    return qtrue;
}

/*
==================
CM_GetHitLocationInfo
==================
*/
const char *CM_GetHitLocationInfo(int i_iLocation, float *o_fRadius, vec3_t o_vOffset)
{
    if (i_iLocation < MAX_HITLOCATIONS) {
        *o_fRadius = fLocRadius[i_iLocation];
        VectorCopy(vLocOffset[i_iLocation], o_vOffset);
        return szLocArray[i_iLocation];
    } else {
        *o_fRadius = 8.0f;
        VectorClear(o_vOffset);
        return NULL;
    }
}

/*
==================
CM_GetHitLocationInfoSecondary
==================
*/
const char *CM_GetHitLocationInfoSecondary(int i_iLocation, float *o_fRadius, vec3_t o_vOffset)
{
    if (i_iLocation < MAX_HITLOCATIONS) {
        *o_fRadius = fLocRadius_Secondary[i_iLocation];
        VectorCopy(vLocOffset_Secondary[i_iLocation], o_vOffset);
        return szLocArray[i_iLocation];
    } else {
        *o_fRadius = 8.0f;
        VectorClear(o_vOffset);
        return NULL;
    }
}

/*
==================
CM_TraceDeepSimple
==================
*/
static qboolean CM_TraceDeepSimple(
    trace_t     *results,
    const vec3_t vStart,
    const vec3_t vEnd,
    int          iBrushMask,
    int          iEntContents,
    const vec3_t vEntMins,
    const vec3_t vEntMaxs,
    const vec3_t vEntAngles,
    vec3_t       vTransStart,
    vec3_t       vTransEnd
)
{
    vec3_t       vCntr;
    vec3_t       vTemp;
    vec3_t       vNewMins, vNewMaxs;
    vec3_t       vForward, vLeft, vUp;
    clipHandle_t clipHandle;

    vNewMins[0] = vEntMins[0] - 40.0;
    vNewMins[1] = vEntMins[1] - 40.0;
    vNewMins[2] = vEntMins[2] - 40.0;
    vNewMaxs[0] = vEntMaxs[0] + 40.0;
    vNewMaxs[1] = vEntMaxs[1] + 40.0;
    vNewMaxs[2] = vEntMaxs[2] + 40.0;

    clipHandle = CM_TempBoxModel(vNewMins, vNewMaxs, iEntContents);
    AngleVectorsLeft(vEntAngles, vForward, vLeft, vUp);

    VectorCopy(vTransStart, vTemp);
    vTransStart[0] = DotProduct(vTemp, vForward);
    vTransStart[1] = DotProduct(vTemp, vLeft);
    vTransStart[2] = DotProduct(vTemp, vUp);

    VectorCopy(vTransEnd, vTemp);
    vTransEnd[0] = DotProduct(vTemp, vForward);
    vTransEnd[1] = DotProduct(vTemp, vLeft);
    vTransEnd[2] = DotProduct(vTemp, vUp);

    // don't use mins and maxs
    VectorClear(vCntr);
    CM_BoxTrace(results, vTransStart, vTransEnd, vCntr, vCntr, clipHandle, iBrushMask, qfalse);

    if (results->fraction == 1.0 && !results->startsolid && !results->allsolid) {
        VectorCopy(vEnd, results->endpos);
        return qfalse;
    }

    return qtrue;
}

/*
==================
CM_TraceDeepSimple2
==================
*/
static qboolean CM_TraceDeepSimple2(
    trace_t             *results,
    const orientation_t *orPosition,
    vec3_t               vOffset,
    float                fRad,
    const char          *pszTagName,
    int                  iLocation,
    const vec3_t         vTransStart,
    const vec3_t         vTransEnd
)
{
    vec3_t vCntr;

    VectorCopy(orPosition->origin, vCntr);

    if (vOffset[0] != 0.0) {
        VectorMA(vCntr, vOffset[0], orPosition->axis[0], vCntr);
    }
    if (vOffset[1] != 0.0) {
        VectorMA(vCntr, vOffset[1], orPosition->axis[1], vCntr);
    }
    if (vOffset[2] != 0.0) {
        VectorMA(vCntr, vOffset[2], orPosition->axis[2], vCntr);
    }

    if (LineSegmentToSphereIntersect(results, fRad, vCntr, vTransStart, vTransEnd)) {
        return qtrue;
    }

    // get the secondary location if any
    if (!CM_GetHitLocationInfoSecondary(iLocation, &fRad, vOffset)) {
        return qfalse;
    }

    VectorCopy(orPosition->origin, vCntr);

    if (vOffset[0] != 0.0) {
        VectorMA(vCntr, vOffset[0], orPosition->axis[0], vCntr);
    }
    if (vOffset[1] != 0.0) {
        VectorMA(vCntr, vOffset[1], orPosition->axis[1], vCntr);
    }
    if (vOffset[2] != 0.0) {
        VectorMA(vCntr, vOffset[2], orPosition->axis[2], vCntr);
    }

    if (LineSegmentToSphereIntersect(results, fRad, vCntr, vTransStart, vTransEnd)) {
        return qtrue;
    }

    return qfalse;
}

/*
==================
CM_TraceDeepFail
==================
*/
static void CM_TraceDeepFail(trace_t *results, const vec3_t vEnd)
{
    results->fraction   = 1.0;
    results->allsolid   = qfalse;
    results->startsolid = qfalse;
    VectorCopy(vEnd, results->endpos);
    results->entityNum = ENTITYNUM_NONE;
    results->location  = LOCATION_FAIL;
    results->ent       = NULL;
}

/*
==================
CM_TraceDeepSuccess
==================
*/
static void CM_TraceDeepSuccess(
    trace_t *results, const vec3_t vStart, const vec3_t vEnd, int iEntNum, int iEntContents, int iLocation
)
{
    results->endpos[0]  = vStart[0] + results->fraction * (vEnd[0] - vStart[0]);
    results->endpos[1]  = vStart[1] + results->fraction * (vEnd[1] - vStart[1]);
    results->endpos[2]  = vStart[2] + results->fraction * (vEnd[2] - vStart[2]);
    results->allsolid   = qfalse;
    results->startsolid = qfalse;
    results->contents   = iEntContents;
    results->entityNum  = iEntNum;
    results->location   = iLocation;
    results->ent        = NULL;
}

/*
==================
SV_TraceDeep_DebugDraw
==================
*/
void SV_TraceDeep_DebugDraw(gentity_t *touch, orientation_t& orTag, int iLocation, qboolean bHit)
{
    int           i;
    float         fRad;
    vec3_t        vOffset;
    vec3_t        vCntr;
    orientation_t orEnt;
    orientation_t orPosition;
    const char   *pszLocationName;

    if (!sv_deeptracedebug->integer) {
        return;
    }

    VectorCopy(touch->s.origin, orEnt.origin);
    AngleVectors(touch->s.angles, orEnt.axis[0], orEnt.axis[1], orEnt.axis[2]);
    VectorInverse(orEnt.axis[1]);

    pszLocationName = CM_GetHitLocationInfo(iLocation, &fRad, vOffset);

    if (bHit) {
        Com_Printf("Hit %i '%s'\n", iLocation, pszLocationName);
    }

    // get the orientation
    VectorCopy(orEnt.origin, orPosition.origin);

    for (i = 0; i < 3; i++) {
        VectorMA(orPosition.origin, orEnt.origin[i], orEnt.axis[i], orPosition.origin);
    }
    MatrixMultiply(orTag.axis, orEnt.axis, orPosition.axis);

    VectorCopy(orPosition.origin, vCntr);

    if (vOffset[0] != 0.0) {
        VectorMA(vCntr, vOffset[0], orPosition.axis[0], vCntr);
    }
    if (vOffset[1] != 0.0) {
        VectorMA(vCntr, vOffset[1], orPosition.axis[1], vCntr);
    }
    if (vOffset[2] != 0.0) {
        VectorMA(vCntr, vOffset[2], orPosition.axis[2], vCntr);
    }

    if (bHit) {
        ge->DebugCircle(vCntr, fRad, 1.0, 0.5, 0.0, 1.0, qfalse);
    } else {
        ge->DebugCircle(vCntr, fRad, 0.0, 0.5, 1.0, 1.0, qfalse);
    }

    // get the secondary location if any
    if (!CM_GetHitLocationInfoSecondary(iLocation, &fRad, vOffset)) {
        return;
    }

    VectorCopy(orPosition.origin, vCntr);

    if (vOffset[0] != 0.0) {
        VectorMA(vCntr, vOffset[0], orPosition.axis[0], vCntr);
    }
    if (vOffset[1] != 0.0) {
        VectorMA(vCntr, vOffset[1], orPosition.axis[1], vCntr);
    }
    if (vOffset[2] != 0.0) {
        VectorMA(vCntr, vOffset[2], orPosition.axis[2], vCntr);
    }

    if (bHit) {
        ge->DebugCircle(vCntr, fRad, 1.0, 0.0, 0.5, 1.0, qfalse);
    } else {
        ge->DebugCircle(vCntr, fRad, 0.5, 0.0, 1.0, 1.0, qfalse);
    }
}

/*
==================
SV_BodyPart

Brutal gore: he's hit; where, by his real shape (cm_bodypart.h) and not by which of the balls was
tried first. Single player only, and not the player himself; the balls' own answer for a dog, or a
model without a man's bones.
==================
*/
static int SV_BodyPart(gentity_t *touch, dtiki_t *tiki, const vec3_t vTransStart, const vec3_t vTransEnd, int iLocation)
{
    static cvar_t *sv_bodyParts;
    float          j[BP_JOINTS][3];
    orientation_t  head, or_;
    vec3_t         dir;
    int            i, found;

    if (!sv_bodyParts) {
        sv_bodyParts = Cvar_Get("sv_bodyParts", "1", CVAR_ARCHIVE);
    }
    if (!sv_bodyParts->integer || Cvar_VariableIntegerValue("g_gametype") != 0 || touch->client
        || tiki->GetBoneNumFromName("Bip01 Tail") != -1) {
        return iLocation;
    }
    for (i = 0; i < BP_JOINTS; i++) {
        const int bone = tiki->GetBoneNumFromName(bpJointNames[i]);
        if (bone == -1) {
            return iLocation;
        }
        or_ = ge->TIKI_Orientation(touch, bone);
        VectorCopy(or_.origin, j[i]);
        if (i == BP_HEAD) {
            head = or_;
        }
    }
    VectorSubtract(vTransEnd, vTransStart, dir);
    if (VectorNormalize(dir) <= 0) {
        return iLocation;
    }
    found = BP_Find(vTransStart, dir, j, head.axis[0], head.axis[1]);
    if (found < 0 || (found == 0 && iLocation == 1)) {
        return iLocation; // (the head: the helmet's part of it, as the balls had it)
    }
    if (found >= 7) {
        // (an arm in the way, or a leg: where it goes on to is what counts, if that kills)
        i = BP_Behind(vTransStart, dir, j, head.axis[0], head.axis[1]);
        if (i >= 0) {
            return i;
        }
    }
    return found;
}

/*
==============================================================================

Brutal gore: the player's rounds against the real shape of a man

What is drawn is what is hit: his model's own triangles, in the pose and at the place the player saw him in when he
fired. The client draws everybody between the last two server frames, up to a twentieth of a second ago (a running man
is ten units on by then), so the last frames are remembered, and he is put back to the time of the player's last command.
Single player, the player's own rounds only (sv_meshHits 1); everybody else's go by the stock balls.

==============================================================================
*/
#define DEEP_FRAMES 4

typedef struct {
    int         time;
    dtiki_t    *tiki;
    int         usageIndex;
    vec3_t      origin, angles;
    float       scale, actionWeight;
    frameInfo_t frameInfo[MAX_FRAMEINFOS];
    int         bone_tag[NUM_BONE_CONTROLLERS];
    quat_t      bone_quat[NUM_BONE_CONTROLLERS];
} deepFrame_t;

typedef struct {
    int   time, bone;
    float local[3];
} deepHit_t;

static deepFrame_t deepFrames[MAX_GENTITIES][DEEP_FRAMES];
static int         deepNext[MAX_GENTITIES];
static deepHit_t   deepHits[MAX_GENTITIES];
static int         deepShooter = -1; // whose round is on its way (gone through someone, it is traced as that one's)

void SV_DeepShooter(int entnum)
{
    deepShooter = entnum;
}

qboolean SV_DeepByMesh(int iShooter)
{
    static cvar_t *sv_meshHits, *gametype;

    if (!sv_meshHits) {
        sv_meshHits = Cvar_Get("sv_meshHits", "1", CVAR_ARCHIVE);
        gametype    = Cvar_Get("g_gametype", "0", 0);
    }
    return sv_meshHits->integer && !gametype->integer && (iShooter == 0 || deepShooter == 0) && svs.clients ? qtrue : qfalse;
}

static void SV_DeepTake(const gentity_t *ent, deepFrame_t *f)
{
    f->time       = svs.time;
    f->tiki       = ent->tiki;
    f->usageIndex = ent->s.usageIndex;
    VectorCopy(ent->s.origin, f->origin);
    VectorCopy(ent->s.angles, f->angles);
    f->scale        = ent->s.scale;
    f->actionWeight = ent->s.actionWeight;
    memcpy(f->frameInfo, ent->s.frameInfo, sizeof(f->frameInfo));
    memcpy(f->bone_tag, ent->s.bone_tag, sizeof(f->bone_tag));
    memcpy(f->bone_quat, ent->s.bone_quat, sizeof(f->bone_quat));
}

// after each server frame
void SV_DeepRemember(void)
{
    int i;

    if (!SV_DeepByMesh(0)) {
        return;
    }
    for (i = 1; i < ge->num_entities && i < MAX_GENTITIES; i++) {
        const gentity_t *ent = SV_GentityNum(i);

        if (!ent->inuse || !ent->tiki || !ent->tiki->a || !ent->tiki->a->bIsCharacter) {
            deepFrames[i][0].tiki = deepFrames[i][1].tiki = deepFrames[i][2].tiki = deepFrames[i][3].tiki = NULL;
            continue;
        }
        SV_DeepTake(ent, &deepFrames[i][deepNext[i]]);
        deepNext[i] = (deepNext[i] + 1) % DEEP_FRAMES;
    }
}

// him as the client drew him at that time (cg_ents.c CG_CalcEntityLerpPositions, cg_modelanim.c CG_InterpolateAnimParms)
static void SV_DeepShown(const gentity_t *ent, int when, deepFrame_t *out)
{
    const deepFrame_t *from = NULL, *to = NULL;
    vec3_t             d;
    float              t;
    int                i;

    for (i = 0; i < DEEP_FRAMES; i++) {
        const deepFrame_t *f = &deepFrames[ent->s.number][i];
        if (f->tiki != ent->tiki || f->time > svs.time || f->time < svs.time - 1000) {
            continue;
        }
        if (f->time <= when && (!from || f->time > from->time)) {
            from = f;
        }
        if (f->time > when && (!to || f->time < to->time)) {
            to = f;
        }
    }
    if (!from && !to) {
        SV_DeepTake(ent, out);
        return;
    }
    if (!from || !to) {
        *out = from ? *from : *to;
        return;
    }
    *out = *from;
    VectorSubtract(to->origin, from->origin, d);
    if (VectorLengthSquared(d) > 128 * 128) {
        return; // (put somewhere else, he didn't walk there)
    }
    t = (float)(when - from->time) / (to->time - from->time);
    for (i = 0; i < 3; i++) {
        out->origin[i] = from->origin[i] + d[i] * t;
        out->angles[i] = from->angles[i] + AngleNormalize180(to->angles[i] - from->angles[i]) * t;
    }
    memcpy(out->bone_tag, to->bone_tag, sizeof(out->bone_tag));
    for (i = 0; i < NUM_BONE_CONTROLLERS; i++) {
        SlerpQuaternion((float *)from->bone_quat[i], (float *)to->bone_quat[i], t, out->bone_quat[i]);
    }
    if (from->usageIndex != to->usageIndex) {
        return;
    }
    out->actionWeight = from->actionWeight + (to->actionWeight - from->actionWeight) * t;
    for (i = 0; i < MAX_FRAMEINFOS; i++) {
        const frameInfo_t *a = &from->frameInfo[i], *b = &to->frameInfo[i];
        frameInfo_t       *o = &out->frameInfo[i];
        const float        secs = (to->time - from->time) / 1000.0f;

        if (b->weight) {
            o->index = b->index;
            if (a->index == b->index && a->weight) {
                o->weight = a->weight + (b->weight - a->weight) * t;
                if (b->time >= a->time) {
                    o->time = a->time + (b->time - a->time) * t;
                } else {
                    const float len = TIKI_Anim_Time(ent->tiki, b->index);
                    o->time         = len > 0 ? fmod(a->time + (len + b->time - a->time) * t, len) : 0;
                }
            } else {
                o->time   = Q_max(0, b->time - secs * (1 - t));
                o->weight = b->weight;
            }
        } else if (a->index == b->index) {
            const float len = TIKI_Anim_Time(ent->tiki, a->index);
            o->time         = Q_min(len, a->time + secs * t);
            o->weight       = a->weight * (1 - t);
        } else {
            o->weight = 0;
        }
    }
}

// which bone it met him on last, and where on it (its own axes, the model's units); once
qboolean SV_DeepHit(int entnum, int *bone, float *local)
{
    deepHit_t *h;

    if (entnum < 0 || entnum >= MAX_GENTITIES) {
        return qfalse;
    }
    h = &deepHits[entnum];
    if (h->bone < 0 || !h->time || h->time != svs.time) {
        return qfalse;
    }
    h->time = 0;
    *bone   = h->bone;
    VectorCopy(h->local, local);
    return qtrue;
}

static qboolean SV_RayTriangle(const float *o, const float *d, const float *A, const float *B, const float *C, float *t, float *u, float *v)
{
    vec3_t e1, e2, h, w, q;
    float  det;

    VectorSubtract(B, A, e1);
    VectorSubtract(C, A, e2);
    CrossProduct(d, e2, h);
    det = DotProduct(e1, h);
    if (det > -1e-7f && det < 1e-7f) {
        return qfalse;
    }
    VectorSubtract(o, A, w);
    *u = DotProduct(w, h) / det;
    if (*u < 0 || *u > 1) {
        return qfalse;
    }
    CrossProduct(w, e1, q);
    *v = DotProduct(d, q) / det;
    if (*v < 0 || *u + *v > 1) {
        return qfalse;
    }
    *t = DotProduct(e2, q) / det;
    return *t >= 0 ? qtrue : qfalse;
}

// a bone's part of him, for an arm from the elbow down and a leg; -1 for the rest
static int SV_LimbOf(const char *name)
{
    const int left = Q_stristr(name, " L ") ? 1 : 0;

    if (Q_stristr(name, "Finger") || Q_stristr(name, "Hand")) {
        return 15 + left;
    }
    if (Q_stristr(name, "Forearm")) {
        return 11 + left;
    }
    if (Q_stristr(name, "Calf")) {
        return 13 + left;
    }
    if (Q_stristr(name, "Foot") || Q_stristr(name, "Toe")) {
        return 17 + left;
    }
    return -1;
}

/*
==================
SV_MeshTrace

1: he is hit (results), 0: he is missed, -1: he has no mesh to go by
==================
*/
static int SV_MeshTrace(trace_t *results, const vec3_t vStart, const vec3_t vEnd, int iBrushMask, gentity_t *touch)
{
    static std::vector<float> verts;
    static std::vector<int>   vertBone;
    static std::vector<char>  frameMem;
    dtiki_t                  *tiki = touch->tiki;
    deepFrame_t               shown;
    skelAnimFrame_t          *frame;
    skeletor_c               *skel;
    vec3_t                    axis[3], from, to, along, side, up, unit, tmp, hitPoint;
    vec3_t                    entFrom, entTo, entDir;
    float                     scale, length, best = 1e9f;
    int                       numBones, mesh, s, i, k, pass, surfNum, bestBone = -1, location = -1;
    qboolean                  any = qfalse, man = qtrue, close = qfalse;

    if (!tiki || !tiki->numMeshes) {
        return -1;
    }
    deepHits[touch->s.number].bone = -1;
    skel                           = (skeletor_c *)TIKI_GetSkeletor(tiki, touch->s.number);
    numBones                       = tiki->m_boneList.NumChannels();
    if (!skel || numBones <= 0) {
        return -1;
    }
    SV_DeepShown(touch, svs.clients[0].lastUsercmd.serverTime, &shown);
    scale = tiki->load_scale * (shown.scale > 0 ? shown.scale : 1.0f);

    // near him at all
    VectorSubtract(vStart, shown.origin, entFrom);
    VectorSubtract(vEnd, shown.origin, entTo);
    if (!CM_TraceDeepSimple(
            results, vStart, vEnd, iBrushMask, touch->r.contents, touch->r.mins, touch->r.maxs, shown.angles, entFrom, entTo
        )) {
        return 0;
    }

    // his bones (a living man the client has as a ragdoll has that one's: the pose set here doesn't touch it)
    TIKI_SetPoseInternal(skel, shown.frameInfo, shown.bone_tag, shown.bone_quat, shown.actionWeight);
    frameMem.resize(sizeof(skelAnimFrame_t) + (numBones + 1) * sizeof(SkelMat4));
    frame = (skelAnimFrame_t *)&frameMem[0];
    skel->GetFrame(frame);
    TIKI_SetPoseInternal(skel, touch->s.frameInfo, touch->s.bone_tag, touch->s.bone_quat, touch->s.actionWeight);

    // the round in his model's own space
    for (k = 0; k < 3; k++) {
        from[k] = entFrom[k] / scale - tiki->load_origin[k];
        to[k]   = entTo[k] / scale - tiki->load_origin[k];
    }
    VectorSubtract(to, from, along);
    VectorCopy(along, unit);
    length = VectorNormalize(unit);
    if (length <= 0) {
        return -1;
    }
    for (i = 0; i < numBones && !close; i++) {
        VectorSubtract(frame->bones[i].val[3], from, tmp);
        VectorMA(tmp, -DotProduct(tmp, unit), unit, tmp);
        close = VectorLengthSquared(tmp) * scale * scale < 24 * 24 ? qtrue : qfalse;
    }

    // his skin as it is drawn
    verts.clear();
    vertBone.clear();
    for (mesh = 0, surfNum = 0; mesh < tiki->numMeshes; mesh++) {
        const skelHeaderGame_t  *sk = TIKI_GetSkel(tiki->mesh[mesh]);
        const skelSurfaceGame_t *surf;

        if (!sk) {
            continue;
        }
        for (s = 0, surf = sk->pSurfaces; s < sk->numSurfaces && surf; s++, surfNum++, surf = surf->pNext) {
            const skeletorVertex_t *v = surf->pVerts;

            if (!v || !surf->pTriangles || surf->numTriangles <= 0) {
                continue;
            }
            any = qtrue;
            if (!close || (surfNum < MAX_MODEL_SURFACES && (touch->s.surfaces[surfNum] & MDL_SURFACE_NODRAW))) {
                continue;
            }
            const int base = (int)vertBone.size();
            for (i = 0; i < surf->numVerts; i++) {
                const skelWeight_t *w =
                    (const skelWeight_t *)((const byte *)v + sizeof(skeletorVertex_t) + sizeof(skeletorMorph_t) * v->numMorphs);
                float out[3] = {0, 0, 0}, most = -1;
                int   bone = -1;

                for (k = 0; k < v->numWeights; k++, w++) {
                    const int b = mesh > 0 ? tiki->m_boneList.LocalChannel(sk->pBones[w->boneIndex].channel) : w->boneIndex;
                    if (b < 0 || b >= numBones) {
                        continue;
                    }
                    const SkelMat4& m = frame->bones[b];
                    for (int c = 0; c < 3; c++) {
                        out[c] += (w->offset[0] * m.val[0][c] + w->offset[1] * m.val[1][c] + w->offset[2] * m.val[2][c] + m.val[3][c])
                                * w->boneWeight;
                    }
                    if (w->boneWeight > most) {
                        most = w->boneWeight;
                        bone = b;
                    }
                }
                verts.push_back(out[0]);
                verts.push_back(out[1]);
                verts.push_back(out[2]);
                vertBone.push_back(bone);
                v = (const skeletorVertex_t *)w;
            }
            // through its middle, else by its edge: a round has some thickness
            for (pass = 0; pass < 5; pass++) {
                vec3_t o;

                if (pass && best < 1e8f) {
                    break;
                }
                VectorCopy(from, o);
                if (pass) {
                    PerpendicularVector(side, unit);
                    CrossProduct(unit, side, up);
                    VectorMA(o, (pass == 1 ? 0.4f : pass == 2 ? -0.4f : 0) / scale, side, o);
                    VectorMA(o, (pass == 3 ? 0.4f : pass == 4 ? -0.4f : 0) / scale, up, o);
                }
                for (i = 0; i < surf->numTriangles; i++) {
                    const int A = base + surf->pTriangles[i * 3], B = base + surf->pTriangles[i * 3 + 1],
                              C = base + surf->pTriangles[i * 3 + 2];
                    float t, u, w;

                    if (SV_RayTriangle(o, along, &verts[A * 3], &verts[B * 3], &verts[C * 3], &t, &u, &w) && t <= 1 && t < best) {
                        best     = t;
                        bestBone = vertBone[u + w < 0.5f ? A : u > w ? B : C];
                    }
                }
            }
        }
    }
    if (!any) {
        return -1;
    }
    if (best > 1 || bestBone < 0) {
        CM_TraceDeepFail(results, vEnd);
        return 0;
    }

    // where on that bone
    {
        const SkelMat4& m = frame->bones[bestBone];
        VectorMA(from, best, along, hitPoint);
        VectorSubtract(hitPoint, m.val[3], tmp);
        deepHits[touch->s.number].time = svs.time;
        deepHits[touch->s.number].bone = bestBone;
        for (k = 0; k < 3; k++) {
            deepHits[touch->s.number].local[k] = DotProduct(tmp, m.val[k]);
        }
    }

    // which part of him that is
    {
        float       j[BP_JOINTS][3];
        const char *name = tiki->GetBoneNameFromNum(bestBone);
        const int   limb = SV_LimbOf(name ? name : "");
        int         head = -1;

        for (i = 0; i < BP_JOINTS; i++) {
            const int b = tiki->GetBoneNumFromName(bpJointNames[i]);
            if (b < 0) {
                man = qfalse;
                break;
            }
            if (i == BP_HEAD) {
                head = b;
            }
            for (k = 0; k < 3; k++) {
                j[i][k] = (frame->bones[b].val[3][k] + tiki->load_origin[k]) * scale;
            }
        }
        if (man && tiki->GetBoneNumFromName("Bip01 Tail") == -1) {
            VectorSubtract(entTo, entFrom, entDir);
            VectorNormalize(entDir);
            location = BP_Find(entFrom, entDir, j, frame->bones[head].val[0], frame->bones[head].val[1], 1e8f);
            if (limb >= 0 && location < 7) {
                location = limb;
            } else if (limb < 0 && name && location >= 11
                       && (Q_stristr(name, "Spine") || Q_stristr(name, "Head") || Q_stristr(name, "Neck") || Q_stristr(name, "Clavicle")
                           || Q_stristr(name, "Pelvis"))) {
                location = BP_Find(entFrom, entDir, j, frame->bones[head].val[0], frame->bones[head].val[1], 1e8f, 0);
            }
            if (location >= 7) {
                i = BP_Behind(entFrom, entDir, j, frame->bones[head].val[0], frame->bones[head].val[1]);
                if (i >= 0) {
                    location = i;
                }
            }
        }
        // (a dog, and the helmet's part of the head: by the balls)
        if (location <= 0) {
            for (i = 0; i < (location == 0 ? 2 : MAX_HITLOCATIONS); i++) {
                orientation_t or_;
                float         rad;
                vec3_t        offset;
                trace_t       t;
                const char   *tag = CM_GetHitLocationInfo(i, &rad, offset);
                const int     b   = tiki->GetBoneNumFromName(tag);

                if (b < 0) {
                    continue;
                }
                for (k = 0; k < 3; k++) {
                    or_.origin[k] = (frame->bones[b].val[3][k] + tiki->load_origin[k]) * scale;
                    VectorCopy(frame->bones[b].val[k], or_.axis[k]);
                }
                if (CM_TraceDeepSimple2(&t, &or_, offset, rad, tag, i, entFrom, entTo)) {
                    location = i;
                    break;
                }
            }
            if (location < 0) {
                location = limb >= 0 ? limb : name && Q_stristr(name, "Head") ? 0 : 4;
            }
        }
    }

    results->fraction = best;
    CM_TraceDeepSuccess(results, vStart, vEnd, touch->s.number, touch->r.contents, location);
    return 1;
}

/*
==================
SV_TraceDeep
==================
*/
void SV_TraceDeep(
    trace_t *results, const vec3_t vStart, const vec3_t vEnd, int iBrushMask, gentity_t *touch, int iShooter
)
{
    int           iLocation, iBoneNum;
    float         fRad;
    vec3_t        vOffset;
    orientation_t orPosition;
    const char   *pszTagName;
    dtiki_t      *tiki;
    vec3_t        vTransStart, vTransEnd;

    if (SV_DeepByMesh(iShooter)) {
        const int met = SV_MeshTrace(results, vStart, vEnd, iBrushMask, touch);
        if (met > 0) {
            return; // (hit, by his real shape)
        }
        // missed his drawn shape: the stock balls still count, so the player's round is never lost to the mesh test
        // (a man running, or far off, is drawn a moment later than he was posed here, and a round that the game
        // has always counted as a hit went through him to the wall behind)
    }

    // subtract the origin
    VectorSubtract(vStart, touch->s.origin, vTransStart);
    VectorSubtract(vEnd, touch->s.origin, vTransEnd);

    // check if something was not hit first
    if (!CM_TraceDeepSimple(
            results,
            vStart,
            vEnd,
            iBrushMask,
            touch->r.contents,
            touch->r.mins,
            touch->r.maxs,
            touch->s.angles,
            vTransStart,
            vTransEnd
        )) {
        return;
    }

    tiki = touch->tiki;

    // trace through each locations
    for (iLocation = 0; iLocation < MAX_HITLOCATIONS; iLocation++) {
        pszTagName = CM_GetHitLocationInfo(iLocation, &fRad, vOffset);
        iBoneNum   = tiki->GetBoneNumFromName(pszTagName);

        if (iBoneNum == -1) {
            continue;
        }

        // retrieve the orientation from the game dll
        orPosition = ge->TIKI_Orientation(touch, iBoneNum);

        // check if the tag was hit
        if (CM_TraceDeepSimple2(results, &orPosition, vOffset, fRad, pszTagName, iLocation, vTransStart, vTransEnd)) {
            SV_TraceDeep_DebugDraw(touch, orPosition, iLocation, qtrue);

            // set the location
            iLocation = SV_BodyPart(touch, tiki, vTransStart, vTransEnd, iLocation);
            CM_TraceDeepSuccess(results, vStart, vEnd, touch->s.number, touch->r.contents, iLocation);
            return;
        }

        SV_TraceDeep_DebugDraw(touch, orPosition, iLocation, qfalse);
    }

    // fail
    CM_TraceDeepFail(results, vEnd);
}

/*
==================
CL_CheckWeights
==================
*/
qboolean CL_CheckWeights(refEntity_t *ent)
{
    int i;

    if (!ent->tiki) {
        return qtrue;
    }

    for (i = 0; i < MAX_FRAMEINFOS; i++) {
        if (ent->frameInfo[i].weight > 0.0f) {
            return qtrue;
        }
    }

    return qfalse;
}

#ifdef CLIENT

/*
==================
CL_TraceDeep
==================
*/
qboolean CL_TraceDeep(
    trace_t     *results,
    const vec3_t vStart,
    const vec3_t vEnd,
    int          iBrushMask,
    int          iEntNum,
    int          iEntContents,
    const vec3_t vEntMins,
    const vec3_t vEntMaxs,
    const vec3_t vEntOrigin,
    const vec3_t vEntAngles,
    refEntity_t *model
)
{
    int           iLocation, iBoneNum;
    float         fRad;
    vec3_t        vOffset;
    orientation_t orPosition;
    const char   *pszTagName;
    dtiki_t      *tiki;
    vec3_t        vTransStart, vTransEnd;

    // subtract the origin
    VectorSubtract(vStart, vEntOrigin, vTransStart);
    VectorSubtract(vEnd, vEntOrigin, vTransEnd);

    // check if something was not hit first
    if (!CM_TraceDeepSimple(
            results, vStart, vEnd, iBrushMask, iEntContents, vEntMins, vEntMaxs, vEntAngles, vTransStart, vTransEnd
        )) {
        return qfalse;
    }

    tiki = model->tiki;

    // trace through each locations
    for (iLocation = 0; iLocation < MAX_HITLOCATIONS; iLocation++) {
        pszTagName = CM_GetHitLocationInfo(iLocation, &fRad, vOffset);
        iBoneNum   = tiki->GetBoneNumFromName(pszTagName);

        if (iBoneNum == -1) {
            continue;
        }

        // retrieve the orientation from the game dll
        orPosition = re.TIKI_Orientation(model, iBoneNum);

        // check if the tag was hit
        if (CM_TraceDeepSimple2(results, &orPosition, vOffset, fRad, pszTagName, iLocation, vTransStart, vTransEnd)) {
            // set the location
            CM_TraceDeepSuccess(results, vStart, vEnd, iEntNum, iEntContents, iLocation);
            return qtrue;
        }
    }

    // fail
    CM_TraceDeepFail(results, vEnd);
    return qfalse;
}

#endif
