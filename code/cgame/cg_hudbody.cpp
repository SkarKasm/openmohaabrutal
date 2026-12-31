/*
===========================================================================
Copyright (C) 2026 the OpenMoHAA team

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

// cg_hudbody.cpp -- MoH Brutal Assault: the health bar's place taken by the player's own silhouette
//
// The stock American soldier (the player's third person model, models/brutalgore/powell_hud.tik) as
// the Rangers stand in the Higgins boat on the way to Omaha, rifle held up, seen from in front, drawn
// flat in the bottom left corner. Each part of him (head, neck, chest, belly, arms, legs) is coloured by
// what the rounds that hit him did to it, green to red, and beside it the values: his health, each hurt
// part's condition and the organs and bones it went through. The hits are the ones his own voxel body
// takes (cg_brutalgore.cpp BG_Shot); healing takes them back as his health comes back.
// cg_hudBody 0: the stock health bar (the client draws it, cl_ui.cpp, when this is off).

#include "cg_local.h"
#include "cg_xray.h"

#define HB_PARTS 8

static cvar_t   *cg_hudBody, *cg_hudBodyPose;
static qhandle_t hbModel, hbRifle, hbFlat, hbSpot;

static const char *hbNames[HB_PARTS] = {"Head", "Neck", "Chest", "Belly", "Left arm", "Right arm", "Left leg", "Right leg"};
// (what each part takes before it is at nothing: a rifle round is some 50)
static const float hbTakes[HB_PARTS] = {30, 25, 60, 55, 40, 40, 45, 45};

static struct {
    float damage[HB_PARTS];
    int   organs[HB_PARTS]; // BG_ORG_* bits (cg_brutalgore.cpp), and 1 << 16: a bone broken there
    int   lastHealth;
} hb;

static const struct {
    int         bit;
    const char *name;
} hbOrgans[] = {
    {1,       "brain"       },
    {2,       "heart"       },
    {4,       "left lung"   },
    {8,       "right lung"  },
    {16,      "liver"       },
    {32,      "neck vessels"},
    {64,      "spine"       },
    {128,     "left kidney" },
    {256,     "right kidney"},
    {512,     "spleen"      },
    {1024,    "gut"         },
    {2048,    "groin"       },
    {4096,    "backbone"    },
    {1 << 16, "bone broken" },
};

void CG_HudBody_Init(void)
{
    cg_hudBody     = cgi.Cvar_Get("cg_hudBody", "1", CVAR_ARCHIVE);
    cg_hudBodyPose = cgi.Cvar_Get("cg_hudBodyPose", "2", CVAR_ARCHIVE);
    hbModel = hbRifle = hbFlat = hbSpot = 0;
    memset(&hb, 0, sizeof(hb));
}

qboolean CG_HudBody_On(void)
{
    static int tried;
    if (!cg_hudBody || !cg_hudBody->integer) {
        return qfalse;
    }
    if (!hbModel && !tried && cg.snap) {
        // (once the level is up: the renderer takes models then)
        tried   = 1;
        hbModel = cgi.R_RegisterModel("models/brutalgore/powell_hud.tik");
        hbRifle = cgi.R_RegisterModel("models/weapons/m1_garand.tik");
        hbFlat  = cgi.R_RegisterShader("brutalgore/silhouette");
        hbSpot  = cgi.R_RegisterShader("brutalgore/hudspot");
    }
    return hbModel ? qtrue : qfalse;
}

static int HB_Part(int location)
{
    switch (location) {
    case HITLOC_HEAD:
    case HITLOC_HELMET:
        return 0;
    case HITLOC_NECK:
        return 1;
    case HITLOC_TORSO_UPPER:
        return 2;
    case HITLOC_TORSO_MID:
    case HITLOC_TORSO_LOWER:
    case HITLOC_PELVIS:
        return 3;
    case HITLOC_L_ARM_UPPER:
    case HITLOC_L_ARM_LOWER:
    case HITLOC_L_HAND:
        return 4;
    case HITLOC_R_ARM_UPPER:
    case HITLOC_R_ARM_LOWER:
    case HITLOC_R_HAND:
        return 5;
    case HITLOC_L_LEG_UPPER:
    case HITLOC_L_LEG_LOWER:
    case HITLOC_L_FOOT:
        return 6;
    case HITLOC_R_LEG_UPPER:
    case HITLOC_R_LEG_LOWER:
    case HITLOC_R_FOOT:
        return 7;
    }
    return 2;
}

// a round into him (cg_brutalgore.cpp BG_Shot, his own body): where, how much, what it went through
void CG_HudBody_Hit(int location, int damage, int organs, qboolean inBone)
{
    int p = HB_Part(location);

    hb.damage[p] += damage > 0 ? damage : 0;
    hb.organs[p] |= (organs & 0xffff) | (inBone && p >= 4 ? 1 << 16 : 0);
}

// his health came back (a pickup, the medical kit): the parts heal by as much, and are whole at full health
static void HB_Heals(void)
{
    int health = cg.snap->ps.stats[STAT_HEALTH], full = cg.snap->ps.stats[STAT_MAXHEALTH];

    if (full <= 0) {
        return;
    }
    if (health <= 0 || health >= full) {
        if (health >= full && hb.lastHealth < full) {
            memset(hb.damage, 0, sizeof(hb.damage));
            memset(hb.organs, 0, sizeof(hb.organs));
        }
    } else if (hb.lastHealth > 0 && health > hb.lastHealth) {
        float keep = (float)(full - health) / (float)(full - hb.lastHealth);
        for (int p = 0; p < HB_PARTS; p++) {
            hb.damage[p] *= keep;
            if (hb.damage[p] < 1) {
                hb.damage[p] = 0;
                hb.organs[p] = 0;
            }
        }
    }
    hb.lastHealth = health;
}

static float HB_Left(int p)
{
    float left = 1 - hb.damage[p] / hbTakes[p];
    return left < 0 ? 0 : left > 1 ? 1 : left;
}

// green at whole, yellow at half, red at nothing
static void HB_Colour(float left, byte *rgb)
{
    float r = left > 0.5f ? (1 - left) * 2 : 1, g = left > 0.5f ? 1 : left * 2;
    rgb[0]  = (byte)(60 + 195 * r);
    rgb[1]  = (byte)(40 + 200 * g);
    rgb[2]  = 40;
}

static void HB_Text(float x, float y, const char *s, const float *rgba, float scale)
{
    vec2_t sc = {scale, scale};
    float  shadow[4] = {0, 0, 0, rgba[3] * 0.8f};

    // (R_DrawString's place is in its own scaled units)
    cgi.R_SetColor(shadow);
    cgi.R_DrawString(cgs.media.objectiveFont, s, x / scale + 1, y / scale + 1, -1, sc);
    cgi.R_SetColor(rgba);
    cgi.R_DrawString(cgs.media.objectiveFont, s, x / scale, y / scale, -1, sc);
}

// his rifle in his hands (tag_weapon_right, as the game hangs a held gun there)
static void HB_AddRifle(const refEntity_t *bodyp)
{
    const refEntity_t &body = *bodyp;
    refEntity_t        rifle;
    vec3_t             tagAxis[3], tagAt;
    int                i, tag;

    tag = cgi.Tag_NumForName(body.tiki, "tag_weapon_right");
    if (hbRifle && tag >= 0 && CG_PlayerBody_TagInWorld(&body, tag, tagAt, tagAxis)) {

        memset(&rifle, 0, sizeof(rifle));
        rifle.reType       = RT_MODEL;
        rifle.hModel       = hbRifle;
        rifle.tiki         = cgi.R_Model_GetHandle(hbRifle);
        rifle.entityNumber = ENTITYNUM_NONE;
        rifle.parentEntity = ENTITYNUM_NONE;
        rifle.scale        = 1;
        i                  = rifle.tiki ? cgi.Anim_NumForName(rifle.tiki, "idle") : -1;
        rifle.frameInfo[0].index  = i >= 0 ? i : 0;
        rifle.frameInfo[0].weight = 1;
        rifle.actionWeight        = 1;
        VectorCopy(tagAt, rifle.origin);
        AxisCopy(tagAxis, rifle.axis);
        VectorCopy(rifle.origin, rifle.oldorigin);
        VectorCopy(rifle.origin, rifle.lightingOrigin);
        rifle.customShader = hbFlat;
        rifle.renderfx     = RF_FULLBRIGHT;
        memcpy(rifle.shaderRGBA, body.shaderRGBA, 4);
        rifle.shaderRGBA[0] = (byte)(rifle.shaderRGBA[0] * 0.7f);
        rifle.shaderRGBA[1] = (byte)(rifle.shaderRGBA[1] * 0.7f);
        rifle.shaderRGBA[2] = (byte)(rifle.shaderRGBA[2] * 0.7f);
        cgi.R_AddRefEntityToScene(&rifle, ENTITYNUM_NONE);
    }
}

/*
=================
CG_HudBody_Draw

Last of the 2D phase: the silhouette is a scene of its own, and no 2D drawn after one is seen.
=================
*/
void CG_HudBody_Draw(void)
{
    static const char *poses[] = {"pose1", "pose2", "pose3", "pose4", "pose5", "pose6"};
    refEntity_t        body;
    refdef_t           rd;
    vec3_t             spot[HB_PARTS];
    qboolean           got[HB_PARTS];
    float              W, H, k, fx, fy, fw, fh, tx, ty, lh, scale;
    int                health, full, i, pose;

    if (!CG_HudBody_On() || !cg.snap || cg.snap->ps.stats[STAT_HEALTH] <= 0
        || (cg.snap->ps.pm_flags & (PMF_CAMERA_VIEW | PMF_INTERMISSION | PMF_SPECTATING)) || CG_XRay_Active()) {
        if (cg.snap) {
            hb.lastHealth = cg.snap->ps.stats[STAT_HEALTH];
        }
        return;
    }
    HB_Heals();
    health = cg.snap->ps.stats[STAT_HEALTH];
    full   = cg.snap->ps.stats[STAT_MAXHEALTH] > 0 ? cg.snap->ps.stats[STAT_MAXHEALTH] : 100;
    W      = cgs.glconfig.vidWidth;
    H      = cgs.glconfig.vidHeight;
    k      = H / 720.0f;
    if (k < 0.75f) {
        k = 0.75f;
    }

    // the window he stands in, bottom left where the health bar was
    fh = 190 * k;
    fw = 96 * k;
    fx = 14 * k;
    fy = H - fh - 10 * k;

    // the values beside him: a little larger than the HUD's own lettering
    scale = 1.15f * k;
    lh    = 15 * scale;
    tx    = fx + fw + 6 * k;
    {
        int   lines = 1, n = 0;
        float white[4] = {1, 1, 1, 0.95f};
        for (i = 0; i < HB_PARTS; i++) {
            lines += hb.damage[i] > 0 ? 1 : 0;
        }
        ty = fy + fh - lines * lh;
        {
            // (a faint backing, so they read against snow and sand)
            float back[4] = {0, 0, 0, 0.35f};
            cgi.R_SetColor(back);
            cgi.R_DrawBox(tx - 4 * k, ty - 3 * k, 250 * scale, lines * lh + 6 * k);
        }
        HB_Text(tx, ty, va("HEALTH %d", health), white, scale);
        ty += lh;
        for (i = 0; i < HB_PARTS; i++) {
            char  line[160], what[96] = "";
            byte  rgb[3];
            float c[4];
            if (hb.damage[i] <= 0) {
                continue;
            }
            for (int o = 0; o < (int)ARRAY_LEN(hbOrgans); o++) {
                if (hb.organs[i] & hbOrgans[o].bit) {
                    Q_strcat(what, sizeof(what), va("%s%s", what[0] ? ", " : "  ", hbOrgans[o].name));
                }
            }
            Com_sprintf(line, sizeof(line), "%s %d%%%s", hbNames[i], (int)(HB_Left(i) * 100 + 0.5f), what);
            HB_Colour(HB_Left(i), rgb);
            c[0] = rgb[0] / 255.0f, c[1] = rgb[1] / 255.0f, c[2] = rgb[2] / 255.0f, c[3] = 0.95f;
            HB_Text(tx, ty, line, c, scale);
            ty += lh;
            n++;
        }
    }

    // him, flat, from in front, in the boat
    memset(&body, 0, sizeof(body));
    body.reType       = RT_MODEL;
    body.hModel       = hbModel;
    body.tiki         = cgi.R_Model_GetHandle(hbModel);
    body.entityNumber = ENTITYNUM_NONE;
    body.parentEntity = ENTITYNUM_NONE;
    body.scale        = 1;
    if (!body.tiki) {
        return;
    }
    pose = cg_hudBodyPose->integer;
    pose = pose < 1 ? 1 : pose > (int)ARRAY_LEN(poses) ? (int)ARRAY_LEN(poses) : pose;
    i    = cgi.Anim_NumForName(body.tiki, poses[pose - 1]);
    body.frameInfo[0].index  = i >= 0 ? i : 0;
    body.frameInfo[0].time   = 0;
    body.frameInfo[0].weight = 1;
    body.actionWeight        = 1;
    AxisClear(body.axis);
    body.customShader = hbFlat;
    body.renderfx     = RF_FULLBRIGHT;
    {
        // (the whole of him the colour of his health: pale when well, darker red as it goes)
        float f = (float)health / full;
        f       = f < 0 ? 0 : f > 1 ? 1 : f;
        body.shaderRGBA[0] = (byte)(150 + 60 * f);
        body.shaderRGBA[1] = (byte)(60 + 150 * f);
        body.shaderRGBA[2] = (byte)(55 + 150 * f);
        body.shaderRGBA[3] = 215;
    }

    memset(&rd, 0, sizeof(rd));
    rd.x       = (int)fx;
    rd.y       = (int)fy;
    rd.width   = (int)fw;
    rd.height  = (int)fh;
    rd.fov_y   = 30;
    rd.fov_x   = RAD2DEG(2.0f * atanf(tanf(DEG2RAD(rd.fov_y * 0.5f)) * fw / fh));
    rd.time    = cg.time;
    rd.rdflags = RDF_NOWORLDMODEL | RDF_NOFLARES;
    rd.farplaneColorOverride[0] = rd.farplaneColorOverride[1] = rd.farplaneColorOverride[2] = -1;
    cgi.R_ClearScene();
    cgi.R_AddRefEntityToScene(&body, ENTITYNUM_NONE);
    CG_PlayerBody_FigureSpots(&body, spot, got);
    {
        // in front of him, far enough off to take in all of him, his middle at the window's
        // (his height as the model stands: the head bone's place isn't the top of his helmet in every pose)
        float  top = 84, low = -2, mid, dist;
        vec3_t at;
        mid  = (top + low) * 0.5f;
        dist = (top - low) * 0.5f / tanf(DEG2RAD(rd.fov_y * 0.5f)) * 1.06f;
        VectorSet(at, 0, 0, mid);
        VectorSet(rd.vieworg, dist, 0, mid);
        VectorSet(rd.viewaxis[0], -1, 0, 0);
        VectorSet(rd.viewaxis[1], 0, -1, 0);
        VectorSet(rd.viewaxis[2], 0, 0, 1);
        (void)at;
    }
    HB_AddRifle(&body);
    // each hurt part's colour over it
    for (i = 0; i < HB_PARTS; i++) {
        refEntity_t m;
        byte        rgb[3];
        if (!got[i] || hb.damage[i] <= 0) {
            continue;
        }
        memset(&m, 0, sizeof(m));
        m.reType = RT_SPRITE;
        VectorCopy(spot[i], m.origin);
        m.origin[0] += 12;
        VectorCopy(m.origin, m.oldorigin);
        m.radius       = i == 2 || i == 3 ? 5.5f : i == 1 ? 2.6f : 3.6f;
        m.customShader = hbSpot;
        m.renderfx     = RF_DEPTHHACK | RF_FULLBRIGHT;
        m.scale        = 1;
        AxisClear(m.axis);
        HB_Colour(HB_Left(i), rgb);
        m.shaderRGBA[0] = rgb[0], m.shaderRGBA[1] = rgb[1], m.shaderRGBA[2] = rgb[2];
        m.shaderRGBA[3] = 190;
        cgi.R_AddRefEntityToScene(&m, ENTITYNUM_NONE);
    }
    cgi.R_SetColor(NULL);
    cgi.R_RenderScene(&rd);
}
