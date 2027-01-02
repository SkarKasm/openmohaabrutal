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
// turned and moved so that the line through them is the line of sight, in every frame anew: nothing
// sways the gun, whatever the arms do. Firing kicks it a tenth of what it does at the hip
// (cg_adsRecoil 0.1; 0 none, 1 all of it). Reloading and changing guns bring it down. The guns with a scope keep it.
// The server's half (steadier shots, slower steps) is Player::UpdateAds. g_ads 0: none of it.

#include "cg_local.h"
#include "../fgame/bg_public.h"
#include "../client/keycodes.h"

typedef struct {
    const char *name;     // as in the weapon's tiki
    vec3_t      rear;     // the rear sight, in the mesh's own space and units (cm; x forward, y right, z down)
    vec3_t      front;    // the front sight
    float       distance; // from the eye to the rear sight, game units
    float       roll;     // how far the mesh leans over, degrees
    const char *mesh;     // only for this other model of the gun, from a weapon mod: part of the mesh's path
} adsGun_t;

static const adsGun_t adsGuns[] = {
    {"BAR", {-3.5f, -1.2f, -8.1f}, {76.0f, -1.24f, -8.8f}, 12.0f, -4.0f},
    {"Beretta", {-2.45f, -0.45f, -7.45f}, {15.2f, 0.0f, -7.7f}, 16.0f, 2.0f},
    {"Breda", {-2.5f, -0.03f, -9.2f}, {58.0f, -0.03f, -8.7f}, 10.0f, 0.0f},
    {"Carcano", {23.5f, -2.66f, -9.9f}, {69.8f, -2.66f, -9.0f}, 15.0f, 0.0f},
    {"Colt 45", {1.0f, -1.35f, -6.35f}, {20.1f, -1.39f, -6.6f}, 16.0f, -3.0f},
    {"DeLisle", {24.2f, -2.39f, -9.52f}, {56.0f, -2.39f, -9.92f}, 14.0f, 0.0f},
    {"Hi-Standard Silenced", {1.1f, -0.88f, -6.55f}, {44.6f, -0.88f, -6.3f}, 16.0f, 0.0f},
    {"Lee-Enfield", {3.5f, -1.95f, -10.05f}, {77.0f, -2.04f, -8.96f}, 10.0f, 0.0f},
    {"M1 Garand", {6.9f, -1.72f, -10.8f}, {78.2f, -1.67f, -10.4f}, 9.0f, 0.0f},
    {"MP40", {13.45f, -1.7f, -11.1f}, {54.7f, -1.7f, -12.18f}, 20.0f, 0.0f},
    {"Mauser KAR 98K", {20.0f, -1.51f, -10.3f}, {84.0f, -1.43f, -11.4f}, 14.0f, 0.0f},
    {"Moschetto", {13.9f, -0.02f, -9.1f}, {57.6f, 1.14f, -8.9f}, 12.0f, 0.0f},
    {"Mosin Nagant Rifle", {28.3f, -2.08f, -9.65f}, {87.5f, -1.7f, -9.9f}, 16.0f, 0.0f},
    {"Nagant Revolver", {4.8f, -1.35f, -7.0f}, {22.0f, -1.42f, -7.4f}, 16.0f, 0.0f},
    {"PPSH SMG", {5.3f, 0.44f, -10.8f}, {39.0f, 0.45f, -11.6f}, 10.0f, 0.0f},
    {"Shotgun", {5.0f, -2.7f, -8.2f}, {66.5f, -2.6f, -9.4f}, 12.0f, -6.0f},
    {"StG 44", {12.7f, -1.7f, -14.75f}, {55.5f, -1.31f, -13.5f}, 12.0f, -5.0f},
    {"Sten Mark II", {-4.0f, -1.33f, -8.45f}, {42.0f, -1.31f, -9.23f}, 10.0f, 0.0f},
    {"Thompson", {-14.5f, -1.51f, -10.0f}, {43.0f, -1.57f, -9.91f}, 12.0f, 0.0f},
    {"Vickers-Berthier", {5.0f, -2.4f, -13.5f}, {76.0f, -2.4f, -13.5f}, 12.0f, 0.0f},
    {"Walther P38", {0.6f, -1.1f, -6.25f}, {20.0f, -1.35f, -6.3f}, 16.0f, -2.5f},
    {"Webley Revolver", {8.4f, -1.48f, -8.6f}, {28.5f, -1.48f, -9.1f}, 16.0f, 0.0f},
    // the Pacific Assault guns that go round as a mod for the game
    {"BAR", {-3.2f, -1.07f, -8.1f}, {68.6f, -2.05f, -7.02f}, 9.0f, -4.0f, "weapons/bar_lmg/"},
    {"Colt 45", {1.5f, -0.93f, -6.55f}, {20.95f, -1.23f, -6.39f}, 16.0f, -3.0f, "weapons/colt1911/"},
    {"M1 Garand", {5.4f, -1.67f, -10.18f}, {68.7f, -0.87f, -10.66f}, 9.0f, 0.0f, "weapons/garand/"},
};

#define ADS_GUN_SCALE 0.52f // of every gun's tiki: cm to game units

static cvar_t *g_ads;
static cvar_t *cg_adsZoom;
static cvar_t *cg_adsRecoil;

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
static int             adsKickTime;
static vec3_t          adsKickOrigin; // the kick shown, already cut down
static vec3_t          adsKickAxis[3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};

/*
===============
The sight tool ("sighttool", or Options > Mod Features > Sight Tool)

Lines a gun's sights up by eye, in the game: the gun held at the eye, and keys move its rear sight and its
front sight, the eye's distance from them and the gun's lean, as it is seen. Enter keeps it for that gun (an
archived cvar for each, cg_adsFix_<gun>: it lasts through a restart), Backspace puts that gun back as it came.
"sighttool_print" writes every gun's fixed sights into the console and the log, as the table above has them.
The numbers are added to the table's, in the mesh's own centimetres (x forward, y right, z down).
===============
*/
static qboolean adsTool;
static float    adsEdit[6];      // rear y, rear z, front y, front z, distance, roll: the tool's, unsaved
static qboolean adsEdited;
static float    adsStep = 0.1f;

static const char *Ads_FixName(const adsGun_t *gun)
{
    static char n[MAX_QPATH];
    int         k = 0;
    Com_sprintf(n, sizeof(n), "cg_adsFix_%s%s", gun->name, gun->mesh ? "_pa" : "");
    for (char *c = n; *c; c++, k++) {
        if (!((*c >= 'a' && *c <= 'z') || (*c >= 'A' && *c <= 'Z') || (*c >= '0' && *c <= '9') || *c == '_')) {
            *c = '_';
        }
    }
    return n;
}

static void Ads_ReadFix(const adsGun_t *gun, float out[6])
{
    const char *v = cgi.Cvar_Get(Ads_FixName(gun), "", CVAR_ARCHIVE)->string;
    memset(out, 0, sizeof(float) * 6);
    if (v && v[0]) {
        sscanf(v, "%f %f %f %f %f %f", &out[0], &out[1], &out[2], &out[3], &out[4], &out[5]);
    }
}

// the gun with its fix on (the one saved, or the tool's while it's being made)
static const adsGun_t *Ads_Fixed(const adsGun_t *gun)
{
    static adsGun_t fixed;
    float           f[6];

    if (!gun) {
        return gun;
    }
    if (adsTool && adsEdited) {
        memcpy(f, adsEdit, sizeof(f));
    } else {
        Ads_ReadFix(gun, f);
    }
    if (!f[0] && !f[1] && !f[2] && !f[3] && !f[4] && !f[5]) {
        return gun;
    }
    fixed = *gun;
    fixed.rear[1] += f[0];
    fixed.rear[2] += f[1];
    fixed.front[1] += f[2];
    fixed.front[2] += f[3];
    fixed.distance += f[4];
    fixed.roll += f[5];
    return &fixed;
}

void CG_Ads_Tool_f(void)
{
    adsTool   = !adsTool;
    adsEdited = qfalse;
    if (adsTool && adsGun) {
        Ads_ReadFix(adsGun, adsEdit);
        adsEdited = qtrue;
    }
    cgi.Printf("sight tool %s\n", adsTool ? "on" : "off");
}

void CG_Ads_ToolPrint_f(void)
{
    for (int i = 0; i < (int)ARRAY_LEN(adsGuns); i++) {
        float           f[6];
        const adsGun_t *g = &adsGuns[i];
        Ads_ReadFix(g, f);
        if (!f[0] && !f[1] && !f[2] && !f[3] && !f[4] && !f[5]) {
            continue;
        }
        cgi.Printf("SIGHTFIX {\"%s\", {%.2ff, %.2ff, %.2ff}, {%.2ff, %.2ff, %.2ff}, %.1ff, %.1ff%s%s%s},\n", g->name, g->rear[0], g->rear[1] + f[0],
                   g->rear[2] + f[1], g->front[0], g->front[1] + f[2], g->front[2] + f[3], g->distance + f[4], g->roll + f[5],
                   g->mesh ? ", \"" : "", g->mesh ? g->mesh : "", g->mesh ? "\"" : "");
    }
}

// the tool's keys (cg_ui.cpp CG_CheckCaptureKey): true when it took the key
qboolean CG_Ads_ToolKey(int key, qboolean down)
{
    int k = -1;
    float d = 0;

    if (!adsTool) {
        return qfalse;
    }
    if (key == K_ESCAPE || key == K_CONSOLE || key == '`' || key == '~' || key == K_F11 || key == K_F12) {
        return qfalse;
    }
    if (!down) {
        return qtrue;
    }
    if (!adsGun) {
        if (key == K_F10) {
            CG_Ads_Tool_f();
        }
        return qtrue;
    }
    if (!adsEdited) {
        Ads_ReadFix(adsGun, adsEdit);
        adsEdited = qtrue;
    }
    switch (key) {
    case K_UPARROW:    k = 1; d = -adsStep; break; // (z is down)
    case K_DOWNARROW:  k = 1; d = adsStep; break;
    case K_LEFTARROW:  k = 0; d = -adsStep; break;
    case K_RIGHTARROW: k = 0; d = adsStep; break;
    case 'i': case 'I': k = 3; d = -adsStep; break;
    case 'k': case 'K': k = 3; d = adsStep; break;
    case 'j': case 'J': k = 2; d = -adsStep; break;
    case 'l': case 'L': k = 2; d = adsStep; break;
    case 'u': case 'U': // the whole gun up or down: both sights together
        adsEdit[1] -= adsStep;
        adsEdit[3] -= adsStep;
        return qtrue;
    case 'o': case 'O':
        adsEdit[1] += adsStep;
        adsEdit[3] += adsStep;
        return qtrue;
    case K_PGUP:       k = 4; d = adsStep * 10; break;
    case K_PGDN:       k = 4; d = -adsStep * 10; break;
    case ',':          k = 5; d = -adsStep * 5; break;
    case '.':          k = 5; d = adsStep * 5; break;
    case '[':
        adsStep = adsStep > 0.015f ? adsStep * 0.5f : 0.01f;
        return qtrue;
    case ']':
        adsStep = adsStep < 0.9f ? adsStep * 2 : 1.0f;
        return qtrue;
    case K_ENTER:
    case K_KP_ENTER:
        cgi.Cvar_Set(Ads_FixName(adsGun), va("%.3f %.3f %.3f %.3f %.2f %.2f", adsEdit[0], adsEdit[1], adsEdit[2], adsEdit[3], adsEdit[4], adsEdit[5]));
        cgi.Printf("sight tool: %s kept (%s)\n", adsGun->name, Ads_FixName(adsGun));
        CG_Ads_ToolPrint_f();
        return qtrue;
    case K_BACKSPACE:
        memset(adsEdit, 0, sizeof(adsEdit));
        cgi.Cvar_Set(Ads_FixName(adsGun), "");
        cgi.Printf("sight tool: %s as it came\n", adsGun->name);
        return qtrue;
    case K_F10:
        CG_Ads_Tool_f();
        return qtrue;
    default:
        return qtrue; // (no moving, no firing while it's on)
    }
    if (k >= 0) {
        adsEdit[k] += d;
    }
    return qtrue;
}

// what it shows: the gun, its numbers, the keys
void CG_Ads_ToolDraw(void)
{
    static const char *help[] = {
        "Your gun is held at the eye. Move its sights until they line up on the green cross.",
        "Arrow keys: move the rear sight          I J K L: move the front sight",
        "U O: both sights up or down               PgUp PgDn: eye closer or farther",
        ", and . : lean the gun                     [ and ]: smaller or bigger steps",
        "Enter: keep this for the gun (kept after a restart)",
        "Backspace: put this gun back as it came      F10: leave the sight tool",
        "Other guns: leave with F10, take the gun out, then open the tool again.",
    };
    static qhandle_t white;
    float c[4] = {1, 0.85f, 0.4f, 1}, k, x, y, lh, f[6];
    char  line[256];
    int   n = sizeof(help) / sizeof(help[0]);

    if (!adsTool || !cgs.media.objectiveFont) {
        return;
    }
    if (!white) {
        white = cgi.R_RegisterShader("brutalgore/white2d");
    }
    // big enough to read at any resolution: 1 at 720 lines, 1.5 at 1080
    k  = cgs.glconfig.vidHeight / 720.0f;
    if (k < 1) {
        k = 1;
    }
    if (k < cgs.uiHiResScale[1]) {
        k = cgs.uiHiResScale[1];
    }
    vec2_t sc = {k, k};
    // (the text is placed in units the font scale multiplies; the panel in pixels)
    lh = 20;
    x  = 24;
    y  = 110;
    {
        float bg[4] = {0, 0, 0, 0.6f};
        cgi.R_SetColor(bg);
        cgi.R_DrawStretchPic((x - 10) * k, (y - 8) * k, 700 * k, (lh * (n + 3) + 16) * k, 0, 0, 1, 1, white);
    }
    cgi.R_SetColor(c);
    Com_sprintf(line, sizeof(line), "SIGHT TOOL: %s", adsGun ? adsGun->name : "this gun has no sights to line up (take out another gun)");
    cgi.R_DrawString(cgs.media.objectiveFont, line, x, y, -1, sc);
    if (adsGun) {
        float kept[6];
        Ads_ReadFix(adsGun, kept);
        if (adsEdited) {
            memcpy(f, adsEdit, sizeof(f));
        } else {
            memcpy(f, kept, sizeof(f));
        }
        Com_sprintf(line, sizeof(line), "rear %+.2f %+.2f    front %+.2f %+.2f    eye %+.1f    lean %+.1f    step %.2f%s", f[0], -f[1], f[2], -f[3], f[4], f[5], adsStep, memcmp(f, kept, sizeof(f)) ? "    (not kept yet: Enter)" : "");
        cgi.R_DrawString(cgs.media.objectiveFont, line, x, y + lh, -1, sc);
    }
    c[0] = c[1] = c[2] = 0.92f;
    cgi.R_SetColor(c);
    for (int i = 0; i < n; i++) {
        cgi.R_DrawString(cgs.media.objectiveFont, help[i], x, y + lh * (i + 2.5f), -1, sc);
    }
    {
        // the middle of the screen, where the sights should meet
        float w = 10 * k, h = 2 * k;
        float cx = cgs.glconfig.vidWidth * 0.5f, cy = cgs.glconfig.vidHeight * 0.5f;
        float g[4] = {0.2f, 1, 0.3f, 0.85f};
        cgi.R_SetColor(g);
        cgi.R_DrawStretchPic(cx - w, cy - h * 0.5f, w * 2, h, 0, 0, 1, 1, white);
        cgi.R_DrawStretchPic(cx - h * 0.5f, cy - w, h, w * 2, 0, 0, 1, 1, white);
    }
    cgi.R_SetColor(NULL);
}

void CG_Ads_Init(void)
{
    g_ads      = cgi.Cvar_Get("g_ads", "1", CVAR_ARCHIVE);
    cg_adsZoom = cgi.Cvar_Get("cg_adsZoom", "0.25", CVAR_ARCHIVE);
    cg_adsRecoil = cgi.Cvar_Get("cg_adsRecoil", "0.1", CVAR_ARCHIVE);
    adsGun     = NULL;
    adsKickTime = -10000;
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

    if (cgi.Cvar_Get("cg_adsDebug", "0", 0)->integer > 1) {
        cgi.Printf("ads: %s, view anim %d\n", adsGun ? adsGun->name : "?", ps->iViewModelAnim);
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

    if (adsTool) {
        return qtrue; // (the sight tool: held at the eye)
    }
    cgi.GetUserCmd(cgi.GetCurrentCmdNumber(), &cmd);
    if ((cmd.buttons & BUTTON_ATTACKRIGHT) && cgi.Cvar_Get("cg_adsDebug", "0", 0)->integer) {
        cgi.Printf("ads: %s up, view anim %d\n", adsGun ? adsGun->name : "?", ps->iViewModelAnim);
    }
    return (cmd.buttons & BUTTON_ATTACKRIGHT) ? qtrue : qfalse;
}

/*
===============
CG_Ads_Update

Once a frame, before the field of view is worked out
===============
*/
// does he carry a gun of this mesh? (the guns hang on him as entities of their own)
static qboolean Ads_HasMesh(const char *path)
{
    const entityState_t *es;
    const char          *name;
    dtiki_t             *tiki;
    int                  i, j;

    for (i = 0; i < cg.snap->numEntities; i++) {
        es = &cg.snap->entities[i];
        if (es->parent != cg.snap->ps.clientNum || es->modelindex <= 0 || es->modelindex >= MAX_MODELS) {
            continue;
        }
        tiki = cgi.R_Model_GetHandle(cgs.model_draw[es->modelindex]);
        for (j = 0; tiki && j < tiki->numMeshes; j++) {
            name = cgi.Gore_GetSkelPath(tiki->mesh[j]);
            if (name && Q_stristr(name, path)) {
                return qtrue;
            }
        }
    }
    return qfalse;
}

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
            if (!adsGuns[i].mesh && !Q_stricmp(name, adsGuns[i].name)) {
                adsGun = &adsGuns[i];
                break;
            }
        }
    }
    if (adsGun && !adsGun->mesh && adsFrac <= 0) {
        // (looked for while the gun is down: it can come a moment after its name)
        for (i = 0; i < (int)ARRAY_LEN(adsGuns); i++) {
            if (adsGuns[i].mesh && !Q_stricmp(name, adsGuns[i].name) && Ads_HasMesh(adsGuns[i].mesh)) {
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
Ads_Kick

How far the animation of the moment has the gun from where it hangs at rest, in the gun's own space at
rest. Taken with the arms' skeleton posed by the animation alone: the game also bends it to follow
the view, a little late, and that is no part of a gun's kick.
===============
*/
static void Ads_Kick(refEntity_t *arms, int iTag, vec3_t kickOrigin, vec3_t kickAxis[3])
{
    int          *boneTag  = arms->bone_tag;
    vec4_t       *boneQuat = arms->bone_quat;
    orientation_t tag;
    vec3_t        delta;
    float         blend;
    int           i, j;

    arms->bone_tag  = NULL;
    arms->bone_quat = NULL;
    cgi.ForceUpdatePose(arms);
    tag             = cgi.TIKI_Orientation(arms, iTag);
    arms->bone_tag  = boneTag;
    arms->bone_quat = boneQuat;
    cgi.ForceUpdatePose(arms);

    // the resting pose, followed slowly, so his breathing is no kick
    if (cg.snap->ps.iViewModelAnim == VM_ANIM_IDLE && (!adsRest || cg.time - adsAnimSince > 350)) {
        blend = adsRest ? (cg.time - adsRestTime) / 300.0f : 1;
        blend = blend < 0 ? 0 : blend > 1 ? 1 : blend;
        for (i = 0; i < 3; i++) {
            adsRestOrigin[i] += (tag.origin[i] - adsRestOrigin[i]) * blend;
            for (j = 0; j < 3; j++) {
                adsRestAxis[i][j] += (tag.axis[i][j] - adsRestAxis[i][j]) * blend;
            }
        }
        Ads_Straighten(adsRestAxis);
        if (cg.time - adsAnimSince > 350) {
            adsRest = qtrue;
        }
    }
    adsRestTime = cg.time;

    VectorClear(kickOrigin);
    AxisClear(kickAxis);
    if (!adsRest || cg.snap->ps.iViewModelAnim == VM_ANIM_IDLE) {
        // (at rest there's none. What is left of the last shot's as the arms settle goes with it)
        return;
    }

    VectorSubtract(tag.origin, adsRestOrigin, delta);
    for (i = 0; i < 3; i++) {
        kickOrigin[i] = DotProduct(delta, adsRestAxis[i]);
        for (j = 0; j < 3; j++) {
            kickAxis[i][j] = DotProduct(tag.axis[i], adsRestAxis[j]);
        }
    }
    // (a fire animation that poses only some of his bones, as the StG 44's, puts the gun's tag far off
    // where nothing holds it: a kick of two feet is none, and the gun stays at the eye)
    if (VectorLength(kickOrigin) > 8.0f || kickAxis[0][0] < 0.9f || kickAxis[2][2] < 0.9f) {
        VectorClear(kickOrigin);
        AxisClear(kickAxis);
    }
    if (cgi.Cvar_Get("cg_adsDebug", "0", 0)->integer > 2) {
        cgi.Printf("ads kick: anim %d  origin %.2f %.2f %.2f  fwd %.3f %.3f %.3f\n", cg.snap->ps.iViewModelAnim, kickOrigin[0],
                   kickOrigin[1], kickOrigin[2], kickAxis[0][0], kickAxis[0][1], kickAxis[0][2]);
    }
}

/*
===============
Ads_GunTag

The tag of the arms the gun hangs on now. Working a bolt he holds it in his left hand (the player's
animations have "attachtohand offhand" there) while the right one lets go and turns over to the bolt:
put in its place by the right hand's tag, the gun flew about.
===============
*/
static int Ads_GunTag(const refEntity_t *arms)
{
    int num = CG_PlayerBody_Rifle(), iTag;

    if (num != ENTITYNUM_NONE && cg.pLastPlayerWorldModel) {
        const char *name = cgi.Tag_NameForNum(cg.pLastPlayerWorldModel, cg_entities[num].currentState.tag_num & TAG_MASK);

        if (name && !Q_stricmp(name, "tag_weapon_left") && (iTag = cgi.Tag_NumForName(arms->tiki, name)) >= 0) {
            return iTag;
        }
    }
    return cgi.Tag_NumForName(arms->tiki, "tag_weapon_right");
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
    vec3_t          sight[3], held[3], kicked[3], hip[3], kickAxis[3], kickOrigin;
    vec3_t          rear, up, at, hipAt, origin;
    float           frac, recoil, ease;
    int             iTag, i, j;

    if (!gun || !g_ads->integer || cgs.gametype != GT_SINGLE_PLAYER) {
        return;
    }
    iTag = Ads_GunTag(arms);
    if (iTag < 0) {
        return;
    }

    Ads_Kick(arms, iTag, kickOrigin, kickAxis);

    // the kick comes and goes smoothly, so the arms settling after a shot don't make the gun jump
    recoil = cg_adsRecoil->value;
    recoil = recoil < 0 ? 0 : recoil > 1 ? 1 : recoil;
    ease   = 1 - exp(-(cg.time - adsKickTime) / 25.0f);
    if (cg.time < adsKickTime || cg.time - adsKickTime > 500) {
        ease = 1;
    }
    adsKickTime = cg.time;
    for (i = 0; i < 3; i++) {
        adsKickOrigin[i] += (kickOrigin[i] * recoil - adsKickOrigin[i]) * ease;
        for (j = 0; j < 3; j++) {
            float to = (i == j ? 1 : 0) + (kickAxis[i][j] - (i == j ? 1 : 0)) * recoil;

            adsKickAxis[i][j] += (to - adsKickAxis[i][j]) * ease;
        }
    }

    frac = CG_Ads_Fraction();
    if (frac <= 0) {
        return;
    }

    // where the arms have the gun right now, bent to the view and all: from here the arms are put
    // so that the gun comes out exactly in its place
    tag = cgi.TIKI_Orientation(arms, iTag);

    gun = Ads_Fixed(gun);
    {
        // cg_adsNudge "y z [rear z] [distance]": a gun's sights tried elsewhere (cm, units), to measure them by
        static adsGun_t tried;
        const char     *n = cgi.Cvar_Get("cg_adsNudge", "", 0)->string;
        float           ny = 0, nz = 0, nrz = 0, nd = 0;
        if (n && n[0] && sscanf(n, "%f %f %f %f", &ny, &nz, &nrz, &nd) >= 2) {
            tried = *gun;
            tried.rear[1] += ny;
            tried.front[1] += ny;
            tried.rear[2] += nz + nrz;
            tried.front[2] += nz;
            tried.distance += nd;
            gun = &tried;
        }
    }
    // the sight line in the gun: forward, left and up
    VectorSubtract(gun->front, gun->rear, sight[0]);
    VectorNormalize(sight[0]);
    VectorSet(up, 0, sin(DEG2RAD(gun->roll)), -cos(DEG2RAD(gun->roll)));
    CrossProduct(up, sight[0], sight[1]);
    VectorNormalize(sight[1]);
    CrossProduct(sight[0], sight[1], sight[2]);
    VectorScale(gun->rear, ADS_GUN_SCALE, rear);

    // the gun in the world with that line as the line of sight, the rear sight right before the eye
    VectorMA(cg.playerHeadPos, gun->distance, cg.refdef.viewaxis[0], at);
    for (i = 0; i < 3; i++) {
        for (j = 0; j < 3; j++) {
            held[i][j] = sight[0][i] * cg.refdef.viewaxis[0][j] + sight[1][i] * cg.refdef.viewaxis[1][j]
                       + sight[2][i] * cg.refdef.viewaxis[2][j];
        }
    }

    // a little of its kick (cg_adsRecoil): the gun's origin and axes, kicked, then its rear sight again
    VectorCopy(at, origin);
    for (i = 0; i < 3; i++) {
        VectorMA(origin, adsKickOrigin[i] - rear[i], held[i], origin);
    }
    MatrixMultiply(adsKickAxis, held, kicked);
    Ads_Straighten(kicked);
    VectorCopy(origin, at);
    for (i = 0; i < 3; i++) {
        VectorMA(at, rear[i], kicked[i], at);
    }

    // on the way between the hip and the eye
    if (frac < 1) {
        MatrixMultiply(tag.axis, arms->axis, hip);
        VectorCopy(arms->origin, hipAt);
        for (i = 0; i < 3; i++) {
            VectorMA(hipAt, tag.origin[i], arms->axis[i], hipAt);
        }
        for (i = 0; i < 3; i++) {
            VectorMA(hipAt, rear[i], hip[i], hipAt);
        }
        for (i = 0; i < 3; i++) {
            at[i] = hipAt[i] + (at[i] - hipAt[i]) * frac;
            for (j = 0; j < 3; j++) {
                kicked[i][j] = hip[i][j] + (kicked[i][j] - hip[i][j]) * frac;
            }
        }
        Ads_Straighten(kicked);
    }

    // and the arms that hold it there
    for (i = 0; i < 3; i++) {
        for (j = 0; j < 3; j++) {
            arms->axis[i][j] =
                tag.axis[0][i] * kicked[0][j] + tag.axis[1][i] * kicked[1][j] + tag.axis[2][i] * kicked[2][j];
        }
    }
    VectorCopy(at, origin);
    for (i = 0; i < 3; i++) {
        VectorMA(origin, -rear[i], kicked[i], origin);
    }
    for (i = 0; i < 3; i++) {
        VectorMA(origin, -tag.origin[i], arms->axis[i], origin);
    }
    VectorCopy(origin, arms->origin);
}

/*
===============
CG_Ads_Dump_f

adsdump: every gun he carries, its meshes posed in their first animation as the renderer draws them,
printed point by point in the gun's own space ("ADSV <gun> x y z"): what the sights in adsGuns are
measured on (their x forward is the mesh's -x, their z down its -z)
===============
*/
void CG_Ads_Dump_f(void)
{
    static float bones[128 * 12];
    int          i, mesh, s, j, k, n;

    for (i = 0; i < cg.snap->numEntities; i++) {
        const entityState_t *es = &cg.snap->entities[i];
        refEntity_t          ref;
        dtiki_t             *tiki;

        if (es->parent != cg.snap->ps.clientNum || es->modelindex <= 0 || es->modelindex >= MAX_MODELS) {
            continue;
        }
        tiki = cgi.R_Model_GetHandle(cgs.model_draw[es->modelindex]);
        if (!tiki) {
            continue;
        }
        memset(&ref, 0, sizeof(ref));
        ref.hModel                = cgs.model_draw[es->modelindex];
        ref.tiki                  = tiki;
        ref.entityNumber          = es->number;
        ref.frameInfo[0].index    = 0;
        ref.frameInfo[0].time     = 0;
        ref.frameInfo[0].weight   = 1;
        ref.actionWeight          = 1;
        n = cgi.Gore_GetPose(&ref, bones, 128);
        cgi.Printf("ADSGUN %s: %d bones, %d meshes\n", tiki->name, n, tiki->numMeshes);
        for (mesh = 0; mesh < tiki->numMeshes && n > 0; mesh++) {
            skelHeaderGame_t  *skel = cgi.Gore_GetSkel(tiki->mesh[mesh]);
            skelSurfaceGame_t *sf   = skel ? skel->pSurfaces : NULL;
            for (s = 0; skel && s < skel->numSurfaces && sf; s++, sf = sf->pNext) {
                byte *v = (byte *)sf->pVerts;
                for (j = 0; j < sf->numVerts; j++) {
                    skeletorVertex_t *sv = (skeletorVertex_t *)v;
                    skelWeight_t     *w  = (skelWeight_t *)(v + sizeof(skeletorVertex_t) + sizeof(skeletorMorph_t) * sv->numMorphs);
                    vec3_t            p  = {0, 0, 0};
                    for (k = 0; k < sv->numWeights; k++, w++) {
                        int b = !mesh ? w->boneIndex : cgi.Gore_GetLocalChannel(tiki, skel->pBones[w->boneIndex].channel);
                        if (b < 0 || b >= n) {
                            continue;
                        }
                        const float *m = bones + b * 12;
                        for (int r = 0; r < 3; r++) {
                            p[r] += w->boneWeight * (m[r * 3] * w->offset[0] + m[r * 3 + 1] * w->offset[1] + m[r * 3 + 2] * w->offset[2] + m[9 + r]);
                        }
                    }
                    cgi.Printf("ADSV %s %d %.2f %.2f %.2f\n", tiki->name, mesh, p[0], p[1], p[2]);
                    v += sizeof(skeletorVertex_t) + sizeof(skeletorMorph_t) * sv->numMorphs + sizeof(skelWeight_t) * sv->numWeights;
                }
            }
        }
    }
}
