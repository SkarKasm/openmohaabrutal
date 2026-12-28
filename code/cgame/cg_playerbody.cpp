/*
===========================================================================
Copyright (C) 2026 the OpenMoHAA team

This file is part of OpenMoHAA source code.

OpenMoHAA source code is free software; you can redistribute it
and/or modify it under the terms of the GNU General Public License as
published by the Free Software Foundation; either version 2 of the License,
or (at your option) any later version.
===========================================================================
*/

// cg_playerbody.cpp -- the player's own body in first person (Brutally MoHAA)
//
// Look down, and there are your legs, boots and uniform. The model the other players and the
// mirrors see, in the animation the server has it in, a little behind the eyes. Its head is folded
// away into the neck (the eyes would be inside it), and its arms, shoulders and all, into the chest
// while the view model's own arms are shown (folded only from the upper arm down, the shoulders,
// which hang on the collarbones, stayed: two stumps swinging about in front of him as he aimed).
// It is wounded as the enemies are (cg_brutalgore.cpp CG_BrutalGore_Player). Its neck is kept just behind and below the eyes (cg_playerBodyBehind,
// units behind them; -1: placed cg_playerBodyBack behind his origin, as before), so a crouch that
// leans his trunk forward doesn't put his chest in the camera. cg_playerBody 0: none, as the game had it.

#include "cg_local.h"
#include "cg_gore.h"

#define PB_MAX_BONES 128

static cvar_t *cg_playerBody;
static cvar_t *cg_playerBodyBack;
static cvar_t *cg_playerBodyBehind;

static dtiki_t *pbTiki;
static int      pbNumBones;             // 0: not a man we know, not drawn
static int      pbFold[PB_MAX_BONES];   // 0 kept, 1 the head, 2 and 3 the arms from the collarbones on
static int      pbJoint[4];             // the neck, and the bone each arm starts at
static int      pbChest;                // the arms fold in between this and the neck

void CG_PlayerBody_Init(void)
{
    cg_playerBody     = cgi.Cvar_Get("cg_playerBody", "1", CVAR_ARCHIVE);
    cg_playerBodyBack = cgi.Cvar_Get("cg_playerBodyBack", "10", CVAR_ARCHIVE);
    cg_playerBodyBehind = cgi.Cvar_Get("cg_playerBodyBehind", "15", CVAR_ARCHIVE);
    pbTiki            = NULL;
}

static void PB_Learn(dtiki_t *tiki, float scale)
{
    static int   parents[PB_MAX_BONES];
    static char  names[PB_MAX_BONES * 32];
    static float bones[PB_MAX_BONES * 12];
    static const char *const joints[4] = {"", "Bip01 Neck", "Bip01 L Clavicle", "Bip01 R Clavicle"};
    int n, i, j, k;

    pbTiki     = tiki;
    pbNumBones = 0;
    n = cgi.TIKI_GetSkeleton(tiki, ENTITYNUM_NONE, scale, PB_MAX_BONES, parents, names, 32, bones);
    if (n <= 0 || n > PB_MAX_BONES) {
        return;
    }
    for (j = 1; j < 4; j++) {
        pbJoint[j] = -1;
        for (i = 0; i < n; i++) {
            if (!Q_stricmp(names + i * 32, joints[j])) {
                pbJoint[j] = i;
            }
        }
        if (pbJoint[j] < 0) {
            return;
        }
    }
    for (i = 0; i < n; i++) {
        pbFold[i] = 0;
        for (j = i, k = 0; j >= 0 && k < PB_MAX_BONES && !pbFold[i]; j = parents[j], k++) {
            // (the collarbones hang from the neck: met first on the way up from an arm)
            pbFold[i] = j == pbJoint[1] ? 1 : j == pbJoint[2] ? 2 : j == pbJoint[3] ? 3 : 0;
        }
    }
    pbChest = parents[pbJoint[1]] >= 0 ? parents[pbJoint[1]] : pbJoint[1];
    pbNumBones = n;
}

void CG_PlayerBody_Add(centity_t *cent, const refEntity_t *worldModel, qboolean armsShown)
{
    static float  pose[PB_MAX_BONES * 12], whole[PB_MAX_BONES * 12];
    static int    noTags[NUM_BONE_CONTROLLERS];
    static vec4_t noQuats[NUM_BONE_CONTROLLERS];
    refEntity_t   body;
    vec3_t        yaw, joint[4];
    qboolean      zoomed;
    int           i;

    if (!cg_playerBody || !cg_playerBody->integer || !worldModel->tiki || !cg.snap
        || (cg.snap->ps.pm_flags & (PMF_CAMERA_VIEW | PMF_TURRET | PMF_SPECTATING | PMF_INTERMISSION))
        || cg.snap->ps.stats[STAT_HEALTH] <= 0
        || cent->currentState.parent != ENTITYNUM_NONE || worldModel->tiki == cg.pPlayerFPSModel) {
        return;
    }

    zoomed            = cg.snap->ps.stats[STAT_INZOOM] || CG_XRay_Active() ? qtrue : qfalse; // (not drawn, but he can be hit)
    body              = *worldModel;
    body.reType       = RT_MODEL;
    body.entityNumber = ENTITYNUM_NONE; // (the view model goes by his number: what he holds hangs on that)
    body.renderfx &= ~(RF_FIRST_PERSON | RF_THIRD_PERSON | RF_DEPTHHACK);
    body.goreDraw = NULL;
    body.goreMode = GORE_DRAW_NONE;

    // upright, facing the way he looks: he'd bend his chest into his own eyes looking down
    for (i = 0; i < NUM_BONE_CONTROLLERS; i++) {
        noTags[i] = -1;
        VectorClear(noQuats[i]);
        noQuats[i][3] = 1;
    }
    body.bone_tag  = noTags;
    body.bone_quat = noQuats;
    VectorSet(yaw, 0, cg.refdefViewAngles[YAW], 0);
    AnglesToAxis(yaw, body.axis);
    VectorMA(cg.predicted_player_state.origin, -cg_playerBodyBack->value, body.axis[0], body.origin);
    VectorCopy(body.origin, body.oldorigin);

    if (cgi.Gore_GetPose(&body, pose, PB_MAX_BONES) <= 0) {
        return;
    }
    if (pbTiki != body.tiki) {
        PB_Learn(body.tiki, body.scale);
    }
    if (!pbNumBones || pbNumBones != cgi.Gore_GetPose(&body, pose, PB_MAX_BONES)) {
        return;
    }
    if (cg.predicted_player_state.stats[STAT_BRUTAL] & STAT_BRUTAL_PRONE) {
        // lying prone: the soldiers' prone animations on his bones (crawling the way he moves)
        const float *v   = cg.predicted_player_state.velocity;
        float        fwd = v[0] * body.axis[0][0] + v[1] * body.axis[0][1];
        float        lft = v[0] * body.axis[1][0] + v[1] * body.axis[1][1];
        const char  *a   = "rifle_prone_aim";
        if (fabs(fwd) > 8 || fabs(lft) > 8) {
            a = fabs(fwd) >= fabs(lft) ? (fwd > 0 ? "rifle_prone_walk_forward" : "rifle_prone_walk_back")
                                       : (lft > 0 ? "rifle_prone_walk_left" : "rifle_prone_walk_right");
        }
        static int said;
        int        ok = CG_Ragdoll_BorrowPose(body.tiki, pose, pbNumBones, a, cg.time * 0.001f);
        if (said != ok + 1 && cgi.Cvar_Get("cg_ragdollDebug", "0", 0)->integer) {
            cgi.Printf("player body: prone pose %s (%s)\n", ok ? "on" : "not found", a);
            said = ok + 1;
        }
        if (!ok) {
            return;
        }
    }
    if (cg_playerBodyBehind->value >= 0) {
        // his neck goes where his eyes are, whatever the animation does with his trunk: crouched,
        // the animation leans him forward and would put his chest into the camera. The neck sits
        // cg_playerBodyBehind units behind the eyes and a little below them; the rest hangs from it.
        float  s = body.tiki->load_scale * (body.scale > 0 ? body.scale : 1.0f);
        vec3_t n, neckWorld, want, d;
        for (int k = 0; k < 3; k++) {
            n[k] = (pose[pbJoint[1] * 12 + 9 + k] + body.tiki->load_origin[k]) * s;
        }
        VectorCopy(body.origin, neckWorld);
        for (int k = 0; k < 3; k++) {
            VectorMA(neckWorld, n[k], body.axis[k], neckWorld);
        }
        VectorMA(cg.refdef.vieworg, -cg_playerBodyBehind->value, body.axis[0], want);
        VectorSubtract(want, neckWorld, d);
        // (up and down only if it would come up into the eyes: his feet stay on the ground)
        d[2] = neckWorld[2] > cg.refdef.vieworg[2] - 3 ? cg.refdef.vieworg[2] - 3 - neckWorld[2] : 0;
        VectorAdd(body.origin, d, body.origin);
        VectorCopy(body.origin, body.oldorigin);
    }
    memcpy(whole, pose, sizeof(float) * 12 * pbNumBones);
    VectorCopy(pose + pbJoint[1] * 12 + 9, joint[1]);
    for (i = 0; i < 3; i++) {
        joint[2][i] = joint[3][i] = 0.35f * joint[1][i] + 0.65f * pose[pbChest * 12 + 9 + i];
    }
    for (i = 0; i < pbNumBones; i++) {
        int f = pbFold[i];
        if (!f || (f > 1 && armsShown)) {
            continue;
        }
        memset(pose + i * 12, 0, sizeof(float) * 9);
        VectorCopy(joint[f], pose + i * 12 + 9);
    }
    body.goreBones = pose;
    CG_BrutalGore_Player(cent, &body, pose, whole, pbNumBones, zoomed);
    if (!zoomed) {
        cgi.R_AddRefEntityToScene(&body, ENTITYNUM_NONE);
    }
}
