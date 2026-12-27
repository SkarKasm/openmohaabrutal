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

// cg_ads.cpp -- aiming down the sights (Brutally MoHAA, single player, flat screen)
//
// Hold the secondary attack button (the right mouse button) and the gun comes up until its rear and
// front sight stand in line with the eye. The game has no animations for that, so the arms and the gun
// are moved together: each gun's two sights were measured on its mesh (adsGuns), and the view model is
// turned and moved so that the line through them is the line of sight. The place is worked out from
// the pose the arms rest in, not from the one of the moment, so firing still kicks the gun and a bolt
// is still worked. Reloading and changing guns bring it down. The guns with a scope keep it.
// The server's half (steadier shots, slower steps) is Player::UpdateAds. g_ads 0: none of it.

#include "cg_local.h"
#include "../fgame/bg_public.h"

typedef struct {
    const char *name;     // as in the weapon's tiki
    vec3_t      rear;     // the rear sight, in the mesh's own space and units (cm; x forward, y right, z down)
    vec3_t      front;    // the front sight
    float       distance; // from the eye to the rear sight, game units
    float       roll;     // how far the mesh leans over, degrees
} adsGun_t;

static const adsGun_t adsGuns[] = {
    {"BAR", {-3.5f, -1.2f, -8.1f}, {76.0f, -1.24f, -8.8f}, 9.0f, -4.0f},
    {"Beretta", {-2.45f, -0.45f, -7.45f}, {15.2f, 0.0f, -7.7f}, 16.0f, 2.0f},
    {"Breda", {-2.5f, -0.03f, -9.2f}, {58.0f, -0.03f, -8.7f}, 10.0f, 0.0f},
    {"Carcano", {23.5f, -2.66f, -9.9f}, {69.8f, -2.66f, -9.0f}, 15.0f, 0.0f},
    {"Colt 45", {1.0f, -1.35f, -6.35f}, {20.1f, -1.39f, -6.6f}, 16.0f, -3.0f},
    {"DeLisle", {24.2f, -2.39f, -10.85f}, {56.0f, -2.39f, -10.5f}, 14.0f, 0.0f},
    {"Hi-Standard Silenced", {1.1f, -0.88f, -6.55f}, {44.6f, -0.88f, -6.3f}, 16.0f, 0.0f},
    {"Lee-Enfield", {3.5f, -1.94f, -10.75f}, {77.0f, -2.06f, -9.7f}, 10.0f, 0.0f},
    {"M1 Garand", {6.9f, -1.72f, -10.8f}, {78.2f, -1.67f, -10.4f}, 9.0f, 0.0f},
    {"MP40", {13.4f, -1.7f, -11.2f}, {54.7f, -1.71f, -12.2f}, 12.0f, 0.0f},
    {"Mauser KAR 98K", {20.0f, -1.51f, -10.3f}, {84.0f, -1.43f, -11.4f}, 14.0f, 0.0f},
    {"Moschetto", {13.9f, -0.02f, -9.1f}, {57.6f, 1.14f, -8.9f}, 12.0f, 0.0f},
    {"Mosin Nagant Rifle", {28.3f, -2.08f, -9.65f}, {87.5f, -1.7f, -9.9f}, 16.0f, 0.0f},
    {"Nagant Revolver", {4.8f, -1.35f, -7.0f}, {22.0f, -1.42f, -7.4f}, 16.0f, 0.0f},
    {"PPSH SMG", {5.3f, 0.44f, -10.8f}, {39.0f, 0.45f, -11.6f}, 10.0f, 0.0f},
    {"Shotgun", {5.0f, -2.7f, -8.2f}, {66.5f, -2.6f, -9.4f}, 12.0f, -6.0f},
    {"StG 44", {12.7f, -1.7f, -14.75f}, {55.5f, -1.31f, -13.5f}, 12.0f, -5.0f},
    {"Sten Mark II", {-4.0f, -1.32f, -10.7f}, {42.0f, -1.34f, -9.7f}, 10.0f, 0.0f},
    {"Thompson", {-10.0f, -1.5f, -11.8f}, {43.0f, -1.57f, -9.9f}, 10.0f, 0.0f},
    {"Vickers-Berthier", {5.0f, -2.4f, -13.5f}, {76.0f, -2.4f, -13.5f}, 12.0f, 0.0f},
    {"Walther P38", {0.6f, -1.1f, -6.25f}, {20.0f, -1.35f, -6.3f}, 16.0f, -2.5f},
    {"Webley Revolver", {8.4f, -1.48f, -8.6f}, {28.5f, -1.48f, -9.1f}, 16.0f, 0.0f},
};

#define ADS_GUN_SCALE 0.52f // of every gun's tiki: cm to game units

static cvar_t *g_ads;
static cvar_t *cg_adsZoom;

static const adsGun_t *adsGun;
static char            adsName[MAX_QPATH];
static float           adsFrac;       // 0 at the hip, 1 at the eye
static int             adsTime;       // cg.time adsFrac is of
static int             adsAnim;       // the view model animation last seen,
static int             adsAnimSince;  // and since when
static qboolean        adsRest;       // the resting pose is known
static int             adsRestTime;
static vec3_t          adsRestOrigin; // where the gun hangs in the arms at rest
static vec3_t          adsRestAxis[3];

void CG_Ads_Init(void)
{
    g_ads      = cgi.Cvar_Get("g_ads", "1", CVAR_ARCHIVE);
    cg_adsZoom = cgi.Cvar_Get("cg_adsZoom", "0.25", CVAR_ARCHIVE);
    adsGun     = NULL;
    adsName[0] = 0;
    adsFrac    = 0;
    adsTime    = 0;
    adsRest    = qfalse;
}

static qboolean Ads_Wanted(void)
{
    const playerState_t *ps = &cg.snap->ps;
    usercmd_t            cmd;

    if (!g_ads->integer || !adsGun || cgs.gametype != GT_SINGLE_PLAYER || cg_3rd_person->integer) {
        return qfalse;
    }
    if (ps->stats[STAT_HEALTH] <= 0 || ps->stats[STAT_INZOOM]
        || (ps->pm_flags & (PMF_CAMERA_VIEW | PMF_FROZEN | PMF_TURRET | PMF_INTERMISSION | PMF_NO_HUD))
        || (cg_entities[ps->clientNum].currentState.eFlags & (EF_UNARMED | EF_CLIMBWALL))) {
        return qfalse;
    }

    switch (ps->iViewModelAnim) {
    case VM_ANIM_DISABLED:
    case VM_ANIM_CHARGE:
    case VM_ANIM_FIRE_SECONDARY:
    case VM_ANIM_RELOAD:
    case VM_ANIM_RELOAD_SINGLE:
    case VM_ANIM_RELOAD_END:
    case VM_ANIM_PULLOUT:
    case VM_ANIM_PUTAWAY:
    case VM_ANIM_LADDERSTEP:
        return qfalse;
    }

    cgi.GetUserCmd(cgi.GetCurrentCmdNumber(), &cmd);
    return (cmd.buttons & BUTTON_ATTACKRIGHT) ? qtrue : qfalse;
}

/*
===============
CG_Ads_Update

Once a frame, before the field of view is worked out
===============
*/
void CG_Ads_Update(void)
{
    const char *name = "";
    int         msec, i;

    if (!g_ads || !cg.snap) {
        return;
    }

    msec    = cg.time - adsTime;
    adsTime = cg.time;
    if (msec < 0 || msec > 1000) {
        // a level begun, or a game loaded
        msec    = 0;
        adsFrac = 0;
        adsRest = qfalse;
    }

    if (cg.snap->ps.activeItems[1] >= 0) {
        name = CG_ConfigString(CS_WEAPONS + cg.snap->ps.activeItems[1]);
    }
    if (Q_stricmp(name, adsName)) {
        Q_strncpyz(adsName, name, sizeof(adsName));
        adsGun  = NULL;
        adsFrac = 0;
        adsRest = qfalse;
        for (i = 0; i < (int)ARRAY_LEN(adsGuns); i++) {
            if (!Q_stricmp(name, adsGuns[i].name)) {
                adsGun = &adsGuns[i];
                break;
            }
        }
    }

    if (adsAnim != cg.snap->ps.iViewModelAnimChanged) {
        adsAnim      = cg.snap->ps.iViewModelAnimChanged;
        adsAnimSince = cg.time;
    }

    if (Ads_Wanted()) {
        adsFrac += msec / 200.0f;
        if (adsFrac > 1) {
            adsFrac = 1;
        }
    } else {
        adsFrac -= msec / 160.0f;
        if (adsFrac < 0 || (cg.snap->ps.pm_flags & PMF_CAMERA_VIEW) || cg.snap->ps.stats[STAT_HEALTH] <= 0) {
            adsFrac = 0;
        }
    }
}

// 0 to 1, starting and ending gently
float CG_Ads_Fraction(void)
{
    return adsFrac * adsFrac * (3 - 2 * adsFrac);
}

// the field of view, narrowed a little while aiming
float CG_Ads_Fov(float fov)
{
    float zoom = cg_adsZoom ? cg_adsZoom->value : 0;

    if (adsFrac <= 0 || zoom <= 0) {
        return fov;
    }
    if (zoom > 0.6f) {
        zoom = 0.6f;
    }
    return RAD2DEG(atan(tan(DEG2RAD(fov * 0.5f)) * (1 - zoom * CG_Ads_Fraction()))) * 2;
}

static void Ads_Straighten(vec3_t axis[3])
{
    VectorNormalize(axis[0]);
    VectorMA(axis[1], -DotProduct(axis[1], axis[0]), axis[0], axis[1]);
    VectorNormalize(axis[1]);
    CrossProduct(axis[0], axis[1], axis[2]);
}

/*
===============
CG_Ads_PlaceArms

arms: the view model, posed and placed as it is held at the hip
===============
*/
void CG_Ads_PlaceArms(refEntity_t *arms)
{
    const adsGun_t *gun = adsGun;
    orientation_t   tag;
    vec3_t          sight[3], inArms[3], axis[3], rear, rearInArms, up, origin, at;
    float           frac, bob;
    int             iTag, i, j;

    if (!gun || !g_ads->integer || cgs.gametype != GT_SINGLE_PLAYER) {
        return;
    }
    iTag = cgi.Tag_NumForName(arms->tiki, "tag_weapon_right");
    if (iTag < 0) {
        return;
    }
    tag = cgi.TIKI_Orientation(arms, iTag);

    // the resting pose, followed slowly so the arms' breathing doesn't draw the sights off
    if (cg.snap->ps.iViewModelAnim == VM_ANIM_IDLE && (!adsRest || cg.time - adsAnimSince > 350)) {
        float blend = 1;

        if (adsRest) {
            blend = (cg.time - adsRestTime) / 300.0f;
            blend = blend < 0 ? 0 : blend > 1 ? 1 : blend;
        }
        for (i = 0; i < 3; i++) {
            adsRestOrigin[i] = blend >= 1 ? tag.origin[i] : adsRestOrigin[i] + (tag.origin[i] - adsRestOrigin[i]) * blend;
            for (j = 0; j < 3; j++) {
                adsRestAxis[i][j] =
                    blend >= 1 ? tag.axis[i][j] : adsRestAxis[i][j] + (tag.axis[i][j] - adsRestAxis[i][j]) * blend;
            }
        }
        Ads_Straighten(adsRestAxis);
        if (!adsRest && cg.time - adsAnimSince > 350) {
            adsRest = qtrue;
        }
    }
    adsRestTime = cg.time;

    frac = CG_Ads_Fraction();
    if (frac <= 0) {
        return;
    }
    if (adsRest) {
        VectorCopy(adsRestOrigin, tag.origin);
        AxisCopy(adsRestAxis, tag.axis);
    }

    // the sight line in the gun: forward, left and up
    VectorSubtract(gun->front, gun->rear, sight[0]);
    VectorNormalize(sight[0]);
    VectorSet(up, 0, sin(DEG2RAD(gun->roll)), -cos(DEG2RAD(gun->roll)));
    CrossProduct(up, sight[0], sight[1]);
    VectorNormalize(sight[1]);
    CrossProduct(sight[0], sight[1], sight[2]);

    // and in the arms
    for (i = 0; i < 3; i++) {
        for (j = 0; j < 3; j++) {
            inArms[i][j] =
                sight[i][0] * tag.axis[0][j] + sight[i][1] * tag.axis[1][j] + sight[i][2] * tag.axis[2][j];
        }
    }
    VectorScale(gun->rear, ADS_GUN_SCALE, rear);
    for (j = 0; j < 3; j++) {
        rearInArms[j] = tag.origin[j] + rear[0] * tag.axis[0][j] + rear[1] * tag.axis[1][j] + rear[2] * tag.axis[2][j];
    }

    // turn the arms so that it is the view's forward, left and up
    for (i = 0; i < 3; i++) {
        for (j = 0; j < 3; j++) {
            axis[i][j] = inArms[0][i] * cg.refdef.viewaxis[0][j] + inArms[1][i] * cg.refdef.viewaxis[1][j]
                       + inArms[2][i] * cg.refdef.viewaxis[2][j];
        }
    }

    // and move them so that the rear sight is right before the eye, swaying a little with his steps
    VectorMA(cg.playerHeadPos, gun->distance, cg.refdef.viewaxis[0], at);
    bob = cg.fCurrentViewBobAmp > 0 ? cg.fCurrentViewBobAmp * 0.0008f : 0;
    VectorMA(at, sin(cg.fCurrentViewBobPhase) * bob, cg.refdef.viewaxis[1], at);
    VectorMA(at, -fabs(sin(cg.fCurrentViewBobPhase)) * bob, cg.refdef.viewaxis[2], at);
    VectorCopy(at, origin);
    for (i = 0; i < 3; i++) {
        VectorMA(origin, -rearInArms[i], axis[i], origin);
    }

    // on the way between the hip and the eye the gun itself goes straight there, whatever the arms' origin does
    if (frac < 1) {
        vec3_t hip;

        VectorCopy(arms->origin, hip);
        for (i = 0; i < 3; i++) {
            VectorMA(hip, rearInArms[i], arms->axis[i], hip);
        }
        for (i = 0; i < 3; i++) {
            at[i] = hip[i] + (at[i] - hip[i]) * frac;
            for (j = 0; j < 3; j++) {
                axis[i][j] = arms->axis[i][j] + (axis[i][j] - arms->axis[i][j]) * frac;
            }
        }
        Ads_Straighten(axis);
        VectorCopy(at, origin);
        for (i = 0; i < 3; i++) {
            VectorMA(origin, -rearInArms[i], axis[i], origin);
        }
    }

    VectorCopy(origin, arms->origin);
    AxisCopy(axis, arms->axis);
}
