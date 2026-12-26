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
// away into the neck (the eyes would be inside it). While he holds something, its arms reach from its
// shoulders to the view model's hands (cg_playerarms.h) in place of the view model's sleeves; with
// cg_playerBodyArms 0 the view model keeps its sleeves and the body's arms are folded away,
// shoulders and all, into the chest (folded only from the upper arm down, the shoulders, which hang
// on the collarbones, stayed: two stumps swinging about in front of him as he aimed).
// It is wounded as the enemies are (cg_brutalgore.cpp CG_BrutalGore_Player). Its neck is kept just behind and below the eyes (cg_playerBodyNeck,
// units behind them; -1: placed cg_playerBodyBack behind his origin, as before), so a crouch that
// leans his trunk forward doesn't put his chest in the camera. cg_playerBody 0: none, as the game had it.

#include "cg_local.h"
#include "cg_gore.h"
#include "cg_playerarms.h"
#include "../qcommon/gore_draw.h"

#include <vector>

#define PB_MAX_BONES 128

static cvar_t *cg_playerBody;
static cvar_t *cg_playerBodyBack;
static cvar_t *cg_playerBodyNeck;

static dtiki_t *pbTiki;
static int      pbNumBones;             // 0: not a man we know, not drawn
static int      pbFold[PB_MAX_BONES];   // 0 kept, 1 the head, 2 and 3 the arms from the collarbones on
static int      pbJoint[4];             // the neck, and the bone each arm starts at
static cvar_t *cg_playerBodyArms;

// the arms (cg_playerarms.h): what each bone of them is, left and right
static unsigned char pbKind[2][PB_MAX_BONES], pbKinds[PB_MAX_BONES];
static paArm_t       pbArm[2];
static int           pbHands;                    // the surface his hands are, < 0: none
static dtiki_t      *pbViewTiki;                 // the view model pbView is of
static int           pbView[PB_MAX_BONES];       // the view model's bone of the same name, < 0: none
static int           pbNumSurfs;                 // of all his meshes
static int           pbSurfVerts[VRG_MAX_SURFS], pbSurfTris[VRG_MAX_SURFS];
static std::vector<unsigned char> pbArmTri[VRG_MAX_SURFS]; // its triangles that are arm

static int      pbChest;                // the arms fold in between this and the neck

void CG_PlayerBody_Init(void)
{
    cg_playerBody     = cgi.Cvar_Get("cg_playerBody", "1", CVAR_ARCHIVE);
    cg_playerBodyBack = cgi.Cvar_Get("cg_playerBodyBack", "10", CVAR_ARCHIVE);
    cg_playerBodyNeck = cgi.Cvar_Get("cg_playerBodyNeck", "7", CVAR_ARCHIVE);
    cg_playerBodyArms = cgi.Cvar_Get("cg_playerBodyArms", "1", CVAR_ARCHIVE);
    pbTiki            = NULL;
    pbViewTiki        = NULL;
}

// what his arms are made of: the bones by name, and the triangles that hang on them
static void PB_LearnArms(dtiki_t *tiki, const int *parents, const char *names, int n)
{
    int i, j, k, s, mesh;

    pbViewTiki = NULL;
    pbNumSurfs = 0;
    pbHands    = -1;
    for (s = 0; s < 2; s++) {
        pbArm[s].clavicle = pbArm[s].upper = pbArm[s].forearm = pbArm[s].hand = -1;
        for (i = 0; i < n; i++) {
            const char *name = names + i * 32;
            if (!Q_stricmp(name, s ? "Bip01 R Clavicle" : "Bip01 L Clavicle")) {
                pbArm[s].clavicle = i;
            } else if (!Q_stricmp(name, s ? "Bip01 R UpperArm" : "Bip01 L UpperArm")) {
                pbArm[s].upper = i;
            } else if (!Q_stricmp(name, s ? "Bip01 R Forearm" : "Bip01 L Forearm")) {
                pbArm[s].forearm = i;
            } else if (!Q_stricmp(name, s ? "Bip01 R Hand" : "Bip01 L Hand")) {
                pbArm[s].hand = i;
            }
        }
    }
    memset(pbKinds, 0, sizeof(pbKinds));
    for (s = 0; s < 2; s++) {
        for (i = 0; i < n; i++) {
            int in = 0, hand = 0;
            for (j = i, k = 0; j >= 0 && k < PB_MAX_BONES; j = parents[j], k++) {
                in |= j == pbArm[s].clavicle;
                hand |= j == pbArm[s].hand;
            }
            pbKind[s][i] = in ? PA_Kind(names + i * 32, hand) : PA_NONE;
            pbKinds[i] |= pbKind[s][i];
        }
    }
    for (mesh = 0; mesh < tiki->numMeshes; mesh++) {
        skelHeaderGame_t  *skel = cgi.Gore_GetSkel(tiki->mesh[mesh]);
        skelSurfaceGame_t *sf   = skel ? skel->pSurfaces : NULL;

        for (s = 0; skel && s < skel->numSurfaces && sf; s++, sf = sf->pNext) {
            std::vector<float> arm(sf->numVerts, 0.0f);
            byte              *v = (byte *)sf->pVerts;

            if (pbNumSurfs >= VRG_MAX_SURFS) {
                pbNumSurfs = 0;
                return;
            }
            for (j = 0; j < sf->numVerts; j++) {
                skeletorVertex_t *sv = (skeletorVertex_t *)v;
                skelWeight_t     *w  = (skelWeight_t *)(v + sizeof(*sv) + sizeof(skeletorMorph_t) * sv->numMorphs);
                for (k = 0; k < sv->numWeights; k++, w++) {
                    // (as tr_model.cpp RB_SkelMesh: the first mesh's bones are the TIKI's own)
                    int b = !mesh ? w->boneIndex : cgi.Gore_GetLocalChannel(tiki, skel->pBones[w->boneIndex].channel);
                    if (b >= 0 && b < n && pbKinds[b] != PA_NONE && pbKinds[b] != PA_CLAVICLE) {
                        arm[j] += w->boneWeight;
                    }
                }
                v = (byte *)w;
            }
            pbSurfVerts[pbNumSurfs] = sf->numVerts;
            pbSurfTris[pbNumSurfs]  = sf->numTriangles;
            pbArmTri[pbNumSurfs].assign(sf->numTriangles + 1, 0);
            for (j = 0; j < sf->numTriangles; j++) {
                const skelIndex_t *t = sf->pTriangles + j * 3;
                pbArmTri[pbNumSurfs][j] = arm[t[0]] > 0.5f && arm[t[1]] > 0.5f && arm[t[2]] > 0.5f;
            }
            pbNumSurfs++;
        }
    }
    pbHands = cgi.Surface_NameToNum(tiki, "hand");
    if (pbHands >= MAX_MODEL_SURFACES || !pbNumSurfs) {
        pbHands = -1;
    }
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
    PB_LearnArms(tiki, parents, names, n);
}

/*
=================
PB_ArmPose

His arms from his shoulders to the view model's hands: pose, whole, is changed. False: they can't
be (a view model without arms), nothing is.
=================
*/
static bool PB_ArmPose(const refEntity_t *body, refEntity_t *viewModel, float *pose)
{
    static float  view[PB_MAX_BONES * 12], mine[PB_MAX_BONES * 12], was[PB_MAX_BONES * 12];
    unsigned char have[PB_MAX_BONES];
    dtiki_t      *vt = viewModel->tiki;
    float         sb, sv, turn[9];
    int           n, i, j, k;

    if (!cg_playerBodyArms->integer || !vt || pbHands < 0 || pbArm[0].hand < 0 || pbArm[1].hand < 0
        || cgi.Surface_NameToNum(vt, "viewsleeves") < 0) {
        return false;
    }
    n = cgi.Gore_GetPose(viewModel, view, PB_MAX_BONES);
    if (n <= 0) {
        return false;
    }
    if (pbViewTiki != vt) {
        pbViewTiki = vt;
        for (i = 0; i < pbNumBones; i++) {
            const char *name = pbKinds[i] ? cgi.Tag_NameForNum(body->tiki, i) : NULL;
            pbView[i]        = -1;
            for (j = 0; name && j < n; j++) {
                const char *other = cgi.Tag_NameForNum(vt, j);
                if (other && !Q_stricmp(name, other)) {
                    pbView[i] = j;
                    break;
                }
            }
        }
    }
    sb = body->tiki->load_scale * (body->scale > 0 ? body->scale : 1.0f);
    sv = vt->load_scale * (viewModel->scale > 0 ? viewModel->scale : 1.0f);
    if (sb <= 0 || sv <= 0) {
        return false;
    }
    // from the view model's space into the body's (an axis is a row in both)
    for (i = 0; i < 3; i++) {
        for (j = 0; j < 3; j++) {
            turn[i * 3 + j] = DotProduct(body->axis[i], viewModel->axis[j]);
        }
    }
    for (i = 0; i < pbNumBones; i++) {
        const float *v = view + pbView[i] * 12;
        float       *m = mine + i * 12;
        vec3_t       at, d;

        have[i] = pbKinds[i] && pbView[i] >= 0 && pbView[i] < n;
        if (!have[i]) {
            continue;
        }
        PA_Mul(turn, v, m);
        VectorCopy(viewModel->origin, at);
        for (k = 0; k < 3; k++) {
            VectorMA(at, (v[9 + k] + vt->load_origin[k]) * sv, viewModel->axis[k], at);
        }
        VectorSubtract(at, body->origin, d);
        for (k = 0; k < 3; k++) {
            m[9 + k] = DotProduct(d, body->axis[k]) / sb - body->tiki->load_origin[k];
        }
    }
    memcpy(was, pose, sizeof(float) * 12 * pbNumBones);
    for (i = 0; i < 2; i++) {
        const float side[3] = {0, i ? -1.0f : 1.0f, 0}, up[3] = {0, 0, 1};
        if (!PA_Reach(pose, mine, have, pbKind[i], pbNumBones, &pbArm[i], side, up)) {
            memcpy(pose, was, sizeof(float) * 12 * pbNumBones);
            return false;
        }
    }
    return true;
}

// is a point of the pose on one of his arms, below the shoulder
static bool PB_OnArm(const float *pose, const float *p)
{
    int a, b, k;

    for (a = 0; a < 2; a++) {
        const float *j[3] = {pose + pbArm[a].upper * 12 + 9, pose + pbArm[a].forearm * 12 + 9, pose + pbArm[a].hand * 12 + 9};
        for (b = 0; b < 2; b++) {
            float d[3], o[3], l, t;
            for (k = 0; k < 3; k++) {
                d[k] = j[b + 1][k] - j[b][k];
                o[k] = p[k] - j[b][k];
            }
            l = DotProduct(d, d);
            t = l > 0 ? DotProduct(o, d) / l : 0;
            if (t < (b ? -0.2f : 0.1f) || t > 1.2f) {
                continue;
            }
            for (k = 0; k < 3; k++) {
                o[k] -= d[k] * t;
            }
            if (DotProduct(o, o) < 9.0f * 9.0f) {
                return true;
            }
        }
    }
    return false;
}

static int PB_ArmIndexes(const float *pose, const float *xyz, const int *idx, int num, std::vector<int>& out)
{
    int i;

    out.clear();
    for (i = 0; i + 2 < num; i += 3) {
        if (PB_OnArm(pose, xyz + idx[i] * 3)) {
            out.insert(out.end(), idx + i, idx + i + 3);
        }
    }
    return (int)out.size();
}

/*
=================
PB_AddArms

The view model's hands and weapon are drawn in front of the world (RF_DEPTHHACK), so his arms, drawn
with the rest of him, would always be behind them: their hidden cuffs would show on his sleeves. The
arms once more, then, the same triangles in the same places, but in front as the hands are.
=================
*/
static void PB_AddArms(const refEntity_t *body, const refEntity_t *viewModel, const float *pose)
{
    static vrGoreDraw_t     arms;
    static std::vector<int> keep, sub[VRG_MAX_SURFS], flesh, soak;
    const vrGoreDraw_t     *d = body->goreDraw;
    refEntity_t             e = *body;
    size_t                  total = 0, at = 0;
    int                     s, i;

    if (!(viewModel->renderfx & RF_DEPTHHACK)) {
        return;
    }
    for (s = 0; s < pbNumSurfs; s++) {
        total += pbSurfTris[s];
    }
    keep.resize(total + 1);
    arms             = *d;
    arms.numSurfaces = pbNumSurfs;
    for (s = 0; s < pbNumSurfs; s++) {
        const vrGoreSurf_t *g    = s < d->numSurfaces ? &d->surf[s] : NULL;
        vrGoreSurf_t       *a    = &arms.surf[s];
        bool                cut  = g && g->numKeep >= 0 && g->numTriangles == pbSurfTris[s];
        int                 n    = cut ? g->numKeep : pbSurfTris[s];

        memset(a, 0, sizeof(*a));
        a->numVerts     = pbSurfVerts[s];
        a->numTriangles = pbSurfTris[s];
        a->keep         = keep.data() + at;
        for (i = 0; i < n; i++) {
            int t = cut ? g->keep[i] : i;
            if (t >= 0 && t < pbSurfTris[s] && pbArmTri[s][t]) {
                keep[at++] = t;
                a->numKeep++;
            }
        }
        if (cut && g->numSub > 0) {
            sub[s].clear();
            for (i = 0; i < g->numSub; i++) {
                const int *c = g->subIndexes + i * 3;
                int        t = (int)g->subVerts[c[0] * VRG_SUBVERT_FLOATS];
                if (t >= 0 && t < pbSurfTris[s] && pbArmTri[s][t]) {
                    sub[s].insert(sub[s].end(), c, c + 3);
                }
            }
            a->numSub      = (int)sub[s].size() / 3;
            a->numSubVerts = g->numSubVerts;
            a->subVerts    = g->subVerts;
            a->subIndexes  = sub[s].data();
        }
    }
    arms.numFleshIndexes = PB_ArmIndexes(pose, d->fleshXyz, d->fleshIndexes, d->numFleshIndexes, flesh);
    arms.fleshIndexes    = flesh.data();
    arms.numSoakIndexes  = PB_ArmIndexes(pose, d->soakXyz, d->soakIndexes, d->numSoakIndexes, soak);
    arms.soakIndexes     = soak.data();

    e.goreDraw = &arms;
    e.goreMode = GORE_DRAW_SKIN;
    e.renderfx |= RF_DEPTHHACK | RF_FIRST_PERSON;
    cgi.R_AddRefEntityToScene(&e, ENTITYNUM_NONE);
    if (d->numFleshIndexes > 0 || d->numSoakIndexes > 0) {
        CG_BrutalGore_AddWounds(&e, ENTITYNUM_NONE);
    }
}

qboolean CG_PlayerBody_Add(centity_t *cent, const refEntity_t *worldModel, refEntity_t *viewModel, qboolean armsShown)
{
    static float  pose[PB_MAX_BONES * 12], whole[PB_MAX_BONES * 12];
    static int    noTags[NUM_BONE_CONTROLLERS];
    static vec4_t noQuats[NUM_BONE_CONTROLLERS];
    refEntity_t   body;
    vec3_t        yaw, joint[4];
    static vrGoreDraw_t untouched;
    qboolean      zoomed;
    bool          reaching = false;
    int           i;

    if (!cg_playerBody || !cg_playerBody->integer || !worldModel->tiki || !cg.snap
        || (cg.snap->ps.pm_flags & (PMF_CAMERA_VIEW | PMF_TURRET | PMF_SPECTATING | PMF_INTERMISSION))
        || cg.snap->ps.stats[STAT_HEALTH] <= 0
        || cent->currentState.parent != ENTITYNUM_NONE || worldModel->tiki == cg.pPlayerFPSModel) {
        return qfalse;
    }

    zoomed            = cg.snap->ps.stats[STAT_INZOOM] ? qtrue : qfalse; // (not drawn, but he can be hit)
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
        return qfalse;
    }
    if (pbTiki != body.tiki) {
        PB_Learn(body.tiki, body.scale);
    }
    if (!pbNumBones || pbNumBones != cgi.Gore_GetPose(&body, pose, PB_MAX_BONES)) {
        return qfalse;
    }
    if (cg_playerBodyNeck->value >= 0) {
        // his neck goes where his eyes are, whatever the animation does with his trunk: crouched,
        // the animation leans him forward and would put his chest into the camera. The neck sits
        // cg_playerBodyNeck units behind the eyes and a little below them; the rest hangs from it.
        float  s = body.tiki->load_scale * (body.scale > 0 ? body.scale : 1.0f);
        vec3_t n, neckWorld, want, d;
        for (int k = 0; k < 3; k++) {
            n[k] = (pose[pbJoint[1] * 12 + 9 + k] + body.tiki->load_origin[k]) * s;
        }
        VectorCopy(body.origin, neckWorld);
        for (int k = 0; k < 3; k++) {
            VectorMA(neckWorld, n[k], body.axis[k], neckWorld);
        }
        VectorMA(cg.refdef.vieworg, -cg_playerBodyNeck->value, body.axis[0], want);
        VectorSubtract(want, neckWorld, d);
        // (up and down only if it would come up into the eyes: his feet stay on the ground)
        d[2] = neckWorld[2] > cg.refdef.vieworg[2] - 3 ? cg.refdef.vieworg[2] - 3 - neckWorld[2] : 0;
        VectorAdd(body.origin, d, body.origin);
        VectorCopy(body.origin, body.oldorigin);
    }
    if (!armsShown && !zoomed && PB_ArmPose(&body, viewModel, pose)) {
        reaching = true;
        body.surfaces[pbHands] |= MDL_SURFACE_NODRAW; // (the view model's are there)
    }
    memcpy(whole, pose, sizeof(float) * 12 * pbNumBones);
    if (reaching) {
        PA_Slim(pose, pbKinds, pbNumBones);
    }
    VectorCopy(pose + pbJoint[1] * 12 + 9, joint[1]);
    for (i = 0; i < 3; i++) {
        joint[2][i] = joint[3][i] = 0.35f * joint[1][i] + 0.65f * pose[pbChest * 12 + 9 + i];
    }
    for (i = 0; i < pbNumBones; i++) {
        int f = pbFold[i];
        if (!f || (f > 1 && (armsShown || reaching))) {
            continue;
        }
        memset(pose + i * 12, 0, sizeof(float) * 9);
        VectorCopy(joint[f], pose + i * 12 + 9);
    }
    body.goreBones = pose;
    CG_BrutalGore_Player(cent, &body, pose, whole, pbNumBones, zoomed, reaching ? qtrue : qfalse);
    if (reaching) {
        if (!body.goreDraw) {
            // (no surface touched, but drawn in full detail, so the arms drawn twice are the same)
            body.goreDraw = &untouched;
            body.goreMode = GORE_DRAW_SKIN;
        }
        PB_AddArms(&body, viewModel, pose);
    }
    if (!zoomed) {
        cgi.R_AddRefEntityToScene(&body, ENTITYNUM_NONE);
    }
    return reaching ? qtrue : qfalse;
}
