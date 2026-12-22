/*
===========================================================================
Copyright (C) 2023 the OpenMoHAA team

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

// tiki_tag.cpp : TIKI Tag

#include "q_shared.h"
#include "qcommon.h"
#include "../skeletor/skeletor.h"
#include "tiki_cache.h"
#include "tiki_tag.h"

/*
===============
TIKI_Tag_NameToNum
===============
*/
int TIKI_Tag_NameToNum(dtiki_t *pmdl, const char *name)
{
    return pmdl->GetBoneNumFromName(name);
}

/*
===============
TIKI_Tag_NumToName
===============
*/
const char *TIKI_Tag_NumToName(dtiki_t *pmdl, int iTagNum)
{
    return pmdl->GetBoneNameFromNum(iTagNum);
}

/*
===============
TIKI_TransformInternal
===============
*/
SkelMat4 *TIKI_TransformInternal(dtiki_t *tiki, int entnum, int tagnum)
{
    skeletor_c *skeletor;

    if (tagnum < 0 || !tiki || tagnum >= tiki->m_boneList.NumChannels()) {
        return NULL;
    }

    skeletor = (skeletor_c *)TIKI_GetSkeletor(tiki, entnum);
    if (!skeletor) {
        return NULL;
    }

    return &skeletor->GetBoneFrame(tagnum);
}

/*
===============
TIKI_IsOnGroundInternal
===============
*/
qboolean TIKI_IsOnGroundInternal(dtiki_t *tiki, int entnum, int tagnum, float threshold)
{
    skeletor_c *skeletor;

    if (tagnum < 0 || !tiki || tagnum >= tiki->m_boneList.NumChannels()) {
        return qfalse;
    }

    skeletor = (skeletor_c *)TIKI_GetSkeletor(tiki, entnum);
    return skeletor->IsBoneOnGround(tagnum, threshold);
}

/*
===============
TIKI_OrientationInternal
===============
*/
orientation_t TIKI_OrientationInternal(dtiki_t *tiki, int entnum, int tagnum, float scale)
{
    if (tagnum < 0 || !tiki || tagnum >= tiki->m_boneList.NumChannels()) {
        return orientation_t {};
    }

    const skeletor_c *skeletor   = (skeletor_c *)TIKI_GetSkeletor(tiki, entnum);
    if (!skeletor) {
        return orientation_t {};
    }

    const SkelMat4  & pTransform = skeletor->GetBoneFrame(tagnum);

    orientation_t orient;
    orient.origin[0] = (pTransform.val[3][0] + tiki->load_origin[0]) * (scale * tiki->load_scale);
    orient.origin[1] = (pTransform.val[3][1] + tiki->load_origin[1]) * (scale * tiki->load_scale);
    orient.origin[2] = (pTransform.val[3][2] + tiki->load_origin[2]) * (scale * tiki->load_scale);
    memcpy(orient.axis, pTransform.val, sizeof(orient.axis));

    return orient;
}

/*
===============
TIKI_SetPoseInternal
===============
*/
void TIKI_SetPoseInternal(
    void *skeletor, const frameInfo_t *frameInfo, const int *bone_tag, const vec4_t *bone_quat, float actionWeight
)
{
    skeletor_c *skel = (skeletor_c *)skeletor;
    skel->SetPose(frameInfo, bone_tag, bone_quat, actionWeight);
}

/*
===============
TIKI_GetRadiusInternal
===============
*/
float TIKI_GetRadiusInternal(dtiki_t *tiki, int entnum, float scale)
{
    skeletor_c *skeletor = (skeletor_c *)TIKI_GetSkeletor(tiki, entnum);
    return skeletor->GetRadius() * tiki->load_scale * scale;
}

/*
===============
TIKI_GetCentroidRadiusInternal
===============
*/
float TIKI_GetCentroidRadiusInternal(dtiki_t *tiki, int entnum, float scale, float *centroid)
{
    skeletor_c *skeletor = (skeletor_c *)TIKI_GetSkeletor(tiki, entnum);
    return skeletor->GetCentroidRadius(centroid) * tiki->load_scale * scale;
}

/*
===============
TIKI_GetFrameInternal
===============
*/
void TIKI_GetFrameInternal(dtiki_t *tiki, int entnum, skelAnimFrame_t *newFrame)
{
    skeletor_c *skeletor = (skeletor_c *)TIKI_GetSkeletor(tiki, entnum);
    skeletor->GetFrame(newFrame);
}

/*
===============
TIKI_SetEyeTargetPos
===============
*/
void TIKI_SetEyeTargetPos(dtiki_t *tiki, int entnum, vec3_t pos)
{
    skeletor_c *skeletor = (skeletor_c *)TIKI_GetSkeletor(tiki, entnum);
    skeletor->SetEyeTargetPos(pos);
}

/*
==============================================================================

Brutally MoHAA: the skeleton for the ragdolls

Bones are 12 floats each: three axis rows, then the origin, in the model's space with its load
origin and scale applied (as TIKI_OrientationInternal gives a tag).

==============================================================================
*/

/*
===============
TIKI_GetSkeletonInternal

The number of bones; their parents (-1: none), names (nameLen chars each) and pose as it was
last set, each where non-NULL, for at most maxBones of them
===============
*/
int TIKI_GetSkeletonInternal(
    dtiki_t *tiki, int entnum, float scale, int maxBones, int *parents, char *names, int nameLen, float *bones
)
{
    skeletor_c *skeletor;
    int         numBones;
    int         i, k;
    float       s;

    if (!tiki) {
        return 0;
    }

    skeletor = (skeletor_c *)TIKI_GetSkeletor(tiki, entnum);
    if (!skeletor) {
        return 0;
    }

    numBones = tiki->m_boneList.NumChannels();
    s        = scale * tiki->load_scale;

    for (i = 0; i < numBones && i < maxBones; i++) {
        if (parents) {
            parents[i] = skeletor->GetBoneParent(i);
        }
        if (names && nameLen > 0) {
            const char *name = tiki->GetBoneNameFromNum(i);
            Q_strncpyz(names + i * nameLen, name ? name : "", nameLen);
        }
        if (bones) {
            const SkelMat4& m = skeletor->GetBoneFrame(i);
            float          *b = bones + i * 12;
            for (k = 0; k < 3; k++) {
                b[k * 3 + 0] = m.val[k][0];
                b[k * 3 + 1] = m.val[k][1];
                b[k * 3 + 2] = m.val[k][2];
                b[9 + k]     = (m.val[3][k] + tiki->load_origin[k]) * s;
            }
        }
    }

    return numBones;
}

/*
===============
TIKI_SetRagdollPoseInternal

The bones (as TIKI_GetSkeletonInternal gives them) replace the animation until cleared
(bones NULL or numBones 0)
===============
*/
void TIKI_SetRagdollPoseInternal(dtiki_t *tiki, int entnum, float scale, const float *bones, int numBones)
{
    static float *raw;
    static int    rawSize;
    skeletor_c   *skeletor;
    int           i, k;
    float         s;

    if (!tiki) {
        return;
    }

    skeletor = (skeletor_c *)TIKI_GetSkeletor(tiki, entnum);
    if (!skeletor) {
        return;
    }

    if (!bones || numBones <= 0) {
        skeletor->SetRagdollPose(NULL, 0);
        return;
    }

    if (numBones > rawSize) {
        free(raw);
        rawSize = numBones;
        raw     = (float *)malloc(sizeof(float) * 12 * rawSize);
    }

    s = scale * tiki->load_scale;
    if (s < 0.0001f) {
        s = 0.0001f;
    }

    for (i = 0; i < numBones; i++) {
        const float *in  = bones + i * 12;
        float       *out = raw + i * 12;
        for (k = 0; k < 9; k++) {
            out[k] = in[k];
        }
        for (k = 0; k < 3; k++) {
            out[9 + k] = in[9 + k] / s - tiki->load_origin[k];
        }
    }

    skeletor->SetRagdollPose(raw, numBones);
}
