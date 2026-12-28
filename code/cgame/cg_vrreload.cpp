/*
===========================================================================
Copyright (C) 2026 the OpenMoHAA team and the Brutally MoHAA authors

This file is part of OpenMoHAA source code.

OpenMoHAA source code is free software; you can redistribute it
and/or modify it under the terms of the GNU General Public License as
published by the Free Software Foundation; either version 2 of the License,
or (at your option) any later version.
===========================================================================
*/
// cg_vrreload.cpp -- reloading by hand in VR (Brutally MoHAA; vr_manualReload, 0: a tap reloads, as before)
//
// A tap of the weapon hand's grip drops the magazine. The free hand takes a new one from the belt or the
// chest (its grip, held), and holds it to the gun: it goes in. A gun that was empty needs its bolt pulled
// too: the free hand's grip at the bolt, back, and let go (or another tap of the weapon hand's grip).
// The Garand throws its empty clip out itself and closes itself; the bolt rifles take a clip from above and
// always want the bolt worked.
//
// Nothing here is measured for each gun: where its magazine sits is where that part of its own mesh is, and
// the magazine in the hand is that part, drawn alone. The rounds are the server's: "vrmag out" puts what was
// left back with the rest, "vrmag in" fills the gun. While g_vrManualReload is set the game doesn't
// reload by itself (Weapon::ShouldReload). Guns not listed, or no tracked free hand: as before.

#include "cg_local.h"
#include "cg_xray.h"
#include "../tiki/tiki_shared.h"

#include <math.h>
#include <string.h>

#define VRR_CM        0.52f  // the guns' tiki: cm to game units
#define VRR_REACH     5.5f   // hand to magazine well, game units (10 cm)
#define VRR_BOLT      7.0f   // hand to bolt
#define VRR_PULL      2.6f   // how far back it's pulled (5 cm)
#define VRR_LOST      3000   // the free hand unseen for so long: the game reloads for him

enum {
    VRR_READY,
    VRR_EMPTY,  // shot dry, the empty magazine still in it
    VRR_OUT,    // none in it
    VRR_HELD,   // and a new one in his hand
    VRR_SEATED, // it's in; the bolt is still to be worked
};

enum {
    VRR_MAG,
    VRR_CLIP, // the Garand
    VRR_BOLTGUN
};

typedef struct {
    const char *name;     // the weapon's
    int         kind;
    const char *mag[2];   // the surfaces of its magazine or clip (NULL: the Kar98's own clip model)
    int         boltBone; // of its mesh: the bolt or slide; 0: none of its own, boltAt
    float       boltAt[3];
    float       well[3];  // a clip's way in
} vrrGun_t;

// (points: in the gun, in cm, as cg_ads.cpp's sights: ahead, left, and down)
static const vrrGun_t vrrGuns[] = {
    {"M1 Garand",            VRR_CLIP,    {"material8", NULL},        0, {0, 0, 0},            {17.0f, -1.7f, -8.0f}},
    {"Mauser KAR 98K",       VRR_BOLTGUN, {"material7", "material8"}, 4, {0, 0, 0},            {14.0f, -1.0f, -8.5f}},
    {"KAR98 - Sniper",       VRR_BOLTGUN, {NULL, NULL},               2, {0, 0, 0},            {14.0f, -1.0f, -8.5f}},
    {"Springfield '03 Sniper", VRR_BOLTGUN, {NULL, NULL},             2, {0, 0, 0},            {15.0f, 0, -8.0f}    },
    {"Thompson",             VRR_MAG,     {"Clip", NULL},             0, {12.0f, -1.5f, -11.0f}, {0, 0, 0}          },
    {"MP40",                 VRR_MAG,     {"CLIP", NULL},             0, {18.0f, 0.5f, -8.5f}, {0, 0, 0}            },
    {"StG 44",               VRR_MAG,     {"mp44clip", NULL},         4, {0, 0, 0},            {0, 0, 0}            },
    {"BAR",                  VRR_MAG,     {"bar4", NULL},             4, {0, 0, 0},            {0, 0, 0}            },
    {"Colt 45",              VRR_MAG,     {"clip", NULL},             4, {0, 0, 0},            {0, 0, 0}            },
    {"Walther P38",          VRR_MAG,     {"clip", NULL},             0, {4.0f, -1.2f, -5.5f}, {0, 0, 0}            },
    {"Hi-Standard Silenced", VRR_MAG,     {"clip", NULL},             4, {0, 0, 0},            {0, 0, 0}            },
};

static struct {
    const vrrGun_t *gun;
    char            name[MAX_QPATH];
    int             state;
    qboolean        chambered; // the magazine came out of a loaded gun: no need of the bolt
    int             said;      // when the server was last told something (its answer takes a moment)
    int             handSeen;
    qboolean        grip;      // the free hand's, last time
    qboolean        pulling;
    float           pulledFrom, pulled;
    // where things are on this mesh, in game units from its origin
    dtiki_t        *tiki;
    qboolean        placed;
    vec3_t          mag, bolt, well;
} vrr;

static cvar_t   *vr_manualReload;
static cvar_t   *vr_traceReload;
static qhandle_t vrrClip;

static void VRR_Set(int state)
{
    static const char *const names[] = {"ready", "empty", "magazine out", "magazine in hand", "bolt to work"};

    if (state != vrr.state && vr_traceReload->integer) {
        cgi.Printf("VR reload: %s: %s\n", vrr.name, names[state]);
    }
    vrr.state   = state;
    vrr.pulling = qfalse;
    vrr.pulled  = 0;
}

static void VRR_Say(const char *what)
{
    cgi.SendClientCommand(va("vrmag %s", what));
    vrr.said = cgi.Milliseconds();
}

static void VRR_Sound(const char *name, float volume, float pitch)
{
    sfxHandle_t h = cgi.S_RegisterSound(name, qfalse);

    if (h) {
        cgi.S_StartSound(NULL, cg.snap->ps.clientNum, CHAN_LOCAL, h, volume, 160, pitch, 1200, 0);
    }
}

extern "C" void CG_VRReload_Init(void)
{
    memset(&vrr, 0, sizeof(vrr));
    vr_manualReload = cgi.Cvar_Get("vr_manualReload", "1", CVAR_ARCHIVE);
    vr_traceReload  = cgi.Cvar_Get("vr_traceReload", "0", 0);
    vrrClip         = 0;
    cgi.Cvar_Set("g_vrManualReload", "0");
}

/*
=================
VRR_Centre

The middle of a part of a posed model, in game units from its origin: surfaces by name, or what
hangs on one bone of its mesh (-1: all of it)
=================
*/
static qboolean VRR_Centre(refEntity_t *model, const char *const *names, int bone, vec3_t out)
{
    static float bones[128 * 12];
    dtiki_t     *tiki = model->tiki;
    vec3_t       mins = {99999, 99999, 99999}, maxs = {-99999, -99999, -99999};
    float        scale = model->scale * (tiki->load_scale > 0 ? tiki->load_scale : 1.0f);
    int          n     = cgi.Gore_GetPose(model, bones, 128);
    int          mesh, i, j, k, b;

    if (n <= 0) {
        return qfalse;
    }
    for (mesh = 0; mesh < tiki->numMeshes; mesh++) {
        skelHeaderGame_t  *skel = cgi.Gore_GetSkel(tiki->mesh[mesh]);
        skelSurfaceGame_t *sf   = skel ? skel->pSurfaces : NULL;

        for (i = 0; skel && i < skel->numSurfaces && sf; i++, sf = sf->pNext) {
            byte *v = (byte *)sf->pVerts;

            if (names && !((names[0] && !Q_stricmp(sf->name, names[0])) || (names[1] && !Q_stricmp(sf->name, names[1])))) {
                continue;
            }
            for (j = 0; j < sf->numVerts; j++) {
                skeletorVertex_t *sv = (skeletorVertex_t *)v;
                skelWeight_t     *w  = (skelWeight_t *)(v + sizeof(*sv) + sizeof(skeletorMorph_t) * sv->numMorphs);

                if (sv->numWeights > 0 && (names || bone < 0 || w->boneIndex == bone)) {
                    b = w->boneIndex < 0 || w->boneIndex >= skel->numBones ? -1
                      : mesh ? cgi.Gore_GetLocalChannel(tiki, skel->pBones[w->boneIndex].channel)
                             : w->boneIndex;
                    if (b >= 0 && b < n) {
                        const float *m = bones + b * 12;
                        for (k = 0; k < 3; k++) {
                            float p = m[k * 3] * w->offset[0] + m[k * 3 + 1] * w->offset[1] + m[k * 3 + 2] * w->offset[2]
                                    + m[9 + k];
                            mins[k] = Q_min(mins[k], p);
                            maxs[k] = Q_max(maxs[k], p);
                        }
                    }
                }
                v += sizeof(*sv) + sizeof(skeletorMorph_t) * sv->numMorphs + sizeof(skelWeight_t) * sv->numWeights;
            }
        }
    }
    if (mins[0] > maxs[0]) {
        return qfalse;
    }
    for (k = 0; k < 3; k++) {
        out[k] = (mins[k] + maxs[k]) * 0.5f * scale;
    }
    return qtrue;
}

// where the magazine and the bolt are on this gun, as it lies at rest
static void VRR_Place(const refEntity_t *model)
{
    refEntity_t rest = *model;
    int         idle = cgi.Anim_NumForName(model->tiki, "idle");

    vrr.tiki = model->tiki;
    memset(rest.frameInfo, 0, sizeof(rest.frameInfo));
    rest.frameInfo[0].index  = idle >= 0 ? idle : 0;
    rest.frameInfo[0].weight = 1;
    rest.actionWeight        = 1;

    vrr.placed = qtrue;
    if (!vrr.gun->mag[0] || !VRR_Centre(&rest, vrr.gun->mag, 0, vrr.mag)) {
        VectorClear(vrr.mag);
        if (vrr.gun->kind == VRR_MAG) {
            vrr.placed = qfalse; // (a mod's mesh with no magazine of its own: the game reloads it)
        }
    }
    if (!vrr.gun->boltBone || !VRR_Centre(&rest, NULL, vrr.gun->boltBone, vrr.bolt)) {
        VectorScale(vrr.gun->boltAt, VRR_CM, vrr.bolt);
        if (vrr.gun->kind == VRR_BOLTGUN) {
            vrr.placed = qfalse;
        }
    }
    if (vrr.gun->kind == VRR_MAG) {
        VectorCopy(vrr.mag, vrr.well);
    } else {
        VectorScale(vrr.gun->well, VRR_CM, vrr.well);
    }
    if (vr_traceReload->integer) {
        cgi.Printf(
            "VR reload: %s%s: magazine %.1f %.1f %.1f, bolt %.1f %.1f %.1f, way in %.1f %.1f %.1f\n",
            vrr.name, vrr.placed ? "" : " (not by hand)", vrr.mag[0], vrr.mag[1], vrr.mag[2], vrr.bolt[0], vrr.bolt[1],
            vrr.bolt[2], vrr.well[0], vrr.well[1], vrr.well[2]
        );
    }
}

// the free hand in the world, as CG_VRPlaceOffHandModel has it
static qboolean VRR_Hand(vec3_t origin, vec3_t axis[3])
{
    vec3_t offset, angles, bodyAngles, bodyAxis[3];
    float  baseYaw = 0;
    int    i;

    if (!cgi.VR_GetHandPose || !cgi.VR_GetHandPose(0, offset, angles, &baseYaw)) {
        return qfalse;
    }
    VectorSet(bodyAngles, 0, cg.refdefViewAngles[YAW] - baseYaw, 0);
    AnglesToAxis(bodyAngles, bodyAxis);
    VectorCopy(cg.refdef.vieworg, origin);
    for (i = 0; i < 3; i++) {
        VectorMA(origin, offset[i], bodyAxis[i], origin);
    }
    angles[YAW] = AngleNormalize360(angles[YAW] + cg.refdefViewAngles[YAW]);
    AnglesToAxis(angles, axis);
    return qtrue;
}

static void VRR_ToWorld(const refEntity_t *gun, const vec3_t at, vec3_t out)
{
    int i;

    VectorCopy(gun->origin, out);
    for (i = 0; i < 3; i++) {
        VectorMA(out, at[i], gun->axis[i], out);
    }
}

// a new one in, or straight to ready if the bolt needn't be worked
static void VRR_Insert(void)
{
    VRR_Sound("sound/weapons/foley/KARSniperReloadFill3.wav", 1.0f, vrr.gun->kind == VRR_MAG ? 0.85f : 1.0f);
    if (vrr.gun->kind == VRR_BOLTGUN || (vrr.gun->kind == VRR_MAG && !vrr.chambered)) {
        VRR_Set(VRR_SEATED);
        return;
    }
    VRR_Say("in");
    VRR_Set(VRR_READY);
}

static void VRR_Chamber(void)
{
    VRR_Sound(
        vrr.gun->kind == VRR_BOLTGUN ? "sound/weapons/foley/KARRechamber1.wav" : "sound/weapons/foley/ShotgunReloadEnd1.wav", 1.0f, 1.0f
    );
    VRR_Say("in");
    VRR_Set(VRR_READY);
}

/*
=================
CG_VRReload_Frame

Once a view, before anything is drawn: which gun it is, and whether it's loaded by hand
=================
*/
extern "C" void CG_VRReload_Frame(void)
{
    const char *name = "";
    vec3_t      hand, axis[3];
    qboolean    on;
    int         i, now = cgi.Milliseconds();

    if (!vr_manualReload || !cg.snap) {
        return;
    }
    if (cg.snap->ps.activeItems[1] >= 0) {
        name = CG_ConfigString(CS_WEAPONS + cg.snap->ps.activeItems[1]);
    }
    if (Q_stricmp(name, vrr.name)) {
        Q_strncpyz(vrr.name, name, sizeof(vrr.name));
        vrr.gun  = NULL;
        vrr.tiki = NULL;
        vrr.said = 0;
        for (i = 0; i < (int)ARRAY_LEN(vrrGuns); i++) {
            if (!Q_stricmp(name, vrrGuns[i].name)) {
                vrr.gun = &vrrGuns[i];
            }
        }
        vrr.state   = VRR_READY; // (what it needs shows in its rounds: CG_VRReload_Gun)
        vrr.pulling = qfalse;
    }

    if (VRR_Hand(hand, axis)) {
        vrr.handSeen = now;
    }
    on = vrr.gun && (!vrr.tiki || vrr.placed) && vr_manualReload->integer && cgi.VR_ReloadHands
              && cgs.gametype == GT_SINGLE_PLAYER && vrr.handSeen && now - vrr.handSeen < VRR_LOST
              && cg.snap->ps.stats[STAT_HEALTH] > 0
              && !(cg.snap->ps.pm_flags & (PMF_CAMERA_VIEW | PMF_TURRET | PMF_INTERMISSION))
        ? qtrue : qfalse;
    if (!on) {
        vrr.state = VRR_READY;
    }
    if ((cgi.Cvar_Get("g_vrManualReload", "0", 0)->integer != 0) != (on != qfalse)) {
        cgi.Cvar_Set("g_vrManualReload", on ? "1" : "0");
    }
    if (!on && cgi.VR_ReloadHands) {
        cgi.VR_ReloadHands(0, NULL, NULL, NULL);
    }
}

/*
=================
CG_VRReload_Gun

The gun, placed in his hand and about to be drawn: what his hands do to it, then the parts that are out
of it. False: draw it as it is.
=================
*/
extern "C" qboolean CG_VRReload_Gun(refEntity_t *gun)
{
    vec3_t   hand, handAxis[3], body, at, delta;
    qboolean grip = qfalse, tap = qfalse, seen, pressed;
    int      clip, i, now;

    if (!vrr.gun || !gun->tiki || CG_XRay_Active() || !cgi.Cvar_Get("g_vrManualReload", "0", 0)->integer) {
        return qfalse;
    }
    if (vrr.tiki != gun->tiki) {
        VRR_Place(gun);
    }
    if (!vrr.placed) {
        return qfalse;
    }

    now     = cgi.Milliseconds();
    clip    = cg.snap->ps.stats[STAT_CLIPAMMO];
    seen    = VRR_Hand(hand, handAxis);
    VectorClear(body);
    cgi.VR_ReloadHands(vrr.state == VRR_READY || vrr.state == VRR_EMPTY ? 1 : 2, &grip, &tap, body);
    grip    = grip && seen;
    pressed = grip && !vrr.grip ? qtrue : qfalse;
    vrr.grip = grip;

    switch (vrr.state) {
    case VRR_READY:
        if (now - vrr.said < 700) {
            break; // (the server hasn't answered yet)
        }
        if (clip <= 0) {
            vrr.chambered = qfalse;
            VRR_Set(vrr.gun->kind == VRR_MAG ? VRR_EMPTY : VRR_OUT);
        } else if (tap && clip < cg.snap->ps.stats[STAT_MAXCLIPAMMO] && cg.snap->ps.stats[STAT_AMMO] > 0) {
            vrr.chambered = qtrue;
            VRR_Sound("sound/weapons/foley/ShotgunReloadStart1.wav", 1.0f, 1.0f);
            VRR_Say("out");
            VRR_Set(VRR_OUT);
        }
        break;
    case VRR_EMPTY:
        if (clip > 0) {
            VRR_Set(VRR_READY);
        } else if (tap) {
            VRR_Sound("sound/weapons/foley/ShotgunReloadStart1.wav", 1.0f, 1.0f);
            VRR_Set(VRR_OUT);
        }
        break;
    case VRR_OUT:
        if (clip > 0 && now - vrr.said > 700) {
            VRR_Set(VRR_READY); // (filled some other way: a level's script, a cheat)
        } else if (pressed && cg.snap->ps.stats[STAT_AMMO] > 0 && body[2] < -16 && body[2] > -48 && body[0] < 18
                   && body[0] > -14 && fabs(body[1]) < 24) {
            VRR_Sound("sound/weapons/foley/AmmoPUPistol1.wav", 0.8f, 1.0f);
            VRR_Set(VRR_HELD);
        }
        break;
    case VRR_HELD:
        if (!seen) {
            break; // (still in the hand, wherever that is)
        }
        VRR_ToWorld(gun, vrr.well, at);
        if (!grip) {
            VRR_Set(VRR_OUT); // let go of: it's back on his belt
        } else if (Distance(hand, at) < VRR_REACH) {
            VRR_Insert();
        }
        break;
    case VRR_SEATED:
        VRR_ToWorld(gun, vrr.bolt, at);
        VectorSubtract(hand, at, delta);
        if (tap) {
            VRR_Chamber();
        } else if (vrr.pulling && grip) {
            vrr.pulled = Q_max(vrr.pulled, vrr.pulledFrom - DotProduct(delta, gun->axis[0]));
        } else if (vrr.pulling) {
            if (vrr.pulled >= VRR_PULL) {
                VRR_Chamber();
            } else {
                vrr.pulling = qfalse;
            }
        } else if (pressed && VectorLength(delta) < VRR_BOLT) {
            vrr.pulling    = qtrue;
            vrr.pulled     = 0;
            vrr.pulledFrom = DotProduct(delta, gun->axis[0]);
        }
        break;
    }

    // his free hand's magazine: the gun's own, all of it but that hidden, or the Kar98's clip
    if (vrr.state == VRR_HELD && seen) {
        refEntity_t held = *gun;
        vec3_t      centre;
        qboolean    ok = qtrue;

        if (vrr.gun->mag[0]) {
            for (i = 0; i < MAX_MODEL_SURFACES; i++) {
                held.surfaces[i] |= MDL_SURFACE_NODRAW;
            }
            for (i = 0; i < 2; i++) {
                int s = vrr.gun->mag[i] ? cgi.Surface_NameToNum(gun->tiki, vrr.gun->mag[i]) : -1;
                if (s >= 0) {
                    held.surfaces[s] &= ~MDL_SURFACE_NODRAW;
                }
            }
            VectorCopy(vrr.mag, centre);
        } else {
            if (!vrrClip) {
                vrrClip = cgi.R_RegisterModel("models/ammo/kar98_clip_reload.tik");
            }
            held.hModel = vrrClip;
            held.tiki   = vrrClip ? cgi.R_Model_GetHandle(vrrClip) : NULL;
            if (!held.tiki) {
                ok = qfalse;
            } else {
                int idle = cgi.Anim_NumForName(held.tiki, "idle");
                memset(held.surfaces, 0, sizeof(held.surfaces));
                memset(held.frameInfo, 0, sizeof(held.frameInfo));
                held.frameInfo[0].index  = idle >= 0 ? idle : 0;
                held.frameInfo[0].weight = 1;
                held.actionWeight        = 1;
                held.bone_tag            = NULL;
                held.bone_quat           = NULL;
                held.entityNumber        = ENTITYNUM_NONE;
                ok                       = VRR_Centre(&held, NULL, -1, centre);
            }
        }
        if (ok) {
            // near the gun it turns to go in
            VRR_ToWorld(gun, vrr.well, at);
            if (Distance(hand, at) > VRR_REACH * 2) {
                AxisCopy(handAxis, held.axis);
            }
            VectorCopy(hand, held.origin);
            for (i = 0; i < 3; i++) {
                VectorMA(held.origin, -centre[i], held.axis[i], held.origin);
            }
            VectorCopy(held.origin, held.oldorigin);
            cgi.R_AddRefEntityToScene(&held, ENTITYNUM_NONE);
        }
    }

    if (vrr.state == VRR_READY || vrr.state == VRR_EMPTY) {
        return qfalse;
    }
    if (vrr.gun->kind == VRR_MAG && vrr.state != VRR_SEATED) {
        int s = cgi.Surface_NameToNum(gun->tiki, vrr.gun->mag[0]);
        if (s >= 0) {
            gun->surfaces[s] |= MDL_SURFACE_NODRAW;
        }
    }
    if (vrr.gun->kind == VRR_BOLTGUN) {
        // its bolt open, and following the hand that works it
        int a = cgi.Anim_NumForName(gun->tiki, "rechamber");
        if (a >= 0) {
            float open = vrr.state == VRR_SEATED && !vrr.pulling ? 0.25f : 0.5f;
            memset(gun->frameInfo, 0, sizeof(gun->frameInfo));
            gun->frameInfo[0].index  = a;
            gun->frameInfo[0].weight = 1;
            gun->frameInfo[0].time   = cgi.Anim_Time(gun->tiki, a)
                                   * (vrr.pulling ? 0.25f + 0.25f * Q_min(vrr.pulled / VRR_PULL, 1.0f) : open);
            gun->actionWeight        = 1;
        }
    }
    return qtrue;
}
