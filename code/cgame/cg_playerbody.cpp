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
static int      pbHand;                 // tag_weapon_right: what he holds hangs on it (-1: none)

// his model as the server has it, this frame's or the last one's (the kill cam's first shot)
static refEntity_t pbWorld;
static int         pbWorldFrame;

void CG_PlayerBody_Init(void)
{
    cg_playerBody     = cgi.Cvar_Get("cg_playerBody", "1", CVAR_ARCHIVE);
    cg_playerBodyBack = cgi.Cvar_Get("cg_playerBodyBack", "10", CVAR_ARCHIVE);
    cg_playerBodyBehind = cgi.Cvar_Get("cg_playerBodyBehind", "15", CVAR_ARCHIVE);
    pbTiki            = NULL;
    memset(&pbWorld, 0, sizeof(pbWorld));
    pbWorldFrame = -1000;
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
    pbHand = -1;
    for (i = 0; i < n; i++) {
        if (!Q_stricmp(names + i * 32, "tag_weapon_right")) {
            pbHand = i;
        }
    }
    pbChest = parents[pbJoint[1]] >= 0 ? parents[pbJoint[1]] : pbJoint[1];
    pbNumBones = n;
}

/*
The kill cam's first shot (cg_xray.cpp): the player from outside, all of him, aiming where he aims,
with his rifle in his hands.
*/

// the rifle he holds: the entity in his right hand that has a fire animation
int CG_PlayerBody_Rifle(void)
{
    int i;

    for (i = 0; cg.snap && i < cg.snap->numEntities; i++) {
        const entityState_t *s = &cg.snap->entities[i];
        dtiki_t             *tiki;
        if (s->parent == cg.snap->ps.clientNum && s->modelindex > 0 && (tiki = cgi.R_Model_GetHandle(cgs.model_draw[s->modelindex])) != NULL
            && cgi.Anim_NumForName(tiki, "fire") >= 0) {
            return s->number;
        }
    }
    return ENTITYNUM_NONE;
}

// a bone of a model posed there (12 floats a bone: a matrix by rows, then where it is), in the world
static void PB_BoneInWorld(const refEntity_t *e, const float *bone, vec3_t origin, vec3_t axis[3])
{
    float s = e->tiki->load_scale * (e->scale > 0 ? e->scale : 1.0f);
    int   r, k;

    VectorCopy(e->origin, origin);
    for (k = 0; k < 3; k++) {
        VectorMA(origin, (bone[9 + k] + e->tiki->load_origin[k]) * s, e->axis[k], origin);
    }
    for (r = 0; axis && r < 3; r++) {
        VectorClear(axis[r]);
        for (k = 0; k < 3; k++) {
            VectorMA(axis[r], bone[k * 3 + r], e->axis[k], axis[r]);
        }
    }
}

static qboolean PB_Stand(refEntity_t *body, float *pose, refEntity_t *rifle, vec3_t muzzle, qboolean *aims)
{
    static int    parents[PB_MAX_BONES];
    static char   names[PB_MAX_BONES * 32];
    static float  bones[PB_MAX_BONES * 12];
    const entityState_t *s;
    vec3_t        yaw;
    int           i, n, num = CG_PlayerBody_Rifle();

    if (!pbWorld.tiki || cg.clientFrame - pbWorldFrame > 5) {
        return qfalse;
    }
    *aims = qfalse;
    *body              = pbWorld;
    body->reType       = RT_MODEL;
    body->entityNumber = ENTITYNUM_NONE;
    body->renderfx &= ~(RF_FIRST_PERSON | RF_THIRD_PERSON | RF_DEPTHHACK);
    body->goreDraw  = NULL;
    body->goreMode  = GORE_DRAW_NONE;
    body->goreBones = NULL;
    // (his bone controllers kept: they are what leans him into his aim, up or down)
    VectorSet(yaw, 0, cg.refdefViewAngles[YAW], 0);
    AnglesToAxis(yaw, body->axis);
    VectorCopy(cg.predicted_player_state.origin, body->origin);
    VectorCopy(body->origin, body->oldorigin);
    n = cgi.Gore_GetPose(body, pose, PB_MAX_BONES);
    if (n <= 0) {
        return qfalse;
    }
    if (pbTiki != body->tiki) {
        PB_Learn(body->tiki, body->scale);
    }
    if (pbNumBones != n || pbHand < 0) {
        return qfalse;
    }
    if (cg.predicted_player_state.stats[STAT_BRUTAL] & STAT_BRUTAL_PRONE) {
        if (!CG_Ragdoll_BorrowPose(body->tiki, pose, pbNumBones, "rifle_prone_aim", cg.time * 0.001f)) {
            return qfalse;
        }
    }

    memset(rifle, 0, sizeof(*rifle));
    if (num == ENTITYNUM_NONE) {
        return qtrue; // (nothing in his hands)
    }
    s = &cg_entities[num].currentState;
    rifle->reType       = RT_MODEL;
    rifle->hModel       = cgs.model_draw[s->modelindex];
    rifle->tiki         = cgi.R_Model_GetHandle(rifle->hModel);
    rifle->entityNumber = ENTITYNUM_NONE;
    rifle->scale        = (s->scale > 0 ? s->scale : 1.0f) * (body->scale > 0 ? body->scale : 1.0f);
    rifle->parentEntity = ENTITYNUM_NONE;
    memset(rifle->shaderRGBA, 255, 4);
    i                             = cgi.Anim_NumForName(rifle->tiki, "idle");
    rifle->frameInfo[0].index     = i >= 0 ? i : 0;
    rifle->frameInfo[0].weight    = 1;
    rifle->actionWeight           = 1;
    rifle->bone_tag               = NULL;
    rifle->bone_quat              = NULL;
    PB_BoneInWorld(body, pose + pbHand * 12, rifle->origin, rifle->axis);
    {
        // (as CG_AttachEntity hangs it there)
        vec3_t own[3], hand[3];
        AxisCopy(rifle->axis, hand);
        for (i = 0; i < 3; i++) {
            VectorMA(rifle->origin, s->attach_offset[i], hand[i], rifle->origin);
        }
        AnglesToAxis(s->angles, own);
        if (s->attach_use_angles) {
            MatrixMultiply(own, hand, rifle->axis);
        } else {
            AxisCopy(own, rifle->axis);
        }
    }
    VectorCopy(rifle->origin, rifle->oldorigin);
    VectorCopy(rifle->origin, rifle->lightingOrigin);

    // its muzzle
    n = cgi.TIKI_GetSkeleton(rifle->tiki, ENTITYNUM_NONE, rifle->scale, PB_MAX_BONES, parents, names, 32, bones);
    for (i = 0; i < n && i < PB_MAX_BONES; i++) {
        if (!Q_stricmp(names + i * 32, "tag_barrel")) {
            if (cgi.Gore_GetPose(rifle, bones, PB_MAX_BONES) == n) {
                PB_BoneInWorld(rifle, bones + i * 12, muzzle, NULL);
                *aims = qtrue;
            }
            break;
        }
    }
    return qtrue;
}

qboolean CG_PlayerBody_Muzzle(vec3_t muzzle)
{
    static float pose[PB_MAX_BONES * 12];
    refEntity_t  body, rifle;
    qboolean     aims;
    vec3_t       d;

    if (!PB_Stand(&body, pose, &rifle, muzzle, &aims) || !aims) {
        return qfalse;
    }
    // (somewhere near him, or something in there isn't what it was taken for)
    VectorSubtract(muzzle, cg.predicted_player_state.origin, d);
    return VectorLength(d) < 160 ? qtrue : qfalse;
}

void CG_PlayerBody_RifleSound(const vec3_t origin)
{
    refEntity_t e;
    int         num = CG_PlayerBody_Rifle();

    if (num == ENTITYNUM_NONE) {
        return;
    }
    memset(&e, 0, sizeof(e));
    e.hModel       = cgs.model_draw[cg_entities[num].currentState.modelindex];
    e.tiki         = cgi.R_Model_GetHandle(e.hModel);
    e.entityNumber = num;
    e.scale        = 1;
    VectorCopy(origin, e.origin);
    AxisClear(e.axis);
    CG_EntitySoundCommands(cgi.Anim_NumForName(e.tiki, "fire"), num, &e, &cg_entities[num]);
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

    if (worldModel->tiki && worldModel->tiki != cg.pPlayerFPSModel) {
        pbWorld      = *worldModel;
        pbWorldFrame = cg.clientFrame;
    }
    if (CG_XRay_ShowsPlayer()) {
        refEntity_t rifle;
        vec3_t      muzzle;
        qboolean    aims;
        if (PB_Stand(&body, pose, &rifle, muzzle, &aims)) {
            memcpy(whole, pose, sizeof(float) * 12 * pbNumBones);
            body.goreBones = pose;
            CG_BrutalGore_Player(cent, &body, pose, whole, pbNumBones, qfalse);
            cgi.R_AddRefEntityToScene(&body, ENTITYNUM_NONE);
            if (rifle.hModel) {
                cgi.R_AddRefEntityToScene(&rifle, ENTITYNUM_NONE);
            }
        }
        return;
    }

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
