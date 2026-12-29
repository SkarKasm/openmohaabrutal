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
// cg_vrreload.cpp -- his hands in VR, and reloading with them (Brutally MoHAA; vr_manualReload 0: the game reloads)
//
// The controls are Brutally RealRTCW VR's (vr_openxr.c reads them):
//
//   a gun with a magazine   A or X drops it; the free hand's grip at the chest takes a new one, held to the gun
//                           it goes in. Shot dry, it wants its bolt or slide pulled as well: the free hand's
//                           trigger at the handle, back, and let go. A round in the chamber stays there.
//   the Garand              throws its own clip out when it's empty. A new one pushed in from above closes it.
//   the bolt rifles         a tap of the right grip leaves the gun to the left hand, at the shoulder. The right
//                           hand's trigger at the bolt works it, for every shot; its grip at the chest takes a
//                           clip. (Without the tap the left hand can do both.) Empty, the bolt stays open.
//   the shotgun             the left hand is on the pump and the pump goes where the hand does, back and forth,
//                           for every shot. Shells go in from below, one at a time.
//
// A hand that is on something is drawn on it, and what a hand holds is drawn with it in one piece: the hands'
// poses are the game's own reload animations at the moment the magazine is in the gun, so it lies in the palm as
// it was made to, and slides home without leaving it. The points below are in the gun, in cm (x ahead, y right,
// z down), measured from the game's models; the rounds are the server's ("vrmag", Weapon::HandReload).
// Guns not listed, or no tracked free hand: the game reloads as it always did.

#include "cg_local.h"
#include "cg_xray.h"
#include "../tiki/tiki_shared.h"

#include <math.h>
#include <string.h>

#define VRR_CM      0.52f // the guns' and the arms' tiki: cm to game units
#define VRR_NEAR    12.0f // from here on what he holds turns to go in (23 cm)
#define VRR_INSERT  4.0f  // and here it's in (7.5 cm)
#define VRR_HANDLE  7.5f  // hand to bolt, when he pulls the trigger (14 cm)
#define VRR_LOST    3000  // the free hand unseen for so long: the game reloads for him
#define VRR_SETTLE  350   // the server's answer takes a moment
#define VRR_BLEND   120   // a hand's way from one hold to the next, ms
#define VRR_SEATING 130

typedef struct {
    vec3_t o;
    vec3_t a[3];
} vrrPose_t;

typedef enum {
    VRR_MAG,
    VRR_CLIP, // the Garand
    VRR_BOLT,
    VRR_PUMP
} vrrKind_t;

// a piece of one of the game's reload sounds (they are whole reloads, or start with a silence): seconds
typedef struct {
    const char *file;
    float       from, to;
} vrrSound_t;

typedef struct {
    const char *name; // the weapon's
    vrrKind_t   kind;
    const char *mag;  // the surface of its magazine
    // the arms' animation, and its frame, with the left hand on the magazine where it is in the gun
    const char *hand;
    float       handFrame;
    vec3_t      way;     // the way in, from the gun outwards
    // the bolt, slide or pump: shut, unlocked (a bolt turned up), and back
    vec3_t      handle[3];
    const char *anim;    // the gun's own animation that moves it
    float       shut, up, start, back; // its frames
    qboolean    locks;   // stays back when it's empty
    float       raise;   // the left hand under the stock: the game holds it a little low
    vrrSound_t  out, in, pull, close;
} vrrGun_t;

#define VRR_SND(n) "sound/weapons/foley/" n ".wav"

static const vrrGun_t vrrGuns[] = {
    {"M1 Garand", VRR_CLIP, "material8", NULL, 0, {0, 0, -1}, {{0}}, "fire", 4, 4, 4, 1, qtrue, 1.7f,
     {VRR_SND("m1_ping"), 0, 0}, {VRR_SND("M1_reload"), 1.08f, 1.32f}, {NULL}, {VRR_SND("M1_reload"), 1.5f, 1.81f}},
    {"Mauser KAR 98K", VRR_BOLT, NULL, NULL, 0, {0, 0, -1}, {{4.6f, 1.3f, -3.1f}, {4.5f, 2.5f, -9.9f}, {-4.4f, 2.5f, -9.6f}},
     "rechamber", 8, 10, 12, 15, qtrue, 3.2f, {NULL}, {VRR_SND("KARSniperReloadFill3"), 0.28f, 0.45f},
     {VRR_SND("KARSniperReloadStart1"), 0.47f, 0.68f}, {VRR_SND("KARSniperReloadEnd1"), 0.42f, 0.75f}},
    {"KAR98 - Sniper", VRR_BOLT, NULL, NULL, 0, {0, 0, -1}, {{4.6f, 1.3f, -3.1f}, {4.5f, 2.5f, -9.9f}, {-4.4f, 2.5f, -9.6f}},
     "rechamber", 8, 10, 12, 15, qtrue, 3.2f, {NULL}, {VRR_SND("KARSniperReloadFill3"), 0.28f, 0.45f},
     {VRR_SND("KARSniperReloadStart1"), 0.47f, 0.68f}, {VRR_SND("KARSniperReloadEnd1"), 0.42f, 0.75f}},
    {"Springfield '03 Sniper", VRR_BOLT, NULL, NULL, 0, {0, 0, -1}, {{6.7f, 2.2f, -2.7f}, {6.7f, 2.6f, -9.5f}, {-3.9f, 2.6f, -9.5f}},
     "rechamber", 8, 10, 15, 17, qtrue, 2.4f, {NULL}, {VRR_SND("SpringfieldReloadFill1"), 0.18f, 0.55f},
     {VRR_SND("SpringfieldReloadStart1"), 0.42f, 0.66f}, {VRR_SND("SpringfieldReloadEnd1"), 0.38f, 0.71f}},
    {"Shotgun", VRR_PUMP, NULL, NULL, 0, {0, 0, 1}, {{35.6f, -2, -3}, {35.6f, -2, -3}, {25.2f, -2, -3}},
     "fire", 9, 9, 9, 11, qfalse, 0, {NULL}, {VRR_SND("ShotgunFill1"), 0.13f, 0.4f},
     {VRR_SND("ShotgunRechamber1"), 0.34f, 0.67f}, {VRR_SND("ShotgunRechamber1"), 0.7f, 0.91f}},
    {"Thompson", VRR_MAG, "Clip", "thompson_reload", 11, {0, 0, 1}, {{12, -1.5f, -9.5f}, {12, -1.5f, -9.5f}, {6, -1.5f, -9.5f}},
     NULL, 0, 0, 0, 0, qfalse, 1.5f, {VRR_SND("ThompsonReload1a"), 0.31f, 0.45f}, {VRR_SND("ThompsonReload1a"), 1.48f, 1.72f},
     {NULL}, {VRR_SND("ThompsonReload1a"), 2.0f, 2.25f}},
    {"MP40", VRR_MAG, "CLIP", "mp40_reload", 10, {0.06f, 0, 1}, {{18, -3.7f, -7}, {18, -3.7f, -7}, {10, -3.7f, -7}},
     NULL, 0, 0, 0, 0, qfalse, 0, {VRR_SND("MP40Reload1a"), 0.28f, 0.42f}, {VRR_SND("MP40Reload1a"), 1.24f, 1.55f},
     {NULL}, {VRR_SND("MP40Reload1a"), 1.94f, 2.2f}},
    {"StG 44", VRR_MAG, "mp44clip", "mp44_reload", 8, {0.1f, 0, 1}, {{7.7f, -4.4f, -9.3f}, {7.7f, -4.4f, -9.3f}, {-5.1f, -4.4f, -9.3f}},
     "fire", 4, 4, 4, 1, qfalse, 0, {VRR_SND("MP44Reload1"), 0.48f, 0.62f}, {VRR_SND("MP44Reload1"), 1.72f, 1.9f},
     {NULL}, {VRR_SND("MP44Reload1"), 2.08f, 2.4f}},
    {"BAR", VRR_MAG, "bar4", "bar_reload", 12, {0, 0, 1}, {{9.3f, -4.4f, -1.8f}, {9.3f, -4.4f, -1.8f}, {-1.7f, -4.4f, -1.8f}},
     "fire", 3, 3, 3, 0, qfalse, 0, {VRR_SND("BARReload1"), 0.38f, 0.52f}, {VRR_SND("BARReload1"), 1.22f, 1.42f},
     {NULL}, {VRR_SND("BARReload1"), 2.18f, 2.38f}},
    {"Colt 45", VRR_MAG, "clip", "colt45_reload", 18, {-0.2f, 0, 0.98f}, {{0.5f, -1.3f, -5.5f}, {0.5f, -1.3f, -5.5f}, {-4.3f, -1.3f, -5.5f}},
     "fire", 3, 3, 3, 1, qtrue, 0, {VRR_SND("Colt45Reload1b"), 0.2f, 0.33f}, {VRR_SND("Colt45Reload1b"), 0.44f, 0.65f},
     {NULL}, {VRR_SND("Colt45Reload1b"), 1.54f, 1.79f}},
    {"Walther P38", VRR_MAG, "clip", "p38_reload", 18, {-0.3f, 0, 0.95f}, {{1, -1.2f, -5.5f}, {1, -1.2f, -5.5f}, {-3, -1.2f, -5.5f}},
     NULL, 0, 0, 0, 0, qfalse, 0, {VRR_SND("P38Reload1"), 0.19f, 0.32f}, {VRR_SND("P38Reload1"), 0.52f, 0.65f},
     {NULL}, {VRR_SND("P38Reload1"), 1.68f, 1.88f}},
    {"Hi-Standard Silenced", VRR_MAG, "clip", "histandard_reload", 18, {-0.57f, 0, 0.82f},
     {{-0.5f, -0.9f, -5.2f}, {-0.5f, -0.9f, -5.2f}, {-3.5f, -0.9f, -5.2f}},
     NULL, 0, 0, 0, 0, qfalse, 0, {VRR_SND("SilencerReload1"), 0.28f, 0.4f}, {VRR_SND("SilencerReload1"), 0.93f, 1.1f},
     {NULL}, {VRR_SND("SilencerReload1"), 1.64f, 1.8f}},
};

#define VRR_NUM ((int)ARRAY_LEN(vrrGuns))

// fingers closed on something small: a bolt's knob, a clip. The left hand's and the right's
static const char *const vrrPinchAnim[2]  = {"mp40_idle", "kar98_rechamber"};
static const float       vrrPinchFrame[2] = {0, 12};
static const char *const vrrPinchSurf[2]  = {"lefthand", "triggerhand"};
static const vec3_t      vrrPinch[2]      = {{9.3f, 4.3f, -5.0f}, {8.6f, 5.4f, 2.7f}}; // in the hand's bone, cm
static const vec3_t      vrrPalm          = {9, 3, 0};                                  // and the middle of its palm

// which hold a hand has
enum {
    HOLD_FREE,
    HOLD_GUN,  // the left under the stock or on the pump, the right in the view model
    HOLD_ITEM,
    HOLD_SEAT, // what it held is going in
    HOLD_HANDLE
};

// what a gun is left like, when he puts it away
typedef struct {
    qboolean magOut;
    qboolean back;  // the bolt has been all the way back and isn't shut yet
    qboolean spent; // a fired case in the chamber
    float    open;  // 0 shut, 1 all the way back
} vrrLeft_t;

typedef struct {
    qboolean    active;
    int         hold;
    const char *anim; // the arms'
    float       frame;
    const char *surf;
    vrrPose_t   at;   // the hand's bone in the world
    // on its way from the hold before: where it was then, in the hand's own space
    vrrPose_t   was;
    qboolean    wasSet;
    int         since;
} vrrHand_t;

typedef struct {
    qboolean    active;
    refEntity_t ent;
    vec3_t      velocity;
    float       floor;
    int         until;
} vrrDrop_t;

static struct {
    const vrrGun_t *gun;
    vrrLeft_t      *left;
    char            name[MAX_QPATH];
    qboolean        on;
    int             said, chamberedAt, handSeen, lastTime;
    qboolean        wasChambered;
    qboolean        grip[2], trigger[2];
    int             action;    // the hand that works the bolt, or -1
    float           grabbedAt, grabbedOpen;
    float           pumpFrom;
    qboolean        pumpHeld;
    // a magazine, clip or shell in a hand
    qboolean        item;
    int             itemHand, itemSince;
    int             seatedAt;  // it's going in since
    qboolean        opened;    // the bolt opens for it
    refEntity_t     itemEnt;
    vrrPose_t       itemInHand, itemSeat, handSeat; // (the latter two in the gun)
    vec3_t          itemCentre;                     // in the gun, where it goes
    // the gun as last drawn
    refEntity_t     template_;
    dtiki_t        *tiki;
    qboolean        placed;
    vec3_t          mag;
    qboolean        ejectShell;
    qboolean        gunInOff;
    vrrHand_t       hand[2];
    vrrDrop_t       drop[4];
} vrr;

static vrrLeft_t vrrLeft[VRR_NUM];
static cvar_t   *vr_manualReload;
static cvar_t   *vr_traceReload;
static cvar_t   *vrrMode;      // g_vrManualReload: 0 the game reloads, 1 he does, 2 and works it for every shot
static cvar_t   *vrrChambered; // g_vrChambered, the server's

// ---- poses

static void VRR_Compose(const vrrPose_t *child, const vrrPose_t *parent, vrrPose_t *out)
{
    vrrPose_t r;
    int       i;

    VectorCopy(parent->o, r.o);
    for (i = 0; i < 3; i++) {
        VectorMA(r.o, child->o[i], parent->a[i], r.o);
        VectorScale(parent->a[0], child->a[i][0], r.a[i]);
        VectorMA(r.a[i], child->a[i][1], parent->a[1], r.a[i]);
        VectorMA(r.a[i], child->a[i][2], parent->a[2], r.a[i]);
    }
    *out = r;
}

// a, as b sees it
static void VRR_Relative(const vrrPose_t *a, const vrrPose_t *b, vrrPose_t *out)
{
    vrrPose_t r;
    vec3_t    d;
    int       i, j;

    VectorSubtract(a->o, b->o, d);
    for (i = 0; i < 3; i++) {
        r.o[i] = DotProduct(d, b->a[i]);
        for (j = 0; j < 3; j++) {
            r.a[i][j] = DotProduct(a->a[i], b->a[j]);
        }
    }
    *out = r;
}

static void VRR_Point(const vrrPose_t *p, const vec3_t at, vec3_t out)
{
    vec3_t r;
    int    i;

    VectorCopy(p->o, r);
    for (i = 0; i < 3; i++) {
        VectorMA(r, at[i], p->a[i], r);
    }
    VectorCopy(r, out);
}

static void VRR_Lerp(const vrrPose_t *a, const vrrPose_t *b, float f, vrrPose_t *out)
{
    vrrPose_t r;
    float     d;
    int       i, k;

    for (k = 0; k < 3; k++) {
        r.o[k] = a->o[k] + (b->o[k] - a->o[k]) * f;
        for (i = 0; i < 3; i++) {
            r.a[i][k] = a->a[i][k] + (b->a[i][k] - a->a[i][k]) * f;
        }
    }
    if (VectorNormalize(r.a[0]) < 0.01f) {
        VectorCopy(b->a[0], r.a[0]); // (opposite ways: no middle)
    }
    d = DotProduct(r.a[1], r.a[0]);
    VectorMA(r.a[1], -d, r.a[0], r.a[1]);
    if (VectorNormalize(r.a[1]) < 0.01f) {
        *out = f < 0.5f ? *a : *b;
        return;
    }
    CrossProduct(r.a[0], r.a[1], r.a[2]);
    *out = r;
}

static void VRR_Identity(vrrPose_t *p)
{
    memset(p, 0, sizeof(*p));
    p->a[0][0] = p->a[1][1] = p->a[2][2] = 1;
}

static float VRR_Smooth(float f)
{
    f = f < 0 ? 0 : f > 1 ? 1 : f;
    return f * f * (3 - 2 * f);
}

// ---- the server, sounds, buzzes

static void VRR_Say(const char *what)
{
    cgi.SendClientCommand(va("vrmag %s", what));
    vrr.said = cgi.Milliseconds();
    if (vr_traceReload->integer) {
        cgi.Printf("VR reload: %s: %s\n", vrr.name, what);
    }
}

static qboolean VRR_Chambered(void)
{
    return vrrChambered->integer || (vrr.chamberedAt && cgi.Milliseconds() - vrr.chamberedAt < VRR_SETTLE) ? qtrue : qfalse;
}

static void VRR_Buzz(int hand, float amplitude, int ms)
{
    if (cgi.VR_Haptic) {
        cgi.VR_Haptic(hand, amplitude, ms);
    }
}

/*
=================
VRR_Sound

The game has its reloads as one sound each, and the short ones start with up to 0.4 s of nothing, which is no use to
a hand that is there now. So the piece wanted is cut out of the player's own file, once, into sound/vrhands.
=================
*/
static void VRR_Sound(const vrrSound_t *s)
{
    char        name[MAX_QPATH], base[MAX_QPATH];
    const char *play = s->file;
    sfxHandle_t h;

    if (!s->file) {
        return;
    }
    if (s->to > s->from) {
        COM_StripExtension(COM_SkipPath((char *)s->file), base, sizeof(base));
        Com_sprintf(name, sizeof(name), "sound/vrhands/%s_%d.wav", base, (int)(s->from * 1000));
        if (cgi.FS_ReadFile(name, NULL, qtrue) <= 0) {
            byte *data = NULL;
            long  size = cgi.FS_ReadFile(s->file, (void **)&data, qtrue);
            long  at = 12, rate = 0, block = 0, bits = 0, start = 0, len = 0;

            while (data && size > 44 && !memcmp(data, "RIFF", 4) && at + 8 <= size) {
                long n = data[at + 4] | data[at + 5] << 8 | data[at + 6] << 16 | (long)(data[at + 7] & 127) << 24;
                if (!memcmp(data + at, "fmt ", 4) && at + 24 <= size && data[at + 8] == 1) {
                    rate  = data[at + 12] | data[at + 13] << 8 | data[at + 14] << 16;
                    block = data[at + 20] | data[at + 21] << 8;
                    bits  = data[at + 22];
                } else if (!memcmp(data + at, "data", 4)) {
                    start = at + 8;
                    len   = Q_min(n, size - start);
                    break;
                }
                at += 8 + n + (n & 1);
            }
            if (start && rate > 0 && block > 0 && (bits == 8 || bits == 16)) {
                long a = (long)(s->from * rate) * block, b = Q_min((long)(s->to * rate) * block, len);

                if (a < b) {
                    long  out  = b - a, i;
                    byte *wave = (byte *)cgi.Malloc(44 + out);

                    memcpy(wave, "RIFF....WAVEfmt ", 16);
                    memset(wave + 16, 0, 28);
                    wave[16] = 16;
                    wave[20] = 1;
                    wave[22] = (byte)(block / (bits / 8));
                    for (i = 0; i < 4; i++) {
                        wave[4 + i]  = (byte)((36 + out) >> (8 * i));
                        wave[24 + i] = (byte)(rate >> (8 * i));
                        wave[28 + i] = (byte)((rate * block) >> (8 * i));
                        wave[40 + i] = (byte)(out >> (8 * i));
                    }
                    wave[32] = (byte)block;
                    wave[34] = (byte)bits;
                    memcpy(wave + 36, "data", 4);
                    memcpy(wave + 44, data + start + a, out);
                    // its ends to nothing over 4 ms, or it clicks
                    for (i = 0; i < out / block; i++) {
                        const long edge = rate / 250 + 1, near = Q_min(i, out / block - 1 - i);
                        long       c;

                        if (near >= edge) {
                            continue;
                        }
                        for (c = 0; c < block / (bits / 8); c++) {
                            byte *p = wave + 44 + i * block + c * (bits / 8);
                            if (bits == 8) {
                                *p = (byte)(128 + (*p - 128) * near / edge);
                            } else {
                                short v = (short)((short)(p[0] | p[1] << 8) * near / edge);
                                p[0]    = (byte)v;
                                p[1]    = (byte)(v >> 8);
                            }
                        }
                    }
                    cgi.FS_WriteFile(name, wave, 44 + out);
                    cgi.Free(wave);
                }
            }
            if (data) {
                cgi.FS_FreeFile(data);
            }
        }
        if (cgi.FS_ReadFile(name, NULL, qtrue) > 0) {
            play = name;
        }
    }
    h = cgi.S_RegisterSound(play, qfalse);
    if (h) {
        cgi.S_StartSound(NULL, cg.snap->ps.clientNum, CHAN_LOCAL, h, 1.0f, 160, 1.0f, 1200, 0);
    }
}

static void VRR_Click(const char *file, float volume)
{
    sfxHandle_t h = cgi.S_RegisterSound(file, qfalse);

    if (h) {
        cgi.S_StartSound(NULL, cg.snap->ps.clientNum, CHAN_LOCAL, h, volume, 160, 1.0f, 1200, 0);
    }
}

extern "C" void CG_VRReload_Init(void)
{
    memset(&vrr, 0, sizeof(vrr));
    memset(vrrLeft, 0, sizeof(vrrLeft));
    vrr.action      = -1;
    vr_manualReload = cgi.Cvar_Get("vr_manualReload", "1", CVAR_ARCHIVE);
    vr_traceReload  = cgi.Cvar_Get("vr_traceReload", "0", 0);
    vrrMode         = cgi.Cvar_Get("g_vrManualReload", "0", 0);
    vrrChambered    = cgi.Cvar_Get("g_vrChambered", "1", 0);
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

// one frame of one animation, and nothing the renderer keeps from another copy of the same thing
static qboolean VRR_SetFrame(refEntity_t *ent, const char *anim, float frame)
{
    int a = anim ? cgi.Anim_NumForName(ent->tiki, anim) : -1;

    if (a < 0) {
        return qfalse;
    }
    memset(ent->frameInfo, 0, sizeof(ent->frameInfo));
    ent->frameInfo[0].index  = a;
    ent->frameInfo[0].weight = 1;
    ent->frameInfo[0].time   = frame * cgi.Anim_Frametime(ent->tiki, a);
    ent->actionWeight        = 1;
    ent->entityNumber        = ENTITYNUM_NONE;
    return qtrue;
}

static void VRR_ShowOnly(refEntity_t *ent, const char *a, const char *b)
{
    int i, s;

    for (i = 0; i < MAX_MODEL_SURFACES; i++) {
        ent->surfaces[i] |= MDL_SURFACE_NODRAW;
    }
    for (i = 0; i < 2; i++) {
        const char *name = i ? b : a;
        s                = name ? cgi.Surface_NameToNum(ent->tiki, name) : -1;
        if (s >= 0) {
            ent->surfaces[s] &= ~MDL_SURFACE_NODRAW;
        }
    }
}

static void VRR_Place(const refEntity_t *model)
{
    refEntity_t       rest     = *model;
    const char *const names[2] = {vrr.gun->mag, NULL};

    vrr.tiki   = model->tiki;
    vrr.placed = qtrue;
    VectorClear(vrr.mag);
    VRR_SetFrame(&rest, "idle", 0);
    if (vrr.gun->kind == VRR_MAG && !VRR_Centre(&rest, names, 0, vrr.mag)) {
        vrr.placed = qfalse; // (a mod's mesh with no magazine of its own: the game reloads it)
    }
    if (vrr.gun->anim && cgi.Anim_NumForName(model->tiki, vrr.gun->anim) < 0) {
        vrr.placed = qfalse;
    }
    if (vr_traceReload->integer) {
        cgi.Printf(
            "VR reload: %s%s: magazine %.1f %.1f %.1f\n", vrr.name, vrr.placed ? "" : " (not by hand)", vrr.mag[0],
            vrr.mag[1], vrr.mag[2]
        );
    }
}

// where the bolt's handle, the slide or the pump is, so far open
static void VRR_Handle(float open, vec3_t out)
{
    const vrrGun_t *g    = vrr.gun;
    const float     lift = g->up != g->shut ? 0.12f : 0.0f;
    int             k;

    for (k = 0; k < 3; k++) {
        out[k] = open < lift ? g->handle[0][k] + (g->handle[1][k] - g->handle[0][k]) * open / lift
                             : g->handle[1][k] + (g->handle[2][k] - g->handle[1][k]) * (open - lift) / (1 - lift);
        out[k] *= VRR_CM;
    }
}

static float VRR_OpenFrame(float open)
{
    const vrrGun_t *g    = vrr.gun;
    const float     lift = g->up != g->shut ? 0.12f : 0.0f;

    return open < lift ? g->shut + (g->up - g->shut) * open / lift : g->start + (g->back - g->start) * (open - lift) / (1 - lift);
}

/*
=================
VRR_ArmsPose

The arms in one frame of their animations: where a hand's bone is, to the gun they hold in it
=================
*/
static qboolean VRR_ArmsPose(const refEntity_t *arms, const char *anim, float frame, int hand, vrrPose_t *bone, vrrPose_t *left)
{
    refEntity_t   e = *arms;
    orientation_t t;
    vrrPose_t     gun, p;
    int           gunTag, tag;

    if (!VRR_SetFrame(&e, anim, frame)) {
        return qfalse;
    }
    gunTag = cgi.Tag_NumForName(e.tiki, "tag_weapon_right");
    tag    = cgi.Tag_NumForName(e.tiki, hand ? "Bip01 R Hand" : "Bip01 L Hand");
    if (gunTag < 0 || tag < 0) {
        return qfalse;
    }
    t = cgi.TIKI_Orientation(&e, gunTag);
    VectorCopy(t.origin, gun.o);
    AxisCopy(t.axis, gun.a);
    t = cgi.TIKI_Orientation(&e, tag);
    VectorCopy(t.origin, p.o);
    AxisCopy(t.axis, p.a);
    VRR_Relative(&p, &gun, bone);
    if (left && (tag = cgi.Tag_NumForName(e.tiki, "tag_weapon_left")) >= 0) {
        t = cgi.TIKI_Orientation(&e, tag);
        VectorCopy(t.origin, p.o);
        AxisCopy(t.axis, p.a);
        VRR_Relative(&p, &gun, left);
    }
    return qtrue;
}

// how the arms hold this gun at rest
static const char *VRR_IdleAnim(const refEntity_t *arms)
{
    static char name[MAX_QPATH];

    // (some have several, and the plain name is any of them: the first, or the hand would jump about)
    Com_sprintf(name, sizeof(name), "%s_idle1", CG_GetVMAnimPrefix());
    if (cgi.Anim_NumForName(arms->tiki, name) < 0) {
        Com_sprintf(name, sizeof(name), "%s_idle", CG_GetVMAnimPrefix());
        if (cgi.Anim_NumForName(arms->tiki, name) < 0) {
            Q_strncpyz(name, "unarmed_idle", sizeof(name));
        }
    }
    return name;
}

// a controller in the world: its palm, ahead, right and down (the way the guns lie)
static qboolean VRR_Controller(int hand, vrrPose_t *out)
{
    vec3_t offset, angles, bodyAngles, bodyAxis[3];
    float  baseYaw = 0;
    int    i;

    if (!cgi.VR_GetHandPose || !cgi.VR_GetHandPose(hand, offset, angles, &baseYaw)) {
        return qfalse;
    }
    VectorSet(bodyAngles, 0, cg.refdefViewAngles[YAW] - baseYaw, 0);
    AnglesToAxis(bodyAngles, bodyAxis);
    VectorCopy(cg.refdef.vieworg, out->o);
    for (i = 0; i < 3; i++) {
        VectorMA(out->o, offset[i], bodyAxis[i], out->o);
    }
    angles[YAW] = AngleNormalize360(angles[YAW] + cg.refdefViewAngles[YAW]);
    AnglesToAxis(angles, out->a);
    VectorNegate(out->a[1], out->a[1]);
    VectorNegate(out->a[2], out->a[2]);
    return qtrue;
}

// ---- what a hand takes from his chest

static qboolean VRR_MakeItem(const refEntity_t *arms, int hand)
{
    const vrrGun_t *g     = vrr.gun;
    refEntity_t    *e     = &vrr.itemEnt;
    const char     *names[2] = {g->mag, NULL};
    vec3_t          centre, pinch;
    int             k;

    *e              = vrr.template_;
    e->bone_tag     = NULL;
    e->bone_quat    = NULL;
    e->goreDraw     = NULL;
    e->goreMode     = 0;
    e->goreBones    = NULL;
    e->entityNumber = ENTITYNUM_NONE;
    VRR_Identity(&vrr.itemSeat);

    switch (g->kind) {
    case VRR_MAG:
        VRR_SetFrame(e, "idle", 0);
        VRR_ShowOnly(e, g->mag, NULL);
        VectorCopy(vrr.mag, vrr.itemCentre);
        return VRR_ArmsPose(arms, g->hand, g->handFrame, 0, &vrr.handSeat, NULL);
    case VRR_CLIP:
        if (!VRR_SetFrame(e, "reload", 20)) {
            return qfalse;
        }
        VRR_ShowOnly(e, g->mag, NULL);
        vrr.itemSeat.o[2] = 2.5f * VRR_CM;
        break;
    case VRR_BOLT:
        // the Kar98's, for all three: the rifles with scopes have none in their own models
        e->hModel = cgi.R_RegisterModel("models/weapons/kar98.tik");
        e->tiki   = e->hModel ? cgi.R_Model_GetHandle(e->hModel) : NULL;
        if (!e->tiki) {
            return qfalse;
        }
        memset(e->surfaces, 0, sizeof(e->surfaces));
        if (!VRR_SetFrame(e, "reload", 50)) {
            return qfalse;
        }
        VRR_ShowOnly(e, "material7", "material8");
        names[0] = "material7";
        names[1] = "material8";
        if (!Q_stricmp(g->name, "Springfield '03 Sniper")) {
            vrr.itemSeat.o[0] = 1.0f * VRR_CM;
        }
        break;
    case VRR_PUMP:
        e->hModel = cgi.R_RegisterModel("models/ammo/shotgunshell.tik");
        e->tiki   = e->hModel ? cgi.R_Model_GetHandle(e->hModel) : NULL;
        if (!e->tiki) {
            return qfalse;
        }
        memset(e->surfaces, 0, sizeof(e->surfaces));
        e->scale = 1;
        if (!VRR_SetFrame(e, "idle", 0)) {
            return qfalse;
        }
        // nose first and a little up, into the way in under the receiver
        VectorSet(vrr.itemSeat.a[0], -0.342f, 0, -0.94f);
        VectorSet(vrr.itemSeat.a[1], 0, 1, 0);
        VectorSet(vrr.itemSeat.a[2], 0.94f, 0, -0.342f);
        break;
    }

    if (!VRR_Centre(e, g->kind == VRR_PUMP ? NULL : names, -1, centre)) {
        return qfalse;
    }
    if (g->kind == VRR_PUMP) {
        const vec3_t at = {13.0f * VRR_CM, -2.2f * VRR_CM, -0.3f * VRR_CM};

        VRR_Point(&vrr.itemSeat, centre, pinch);
        VectorSubtract(at, pinch, vrr.itemSeat.o);
    }
    VRR_Point(&vrr.itemSeat, centre, vrr.itemCentre);
    // by its rear end, between thumb and fingers
    VectorCopy(vrr.itemCentre, pinch);
    if (g->kind == VRR_PUMP) {
        pinch[0] -= 1.5f * VRR_CM;
        pinch[2] += 1.2f * VRR_CM;
    } else {
        pinch[0] -= 3.5f * VRR_CM;
        pinch[2] -= 1.2f * VRR_CM;
    }
    VRR_Identity(&vrr.handSeat);
    if (hand) {
        vrr.handSeat.a[1][1] = vrr.handSeat.a[2][2] = -1;
    }
    VectorCopy(pinch, vrr.handSeat.o);
    for (k = 0; k < 3; k++) {
        VectorMA(vrr.handSeat.o, -vrrPinch[hand][k] * VRR_CM, vrr.handSeat.a[k], vrr.handSeat.o);
    }
    return qtrue;
}

// out of the gun and to the floor
static void VRR_Drop(const refEntity_t *ent, const vrrPose_t *at, const vec3_t way)
{
    vrrDrop_t *d = &vrr.drop[0];
    trace_t    tr;
    vec3_t     end;
    int        i;

    for (i = 1; i < (int)ARRAY_LEN(vrr.drop); i++) {
        if (d->active && (!vrr.drop[i].active || vrr.drop[i].until < d->until)) {
            d = &vrr.drop[i];
        }
    }
    d->active = qtrue;
    d->ent    = *ent;
    d->until  = cgi.Milliseconds() + 6000;
    VectorCopy(at->o, d->ent.origin);
    AxisCopy(at->a, d->ent.axis);
    VectorScale(way, 70, d->velocity);
    VectorAdd(d->velocity, cg.predicted_player_state.velocity, d->velocity);
    VectorCopy(at->o, end);
    end[2] -= 512;
    CG_Trace(&tr, at->o, vec3_origin, vec3_origin, end, cg.snap->ps.clientNum, MASK_SOLID, qfalse, qfalse, "vr magazine");
    d->floor = tr.endpos[2] + 1.0f;
}

static void VRR_Close(void)
{
    vrr.left->back = qfalse;
    VRR_Sound(&vrr.gun->close);
    if (vrr.action >= 0 || vrr.gun->kind == VRR_PUMP) {
        VRR_Buzz(vrr.action > 0 ? 1 : 0, 0.5f, 35);
    }
    if (!VRR_Chambered() && cg.snap->ps.stats[STAT_CLIPAMMO] > 0) {
        VRR_Say("chamber");
        vrr.chamberedAt = cgi.Milliseconds();
    }
}

static void VRR_Back(int hand)
{
    vrr.left->back = qtrue;
    VRR_Sound(&vrr.gun->pull);
    VRR_Buzz(hand, 0.6f, 40);
    if (vrr.left->spent) {
        vrr.left->spent = qfalse;
        vrr.ejectShell  = qtrue;
    }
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
    vrrPose_t   hand;
    int         i, mode, now = cgi.Milliseconds();

    if (!vr_manualReload || !cg.snap) {
        return;
    }
    if (cg.snap->ps.activeItems[1] >= 0) {
        name = CG_ConfigString(CS_WEAPONS + cg.snap->ps.activeItems[1]);
    }
    if (Q_stricmp(name, vrr.name)) {
        Q_strncpyz(vrr.name, name, sizeof(vrr.name));
        vrr.gun  = NULL;
        vrr.left = NULL;
        vrr.tiki = NULL;
        for (i = 0; i < VRR_NUM; i++) {
            if (!Q_stricmp(name, vrrGuns[i].name)) {
                vrr.gun  = &vrrGuns[i];
                vrr.left = &vrrLeft[i];
            }
        }
        vrr.said = vrr.chamberedAt = vrr.seatedAt = 0;
        vrr.item = vrr.pumpHeld = vrr.opened = vrr.ejectShell = qfalse;
        vrr.action       = -1;
        vrr.wasChambered = qfalse;
    }

    if (VRR_Controller(0, &hand)) {
        vrr.handSeen = now;
    }
    vrr.on = vrr.gun && vrr.tiki && vrr.placed && vr_manualReload->integer && cgi.VR_ReloadHands
                  && cgs.gametype == GT_SINGLE_PLAYER && vrr.handSeen && now - vrr.handSeen < VRR_LOST
                  && cg.snap->ps.stats[STAT_HEALTH] > 0
                  && !(cg.snap->ps.pm_flags & (PMF_CAMERA_VIEW | PMF_TURRET | PMF_INTERMISSION))
               ? qtrue : qfalse;
    if (!vrr.on) {
        vrr.item     = qfalse;
        vrr.seatedAt = 0;
        vrr.action   = -1;
        if (vrr.left && vrr.tiki) {
            memset(vrr.left, 0, sizeof(*vrr.left)); // (the game has it from here)
        }
    }
    mode = !vrr.on ? 0 : vrr.gun->kind == VRR_BOLT || vrr.gun->kind == VRR_PUMP ? 2 : 1;
    if (vrrMode->integer != mode) {
        cgi.Cvar_Set("g_vrManualReload", va("%d", mode));
    }
}

// How far what he holds is from its place in the gun, along the gun's axes. Its middle with the wrist as he has it, or
// the palm from where the palm would be with it in: whichever is nearer. So the angle of his wrist can't make it miss
static void VRR_ItemOff(int hand, const vrrPose_t *control, const vrrPose_t *gun, vec3_t out)
{
    vrrPose_t c, centre;
    vec3_t    v, w, palm, byPalm;
    int       i;

    c = *control;
    if (hand) {
        VectorNegate(c.a[1], c.a[1]);
        VectorNegate(c.a[2], c.a[2]);
    }
    VRR_Identity(&centre);
    VectorCopy(vrr.itemCentre, centre.o);
    VRR_Relative(&centre, &vrr.handSeat, &centre);
    for (i = 0; i < 3; i++) {
        palm[i] = vrrPalm[i] * VRR_CM;
        v[i]    = centre.o[i] - palm[i] * (hand && i == 2 ? -1 : 1);
    }
    VRR_Point(&c, v, w);
    VectorSubtract(w, gun->o, w);
    VRR_Point(&vrr.handSeat, palm, palm);
    VectorSubtract(control->o, gun->o, v);
    for (i = 0; i < 3; i++) {
        out[i]    = DotProduct(w, gun->a[i]) - vrr.itemCentre[i];
        byPalm[i] = DotProduct(v, gun->a[i]) - palm[i];
    }
    if (VectorLength(byPalm) < VectorLength(out)) {
        VectorCopy(byPalm, out);
    }
}

/*
=================
VRR_Work

What his hands do to the gun
=================
*/
static void VRR_Work(const refEntity_t *arms, const vrrPose_t *gun, const vrHands_t *hands, const vrrPose_t *control, const qboolean *seen)
{
    const vrrGun_t *g    = vrr.gun;
    vrrLeft_t      *left = vrr.left;
    const int       now  = cgi.Milliseconds();
    const float     dt   = Q_min(now - vrr.lastTime, 100);
    const int       clip = cg.snap->ps.stats[STAT_CLIPAMMO], most = cg.snap->ps.stats[STAT_MAXCLIPAMMO];
    const int       w    = hands->gunInOff ? 1 : 0; // the hand that has nothing else to do
    const qboolean  settled = now - vrr.said > VRR_SETTLE ? qtrue : qfalse;
    qboolean        chambered = VRR_Chambered(), need, nearIt = qfalse;
    qboolean        gripped[2], pulled[2];
    vec3_t          at, palm[2];
    vrrPose_t       rel;
    float           target, step = dt / 90.0f;
    int             i;

    for (i = 0; i < 2; i++) {
        gripped[i]     = hands->grip[i] && !vrr.grip[i] && seen[i] ? qtrue : qfalse;
        pulled[i]      = hands->trigger[i] && !vrr.trigger[i] && seen[i] ? qtrue : qfalse;
        vrr.grip[i]    = hands->grip[i];
        vrr.trigger[i] = hands->trigger[i];
        VRR_Relative(&control[i], gun, &rel);
        VectorCopy(rel.o, palm[i]);
    }

    if (vrr.wasChambered && !chambered && (g->kind == VRR_BOLT || g->kind == VRR_PUMP)) {
        left->spent = qtrue; // a shot
    }
    vrr.wasChambered = chambered;
    if (left->magOut && settled && clip > 1) {
        left->magOut = qfalse; // (filled some other way: a level's script, a cheat)
    }
    if (settled && clip <= 0 && g->locks && (g->kind == VRR_CLIP || (g->kind == VRR_MAG && !chambered)) && !left->back) {
        left->back = qtrue; // shot dry, and it stays open
        left->open = 1;
    }
    if (g->kind == VRR_CLIP && left->back && clip > 0 && settled) {
        left->back = qfalse;
    }

    // A or X: the magazine
    if (hands->ejects && !vrr.seatedAt && !vrr.item) {
        if (g->kind == VRR_MAG && !left->magOut) {
            left->magOut = qtrue;
            VRR_Sound(&g->out);
            VRR_Buzz(1, 0.4f, 30);
            if (VRR_MakeItem(arms, 0)) {
                vec3_t way;
                VRR_Point(gun, g->way, way);
                VectorSubtract(way, gun->o, way);
                VRR_Compose(&vrr.itemSeat, gun, &rel);
                VRR_Drop(&vrr.itemEnt, &rel, way);
            }
            if (clip > 0) {
                VRR_Say("out");
            }
        } else if (g->kind == VRR_CLIP && clip > 0 && settled) {
            VRR_Sound(&g->out);
            VRR_Buzz(1, 0.4f, 30);
            if (VRR_MakeItem(arms, 0)) {
                vec3_t way;
                VRR_Point(gun, g->way, way);
                VectorSubtract(way, gun->o, way);
                VectorScale(way, 1.5f, way);
                VRR_Compose(&vrr.itemSeat, gun, &rel);
                VRR_Drop(&vrr.itemEnt, &rel, way);
            }
            VRR_Say("clip");
            left->back = qtrue; // and it's open
            left->open = 1;
        }
    }

    // from his chest: a ball 34 cm around it
    need = left->magOut || clip <= 0 ? qtrue : qfalse;
    if (!vrr.item && !vrr.seatedAt && gripped[w] && vrr.action != w && cg.snap->ps.stats[STAT_AMMO] > 0
        && (need || w == 1 || !hands->steady)
        && (g->kind == VRR_MAG ? left->magOut : settled && (g->kind == VRR_CLIP ? clip <= 0 : clip < most))) {
        const vec3_t chest = {4, 0, -26};

        if (Distance(hands->body[w], chest) < 18 && VRR_MakeItem(arms, w)) {
            VRR_Relative(&vrr.itemSeat, &vrr.handSeat, &vrr.itemInHand);
            vrr.item      = qtrue;
            vrr.itemHand  = w;
            vrr.itemSince = now;
            VRR_Click("sound/weapons/foley/AmmoPUPistol1.wav", 0.7f);
            VRR_Buzz(w, 0.35f, 30);
        }
    }
    if (vrr.item && !vrr.seatedAt) {
        if (!hands->grip[vrr.itemHand] || vrr.itemHand != w) {
            vrr.item = qfalse; // let go of: it's back on his chest
        } else if (seen[vrr.itemHand]) {
            vec3_t d;
            float  along, off;

            // where it is in the hand he has, not where it's drawn
            VRR_ItemOff(vrr.itemHand, &control[vrr.itemHand], gun, at);
            along = DotProduct(at, g->way);
            VectorMA(at, -along, g->way, d);
            off    = VectorLength(d);
            nearIt = VectorLength(at) < 14 ? qtrue : qfalse;
            if (now - vrr.itemSince > 200
                && (VectorLength(at) < VRR_INSERT || (along > -2.5f && along < 3.5f && off < 5.5f))) {
                vrr.seatedAt = now;
                VRR_Sound(&g->in);
                VRR_Buzz(vrr.itemHand, 0.6f, 45);
            }
        }
    }
    if (vrr.seatedAt && now - vrr.seatedAt > VRR_SEATING) {
        vrr.seatedAt = 0;
        vrr.item     = qfalse;
        VRR_Say(g->kind == VRR_BOLT ? "in 5" : g->kind == VRR_PUMP ? "in 1" : "in");
        left->magOut = qfalse;
        if (g->kind == VRR_CLIP) {
            VRR_Say("chamber"); // it shuts itself on the new clip
            vrr.chamberedAt = now;
            left->back      = qfalse;
            VRR_Sound(&g->close);
        } else if (g->kind == VRR_BOLT && !chambered && !left->back) {
            left->back = qtrue; // open since it went in: his to shut
            left->open = 1;
        }
    }

    if (g->kind == VRR_PUMP) {
        // the hand is on the pump and the pump is where the hand is
        const float travel = 8.0f * VRR_CM;
        qboolean    onIt   = hands->steady || hands->gunInOff ? qtrue : qfalse;

        if (vrr.item && !vrr.itemHand) {
            onIt = qfalse;
        } else if (!onIt && hands->trigger[0]) {
            VRR_Handle(left->open, at);
            onIt = vrr.pumpHeld || (pulled[0] && Distance(palm[0], at) < VRR_HANDLE * 1.3f) ? qtrue : qfalse;
        }
        if (onIt && seen[0]) {
            if (!vrr.pumpHeld || palm[0][0] > vrr.pumpFrom || (chambered && !hands->trigger[0] && !left->back)) {
                vrr.pumpFrom = palm[0][0];
            }
            left->open = Q_min((vrr.pumpFrom - palm[0][0]) / travel, 1.0f);
            if (left->open > 0.85f && !left->back) {
                VRR_Back(0);
            } else if (left->back && left->open < 0.3f) {
                VRR_Close();
            }
        } else {
            if (left->back) {
                VRR_Close();
            }
            left->open = Q_max(left->open - step, 0.0f);
        }
        vrr.pumpHeld = onIt;
        return;
    }

    // the bolt, or the slide
    if (vrr.action < 0 && g->kind != VRR_CLIP && pulled[w] && !(vrr.item && vrr.itemHand == w)) {
        VRR_Handle(left->open, at);
        if (Distance(palm[w], at) < VRR_HANDLE) {
            vrr.action      = w;
            vrr.grabbedAt   = palm[w][0];
            vrr.grabbedOpen = left->open;
            VRR_Buzz(w, 0.25f, 20);
        }
    }
    if (vrr.action >= 0) {
        const float travel = (g->handle[0][0] - g->handle[2][0]) * 1.1f * VRR_CM;

        if (vrr.action != w || !hands->trigger[vrr.action] || !seen[vrr.action]) {
            if (left->back && clip <= 0 && g->locks) {
                left->open = 1; // nothing to shut it on: it stays open for the clip
            } else if (left->back) {
                VRR_Close();
            }
            vrr.action = -1;
        } else {
            left->open = vrr.grabbedOpen + (vrr.grabbedAt - palm[vrr.action][0]) / travel;
            left->open = left->open < 0 ? 0 : left->open > 1 ? 1 : left->open;
            if (left->open > 0.9f && !left->back) {
                VRR_Back(vrr.action);
            } else if (left->back && left->open < 0.12f) {
                VRR_Close();
            }
        }
        return;
    }
    // no hand on it: back where it was, or open for the clip that's on its way
    target = left->back || (g->kind == VRR_BOLT && (nearIt || vrr.seatedAt)) ? 1.0f : 0.0f;
    if (g->kind == VRR_BOLT && target && !left->back && !vrr.opened) {
        VRR_Sound(&g->pull);
        vrr.opened = qtrue;
        if (left->spent) {
            left->spent    = qfalse;
            vrr.ejectShell = qtrue;
        }
    } else if (vrr.opened && (!target || left->back)) {
        if (!left->back) {
            VRR_Sound(&g->close);
        }
        vrr.opened = qfalse;
    }
    left->open = target > left->open ? Q_min(left->open + step, target) : Q_max(left->open - step, target);
}

/*
=================
CG_VRReload_Hands

The view model is at the weapon hand's controller (or, when that hand has let go, where the other holds the gun).
Its grip goes to the palm, then the hands do what they do, then each finds its place.
=================
*/
extern "C" void CG_VRReload_Hands(refEntity_t *arms, const char *offHand)
{
    static char idle[MAX_QPATH];
    vrrPose_t   gun, control[2], free_[2], rel, grip, p;
    vrHands_t   hands;
    qboolean    seen[2], have;
    vec3_t      point;
    int         i, k, tag, mode = 0, now = cgi.Milliseconds();

    vrr.hand[0].active = vrr.hand[1].active = qfalse;
    tag = cgi.Tag_NumForName(arms->tiki, "tag_weapon_right");
    if (tag < 0 || CG_XRay_Active()) {
        return;
    }
    Q_strncpyz(idle, VRR_IdleAnim(arms), sizeof(idle));

    // the arms as they are: the gun's place in the world
    {
        orientation_t t = cgi.TIKI_Orientation(arms, tag);
        vrrPose_t     m;

        VectorCopy(t.origin, p.o);
        AxisCopy(t.axis, p.a);
        VectorCopy(arms->origin, m.o);
        AxisCopy(arms->axis, m.a);
        VRR_Compose(&p, &m, &gun);
    }
    // its grip in the middle of the palm, not its model's origin
    if (VRR_ArmsPose(arms, idle, 0, 1, &grip, NULL)) {
        VectorScale(vrrPalm, VRR_CM, point);
        VRR_Point(&grip, point, point); // the palm, in the gun
        for (i = 0; i < 3; i++) {
            VectorMA(arms->origin, -point[i], gun.a[i], arms->origin);
            VectorMA(gun.o, -point[i], gun.a[i], gun.o);
        }
        VectorCopy(arms->origin, arms->oldorigin);
    } else {
        VRR_Identity(&grip);
        VectorClear(point);
    }

    for (i = 0; i < 2; i++) {
        seen[i] = VRR_Controller(i, &control[i]);
        if (!seen[i]) {
            control[i] = gun;
        }
    }
    // the hands' bones, when they hold nothing
    if (seen[0]) {
        free_[0] = control[0];
        for (k = 0; k < 3; k++) {
            VectorMA(free_[0].o, -vrrPalm[k] * VRR_CM, free_[0].a[k], free_[0].o);
        }
    } else {
        free_[0] = gun;
    }
    rel = grip;
    VectorSubtract(rel.o, point, rel.o);
    VRR_Compose(&rel, &control[1], &free_[1]);

    memset(&hands, 0, sizeof(hands));
    if (vrr.on) {
        mode = VRHANDS_ON;
        if (vrr.item || vrr.seatedAt) {
            mode |= vrr.itemHand ? VRHANDS_ACTION : VRHANDS_ITEM;
        }
        if (vrr.gun->kind != VRR_MAG) {
            mode |= VRHANDS_GIVE;
        }
        if (vrr.action >= 0) {
            mode |= VRHANDS_ACTION;
        }
    }
    have         = cgi.VR_ReloadHands && cgi.VR_ReloadHands(mode, &hands) ? qtrue : qfalse;
    vrr.gunInOff = hands.gunInOff;
    if (vrr.on && have) {
        VRR_Work(arms, &gun, &hands, control, seen);
    }
    vrr.lastTime = now;

    for (i = 0; i < 2; i++) {
        vrrHand_t *h    = &vrr.hand[i];
        int        hold = HOLD_FREE;
        vrrPose_t  to   = free_[i];

        h->active = (i ? hands.gunInOff : offHand != NULL && seen[0]) ? qtrue : qfalse;
        h->anim   = idle;
        h->frame  = 0;
        h->surf   = i ? "triggerhand" : offHand;

        if (vrr.on && vrr.item && vrr.itemHand == i) {
            // the hand as it is on the thing where it goes in, and the whole of it moved to where his hand is
            vrrPose_t seat;
            vec3_t    d, way;
            float     along;

            if (vrr.gun->hand && !i) {
                h->anim  = vrr.gun->hand;
                h->frame = vrr.gun->handFrame;
                h->surf  = "lefthand";
            } else {
                h->anim  = vrrPinchAnim[i];
                h->frame = vrrPinchFrame[i];
                h->surf  = vrrPinchSurf[i];
            }
            VRR_Compose(&vrr.handSeat, &gun, &seat);
            if (vrr.seatedAt) {
                hold = HOLD_SEAT;
                to   = seat;
            } else {
                hold = HOLD_ITEM;
                if (i) {
                    // (a pinching right hand lies along the controller)
                    to = control[1];
                    VectorNegate(to.a[1], to.a[1]);
                    VectorNegate(to.a[2], to.a[2]);
                    for (k = 0; k < 3; k++) {
                        VectorMA(to.o, -vrrPalm[k] * VRR_CM, to.a[k], to.o);
                    }
                }
                VRR_ItemOff(i, &control[i], &gun, d);
                VectorClear(way);
                for (k = 0; k < 3; k++) {
                    VectorMA(way, vrr.gun->way[k], gun.a[k], way);
                }
                along = Q_max(DotProduct(d, vrr.gun->way), 0.0f);
                VectorMA(seat.o, along, way, seat.o);
                VRR_Lerp(&to, &seat, VRR_Smooth((VRR_NEAR - VectorLength(d)) / (VRR_NEAR - VRR_INSERT)), &to);
            }
        } else if (vrr.on && vrr.action == i) {
            hold     = HOLD_HANDLE;
            h->anim  = vrrPinchAnim[i];
            h->frame = vrrPinchFrame[i];
            h->surf  = vrrPinchSurf[i];
            VRR_Identity(&p);
            if (i) {
                p.a[1][1] = p.a[2][2] = -1;
            }
            if (i && vrr.gun->kind == VRR_BOLT && vrr.left->open < 0.12f) {
                // a shut bolt's knob is down by the stock: the hand comes to it from the side, and turns up with it
                const float roll = DEG2RAD(45) * (1 - vrr.left->open / 0.12f);

                VectorSet(p.a[1], 0, -cosf(roll), sinf(roll));
                VectorSet(p.a[2], 0, -sinf(roll), -cosf(roll));
            }
            VRR_Handle(vrr.left->open, p.o);
            for (k = 0; k < 3; k++) {
                VectorMA(p.o, -vrrPinch[i][k] * VRR_CM, p.a[k], p.o);
            }
            VRR_Compose(&p, &gun, &to);
        } else if (!i && have && (hands.steady || hands.gunInOff || (vrr.on && vrr.gun->kind == VRR_PUMP && vrr.pumpHeld))
                   && VRR_ArmsPose(arms, idle, 0, 0, &p, NULL) && fabs(p.o[1]) < 9 && fabs(p.o[2]) < 9) {
            // (with a pistol the game's left hand hangs far off: then it's where his is)
            hold = HOLD_GUN;
            if (vrr.gun) {
                p.o[2] -= vrr.gun->raise * VRR_CM;
            }
            if (vrr.on && vrr.gun->kind == VRR_PUMP) {
                p.o[0] -= (vrr.gun->handle[0][0] - vrr.gun->handle[2][0]) * vrr.left->open * VRR_CM;
            }
            VRR_Compose(&p, &gun, &to);
        }

        // from one hold to the next without a jump
        if (!h->active) {
            if (i) {
                VRR_Compose(&grip, &gun, &to); // (in the view model, on the gun)
            }
            hold = HOLD_GUN;
        }
        if (hold != h->hold) {
            h->since  = now;
            h->hold   = hold;
            VRR_Relative(&h->at, &free_[i], &h->was);
            h->wasSet = Distance(h->at.o, free_[i].o) < 40 ? qtrue : qfalse;
        }
        if (h->active && h->wasSet && now - h->since < VRR_BLEND) {
            vrrPose_t from;
            VRR_Compose(&h->was, &free_[i], &from);
            VRR_Lerp(&from, &to, VRR_Smooth((float)(now - h->since) / VRR_BLEND), &to);
        }
        h->at = to;
    }

    if (vrr.hand[1].active) {
        // the right hand isn't on the gun: the view model only carries it
        i = cgi.Surface_NameToNum(arms->tiki, "triggerhand");
        if (i >= 0) {
            arms->surfaces[i] |= MDL_SURFACE_NODRAW;
        }
    }
}

static struct {
    vec3_t   o, a[3];
    dtiki_t *tiki;
    int      time;
} vrrGunPose;

// the held gun as it was drawn last (its model's space in the world), for its scope (cg_vrscope.cpp)
extern "C" qboolean CG_VRReload_GunPose(vec3_t o, vec3_t a[3], dtiki_t **tiki)
{
    if (!vrrGunPose.time || !vrrGunPose.tiki || cg.time - vrrGunPose.time > 100 || cg.time < vrrGunPose.time) {
        return qfalse;
    }
    VectorCopy(vrrGunPose.o, o);
    AxisCopy(vrrGunPose.a, a);
    *tiki = vrrGunPose.tiki;
    return qtrue;
}

/*
=================
CG_VRReload_Muzzle

The muzzle of the gun as it is drawn in his hands this frame, and the way its barrel points, handed
to the game to fire from (vr_openxr.c VR_SetMuzzle; fgame weapon.cpp GetMuzzlePosition), so a round
leaves the barrel he sees and lands where it and its sights point. arms: the view model, placed.
=================
*/
extern "C" void CG_VRReload_Muzzle(const refEntity_t *arms)
{
    static cvar_t *vr_muzzleAim;
    orientation_t  t, b;
    refEntity_t    gun;
    vec3_t         gunO, gunA[3], org, dir;
    int            num, tag, btag, i, k;

    if (!vr_muzzleAim) {
        vr_muzzleAim = cgi.Cvar_Get("vr_muzzleAim", "1", CVAR_ARCHIVE);
    }
    if (!vr_muzzleAim->integer || !cgi.VR_SetMuzzle || !arms || !arms->tiki || CG_XRay_Active()) {
        return;
    }
    num = CG_PlayerBody_Rifle();
    if (num == ENTITYNUM_NONE || num < 0 || num >= MAX_GENTITIES) {
        return;
    }
    tag = cgi.Tag_NumForName(arms->tiki, "tag_weapon_right");
    memset(&gun, 0, sizeof(gun));
    gun.hModel = cgs.model_draw[cg_entities[num].currentState.modelindex];
    gun.tiki   = gun.hModel ? cgi.R_Model_GetHandle(gun.hModel) : NULL;
    if (tag < 0 || !gun.tiki || (btag = cgi.Tag_NumForName(gun.tiki, "tag_barrel")) < 0) {
        return;
    }
    // the gun where the arms hold it
    t = cgi.TIKI_Orientation((refEntity_t *)arms, tag);
    VectorCopy(arms->origin, gunO);
    for (k = 0; k < 3; k++) {
        VectorMA(gunO, t.origin[k], arms->axis[k], gunO);
    }
    for (i = 0; i < 3; i++) {
        VectorClear(gunA[i]);
        for (k = 0; k < 3; k++) {
            VectorMA(gunA[i], t.axis[i][k], arms->axis[k], gunA[i]);
        }
    }
    // its barrel, in its first frame (the muzzle doesn't move on the gun)
    gun.scale                = 1;
    gun.actionWeight         = 1;
    gun.frameInfo[0].index   = 0;
    gun.frameInfo[0].weight  = 1;
    gun.entityNumber         = ENTITYNUM_NONE;
    AxisClear(gun.axis);
    b = cgi.TIKI_Orientation(&gun, btag);
    VectorCopy(gunO, org);
    VectorClear(dir);
    for (k = 0; k < 3; k++) {
        VectorMA(org, b.origin[k], gunA[k], org);
        VectorMA(dir, b.axis[0][k], gunA[k], dir);
    }
    if (VectorNormalize(dir) < 0.5f) {
        return;
    }
    // (a barrel tag turned the wrong way round: the gun points the way the arms hold it)
    if (DotProduct(dir, gunA[0]) < 0) {
        VectorNegate(dir, dir);
    }
    // the gun as drawn, for its scope's picture (cg_vrscope.cpp)
    VectorCopy(gunO, vrrGunPose.o);
    AxisCopy(gunA, vrrGunPose.a);
    vrrGunPose.tiki = gun.tiki;
    vrrGunPose.time = cg.time ? cg.time : 1;
    if (cgi.Cvar_Get("vr_muzzleDebug", "0", 0)->integer) {
        static int last;
        if (cg.time - last > 1000 || cg.time < last) {
            last = cg.time;
            cgi.Printf("VR muzzle: %.1f %.1f %.1f dir %.3f %.3f %.3f (gun %.3f %.3f %.3f)\n", org[0], org[1], org[2], dir[0], dir[1], dir[2],
                       gunA[0][0], gunA[0][1], gunA[0][2]);
        }
    }
    cgi.VR_SetMuzzle(org, dir);
}

/*
=================
CG_VRReload_Wrist

Where hand i (0 left, 1 right) has its wrist bone in the world this frame, for the body's
arms to reach (cg_playerbody.cpp CG_PlayerBody_AddVR): the hand's own place when it is free,
the view model's right hand when that one is on the gun. qfalse: no such hand this frame.
=================
*/
extern "C" qboolean CG_VRReload_Wrist(const refEntity_t *arms, int i, vec3_t out)
{
    if (i < 0 || i > 1) {
        return qfalse;
    }
    if (vrr.hand[i].active && vrr.hand[i].surf) {
        VectorCopy(vrr.hand[i].at.o, out);
        return qtrue;
    }
    if (i == 1 && arms && arms->tiki) {
        int tag = cgi.Tag_NumForName(arms->tiki, "Bip01 R Hand");
        if (tag >= 0) {
            orientation_t t = cgi.TIKI_Orientation((refEntity_t *)arms, tag);
            int           k;
            VectorCopy(arms->origin, out);
            for (k = 0; k < 3; k++) {
                VectorMA(out, t.origin[k], arms->axis[k], out);
            }
            return qtrue;
        }
    }
    return qfalse;
}

/*
=================
VRR_Sleeve

vr_bodySleeves: the view model's own sleeve worn on the body. A hand copy (or the view model, for
the hand on the gun) shows its side's half of viewsleeves too, its forearm turned about the hand so
the sleeve runs from the tracked hand back to the body's elbow (cg_playerbody.cpp), bending and
turning with the hand as a first-person sleeve does; the upper arm and the other side's arm fold
into that elbow, where the body's own upper arm covers them. The body cuts its forearm back by the
sleeve's length. pose: kept until the frame is drawn (the renderer reads it then).
=================
*/
#define VRR_SLEEVE_BONES 128
extern "C" qboolean CG_PlayerBody_VRElbow(int side, vec3_t out);
extern "C" void     CG_PlayerBody_VRSleeveLength(int side, float len);

static void VRR_SleeveAlign(const vec3_t u, const vec3_t v, float R[3][3])
{
    vec3_t ax;
    float  c = DotProduct(u, v), k;
    int    i, j;

    CrossProduct(u, v, ax);
    if (c < -0.9999f) {
        // half a turn about any axis square to u
        vec3_t p = {1, 0, 0};
        if (fabs(u[0]) > 0.9f) {
            VectorSet(p, 0, 1, 0);
        }
        CrossProduct(u, p, ax);
        VectorNormalize(ax);
        for (i = 0; i < 3; i++) {
            for (j = 0; j < 3; j++) {
                R[i][j] = 2 * ax[i] * ax[j] - (i == j ? 1.0f : 0.0f);
            }
        }
        return;
    }
    k = 1.0f / (1.0f + c);
    R[0][0] = ax[0] * ax[0] * k + c;
    R[0][1] = ax[0] * ax[1] * k - ax[2];
    R[0][2] = ax[0] * ax[2] * k + ax[1];
    R[1][0] = ax[1] * ax[0] * k + ax[2];
    R[1][1] = ax[1] * ax[1] * k + c;
    R[1][2] = ax[1] * ax[2] * k - ax[0];
    R[2][0] = ax[2] * ax[0] * k - ax[1];
    R[2][1] = ax[2] * ax[1] * k + ax[0];
    R[2][2] = ax[2] * ax[2] * k + c;
}

static qboolean VRR_Under(const int *parents, int n, int bone, int root)
{
    int k;
    for (k = 0; bone >= 0 && bone < n && k < VRR_SLEEVE_BONES; bone = parents[bone], k++) {
        if (bone == root) {
            return qtrue;
        }
    }
    return qfalse;
}

static void VRR_Sleeve(refEntity_t *e, int side, float *pose)
{
    static cvar_t  *on;
    static dtiki_t *learnt;
    static int      n, parents[VRR_SLEEVE_BONES], hand[2], fore[2], upper[2], clav[2];
    static char     names[VRR_SLEEVE_BONES * 32];
    static float    rest[VRR_SLEEVE_BONES * 12];
    orientation_t   o;
    vec3_t          elbowW, rel, q, off, u0, u1, newElbow, tF;
    float           sc, L, R[3][3];
    int             i, k, r, c, tag, surf, other = side ? 0 : 1;

    e->goreBones = NULL;
    if (!on) {
        on = cgi.Cvar_Get("vr_bodySleeves", "1", CVAR_ARCHIVE);
    }
    if (!on->integer || !e->tiki || !cgi.Gore_GetPose || !cgi.TIKI_GetSkeleton || !CG_PlayerBody_VRElbow(side, elbowW)) {
        return;
    }
    if (learnt != e->tiki) {
        static const char *const sn[2] = {"L", "R"};
        learnt = e->tiki;
        n      = cgi.TIKI_GetSkeleton(e->tiki, ENTITYNUM_NONE, 1, VRR_SLEEVE_BONES, parents, names, 32, rest);
        for (k = 0; k < 2; k++) {
            hand[k] = fore[k] = upper[k] = clav[k] = -1;
            for (i = 0; i < n; i++) {
                const char *nm = names + i * 32;
                if (!Q_stricmp(nm, va("Bip01 %s Hand", sn[k]))) {
                    hand[k] = i;
                } else if (!Q_stricmp(nm, va("Bip01 %s Forearm", sn[k]))) {
                    fore[k] = i;
                } else if (!Q_stricmp(nm, va("Bip01 %s UpperArm", sn[k]))) {
                    upper[k] = i;
                } else if (!Q_stricmp(nm, va("Bip01 %s Clavicle", sn[k]))) {
                    clav[k] = i;
                }
            }
        }
        if (cgi.Cvar_Get("vr_bodyDebug", "0", 0)->integer) {
            cgi.Printf("VR sleeves: %d bones, hands %d %d, forearms %d %d, upper %d %d, clavicles %d %d\n", n, hand[0], hand[1],
                       fore[0], fore[1], upper[0], upper[1], clav[0], clav[1]);
        }
    }
    if (n <= 0 || hand[side] < 0 || fore[side] < 0 || cgi.Gore_GetPose(e, pose, VRR_SLEEVE_BONES) != n) {
        return;
    }
    tag = cgi.Tag_NumForName(e->tiki, side ? "Bip01 R Hand" : "Bip01 L Hand");
    if (tag < 0) {
        return;
    }
    // the model's space against the pose's: its scale, and where the hand bone's tag says it is
    sc = e->tiki->load_scale * (e->scale > 0 ? e->scale : 1.0f);
    if (sc < 0.0001f) {
        return;
    }
    o = cgi.TIKI_Orientation(e, tag);
    for (k = 0; k < 3; k++) {
        off[k] = o.origin[k] - sc * pose[hand[side] * 12 + 9 + k];
    }
    // the body's elbow in the pose's space
    VectorSubtract(elbowW, e->origin, rel);
    for (k = 0; k < 3; k++) {
        q[k] = (DotProduct(rel, e->axis[k]) - off[k]) / sc;
    }
    // the forearm turned about the hand, its elbow towards the body's
    VectorCopy(pose + fore[side] * 12 + 9, tF);
    VectorSubtract(pose + hand[side] * 12 + 9, tF, u0);
    L = VectorNormalize(u0);
    VectorSubtract(pose + hand[side] * 12 + 9, q, u1);
    if (L < 0.01f || VectorNormalize(u1) < 0.01f) {
        return;
    }
    VectorMA(pose + hand[side] * 12 + 9, -L, u1, newElbow);
    VRR_SleeveAlign(u0, u1, R);
    for (i = 0; i < n; i++) {
        float *b = pose + i * 12;
        float  m[9];
        vec3_t t;
        if (!VRR_Under(parents, n, i, fore[side]) || VRR_Under(parents, n, i, hand[side])) {
            continue;
        }
        for (r = 0; r < 3; r++) {
            for (c = 0; c < 3; c++) {
                m[r * 3 + c] = R[r][0] * b[0 * 3 + c] + R[r][1] * b[1 * 3 + c] + R[r][2] * b[2 * 3 + c];
            }
        }
        memcpy(b, m, sizeof(m));
        VectorSubtract(b + 9, tF, t);
        for (r = 0; r < 3; r++) {
            b[9 + r] = newElbow[r] + R[r][0] * t[0] + R[r][1] * t[1] + R[r][2] * t[2];
        }
    }
    // and stretched (or shortened) along itself about the hand, so the sleeve reaches the body's
    // elbow exactly and the body's own forearm can go altogether
    {
        vec3_t d;
        float  D, f, S[3][3];
        VectorSubtract(pose + hand[side] * 12 + 9, q, d);
        D = VectorLength(d);
        f = D / L;
        f = f < 0.5f ? 0.5f : f > 2.0f ? 2.0f : f;
        for (r = 0; r < 3; r++) {
            for (c = 0; c < 3; c++) {
                S[r][c] = (r == c ? 1.0f : 0.0f) + (f - 1.0f) * u1[r] * u1[c];
            }
        }
        for (i = 0; i < n; i++) {
            float *b = pose + i * 12;
            float  m[9];
            vec3_t t;
            if (!VRR_Under(parents, n, i, fore[side]) || VRR_Under(parents, n, i, hand[side])) {
                continue;
            }
            for (r = 0; r < 3; r++) {
                for (c = 0; c < 3; c++) {
                    m[r * 3 + c] = S[r][0] * b[0 * 3 + c] + S[r][1] * b[1 * 3 + c] + S[r][2] * b[2 * 3 + c];
                }
            }
            memcpy(b, m, sizeof(m));
            VectorSubtract(b + 9, pose + hand[side] * 12 + 9, t);
            for (r = 0; r < 3; r++) {
                b[9 + r] = pose[hand[side] * 12 + 9 + r] + S[r][0] * t[0] + S[r][1] * t[1] + S[r][2] * t[2];
            }
        }
        VectorMA(pose + hand[side] * 12 + 9, -L * f, u1, newElbow);
        L *= f;
    }
    // the upper arm and shoulder into that elbow; the other arm too (its sleeve is the other copy's)
    for (i = 0; i < n; i++) {
        qboolean fold = qfalse;
        if ((upper[side] >= 0 && i == upper[side]) || (clav[side] >= 0 && i == clav[side])) {
            fold = qtrue;
        } else if (clav[other] >= 0 ? VRR_Under(parents, n, i, clav[other]) : (upper[other] >= 0 && VRR_Under(parents, n, i, upper[other]))) {
            fold = qtrue;
        }
        if (fold) {
            memset(pose + i * 12, 0, sizeof(float) * 9);
            VectorCopy(newElbow, pose + i * 12 + 9);
        }
    }
    CG_PlayerBody_VRSleeveLength(side, L * sc + 0.5f);
    surf = cgi.Surface_NameToNum(e->tiki, "viewsleeves");
    if (surf >= 0) {
        e->surfaces[surf] &= ~MDL_SURFACE_NODRAW;
    }
    e->goreBones = pose;
}

/*
=================
CG_VRReload_Sleeve

The view model's own hand (the one on the gun) wears its sleeve too: see VRR_Sleeve.
=================
*/
extern "C" void CG_VRReload_Sleeve(const refEntity_t *arms)
{
    static float pose[VRR_SLEEVE_BONES * 12];
    refEntity_t  e;

    // a copy of its own with only the sleeve showing: the view model itself is drawn from its
    // animation whatever pose it carries
    if (vrr.hand[1].active || !arms->tiki) {
        return;
    }
    e = *arms;
    VRR_ShowOnly(&e, "viewsleeves", NULL);
    VRR_Sleeve(&e, 1, pose);
    if (e.goreBones) {
        cgi.R_AddRefEntityToScene(&e, ENTITYNUM_NONE);
    }
}

/*
=================
CG_VRReload_Draw

The hands, each a copy of the arms with one hand showing, what they hold, and what fell
=================
*/
extern "C" void CG_VRReload_Draw(const refEntity_t *arms)
{
    const int   now = cgi.Milliseconds();
    static int  last;
    const float dt = Q_min(now - last, 50) * 0.001f;
    int         i, k;

    last = now;
    // the gun hand's sleeve, on a copy of its own (vr_bodySleeves)
    CG_VRReload_Sleeve(arms);
    for (i = 0; i < 2; i++) {
        vrrHand_t    *h = &vrr.hand[i];
        refEntity_t   e = *arms;
        orientation_t t;
        vrrPose_t     bone, model;
        int           tag = cgi.Tag_NumForName(arms->tiki, i ? "Bip01 R Hand" : "Bip01 L Hand");

        if (!h->active || !h->surf || tag < 0 || !VRR_SetFrame(&e, h->anim, h->frame)) {
            continue;
        }
        VRR_ShowOnly(&e, h->surf, NULL);
        e.goreBones = NULL;
        t = cgi.TIKI_Orientation(&e, tag);
        VectorCopy(t.origin, bone.o);
        AxisCopy(t.axis, bone.a);
        // the model, so that this bone comes to where the hand is
        VRR_Identity(&model);
        VRR_Relative(&model, &bone, &model);
        VRR_Compose(&model, &h->at, &model);
        VectorCopy(model.o, e.origin);
        VectorCopy(model.o, e.oldorigin);
        AxisCopy(model.a, e.axis);
        {
            // its sleeve, to the body's elbow (vr_bodySleeves)
            static float sleevePose[2][VRR_SLEEVE_BONES * 12];
            VRR_Sleeve(&e, i, sleevePose[i]);
        }
        cgi.R_AddRefEntityToScene(&e, ENTITYNUM_NONE);

        if (vrr.on && vrr.item && vrr.itemHand == i) {
            VRR_Compose(&vrr.itemInHand, &h->at, &model);
            vrr.itemEnt.renderfx = arms->renderfx;
            VectorCopy(arms->lightingOrigin, vrr.itemEnt.lightingOrigin);
            VectorCopy(model.o, vrr.itemEnt.origin);
            VectorCopy(model.o, vrr.itemEnt.oldorigin);
            AxisCopy(model.a, vrr.itemEnt.axis);
            cgi.R_AddRefEntityToScene(&vrr.itemEnt, ENTITYNUM_NONE);
        }
    }

    for (i = 0; i < (int)ARRAY_LEN(vrr.drop); i++) {
        vrrDrop_t *d = &vrr.drop[i];

        if (!d->active) {
            continue;
        }
        if (now > d->until) {
            d->active = qfalse;
            continue;
        }
        if (d->ent.origin[2] > d->floor || d->velocity[2] > 0) {
            vec3_t turn, axis[3];

            d->velocity[2] -= 800 * dt;
            VectorMA(d->ent.origin, dt, d->velocity, d->ent.origin);
            VectorSet(turn, 140 * dt, 60 * dt, 90 * dt);
            AnglesToAxis(turn, axis);
            {
                vec3_t was[3];
                AxisCopy(d->ent.axis, was);
                MatrixMultiply(was, axis, d->ent.axis);
            }
            if (d->ent.origin[2] <= d->floor && d->velocity[2] <= 0) {
                d->ent.origin[2] = d->floor;
                for (k = 0; k < 3; k++) {
                    d->velocity[k] = 0;
                }
                VRR_Click("sound/weapons/foley/gundrop1.wav", 0.35f);
            }
        }
        d->ent.renderfx = arms->renderfx & ~(RF_DEPTHHACK | RF_FIRST_PERSON);
        VectorCopy(d->ent.origin, d->ent.oldorigin);
        VectorCopy(d->ent.origin, d->ent.lightingOrigin);
        cgi.R_AddRefEntityToScene(&d->ent, ENTITYNUM_NONE);
    }
}

// the shotgun: its shot comes with the pump's sound and the shell, and those are his hand's now
extern "C" qboolean CG_VRReload_Mutes(int entnum, const dtiki_t *tiki)
{
    return vrr.on && vrr.gun->kind == VRR_PUMP && tiki == vrr.tiki && entnum >= 0 && entnum < ENTITYNUM_WORLD
                && cg_entities[entnum].currentState.parent == cg.snap->ps.clientNum
             ? qtrue : qfalse;
}

/*
=================
CG_VRReload_Gun

The gun, about to be drawn: what is out of it goes, and its bolt, slide or pump is where the hand has it.
False: draw it as it is.
=================
*/
extern "C" qboolean CG_VRReload_Gun(refEntity_t *gun, centity_t *cent)
{
    qboolean changed = qfalse;
    int      i;

    if (!vrr.gun || !gun->tiki || CG_XRay_Active()) {
        return qfalse;
    }
    vrr.template_ = *gun;
    if (vrr.tiki != gun->tiki) {
        VRR_Place(gun);
    }
    if (!vrr.on) {
        return qfalse;
    }
    if (vrr.ejectShell) {
        refEntity_t from = *gun;
        int         a    = cgi.Anim_NumForName(gun->tiki, vrr.gun->anim);

        vrr.ejectShell = qfalse;
        if (a >= 0) {
            CG_EntityShellCommands(
                a, vrr.gun->kind == VRR_PUMP ? TIKI_FRAME_ENTRY : !Q_stricmp(vrr.gun->name, "Springfield '03 Sniper") ? 20 : 18,
                cent->currentState.number, &from, cent
            );
        }
    }

    if (vrr.left->magOut && vrr.gun->mag && (i = cgi.Surface_NameToNum(gun->tiki, vrr.gun->mag)) >= 0) {
        gun->surfaces[i] |= MDL_SURFACE_NODRAW;
        gun->entityNumber = ENTITYNUM_NONE;
        changed           = qtrue;
    }
    if (vrr.gun->anim && (vrr.left->open > 0.001f || vrr.gun->kind == VRR_PUMP || vrr.gun->kind == VRR_BOLT)) {
        changed = VRR_SetFrame(gun, vrr.gun->anim, VRR_OpenFrame(vrr.left->open)) || changed ? qtrue : qfalse;
    }
    return changed;
}
