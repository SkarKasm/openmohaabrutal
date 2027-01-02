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

// the men he rides with (PB_Mate)
#define PB_MAX_MEN 16

typedef struct {
    int         num, time;
    qboolean    rides;                  // in one of those animations now
    qboolean    leaves;                 // he goes out of the door before the player
    qboolean    boat;                   // in the landing craft at Omaha
    refEntity_t ref;
} pbMan_t;

static pbMan_t pbMen[PB_MAX_MEN];
static int     pbMate;                  // whom he does as (0: nobody)
static float   pbMateDist;
static cvar_t *cg_playerRide;
static float   pbDuck;                  // how far his eyes are down with that man's
static dtiki_t *pbFrontTiki;            // whose joints PB_Front knows

// his model as the server has it, this frame's or the last one's (the kill cam's first shot)
static refEntity_t pbWorld;
static int         pbWorldFrame;

/*
=================
Another man's pose on his bones

Gore_GetPose (and goreBones, which the renderer draws) has a bone's turn by columns, TIKI_GetSkeleton
and all the ragdolls' code by rows: turned over on the way there and back. Without that every bone
turned the other way: he was folded sideways, his hands crumpled.
=================
*/
static void PB_TurnOver(float *pose, int n)
{
    for (int i = 0; i < n; i++) {
        float *m = pose + i * 12;
        for (int r = 0; r < 3; r++) {
            for (int c = r + 1; c < 3; c++) {
                float t      = m[r * 3 + c];
                m[r * 3 + c] = m[c * 3 + r];
                m[c * 3 + r] = t;
            }
        }
    }
}

static int PB_BorrowPose(dtiki_t *tiki, float *pose, int n, const char *anim, float secs)
{
    int ok;

    PB_TurnOver(pose, n);
    ok = CG_Ragdoll_BorrowPose(tiki, pose, n, anim, secs);
    PB_TurnOver(pose, n);
    return ok;
}

static int PB_BorrowFrom(dtiki_t *tiki, float *pose, int n, const refEntity_t *man)
{
    int ok;

    PB_TurnOver(pose, n);
    ok = CG_Ragdoll_BorrowFrom(tiki, pose, n, man);
    PB_TurnOver(pose, n);
    return ok;
}

void CG_PlayerBody_Init(void)
{
    cg_playerBody     = cgi.Cvar_Get("cg_playerBody", "1", CVAR_ARCHIVE);
    cg_playerBodyBack = cgi.Cvar_Get("cg_playerBodyBack", "10", CVAR_ARCHIVE);
    cg_playerBodyBehind = cgi.Cvar_Get("cg_playerBodyBehind", "15", CVAR_ARCHIVE);
    cg_playerRide     = cgi.Cvar_Get("cg_playerRide", "1", CVAR_ARCHIVE);
    memset(pbMen, 0, sizeof(pbMen));
    pbMate            = 0;
    pbDuck            = 0;
    pbFrontTiki       = NULL;
    pbTiki            = NULL;
    memset(&pbWorld, 0, sizeof(pbWorld));
    pbWorldFrame = -1000;
}

/*
=================
Riding with others

In the landing craft at Omaha and the C-47 over Normandy he sat or stood as someone with nothing in his
hands does anywhere, among men who sway, crouch from the shells, sit on the bench, get up and hook up. He
does as one of them does: the nearest who faces the way he does (never one who jumps before him), in
that man's own animation as it plays, his weapon in his hands if that man has one.
=================
*/

void CG_PlayerBody_Watch(centity_t *cent, const refEntity_t *model)
{
    pbMan_t *m = NULL;
    qboolean fresh;
    int      i, num = cent->currentState.number;
    qboolean rides = qfalse, leaves = qfalse, boat = qfalse;

    if (cgs.gametype != GT_SINGLE_PLAYER || num <= 0 || !model->tiki || !model->tiki->a || !model->tiki->a->bIsCharacter
        || !cg_playerRide || !cg_playerRide->integer
        || Distance(model->origin, cg.predicted_player_state.origin) > 320) {
        return;
    }
    if (!(cent->currentState.eFlags & EF_DEAD)) {
        for (i = 0; i < MAX_FRAMEINFOS; i++) {
            const char *name;
            if (model->frameInfo[i].weight <= 0 || !(name = cgi.Anim_NameForNum(model->tiki, model->frameInfo[i].index))) {
                continue;
            }
            if (Q_stristr(name, "higgins_ride")) {
                rides = boat = qtrue;
            } else if (!Q_stricmpn(name, "11A", 3) && Q_stristr(name, "airman")) {
                rides  = qtrue;
                leaves = Q_stristr(name, "airman01") || Q_stristr(name, "airman02") || Q_stristr(name, "airman03")
                              || Q_stristr(name, "airman04")
                           ? qtrue : qfalse;
            }
        }
    }
    if (!rides && num != pbMate) {
        return;
    }
    for (i = 0; i < PB_MAX_MEN; i++) {
        if (pbMen[i].num == num) {
            m = &pbMen[i];
            break;
        }
        if (!m || pbMen[i].time < m->time) {
            m = &pbMen[i];
        }
    }
    fresh     = m->num != num || !m->time ? qtrue : qfalse;
    m->num    = num;
    m->time   = cent->currentState.eFlags & EF_DEAD ? 0 : cg.time;
    m->boat   = boat || (m->boat && !fresh) ? qtrue : qfalse;
    m->rides  = rides;
    m->leaves = leaves;
    m->ref    = *model;
}

// the way a man posed like that faces, level (his collarbones and his neck, by name)
static qboolean PB_FrontOf(const float *pose, int left, int right, int neck, int chest, vec3_t axis[3], vec3_t out)
{
    vec3_t l, u, f;
    int    k;

    VectorSubtract(pose + left * 12 + 9, pose + right * 12 + 9, l);
    VectorSubtract(pose + neck * 12 + 9, pose + chest * 12 + 9, u);
    CrossProduct(l, u, f);
    VectorClear(out);
    for (k = 0; k < 3; k++) {
        VectorMA(out, f[k], axis[k], out);
    }
    out[2] = 0;
    return VectorNormalize(out) > 0.001f ? qtrue : qfalse;
}

static qboolean PB_Front(const refEntity_t *man, float *pose, vec3_t out, vec3_t neck)
{
    static int      parents[PB_MAX_BONES], at[4], n;
    static char     names[PB_MAX_BONES * 32];
    static float    bones[PB_MAX_BONES * 12];
    static const char *const joints[4] = {"Bip01 L UpperArm", "Bip01 R UpperArm", "Bip01 Neck", "Bip01 Spine1"};
    refEntity_t     e = *man;
    int             i, j;

    if (pbFrontTiki != man->tiki) {
        pbFrontTiki = man->tiki;
        n           = cgi.TIKI_GetSkeleton(pbFrontTiki, ENTITYNUM_NONE, 1, PB_MAX_BONES, parents, names, 32, bones);
        for (j = 0; j < 4; j++) {
            at[j] = -1;
            for (i = 0; i < n && i < PB_MAX_BONES; i++) {
                if (!Q_stricmp(names + i * 32, joints[j])) {
                    at[j] = i;
                }
            }
        }
    }
    if (at[0] < 0 || at[1] < 0 || at[2] < 0 || at[3] < 0) {
        return qfalse;
    }
    e.entityNumber = ENTITYNUM_NONE;
    e.bone_tag     = NULL;
    e.bone_quat    = NULL;
    if (cgi.Gore_GetPose(&e, pose, PB_MAX_BONES) != n) {
        return qfalse;
    }
    VectorCopy(e.origin, neck);
    for (j = 0; j < 3; j++) {
        VectorMA(neck, (pose[at[2] * 12 + 9 + j] + e.tiki->load_origin[j]) * e.tiki->load_scale * (e.scale > 0 ? e.scale : 1.0f),
                 e.axis[j], neck);
    }
    return PB_FrontOf(pose, at[0], at[1], at[2], at[3], e.axis, out);
}

static const pbMan_t *PB_Mate(qboolean unarmed)
{
    const pbMan_t *best = NULL;
    float          least = 150;
    vec3_t         fwd, view;
    int            i;

    if (!cg_playerRide->integer || cgs.gametype != GT_SINGLE_PLAYER) {
        pbMate = 0;
        return NULL;
    }
    for (i = 0; i < PB_MAX_MEN && pbMate; i++) {
        const pbMan_t *m = &pbMen[i];
        float          d;
        if (m->num != pbMate || !m->time || cg.time < m->time || cg.time - m->time > 300) {
            continue;
        }
        d = Distance(m->ref.origin, cg.predicted_player_state.origin);
        // (between two of them, and once they stand ready, as long as they are side by side)
        if (d < 260 && (m->rides || (unarmed && fabs(d - pbMateDist) < 40))) {
            return m;
        }
    }
    pbMate = 0;
    if (VectorLength(cg.predicted_player_state.velocity) > 20) {
        return NULL;
    }
    VectorSet(view, 0, cg.refdefViewAngles[YAW], 0);
    AngleVectors(view, fwd, NULL, NULL);
    for (i = 0; i < PB_MAX_MEN; i++) {
        const pbMan_t *m = &pbMen[i];
        static float   pose[PB_MAX_BONES * 12];
        vec3_t         front, neck;
        float          d;
        if (!m->time || !m->rides || m->leaves || cg.time < m->time || cg.time - m->time > 300) {
            continue;
        }
        // (by where his body is: men in the plane may all hang from one point, their animations put them in their seats)
        if (!PB_Front(&m->ref, pose, front, neck) || DotProduct(front, fwd) < 0.3f || (d = Distance(neck, cg.refdef.vieworg)) >= least) {
            continue;
        }
        least = d;
        best  = m;
    }
    if (best) {
        pbMate     = best->num;
        pbMateDist = Distance(best->ref.origin, cg.predicted_player_state.origin);
    }
    return best;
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

// the gun someone holds: the entity in his right hand that has a fire animation
static int PB_Held(int num)
{
    int i;

    for (i = 0; cg.snap && i < cg.snap->numEntities; i++) {
        const entityState_t *s = &cg.snap->entities[i];
        dtiki_t             *tiki;
        if (s->parent == num && s->modelindex > 0 && (tiki = cgi.R_Model_GetHandle(cgs.model_draw[s->modelindex])) != NULL
            && cgi.Anim_NumForName(tiki, "fire") >= 0) {
            return s->number;
        }
    }
    return ENTITYNUM_NONE;
}

int CG_PlayerBody_Rifle(void)
{
    return cg.snap ? PB_Held(cg.snap->ps.clientNum) : ENTITYNUM_NONE;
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

// what someone holds (entity num, or else a gun of this model) in this body's right hand, as
// CG_AttachEntity would have it there
static void PB_Hang(int num, qhandle_t own, const refEntity_t *body, const float *pose, refEntity_t *rifle)
{
    const entityState_t *s;
    int                  i;

    memset(rifle, 0, sizeof(*rifle));
    s = &cg_entities[num].currentState;
    rifle->reType       = RT_MODEL;
    rifle->hModel       = own ? own : cgs.model_draw[s->modelindex];
    rifle->tiki         = cgi.R_Model_GetHandle(rifle->hModel);
    rifle->entityNumber = ENTITYNUM_NONE;
    rifle->scale        = (!own && s->scale > 0 ? s->scale : 1.0f) * (body->scale > 0 ? body->scale : 1.0f);
    rifle->parentEntity = ENTITYNUM_NONE;
    memset(rifle->shaderRGBA, 255, 4);
    i                             = cgi.Anim_NumForName(rifle->tiki, "idle");
    rifle->frameInfo[0].index     = i >= 0 ? i : 0;
    rifle->frameInfo[0].weight    = 1;
    rifle->actionWeight           = 1;
    rifle->bone_tag               = NULL;
    rifle->bone_quat              = NULL;
    PB_BoneInWorld(body, pose + pbHand * 12, rifle->origin, rifle->axis);
    if (!own) {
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
}

static qboolean PB_Stand(refEntity_t *body, float *pose, refEntity_t *rifle, vec3_t muzzle, qboolean *aims)
{
    static int    parents[PB_MAX_BONES];
    static char   names[PB_MAX_BONES * 32];
    static float  bones[PB_MAX_BONES * 12];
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
        if (!PB_BorrowPose(body->tiki, pose, pbNumBones, "rifle_prone_aim", cg.time * 0.001f)) {
            return qfalse;
        }
    }

    memset(rifle, 0, sizeof(*rifle));
    if (num == ENTITYNUM_NONE) {
        return qtrue; // (nothing in his hands)
    }
    PB_Hang(num, 0, body, pose, rifle);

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

// his own world model as the game drew it a moment ago (his pose now), to be drawn on its own
// where a tag (a bone) of this body is, as it is posed, in the world (the HUD silhouette's rifle)
qboolean CG_PlayerBody_TagInWorld(const refEntity_t *body, int tag, vec3_t origin, vec3_t axis[3])
{
    static int   parents[PB_MAX_BONES];
    static char  names[PB_MAX_BONES * 32];
    static float bones[PB_MAX_BONES * 12], pose[PB_MAX_BONES * 12];
    const char  *want;
    int          n, i;

    if (!body->tiki || tag < 0 || !(want = cgi.Tag_NameForNum(body->tiki, tag))) {
        return qfalse;
    }
    n = cgi.TIKI_GetSkeleton(body->tiki, ENTITYNUM_NONE, body->scale, PB_MAX_BONES, parents, names, 32, bones);
    if (n <= 0 || n > PB_MAX_BONES || cgi.Gore_GetPose((refEntity_t *)body, pose, PB_MAX_BONES) != n) {
        return qfalse;
    }
    for (i = 0; i < n; i++) {
        if (!Q_stricmp(names + i * 32, want)) {
            PB_BoneInWorld(body, pose + i * 12, origin, axis);
            return qtrue;
        }
    }
    return qfalse;
}

// how high the top and how low the bottom of this posed body's bones are, in the world
qboolean CG_PlayerBody_Height(const refEntity_t *body, float *top, float *bottom)
{
    static int   parents[PB_MAX_BONES];
    static char  names[PB_MAX_BONES * 32];
    static float bones[PB_MAX_BONES * 12], pose[PB_MAX_BONES * 12];
    vec3_t       at;
    int          n, i;

    if (!body->tiki) {
        return qfalse;
    }
    n = cgi.TIKI_GetSkeleton(body->tiki, ENTITYNUM_NONE, body->scale, PB_MAX_BONES, parents, names, 32, bones);
    if (n <= 0 || n > PB_MAX_BONES || cgi.Gore_GetPose((refEntity_t *)body, pose, PB_MAX_BONES) != n) {
        return qfalse;
    }
    *top    = -1e9f;
    *bottom = 1e9f;
    for (i = 0; i < n; i++) {
        PB_BoneInWorld(body, pose + i * 12, at, NULL);
        *top    = Q_max(*top, at[2]);
        *bottom = Q_min(*bottom, at[2]);
    }
    return qtrue;
}

qboolean CG_PlayerBody_Figure(refEntity_t *body)
{
    if (!pbWorld.tiki || cg.clientFrame - pbWorldFrame > 5) {
        return qfalse;
    }
    *body              = pbWorld;
    body->reType       = RT_MODEL;
    body->entityNumber = ENTITYNUM_NONE;
    body->renderfx &= ~(RF_FIRST_PERSON | RF_THIRD_PERSON | RF_DEPTHHACK);
    body->goreDraw  = NULL;
    body->goreMode  = GORE_DRAW_NONE;
    body->goreBones = NULL;
    return qtrue;
}

// where his head, neck, chest, belly, arms and legs are on this body as it's posed (the medical
// menu's wound marks): false for a part with no such bone
qboolean CG_PlayerBody_FigureSpots(const refEntity_t *body, vec3_t spots[8], qboolean found[8])
{
    static const char *want[8][2] = {
        {"Bip01 Head", NULL},       {"Bip01 Neck", NULL},       {"Bip01 Spine2", "Bip01 Spine1"}, {"Bip01 Spine", NULL},
        {"Bip01 L Forearm", NULL},  {"Bip01 R Forearm", NULL},  {"Bip01 L Thigh", NULL},          {"Bip01 R Thigh", NULL},
    };
    static int   parents[PB_MAX_BONES];
    static char  names[PB_MAX_BONES * 32];
    static float bones[PB_MAX_BONES * 12], pose[PB_MAX_BONES * 12];
    int          n, i, p, any = 0;

    memset(found, 0, sizeof(qboolean) * 8);
    if (!body->tiki) {
        return qfalse;
    }
    n = cgi.TIKI_GetSkeleton(body->tiki, ENTITYNUM_NONE, body->scale, PB_MAX_BONES, parents, names, 32, bones);
    if (n <= 0 || n > PB_MAX_BONES || cgi.Gore_GetPose((refEntity_t *)body, pose, PB_MAX_BONES) != n) {
        return qfalse;
    }
    for (p = 0; p < 8; p++) {
        for (int w = 0; w < 2 && !found[p] && want[p][w]; w++) {
            for (i = 0; i < n; i++) {
                if (!Q_stricmp(names + i * 32, want[p][w])) {
                    PB_BoneInWorld(body, pose + i * 12, spots[p], NULL);
                    if (p >= 6) {
                        // (the thigh bone starts at the hip: halfway down to the knee)
                        int c;
                        for (c = 0; c < n; c++) {
                            if (parents[c] == i) {
                                vec3_t knee;
                                PB_BoneInWorld(body, pose + c * 12, knee, NULL);
                                VectorAdd(spots[p], knee, spots[p]);
                                VectorScale(spots[p], 0.5f, spots[p]);
                                break;
                            }
                        }
                    }
                    found[p] = qtrue;
                    any++;
                    break;
                }
            }
        }
    }
    return any > 0;
}

// where these bones are on this body as it's posed (the medical menu's treatment animations): false where a
// name isn't one of his bones
qboolean CG_PlayerBody_FigureBones(const refEntity_t *body, const char *const *want, int num, vec3_t *out, qboolean *found)
{
    static int   parents[PB_MAX_BONES];
    static char  names[PB_MAX_BONES * 32];
    static float bones[PB_MAX_BONES * 12], pose[PB_MAX_BONES * 12];
    int          n, any = 0;

    memset(found, 0, sizeof(qboolean) * num);
    if (!body->tiki) {
        return qfalse;
    }
    n = cgi.TIKI_GetSkeleton(body->tiki, ENTITYNUM_NONE, body->scale, PB_MAX_BONES, parents, names, 32, bones);
    if (n <= 0 || n > PB_MAX_BONES || cgi.Gore_GetPose((refEntity_t *)body, pose, PB_MAX_BONES) != n) {
        return qfalse;
    }
    for (int w = 0; w < num; w++) {
        for (int i = 0; i < n && want[w]; i++) {
            if (!Q_stricmp(names + i * 32, want[w])) {
                PB_BoneInWorld(body, pose + i * 12, out[w], NULL);
                found[w] = qtrue;
                any++;
                break;
            }
        }
    }
    return any > 0;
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
    const pbMan_t *mate;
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
        int        ok = PB_BorrowPose(body.tiki, pose, pbNumBones, a, cg.time * 0.001f);
        if (said != ok + 1 && cgi.Cvar_Get("cg_ragdollDebug", "0", 0)->integer) {
            cgi.Printf("player body: prone pose %s (%s)\n", ok ? "on" : "not found", a);
            said = ok + 1;
        }
        if (!ok) {
            return;
        }
    }
    mate = cg.predicted_player_state.stats[STAT_BRUTAL] & STAT_BRUTAL_PRONE ? NULL : PB_Mate(armsShown);
    if (mate && !PB_BorrowFrom(body.tiki, pose, pbNumBones, &mate->ref)) {
        mate = NULL;
    }
    {
        // he ducks with them: his eyes come down as far as that man's are below his
        float want = 0, f = cg.frametime * 0.006f;
        if (mate) {
            float s = body.tiki->load_scale * (body.scale > 0 ? body.scale : 1.0f), z = mate->ref.origin[2];
            for (int k = 0; k < 3; k++) {
                z += (pose[pbJoint[1] * 12 + 9 + k] + body.tiki->load_origin[k]) * s * mate->ref.axis[k][2];
            }
            want = cg.refdef.vieworg[2] - (z + 14);
            want = want < 0 ? 0 : want > 30 ? 30 : want;
        }
        pbDuck += (want - pbDuck) * (f > 1 ? 1 : f < 0 ? 0 : f);
        if (pbDuck > 0.05f) {
            cg.refdef.vieworg[2] -= pbDuck;
        } else {
            pbDuck = 0;
        }
    }
    if (mate) {
        // facing as that man faces, wherever he looks himself; his neck under his eyes, and as high as
        // the other's as far as that goes, so his feet are on the same floor
        float  s = body.tiki->load_scale * (body.scale > 0 ? body.scale : 1.0f);
        vec3_t neck, want, front;
        AxisCopy(mate->ref.axis, body.axis);
        VectorCopy(mate->ref.origin, body.origin);
        VectorCopy(body.origin, neck);
        for (int k = 0; k < 3; k++) {
            VectorMA(neck, (pose[pbJoint[1] * 12 + 9 + k] + body.tiki->load_origin[k]) * s, body.axis[k], neck);
        }
        if (!PB_FrontOf(pose, pbJoint[2], pbJoint[3], pbJoint[1], pbChest, body.axis, front)) {
            AngleVectors(yaw, front, NULL, NULL);
        }
        // (nearer than cg_playerBodyBehind: sitting, his lap and hands would be behind his eyes)
        VectorMA(cg.refdef.vieworg, -6, front, want);
        want[2] = neck[2];
        want[2] = want[2] > cg.refdef.vieworg[2] - 6 ? cg.refdef.vieworg[2] - 6 : want[2];
        want[2] = want[2] < cg.refdef.vieworg[2] - 14 ? cg.refdef.vieworg[2] - 14 : want[2];
        VectorSubtract(want, neck, want);
        VectorAdd(body.origin, want, body.origin);
        VectorCopy(body.origin, body.oldorigin);
        if (armsShown && !zoomed && pbHand >= 0) {
            int held = PB_Held(mate->num);
            if (held != ENTITYNUM_NONE) {
                refEntity_t rifle;
                // (the player's own gun, not that man's: the script gives him a Thompson as the ramp goes
                // down, and he has nothing until then)
                qhandle_t own = mate->boat ? cgi.R_RegisterModel("models/weapons/thompsonsmg.tik") : 0;
                PB_Hang(held, own, &body, pose, &rifle);
                VectorCopy(body.lightingOrigin, rifle.lightingOrigin);
                if (rifle.hModel) {
                    cgi.R_AddRefEntityToScene(&rifle, ENTITYNUM_NONE);
                }
            }
        }
    } else if (cg_playerBodyBehind->value >= 0) {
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
