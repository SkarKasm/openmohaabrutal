/*
===========================================================================
Copyright (C) 2026 Brutally MoHAA contributors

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

// cg_ragdoll.cpp -- Brutally MoHAA: the dead fall as Jolt active ragdolls (HitReact)
//
// Ported from Brutally RealRTCW VR's cg_ragdoll.c (the HitReact host), for MoHAA's skeletal
// models: the same 3ds Max Biped bones, read through the engine's skeletor.
//
// When a body dies (the server sets EF_DEAD), its pose that frame becomes a HitReact body:
// 21 points from its Biped bones, each bone riding on one of 15 segments. HitReact plays the
// death (he fights for his feet by where he was shot, gives out, breaks his fall, goes limp)
// and every frame the bones are skinned from the physics and given to the skeletor, which the
// renderer, the tags and anything attached to him all read.
//
// Cvars:
//   cg_ragdolls            1: the dead are ragdolls (0: their death animations)
//   cg_ragdollActive       1: the dying fight for their feet (0: limp at death)
//   cg_ragdollStrength     the muscles' strength (1)
//   cg_ragdollMaxActive    at most this many fight at once (12)
//   cg_ragdollMax          at most this many ragdolls (32, the oldest give way)
//   cg_ragdollDebug        1: a line for each body made and freed, 2: and HitReact's own
//   cg_ragdollLiving       1: the living are knocked about too (stunned, knocked down, getting
//                          up), when the server says so (fgame g_hitreact.cpp, cg_hitreact.c)
//   cg_ragdollDeathAnim    1: a shot death is a ragdoll death shaped by one of MoHAA's own death
//                          animations: picked by where he was hit and where from (anim/killed.scr's
//                          choice), sampled on a skeleton of its own (never shown) and fed to the
//                          joints in local space only; held till the animation has him going down
//                          (cg_deathanims.h, measured with rd_deathanims), then fading to limp by
//                          cg_ragdollDeathTime, faster once he's off balance. 0: HitReact's own deaths
//   cg_ragdollDeathTime    seconds till he's limp (1.8)
//   cg_ragdollDeathStiff   how firmly the joints follow the animation (0.55: the bullet and gravity
//                          still own the body; 1: the animation as made)
//   cg_ragdollBlastThrow   how hard blasts throw bodies (0.4; 1: as hard as before, far too high)
//   cg_ragdollFlinchHits   1: a shot that doesn't kill or knock him down is a flinch: 0.3 s of
//                          stiff ragdoll chasing his animation, then eased back into it
//                          (0, the default: HitReact's ragdoll stun, the server holding him)
//   rd_deathanims [tiki] [extra]  prints how every death animation moves his body (DEATHANIM lines)
//   (the world, gravity, units and stepping are cg_physworld.cpp's)

#include "cg_local.h"
#include "cg_ragdoll.h"
#include "../hitreact/hitreact.h"
#include "cg_hitreact.h"

#define RD_MAX_RAGDOLLS  32
#define RD_MAX_BONES     160
#define RD_NAME_LEN      64
#define RD_HEAD_LEN      9.0f    // inches: the head bone to the top of the skull
#define RD_KILL_PUSH     110.0f  // inches/s: the fall away from the killer
#define RD_MAX_START_VEL 300.0f  // inches/s
#define RD_PENDING       16
#define RD_PENDING_MS    200     // a hit this long before the death counts as the one that killed
#define RD_FRESH_MS      1000    // seen alive this recently: he's just died (else he's been dead a while)
#define RD_LOST_MS       60000   // a body out of view this long gives its physics back
#define RD_REUSE_DIST    96.0f   // a body back in view within this of where it lay is the same one
#define RD_NECK_SHARE    0.75f   // of the head's turn against the chest, taken at the foot of the neck
#define RD_LIVING_KNOCK  0.25f   // a man alive braces against a bullet: a jolt he rocks with, not a throw
#define RD_LIVING_LOST_MS 1000   // a living body out of view this long goes back to his animation
#define RD_DOWN_LOST_MS  60000   // ...but not one lying there, down or dying: he'd be back where he was shot
#define RD_GETUP_MS      3200    // HitReact's get-up (hr_humanoid.c RD_GETUP_MS)...
#define RD_GETUP_BLEND   0.74f   // ...from this far in, eased into his animation
#define RD_RECOVER_MS    450     // came to on his feet: back into his animation (hr_humanoid.c)

// the points, as HitReact wants them, from these bones (after "Bip01 "), first found wins
static const char *rdPointBones[HR_P_COUNT][3] = {
    {"Pelvis",     NULL,        NULL       },
    {"Spine2",     "Spine3",    "Spine1"   },
    {"Neck",       "Neck1",     NULL       },
    {"Head",       NULL,        NULL       },
    {NULL,         NULL,        NULL       }, // HEADEND: made from the head bone
    {"L UpperArm", NULL,        NULL       },
    {"L Forearm",  NULL,        NULL       },
    {"L Hand",     NULL,        NULL       },
    {"L Finger2",  "L Finger1", "L Finger0"},
    {"R UpperArm", NULL,        NULL       },
    {"R Forearm",  NULL,        NULL       },
    {"R Hand",     NULL,        NULL       },
    {"R Finger2",  "R Finger1", "R Finger0"},
    {"L Thigh",    NULL,        NULL       },
    {"L Calf",     NULL,        NULL       },
    {"L Foot",     NULL,        NULL       },
    {"L Toe0",     "L Toe",     NULL       },
    {"R Thigh",    NULL,        NULL       },
    {"R Calf",     NULL,        NULL       },
    {"R Foot",     NULL,        NULL       },
    {"R Toe0",     "R Toe",     NULL       },
};

// each segment runs between two points, and turns its bones from the first point's bone down
static const struct {
    int from, to;
} rdSegments[HR_S_COUNT] = {
    {HR_P_PELVIS,    HR_P_NECK    }, // torso
    {HR_P_CHEST,     HR_P_NECK    }, // chest
    {HR_P_HEAD,      HR_P_HEADEND },
    {HR_P_LSHOULDER, HR_P_LELBOW  },
    {HR_P_LELBOW,    HR_P_LWRIST  },
    {HR_P_LWRIST,    HR_P_LHANDEND},
    {HR_P_RSHOULDER, HR_P_RELBOW  },
    {HR_P_RELBOW,    HR_P_RWRIST  },
    {HR_P_RWRIST,    HR_P_RHANDEND},
    {HR_P_LHIP,      HR_P_LKNEE   },
    {HR_P_LKNEE,     HR_P_LANKLE  },
    {HR_P_LANKLE,    HR_P_LTOE    },
    {HR_P_RHIP,      HR_P_RKNEE   },
    {HR_P_RKNEE,     HR_P_RANKLE  },
    {HR_P_RANKLE,    HR_P_RTOE    },
};

typedef struct {
    bool     inUse;
    bool     living; // alive: stunned, knocked down or getting up (HR_Living)
    hrBody_t hb; // (must not move while built: HitReact keeps a pointer to it)
    int      entityNum;
    dtiki_t *tiki;
    float    scale;
    int      startTime;
    int      lastSeen; // cg.time this body was last drawn
    int      lastState; // alive: CG_HitReact_State when last in a snapshot
    int      deadSentAt; // dead: when the server was last told where he lies, and where that was
    vec3_t   deadSent;
    int      tornAt;   // cut through the waist then
    int      tornMain; // ...which half his model is (a segment in it; -1: not cut through yet)
    int      torn;     // the segments torn off the ones they hung from (bits: a lift came down on him)
    vec3_t   deathOrigin;

    int           numBones;
    int           boneSeg[RD_MAX_BONES];
    int           segKeyBone[HR_S_COUNT];
    int           neckBone;
    unsigned char boneOnNeck[RD_MAX_BONES];
    vec3_t        bone0Axis[RD_MAX_BONES][3]; // world, as he died (columns)
    vec3_t        bone0Pos[RD_MAX_BONES];
    vec3_t        builtHips;      // (debug) dead a while: where his hips were made, and how far they went
    int           builtShown;
    vec3_t        boneAxis[RD_MAX_BONES][3];  // world, now
    vec3_t        bonePos[RD_MAX_BONES];

    // the death animation acting through the joints (cg_ragdollDeathAnim)
    bool  animDeath;
    int   animStart;
    float animTime;                       // seconds it drives him
    int   collapseAt;                     // off balance then: legs and spine give way (0: not yet)
    float collapseFrom;                   // their stiffness at that moment
    bool  haveTarget;
    float target[HRP_MAX_PARTS * 9];      // per part: where the animation has it (library space)
    int   deathAnim;                      // the death animation picked for him (-1: none), sampled apart
    float deathLen;                       // its length, seconds
    float deathHold;                      // seconds his joints hold their stiffness (till he's going down)
    float deathFallYaw;                   // which way the animation lays him (degrees from his front)
    float deathHipZ;                      // his hips above his feet as he died
    bool  deathNudged;                    // tipped the animation's way once, if he stuck half down
    const char *deathName;
    float       facingYaw;                // which way he faced (degrees), for where a shot came from

    // g_organDamage: shot through the neck (not the spine): locked up, then gone limp (RD_NeckDrive)
    int   neckLock;                       // cg.time it began (0: not)
    float neckTarget[HRP_MAX_PARTS * 9];  // the pose he locks in, head thrown back (library space)
    int   neckSpasm;                      // the next twitch
    int   neckHand;                       // the hand that tries for his throat first (HR_S_LHAND or HR_S_RHAND, 0: none)
    int   neckReach;                      // ...for this long (ms) before the lock
    int   neckSlack;                      // folded: his upper body held only loosely as it lies
    vec3_t neckWrist;                     // where that hand was the frame before (library space)
    int    neckWristAt;
    float blastPeak;                      // cg_ragdollDebug: how high a blast threw him (hips over where he stood)
    int   blastShown;

    // a flinch (cg_ragdollFlinchHits): alive, a moment in the physics
    bool flinch;
    int  flinchStart;

    // getting up with the game's animations (RD_GetUpAnimBegin)
    int    guAnim[2];                     // the second -1: only the one
    float  guFrom[2], guSpeed[2];
    int    guMs[2], guOut;
    float  guYaw;                         // radians
    vec3_t guOrigin;
    vec3_t guAxis[RD_MAX_BONES][3];       // the pose he lay in, world
    vec3_t guPos[RD_MAX_BONES];
} ragdoll_t;

typedef struct {
    int    entityNum;
    int    time;
    vec3_t point;
    vec3_t vel;
} rdPending_t;

typedef struct {
    int      time;      // last drawn alive
    vec3_t   origin;
    vec3_t   vel;
    dtiki_t *tiki;
    int      killerTime;
    vec3_t   killer;
} rdTrack_t;

static ragdoll_t   rdPool[RD_MAX_RAGDOLLS];
static rdPending_t rdPending[RD_PENDING];
static int         rdNextPending;

// the last blast that hurt each one
typedef struct {
    int    time;
    vec3_t origin;
    float  radius, speed;
} rdBlast_t;
static rdBlast_t   rdBlasts[MAX_GENTITIES];

// g_organDamage: what rounds went through each (CG_Ragdoll_Organ), while he lives
#define RD_ORG_BRAIN  1
#define RD_ORG_HEART  2
#define RD_ORG_LUNG_L 4
#define RD_ORG_LUNG_R 8
#define RD_ORG_LIVER  16
#define RD_ORG_NECK   32
#define RD_ORG_SPINE  64 // the spine in his neck
#define RD_ORG_KIDNEY_L 128
#define RD_ORG_KIDNEY_R 256
#define RD_ORG_SPLEEN 512
typedef struct {
    int time;      // last shot through something (0: nothing)
    int kinds;     // all of it so far
    int neckAt;    // the neck's artery, then
    int nextCough; // a lung: coughs blood again then
    int nextPump;  // the neck: the next beat of the artery
    int nextTry;   // down for good: tries to get up again then
    int downAt;    // down for good since then (0: not)
    int until;     // his wounds show till then, dead or alive (the bleed-out: g_organ*Time)
    int nextSound; // the next groan, gasp or cry
} rdOrgan_t;
static rdOrgan_t rdOrgan[MAX_GENTITIES];
static void RD_NeckLock(ragdoll_t *rd);
static void RD_ClearPoses(void);
static int  RD_DumpFind(const char *names, int n, const char *want);
#define RD_BLAST_MS 1000
static rdTrack_t   rdTrack[MAX_GENTITIES];
static float       rdBones[RD_MAX_BONES * 12]; // scratch: the engine's bones, and ours for it

// tikis that aren't human (no Biped pelvis, neck and shoulders): never tried again
static dtiki_t *rdNotHuman[32];
static int      rdNumNotHuman;

static cvar_t *cg_ragdolls;
static cvar_t *cg_ragdollActive;
static cvar_t *cg_ragdollStrength;
static cvar_t *cg_ragdollMaxActive;
static cvar_t *cg_ragdollMax;
static cvar_t *cg_ragdollDebug;
static cvar_t *cg_ragdollGravityRD;
static cvar_t *cg_ragdollRealWeightsRD;
static cvar_t *cg_ragdollLiving;
static cvar_t *cg_ragdollDeathAnim;
static cvar_t *cg_ragdollDeathTime;
static cvar_t *cg_ragdollDeathStiff;
static cvar_t *cg_ragdollBlastThrow;
static cvar_t *cg_ragdollFlinch;
static cvar_t *cg_ragdollArmCalm;
static cvar_t *cg_ragdollDyingFight;

/*
==============================================================================

Small helpers

==============================================================================
*/

static const char *RD_ShortName(const char *name)
{
    if (!Q_stricmpn(name, "Bip01 ", 6)) {
        return name + 6;
    }
    return name;
}

static float RD_In(float inches)
{
    return inches * CG_Physics_UnitsPerInch();
}

// light a body where it lies, but sampled a little above it: the light grid on the floor
// itself is dark (lying bodies came out near black)
static void RD_LightingOrigin(const ragdoll_t *rd, refEntity_t *model)
{
    int k = rd->segKeyBone[HR_S_TORSO] >= 0 ? rd->segKeyBone[HR_S_TORSO] : 0;

    VectorCopy(rd->bonePos[k], model->lightingOrigin);
    model->lightingOrigin[2] += RD_In(16.0f);
}

// model space -> world, by the entity's axes (columns)
static void RD_ToWorld(const refEntity_t *model, const float *in, vec3_t out)
{
    for (int k = 0; k < 3; k++) {
        out[k] = in[0] * model->axis[0][k] + in[1] * model->axis[1][k] + in[2] * model->axis[2][k];
    }
}

static void RD_ToModel(const refEntity_t *model, const vec3_t in, float *out)
{
    for (int k = 0; k < 3; k++) {
        out[k] = DotProduct(in, model->axis[k]);
    }
}

static void RD_Cvars(void)
{
    if (cg_ragdolls) {
        return;
    }
    cg_ragdolls             = cgi.Cvar_Get("cg_ragdolls", "1", CVAR_ARCHIVE);
    cg_ragdollActive        = cgi.Cvar_Get("cg_ragdollActive", "1", CVAR_ARCHIVE);
    cg_ragdollStrength      = cgi.Cvar_Get("cg_ragdollStrength", "1", CVAR_ARCHIVE);
    cg_ragdollMaxActive     = cgi.Cvar_Get("cg_ragdollMaxActive", "12", CVAR_ARCHIVE);
    cg_ragdollMax           = cgi.Cvar_Get("cg_ragdollMax", "32", CVAR_ARCHIVE);
    cg_ragdollDebug         = cgi.Cvar_Get("cg_ragdollDebug", "0", 0);
    cg_ragdollGravityRD     = cgi.Cvar_Get("cg_ragdollGravity", "500", CVAR_ARCHIVE);
    cg_ragdollRealWeightsRD = cgi.Cvar_Get("cg_ragdollRealWeights", "1", CVAR_ARCHIVE);
    cg_ragdollLiving        = cgi.Cvar_Get("cg_ragdollLiving", "1", CVAR_ARCHIVE);
    cg_ragdollDeathAnim     = cgi.Cvar_Get("cg_ragdollDeathAnim", "1", CVAR_ARCHIVE);
    cg_ragdollDeathTime     = cgi.Cvar_Get("cg_ragdollDeathTime", "1.8", CVAR_ARCHIVE);
    cg_ragdollDeathStiff    = cgi.Cvar_Get("cg_ragdollDeathStiff", "0.55", CVAR_ARCHIVE);
    cg_ragdollBlastThrow    = cgi.Cvar_Get("cg_ragdollBlastThrow", "0.4", CVAR_ARCHIVE);
    cg_ragdollFlinch        = cgi.Cvar_Get("cg_ragdollFlinchHits", "0", CVAR_ARCHIVE);
    cg_ragdollArmCalm       = cgi.Cvar_Get("cg_ragdollArmCalm", "1", CVAR_ARCHIVE);
    cg_ragdollDyingFight    = cgi.Cvar_Get("cg_ragdollDyingFight", "1", CVAR_ARCHIVE);
}

static void RD_HostPrint(const char *msg)
{
    cgi.Printf("%s", msg);
}

static void RD_Options(void)
{
    hrOptions_t o;

    o.gravity   = cg_ragdollGravityRD->value;
    o.active    = cg_ragdollActive->integer != 0;
    o.euphoria  = cg_ragdollActive->integer != 0;
    o.strength  = cg_ragdollStrength->value;
    o.maxActive = cg_ragdollMaxActive->integer;
    o.debug     = cg_ragdollDebug->integer > 1 ? 1 : 0;
    o.armCalm   = cg_ragdollArmCalm->value;
    HR_SetOptions(&o);
}

/*
==============================================================================

Bodies

==============================================================================
*/

static void RD_Free(ragdoll_t *rd)
{
    if (!rd->inUse) {
        return;
    }
    HR_BodyFree(&rd->hb);
    // (the skeletor goes back to his animation)
    cgi.TIKI_SetRagdollPose(rd->tiki, rd->entityNum, rd->scale, NULL, 0);
    if (cg_ragdollDebug && cg_ragdollDebug->integer) {
        cgi.Printf("ragdolls: body %d freed\n", rd->entityNum);
    }
    rd->inUse = false;
    memset(&rd->hb, 0, sizeof(rd->hb));
}

static ragdoll_t *RD_Find(int entityNum)
{
    for (int i = 0; i < RD_MAX_RAGDOLLS; i++) {
        if (rdPool[i].inUse && rdPool[i].entityNum == entityNum) {
            return &rdPool[i];
        }
    }
    return NULL;
}

static ragdoll_t *RD_Alloc(void)
{
    ragdoll_t *oldest = NULL;
    int        max    = cg_ragdollMax->integer;
    int        used   = 0;

    if (max < 1) {
        max = 1;
    } else if (max > RD_MAX_RAGDOLLS) {
        max = RD_MAX_RAGDOLLS;
    }

    for (int i = 0; i < RD_MAX_RAGDOLLS; i++) {
        if (rdPool[i].inUse) {
            used++;
            // (the dead before the living; the longest dead, preferring those out of view)
            if (oldest && rdPool[i].living != oldest->living) {
                if (oldest->living) {
                    oldest = &rdPool[i];
                }
                continue;
            }
            if (!oldest || (rdPool[i].lastSeen < cg.time - 1000) > (oldest->lastSeen < cg.time - 1000)
                || ((rdPool[i].lastSeen < cg.time - 1000) == (oldest->lastSeen < cg.time - 1000)
                    && rdPool[i].startTime < oldest->startTime)) {
                oldest = &rdPool[i];
            }
        }
    }

    if (used >= max && oldest) {
        RD_Free(oldest);
    }

    for (int i = 0; i < RD_MAX_RAGDOLLS; i++) {
        if (!rdPool[i].inUse) {
            return &rdPool[i];
        }
    }

    return NULL;
}

static bool RD_IsNotHuman(dtiki_t *tiki)
{
    for (int i = 0; i < rdNumNotHuman; i++) {
        if (rdNotHuman[i] == tiki) {
            return true;
        }
    }
    return false;
}

static void RD_MarkNotHuman(dtiki_t *tiki)
{
    if (rdNumNotHuman < (int)ARRAY_LEN(rdNotHuman)) {
        rdNotHuman[rdNumNotHuman++] = tiki;
    }
}

/*
=================
Animation-driven deaths (cg_ragdollDeathAnim)

MoHAA's directional death animations go on playing on the server (a headshot slump, a chest
stagger, a spin). The ragdoll starts from his pose and velocity at that moment, and each frame
its joints chase that animation's pose, parent to child only: nothing in world space holds him
up or turns him upright, so gravity, the bullet and walls move him while he acts it out. The
joints soften from full at the start to almost nothing over cg_ragdollDeathTime; once his weight
is past his feet, or his hips lean more than 35 degrees, the legs and spine lose most of what's
left within 0.15 s and he goes down.
=================
*/
#define RD_DEATH_FLOOR    0.05f   // the stiffness it fades to before he's let go
#define RD_COLLAPSE_MS    150     // off balance: legs and spine this long to lose 80% of it
#define RD_COLLAPSE_TILT  35.0f   // degrees from upright
#define RD_FLINCH_MS      300     // a flinch: this long chasing his animation, stiff...
#define RD_FLINCH_BLEND   200     // ...then eased back into it
#define RD_FLINCH_STIFF   0.85f
#define RD_FLINCH         100     // RD_Build's living: a flinch

#include "cg_deathanims.h"

static bool RD_DeathAnimOn(void)
{
    return cg_ragdollDeathAnim && cg_ragdollDeathAnim->integer && cg_ragdollActive && cg_ragdollActive->integer;
}

// which of the game's death animations fits this death: anim/killed.scr's choice by where he was hit
// and where it came from, so the body acts out what the animators made for that wound
static const char *RD_PickDeathName(int seg, const vec3_t dir, float facingYaw)
{
    float yaw = 0;
    int   r   = rand() % 100, r2 = rand() % 100;
    bool  front, back, right, left;

    if (dir && VectorLength(dir) > 0.01f) {
        // where the shot came from, round from his front (0: in front of him, +: his left)
        yaw = AngleNormalize180(RAD2DEG(atan2f(-dir[1], -dir[0])) - facingYaw);
    }
    front = yaw > -45 && yaw < 45;
    back  = yaw > 135 || yaw < -135;
    left  = yaw >= 45 && yaw <= 135;
    right = yaw <= -45 && yaw >= -135;

    switch (seg) {
    case HR_S_HEAD:
        if (front && r > 50) return "death_back";
        if (back && r > 70) return "death_head_flyforward";
        return r2 > 80 ? "death_headpistol" : r2 > 60 ? "death_twist" : r2 > 40 ? "death_shoot" : r2 > 20 ? "death_fall_to_knees" : "death_collapse";
    case HR_S_TORSO:
        if (front && r > 40) return "death_back";
        if (back && r > 70) return r2 > 50 ? "death_knockedup" : "death_run";
        return r2 > 40 ? "death_crotch" : "death_chest";
    case HR_S_LUPPER: case HR_S_LFORE: case HR_S_LHAND:
    case HR_S_RUPPER: case HR_S_RFORE: case HR_S_RHAND:
        if ((seg >= HR_S_RUPPER ? back || left : front || right) && r > 50) return "death_twist";
        return r2 > 70 ? "death_fall_back" : r2 > 40 ? "death_shoot" : "death_chest";
    case HR_S_LTHIGH: case HR_S_LCALF: case HR_S_LFOOT:
    case HR_S_RTHIGH: case HR_S_RCALF: case HR_S_RFOOT:
        if (back && r > 50) return "death_knockedup";
        return r > 70 ? "death_twist" : r > 40 ? "death_shoot" : "death_collapse";
    case HR_S_CHEST:
    default:
        if (front && r > 40) return r > 70 ? "death_knockedup" : "death_back";
        if (back && r > 60) return "death_run";
        return r2 > 70 ? "death_frontchoke" : r2 > 40 ? "death_shoot" : "death_chest";
    }
}

static void RD_DeathAnimStart(ragdoll_t *rd, float seconds, int seg = HR_S_CHEST, const float *dir = NULL)
{
    const char *name = RD_PickDeathName(seg, dir, rd->facingYaw);
    int         anim = -1;

    if (rd->tiki) {
        // one of the animations of that name that starts from standing, as he was
        int cand[16], nc = 0, na = cgi.TIKI_NumAnims(rd->tiki);
        for (int a = 0; a < na && nc < 16; a++) {
            const char *an = cgi.Anim_NameForNum(rd->tiki, a);
            float       len, best = 1e9f;
            int         standing = 1;
            if (!an || Q_stricmp(an, name)) {
                continue;
            }
            len = cgi.Anim_Time(rd->tiki, a);
            for (size_t i = 0; i < sizeof(rdDeathAnimData) / sizeof(rdDeathAnimData[0]); i++) {
                if (!Q_stricmp(rdDeathAnimData[i].name, name) && fabsf(rdDeathAnimData[i].len - len) < best) {
                    best     = fabsf(rdDeathAnimData[i].len - len);
                    standing = rdDeathAnimData[i].standing;
                }
            }
            if (standing) {
                cand[nc++] = a;
            }
        }
        anim = nc ? cand[rand() % nc] : cgi.Anim_Random(rd->tiki, name);
    }

    HR_DieAnimated(&rd->hb);
    rd->animDeath    = true;
    rd->animStart    = cg.time;
    rd->collapseAt   = 0;
    rd->collapseFrom = 1.0f;
    rd->haveTarget   = false;
    rd->deathAnim    = anim;
    rd->deathName    = name;
    rd->deathLen     = anim >= 0 ? cgi.Anim_Time(rd->tiki, anim) : 0;
    rd->deathHold    = 0.3f;
    rd->deathFallYaw = 0;
    rd->deathNudged  = false;
    {
        vec3_t hips;
        HR_GetPoint(&rd->hb, HR_P_PELVIS, hips);
        rd->deathHipZ = hips[2] - rd->deathOrigin[2];
    }
    float settled = 1.0f;
    if (anim >= 0) {
        // the animators' own timing: hold the joints while it has him going down, give out once
        // he's settled where it lays him
        float best = 1e9f;
        for (size_t i = 0; i < sizeof(rdDeathAnimData) / sizeof(rdDeathAnimData[0]); i++) {
            if (!Q_stricmp(rdDeathAnimData[i].name, name) && fabsf(rdDeathAnimData[i].len - rd->deathLen) < best) {
                best             = fabsf(rdDeathAnimData[i].len - rd->deathLen);
                settled          = rdDeathAnimData[i].settled;
                rd->deathFallYaw = rdDeathAnimData[i].fallYaw;
            }
        }
        settled       = settled > 0.3f ? settled : 0.3f;
        rd->deathHold = settled * 0.75f;
    }
    // limp by cg_ragdollDeathTime, or once the animation would have him lying still
    rd->animTime = seconds > settled + 0.5f ? seconds : settled + 0.5f;
    if (cg_ragdollDebug->integer) {
        cgi.Printf("ragdolls: body %d dies with %s (%.2f s, holds %.2f s, limp at %.2f s)\n", rd->entityNum, name, rd->deathLen, rd->deathHold, rd->animTime);
    }
}

static void RD_DeathAnimEnd(ragdoll_t *rd)
{
    rd->animDeath = false;
    if (rd->hb.phys) {
        HRP_RagdollTone(rd->hb.phys, NULL, NULL);
        HRP_RagdollDrive(rd->hb.phys, NULL, NULL, 0); // limp from here: a plain ragdoll
    }
}

// where the death animation has each part now (from his bones as the server's animation poses them)
// his latest shot still waiting to be used, if any
static const rdPending_t *RD_LastShot(int num)
{
    const rdPending_t *shot = NULL;
    for (int i = 0; i < RD_PENDING; i++) {
        if (rdPending[i].entityNum == num && cg.time >= rdPending[i].time && cg.time - rdPending[i].time < RD_PENDING_MS * 2) {
            if (!shot || rdPending[i].time > shot->time) {
                shot = &rdPending[i];
            }
        }
    }
    return shot;
}

static void RD_DeathAnimStartShot(ragdoll_t *rd, float seconds)
{
    const rdPending_t *shot = RD_LastShot(rd->entityNum);
    int                seg  = HR_S_CHEST;
    if (shot) {
        float best = 1e9f;
        for (int s = 0; s < HR_S_COUNT; s++) {
            vec3_t a, b, m;
            if (!rd->hb.segValid[s]) {
                continue;
            }
            HR_GetPoint(&rd->hb, rdSegments[s].from, a);
            HR_GetPoint(&rd->hb, rdSegments[s].to, b);
            VectorAdd(a, b, m);
            VectorScale(m, 0.5f, m);
            float d = Distance(m, shot->point);
            if (d < best) {
                best = d;
                seg  = s;
            }
        }
    }
    RD_DeathAnimStart(rd, seconds, seg, shot ? shot->vel : NULL);
}

static void RD_DeathAnimSample(ragdoll_t *rd, refEntity_t *model)
{
    static int  parents[RD_MAX_BONES];
    static char names[RD_MAX_BONES * RD_NAME_LEN];
    int         n, s;

    if (rd->animDeath && rd->deathAnim >= 0) {
        // the death animation he was given, on a skeleton of its own: the server's never shows
        refEntity_t pose;
        float       t = (cg.time - rd->animStart) * 0.001f;

        memset(&pose, 0, sizeof(pose));
        pose.tiki               = model->tiki;
        pose.entityNumber       = ENTITYNUM_NONE;
        pose.scale              = model->scale;
        pose.actionWeight       = 1;
        pose.frameInfo[0].index  = rd->deathAnim;
        pose.frameInfo[0].time   = t < rd->deathLen ? t : rd->deathLen;
        pose.frameInfo[0].weight = 1;
        cgi.TIKI_SetRagdollPose(model->tiki, ENTITYNUM_NONE, model->scale, NULL, 0);
        cgi.ForceUpdatePose(&pose);
        n = cgi.TIKI_GetSkeleton(model->tiki, ENTITYNUM_NONE, model->scale, RD_MAX_BONES, parents, names, RD_NAME_LEN, rdBones);
    } else {
        cgi.TIKI_SetRagdollPose(model->tiki, rd->entityNum, model->scale, NULL, 0);
        cgi.ForceUpdatePose(model);
        n = cgi.TIKI_GetSkeleton(model->tiki, rd->entityNum, model->scale, RD_MAX_BONES, parents, names, RD_NAME_LEN, rdBones);
    }
    if (n != rd->numBones) {
        return;
    }
    for (s = 0; s < HR_S_COUNT; s++) {
        int    key  = rd->segKeyBone[s];
        int    part = rd->hb.segPart[s];
        vec3_t axis[3];

        if (!rd->hb.segValid[s] || key < 0 || key >= n || part < 0 || part >= rd->hb.numParts) {
            continue;
        }
        for (int k = 0; k < 3; k++) {
            RD_ToWorld(model, rdBones + key * 12 + k * 3, axis[k]);
        }
        HR_PartTargetFromBone(&rd->hb, part, &axis[0][0], &rd->bone0Axis[key][0][0], rd->target + part * 9);
    }
    rd->haveTarget = true;
}

static float RD_SegMass(int s)
{
    switch (s) {
    case HR_S_TORSO:
        return 0.30f;
    case HR_S_CHEST:
        return 0.20f;
    case HR_S_HEAD:
        return 0.08f;
    case HR_S_LTHIGH:
    case HR_S_RTHIGH:
        return 0.10f;
    case HR_S_LCALF:
    case HR_S_RCALF:
        return 0.045f;
    case HR_S_LUPPER:
    case HR_S_RUPPER:
        return 0.03f;
    case HR_S_LFORE:
    case HR_S_RFORE:
        return 0.02f;
    default:
        return 0.012f;
    }
}

// is his weight still over his feet, and his hips near upright
static const char *rdBalanceWhy;
static bool RD_Balanced(const ragdoll_t *rd)
{
    vec3_t com = {0, 0, 0}, pelvis, neck, up;
    vec3_t foot[4];
    float  total = 0;
    int    s, i, n = 0, k0;
    static const int footPts[4] = {HR_P_LANKLE, HR_P_LTOE, HR_P_RANKLE, HR_P_RTOE};

    for (s = 0; s < HR_S_COUNT; s++) {
        vec3_t a, b;
        float  m = RD_SegMass(s);
        if (!rd->hb.segValid[s]) {
            continue;
        }
        HR_GetPoint(&rd->hb, rdSegments[s].from, a);
        HR_GetPoint(&rd->hb, rdSegments[s].to, b);
        for (i = 0; i < 3; i++) {
            com[i] += m * 0.5f * (a[i] + b[i]);
        }
        total += m;
    }
    if (total <= 0) {
        return false;
    }
    VectorScale(com, 1.0f / total, com);

    // the hips' lean
    HR_GetPoint(&rd->hb, HR_P_PELVIS, pelvis);
    HR_GetPoint(&rd->hb, HR_P_NECK, neck);
    VectorSubtract(neck, pelvis, up);
    if (VectorNormalize(up) > 1e-3f && up[2] < cosf(DEG2RAD(RD_COLLAPSE_TILT))) {
        rdBalanceWhy = va("hips lean %.0f deg", RAD2DEG(acosf(up[2] > 1 ? 1 : up[2])));
        return false;
    }

    // the feet's outline on the floor: is the weight over it (with a little slack)
    for (i = 0; i < 4; i++) {
        if (rd->hb.hasPoint[footPts[i]]) {
            HR_GetPoint(&rd->hb, footPts[i], foot[n++]);
        }
    }
    if (n < 2) {
        return true;
    }
    {
        // the hull of the foot points (at most four, counter-clockwise: Andrew's monotone
        // chain), then the weight's place against each edge
        vec3_t pts[4], hull[8];
        int    h = 0;
        memcpy(pts, foot, sizeof(vec3_t) * n);
        for (i = 1; i < n; i++) {
            for (int j = i; j > 0 && (pts[j][0] < pts[j - 1][0] || (pts[j][0] == pts[j - 1][0] && pts[j][1] < pts[j - 1][1])); j--) {
                vec3_t tmp;
                VectorCopy(pts[j], tmp);
                VectorCopy(pts[j - 1], pts[j]);
                VectorCopy(tmp, pts[j - 1]);
            }
        }
#define RD_CROSS(o, a, b) (((a)[0] - (o)[0]) * ((b)[1] - (o)[1]) - ((a)[1] - (o)[1]) * ((b)[0] - (o)[0]))
        for (i = 0; i < n; i++) {
            while (h >= 2 && RD_CROSS(hull[h - 2], hull[h - 1], pts[i]) <= 0) {
                h--;
            }
            VectorCopy(pts[i], hull[h]); // (a macro: not h++ inside it)
            h++;
        }
        for (i = n - 2, k0 = h + 1; i >= 0; i--) {
            while (h >= k0 && RD_CROSS(hull[h - 2], hull[h - 1], pts[i]) <= 0) {
                h--;
            }
            VectorCopy(pts[i], hull[h]); // (a macro: not h++ inside it)
            h++;
        }
        h--; // (the last is the first again)
#undef RD_CROSS

        const float slack = RD_In(2.5f);
        if (h < 3) {
            // the feet in a line: within a few inches of it
            vec3_t d, e;
            VectorSubtract(pts[n - 1], pts[0], d);
            d[2] = 0;
            VectorSubtract(com, pts[0], e);
            e[2]      = 0;
            float len = VectorNormalize(d);
            float t   = DotProduct(e, d);
            t         = t < 0 ? 0 : (t > len ? len : t);
            VectorMA(e, -t, d, e);
            rdBalanceWhy = "weight off the line of his feet";
            return VectorLength(e) <= slack + RD_In(3.0f);
        }
        for (i = 0; i < h; i++) {
            const float *a = hull[i], *b = hull[(i + 1) % h];
            float        ex = b[0] - a[0], ey = b[1] - a[1];
            float        len = sqrtf(ex * ex + ey * ey);
            if (len < 1e-3f) {
                continue;
            }
            // counter-clockwise: inside is to the left of each edge, outside to the right
            float out = ((com[0] - a[0]) * ey - (com[1] - a[1]) * ex) / len;
            if (out > slack) {
                rdBalanceWhy = va("weight %.1f past his feet", out);
                return false;
            }
        }
    }
    return true;
}

// the joints this frame: the animation's pose, as stiff as the time and his balance leave them
static void RD_DeathAnimDrive(ragdoll_t *rd)
{
    float strength[HRP_MAX_PARTS], hz[HRP_MAX_PARTS], tq[HRP_MAX_PARTS];
    float t = (cg.time - rd->animStart) * 0.001f / rd->animTime, base, legs;

    if (!rd->hb.phys || t >= 1.0f || cg.time < rd->animStart) {
        RD_DeathAnimEnd(rd);
        return;
    }
    if (!rd->haveTarget) {
        return; // (not drawn yet this death: next frame)
    }
    {
        // his joints hold the animation's pose (at cg_ragdollDeathStiff, so the bullet and gravity
        // still own him) while it has him on his way down, then give out to limp
        float peak = cg_ragdollDeathStiff->value > 0.05f ? (cg_ragdollDeathStiff->value < 1 ? cg_ragdollDeathStiff->value : 1) : 0.05f;
        float secs = (cg.time - rd->animStart) * 0.001f;
        float f    = secs <= rd->deathHold ? 0 : (secs - rd->deathHold) / (rd->animTime - rd->deathHold);
        f          = f > 1 ? 1 : f;
        base       = RD_DEATH_FLOOR + (peak - RD_DEATH_FLOOR) * powf(1.0f - f, 1.3f);
    }
    if (!rd->deathNudged && (cg.time - rd->animStart) * 0.001f >= rd->deathHold) {
        // the animation has him down by now: if he's stuck half way (on his knees, propped up),
        // tip his chest the way it lays him, as the animators' pose would carry him over
        vec3_t hips, chest, vel;
        float  yaw;
        rd->deathNudged = true;
        HR_GetPoint(&rd->hb, HR_P_PELVIS, hips);
        if (rd->deathHipZ > 1 && hips[2] - rd->deathOrigin[2] > rd->deathHipZ * 0.45f) {
            HR_GetPoint(&rd->hb, HR_P_CHEST, chest);
            yaw    = DEG2RAD(rd->facingYaw + rd->deathFallYaw);
            vel[0] = cosf(yaw) * RD_In(55);
            vel[1] = sinf(yaw) * RD_In(55);
            vel[2] = 0;
            HR_BodyShot(&rd->hb, chest, vel);
            if (cg_ragdollDebug->integer) {
                cgi.Printf("ragdolls: body %d still half up %d ms in (hips %.0f of %.0f): tipped %.0f deg his way\n", rd->entityNum, cg.time - rd->animStart, hips[2] - rd->deathOrigin[2], rd->deathHipZ, rd->deathFallYaw);
            }
        }
    }
    if (!rd->collapseAt && !RD_Balanced(rd)) {
        rd->collapseAt   = cg.time ? cg.time : 1;
        rd->collapseFrom = base;
        if (cg_ragdollDebug->integer) {
            cgi.Printf("ragdolls: body %d off balance %d ms into his death: %s\n", rd->entityNum, cg.time - rd->animStart, rdBalanceWhy ? rdBalanceWhy : "?");
        }
    }
    legs = base;
    if (rd->collapseAt) {
        float c = (cg.time - rd->collapseAt) / (float)RD_COLLAPSE_MS;
        c       = c > 1 ? 1 : c;
        legs    = rd->collapseFrom * (1.0f - 0.8f * c);
        legs    = legs < base ? legs : base;
    }
    for (int i = 0; i < rd->hb.numParts; i++) {
        int   seg = rd->hb.partSeg[i];
        bool  lower = seg == HR_S_TORSO || seg == HR_S_CHEST || seg == HR_S_LTHIGH || seg == HR_S_LCALF
                  || seg == HR_S_LFOOT || seg == HR_S_RTHIGH || seg == HR_S_RCALF || seg == HR_S_RFOOT;
        float k = lower ? legs : base;
        strength[i] = k;
        hz[i]       = 1.5f + 6.5f * k; // (firm enough to act it out, slack at the end)
        tq[i]       = 1.0f;
    }
    HRP_RagdollTone(rd->hb.phys, hz, tq);
    HRP_RagdollDrive(rd->hb.phys, rd->target, strength, 1.0f);

    if (cg_ragdollDebug->integer) {
        // how far the animation has turned his trunk and thighs from where he died, and his
        // hips' height: is it acting the death out
        static int next;
        if (cg.time >= next || cg.time < next - 1000) {
            float  turn[3];
            int    segs[3] = {HR_S_CHEST, HR_S_LTHIGH, HR_S_RTHIGH};
            vec3_t hips;
            for (int j = 0; j < 3; j++) {
                int          part = rd->hb.segPart[segs[j]];
                const float *a = rd->target + part * 9, *b = &rd->hb.part0Axis[part][0][0];
                float        tr = 0;
                for (int q = 0; q < 3; q++) {
                    tr += a[q * 3 + 0] * b[q * 3 + 0] + a[q * 3 + 1] * b[q * 3 + 1] + a[q * 3 + 2] * b[q * 3 + 2];
                }
                float c = (tr - 1) * 0.5f;
                c       = c > 1 ? 1 : (c < -1 ? -1 : c);
                turn[j] = RAD2DEG(acosf(c));
            }
            HR_GetPoint(&rd->hb, HR_P_PELVIS, hips);
            cgi.Printf(
                "ragdolls: body %d dying (%s) %d ms: stiffness %.2f legs %.2f, animation turned chest %.0f thighs %.0f %.0f deg, hips at %.0f%s\n",
                rd->entityNum, rd->deathName ? rd->deathName : "?", cg.time - rd->animStart, base, legs, turn[0], turn[1], turn[2], hips[2], rd->collapseAt ? ", collapsing" : ""
            );
            next = cg.time + 150;
        }
    }
}

// a flinch this frame: stiff after his animation, then let go; true when it's over
static bool RD_FlinchDrive(ragdoll_t *rd)
{
    float strength[HRP_MAX_PARTS], hz[HRP_MAX_PARTS], tq[HRP_MAX_PARTS];
    int   t = cg.time - rd->flinchStart;

    if (!rd->hb.phys || t < 0 || t >= RD_FLINCH_MS + RD_FLINCH_BLEND) {
        return true;
    }
    if (!rd->haveTarget) {
        return false;
    }
    for (int i = 0; i < rd->hb.numParts; i++) {
        strength[i] = RD_FLINCH_STIFF;
        hz[i]       = 1.5f + 8.5f * RD_FLINCH_STIFF;
        tq[i]       = 1.0f;
    }
    HRP_RagdollTone(rd->hb.phys, hz, tq);
    HRP_RagdollDrive(rd->hb.phys, rd->target, strength, 1.0f);
    return false;
}

/*
=================
RD_Build

His pose now (the frame he died in) becomes a HitReact body
=================
*/
static bool RD_Build(ragdoll_t *rd, centity_t *cent, refEntity_t *model, bool fresh, int living)
{
    rd->facingYaw = cent->lerpAngles[YAW];
    rd->deathAnim = -1;
    rd->deathName = NULL;
    rd->neckLock  = 0;
    rd->neckHand  = 0;
    rd->neckReach = 0;
    rd->neckSlack = 0;
    rd->neckWristAt = 0;
    rd->blastPeak = 0;
    rd->blastShown = 0;
    rd->lastState  = living;
    rd->deadSentAt = 0;
    rd->torn       = 0;
    rd->tornAt     = 0;
    rd->tornMain   = -1;
    static int    parents[RD_MAX_BONES];
    static char   names[RD_MAX_BONES * RD_NAME_LEN];
    float         points[HR_P_COUNT][3];
    unsigned char hasPoint[HR_P_COUNT];
    unsigned char segValid[HR_S_COUNT];
    int           pointBone[HR_P_COUNT];
    vec3_t        vel, push;
    int           n, i, k, s, b;
    int           num = cent->currentState.number;

    // the animation's pose, as it would be drawn this frame
    cgi.TIKI_SetRagdollPose(model->tiki, num, model->scale, NULL, 0);
    cgi.ForceUpdatePose(model);
    n = cgi.TIKI_GetSkeleton(model->tiki, num, model->scale, RD_MAX_BONES, parents, names, RD_NAME_LEN, rdBones);
    if (n <= 0 || n > RD_MAX_BONES) {
        RD_MarkNotHuman(model->tiki);
        return false;
    }

    memset(rd, 0, sizeof(*rd));
    rd->numBones = n;
    rd->builtShown = 1;

    for (i = 0; i < n; i++) {
        const float *bm = rdBones + i * 12;
        // each bone's axes (rows in the engine's matrix) and origin, into the world
        for (k = 0; k < 3; k++) {
            RD_ToWorld(model, bm + k * 3, rd->bone0Axis[i][k]);
        }
        RD_ToWorld(model, bm + 9, rd->bone0Pos[i]);
        VectorAdd(rd->bone0Pos[i], model->origin, rd->bone0Pos[i]);
    }

    // the points
    memset(hasPoint, 0, sizeof(hasPoint));
    for (k = 0; k < HR_P_COUNT; k++) {
        pointBone[k] = -1;
        for (s = 0; s < 3 && pointBone[k] < 0; s++) {
            const char *want = rdPointBones[k][s];
            if (!want) {
                break;
            }
            for (i = 0; i < n; i++) {
                if (!Q_stricmp(RD_ShortName(names + i * RD_NAME_LEN), want)) {
                    pointBone[k] = i;
                    break;
                }
            }
        }
        if (pointBone[k] >= 0) {
            VectorCopy(rd->bone0Pos[pointBone[k]], points[k]);
            hasPoint[k] = 1;
        }
    }
    if (!hasPoint[HR_P_PELVIS] || !hasPoint[HR_P_NECK] || !hasPoint[HR_P_LSHOULDER] || !hasPoint[HR_P_RSHOULDER]) {
        RD_MarkNotHuman(model->tiki); // not a Biped (dogs, vehicles...)
        return false;
    }

    // dead a while, and his game body was laid where his ragdoll's hips came to rest (HR_PlaceBody,
    // EF_HR_DOWNED on the dead): his death animation's pose is drawn about that place, not his
    // hips. Built as it is, he'd lie a stride off from where he fell (on top of the man beside
    // him, who it then shoved along the ground), and further each time the game was loaded
    if (!fresh && !living && (cent->currentState.eFlags & (EF_DEAD | EF_HR_DOWNED)) == (EF_DEAD | EF_HR_DOWNED)) {
        vec3_t d;
        VectorSubtract(cent->lerpOrigin, rd->bone0Pos[pointBone[HR_P_PELVIS]], d);
        d[2] = 0;
        if (VectorLength(d) > RD_In(2.0f) && VectorLength(d) < RD_In(80.0f)) {
            for (i = 0; i < n; i++) {
                VectorAdd(rd->bone0Pos[i], d, rd->bone0Pos[i]);
            }
            for (k = 0; k < HR_P_COUNT; k++) {
                if (hasPoint[k]) {
                    VectorAdd(points[k], d, points[k]);
                }
            }
        }
    }
    if (!hasPoint[HR_P_CHEST]) {
        // between the pelvis and the neck, two thirds up
        for (k = 0; k < 3; k++) {
            points[HR_P_CHEST][k] = points[HR_P_PELVIS][k] + (points[HR_P_NECK][k] - points[HR_P_PELVIS][k]) * 0.66f;
        }
        hasPoint[HR_P_CHEST] = 1;
    }

    // the top of the skull: along the head bone's axis that points away from the neck
    if (hasPoint[HR_P_HEAD]) {
        vec3_t up, along;
        float  best = 0;
        int    hb   = pointBone[HR_P_HEAD];

        VectorSubtract(points[HR_P_HEAD], points[HR_P_NECK], up);
        if (VectorNormalize(up) < 1e-3f) {
            VectorCopy(model->axis[2], up);
        }
        VectorCopy(up, along);
        for (k = 0; k < 3; k++) {
            vec3_t ax;
            float  c;
            VectorCopy(rd->bone0Axis[hb][k], ax);
            VectorNormalize(ax);
            c = DotProduct(ax, up);
            if (fabs(c) > fabs(best)) {
                best = c;
                VectorScale(ax, c < 0 ? -1 : 1, along);
            }
        }
        if (fabs(best) > 0.5f) {
            VectorCopy(along, up);
        }
        VectorMA(points[HR_P_HEAD], RD_In(RD_HEAD_LEN), up, points[HR_P_HEADEND]);
        hasPoint[HR_P_HEADEND] = 1;
    }

    // hand ends and toes the skeleton hasn't got
    for (s = 0; s < 2; s++) {
        int wrist = s ? HR_P_RWRIST : HR_P_LWRIST, elbow = s ? HR_P_RELBOW : HR_P_LELBOW;
        int end   = s ? HR_P_RHANDEND : HR_P_LHANDEND;
        int ankle = s ? HR_P_RANKLE : HR_P_LANKLE, toe = s ? HR_P_RTOE : HR_P_LTOE;

        if (!hasPoint[end] && hasPoint[wrist] && hasPoint[elbow]) {
            vec3_t d;
            VectorSubtract(points[wrist], points[elbow], d);
            if (VectorNormalize(d) > 1e-3f) {
                VectorMA(points[wrist], RD_In(4.0f), d, points[end]);
                hasPoint[end] = 1;
            }
        }
        if (!hasPoint[toe] && hasPoint[ankle]) {
            vec3_t fwd;
            VectorCopy(model->axis[0], fwd);
            fwd[2] = 0;
            if (VectorNormalize(fwd) > 1e-3f) {
                VectorMA(points[ankle], RD_In(5.0f), fwd, points[toe]);
                hasPoint[toe] = 1;
            }
        }
    }

    // segments: which are there, and the bone each one turns from
    // (parents come before their children in HitReact's order)
    for (s = 0; s < HR_S_COUNT; s++) {
        int parent = HR_SegmentParent(s);
        rd->segKeyBone[s] = s == HR_S_TORSO ? pointBone[HR_P_PELVIS] : pointBone[rdSegments[s].from];
        segValid[s]       = s == HR_S_TORSO
                      || (rd->segKeyBone[s] >= 0 && hasPoint[rdSegments[s].from] && hasPoint[rdSegments[s].to]
                          && parent >= 0 && parent < s && segValid[parent]);
        if (s == HR_S_CHEST && rd->segKeyBone[s] == rd->segKeyBone[HR_S_TORSO]) {
            segValid[s] = 0; // (the chest only if it's its own bone, not the pelvis's)
        }
    }
    for (i = 0; i < n; i++) {
        rd->boneSeg[i] = HR_S_TORSO;
        for (b = i; b >= 0 && b < n; b = parents[b]) {
            for (s = 1; s < HR_S_COUNT; s++) {
                if (segValid[s] && rd->segKeyBone[s] == b) {
                    break;
                }
            }
            if (s < HR_S_COUNT) {
                rd->boneSeg[i] = s;
                break;
            }
        }
    }

    // the neck: its bone, and what turns with it short of the head (the collar bones, and the
    // arms on them, may hang off the neck in a Biped: they stay the chest's and the arms' own)
    rd->neckBone = pointBone[HR_P_NECK];
    for (i = 0; rd->neckBone >= 0 && i < n; i++) {
        if (rd->boneSeg[i] != rd->boneSeg[rd->neckBone]) {
            continue;
        }
        for (b = i; b >= 0 && b < n; b = parents[b]) {
            if (Q_stristr(names + b * RD_NAME_LEN, "Clavicle")) {
                break;
            }
            if (b == rd->neckBone) {
                rd->boneOnNeck[i] = 1;
                break;
            }
        }
    }

    // how he was moving, and a fall away from his killer (alive: neither, he's on his feet)
    VectorClear(vel);
    VectorClear(push);
    if (fresh && !living) {
        rdTrack_t *t = &rdTrack[num];
        float      maxv = RD_In(RD_MAX_START_VEL);

        VectorCopy(t->vel, vel);
        if (VectorLength(vel) > maxv) {
            VectorNormalize(vel);
            VectorScale(vel, maxv, vel);
        }

        if (t->killerTime && cg.time - t->killerTime < 2000) {
            VectorSubtract(cent->lerpOrigin, t->killer, push);
        } else if (num != cg.snap->ps.clientNum) {
            VectorSubtract(cent->lerpOrigin, cg.predicted_player_state.origin, push);
            if (VectorLength(push) > 3000) {
                VectorClear(push);
            }
        }
        push[2] = 0;
        if (VectorNormalize(push) > 1e-3f) {
            VectorScale(push, RD_In(RD_KILL_PUSH), push);
        }
    }

    VectorCopy(cent->lerpOrigin, rd->deathOrigin);
    HR_BodySetSkeleton(&rd->hb, rd, num, &points[0][0], hasPoint, segValid, vel, push, rd->deathOrigin);
    if (!HR_BodyBuild(&rd->hb, cg_ragdollRealWeightsRD->integer != 0)) {
        HR_BodyFree(&rd->hb);
        memset(&rd->hb, 0, sizeof(rd->hb));
        return false;
    }

    rd->inUse     = true;
    rd->entityNum = num;
    rd->tiki      = model->tiki;
    rd->scale     = model->scale;
    rd->startTime = cg.time;
    rd->lastSeen  = cg.time;
    memcpy(rd->boneAxis, rd->bone0Axis, sizeof(rd->boneAxis));
    memcpy(rd->bonePos, rd->bone0Pos, sizeof(rd->bonePos));

    rdBlast_t *blast = NULL;
    if (num >= 0 && num < MAX_GENTITIES && rdBlasts[num].time && cg.time >= rdBlasts[num].time
        && cg.time - rdBlasts[num].time < RD_BLAST_MS) {
        blast = &rdBlasts[num];
    }

    if (living) {
        // alive: the shot that stunned him (kept a moment, it came just before the server's
        // word), braced against; knocked down, or stunned on his feet
        rdPending_t *shot = NULL;
        rd->living        = true;
        for (i = 0; i < RD_PENDING; i++) {
            if (rdPending[i].entityNum == num && cg.time - rdPending[i].time < RD_PENDING_MS * 2) {
                if (!shot || rdPending[i].time > shot->time) {
                    shot = &rdPending[i];
                }
            }
        }
        if (shot) {
            vec3_t v;
            VectorScale(shot->vel, RD_LIVING_KNOCK, v);
            HR_BodyShot(&rd->hb, shot->point, v);
            shot->entityNum = -1;
        } else {
            // (no word of the bullet, multiplayer or a blast: a jolt in the chest from the
            // player's side)
            vec3_t d;
            VectorSubtract(cent->lerpOrigin, cg.predicted_player_state.origin, d);
            d[2] = 0;
            if (VectorNormalize(d) < 1e-3f) {
                VectorCopy(model->axis[0], d);
                VectorNegate(d, d);
            }
            VectorScale(d, RD_In(300.0f) * RD_LIVING_KNOCK, d);
            HR_BodyShot(&rd->hb, points[HR_P_CHEST], d);
        }
        if (living == RD_FLINCH) {
            // a flinch: no behaviour of the library's, his animation through the joints
            HR_DieAnimated(&rd->hb);
            rd->flinch      = true;
            rd->flinchStart = cg.time;
            rd->haveTarget  = false;
        } else if (living == CG_HR_DOWNED) {
            HR_KnockDown(&rd->hb);
            if (blast) { // off his feet, and away from it
                HR_BodyBlast(&rd->hb, blast->origin, blast->radius, RD_In(blast->speed) * 0.6f);
                blast->time = 0;
            }
        } else {
            HR_Stun(&rd->hb);
        }
    } else if (!fresh) {
        // dead a while (back in view, or after a load): he just lies there
        rd->hb.blasted = 1;
        HR_Die(&rd->hb, -1, NULL);
        // (asleep until something touches him: rebuilt in his death animation's pose, not the one
        // his ragdoll lay in, he may lie a little into the floor or across the man beside him, and
        // the push out of it slid them both along the ground)
        HRP_RagdollSleep(rd->hb.phys);
        HR_PointToHost(rd->hb.p[HR_P_PELVIS], rd->builtHips);
        rd->builtShown = cg_ragdollDebug->integer ? 0 : 1;
    } else if (blast) {
        // killed by it: limp, and thrown
        rd->hb.blasted = 1;
        HR_Die(&rd->hb, -1, NULL);
        HR_BodyBlast(&rd->hb, blast->origin, blast->radius, RD_In(blast->speed));
        blast->time = 0;
    } else {
        rdPending_t *shot = NULL;
        for (i = 0; i < RD_PENDING; i++) {
            if (rdPending[i].entityNum == num && cg.time - rdPending[i].time < RD_PENDING_MS) {
                if (!shot || rdPending[i].time > shot->time) {
                    shot = &rdPending[i];
                }
            }
        }
        int part = -1;
        if (shot) {
            part = HR_BodyShot(&rd->hb, shot->point, shot->vel);
        }
        if (rdOrgan[num].time && rdOrgan[num].neckAt && cg.time - rdOrgan[num].neckAt < 2000) {
            // shot through the neck: the game counts him dead, his body locks up and folds
            HR_DieAnimated(&rd->hb);
            RD_NeckLock(rd);
        } else if (RD_DeathAnimOn()) {
            // his own death animation, acted out (a headshot gives out sooner)
            float secs = cg_ragdollDeathTime->value;
            int seg = part >= 0 ? rd->hb.partSeg[part] : HR_S_CHEST;
            if (seg == HR_S_HEAD) {
                secs *= 0.7f;
            }
            RD_DeathAnimStart(rd, secs, seg, shot ? shot->vel : NULL);
        } else if (shot) {
            HR_Die(&rd->hb, part, shot->point);
        } else {
            HR_Die(&rd->hb, -1, NULL);
        }
        if (shot) {
            shot->entityNum = -1;
        }
    }

    if (cg_ragdollDebug->integer) {
        int numPoints = 0, numSegs = 0;
        for (k = 0; k < HR_P_COUNT; k++) {
            numPoints += hasPoint[k];
        }
        for (s = 0; s < HR_S_COUNT; s++) {
            numSegs += rd->hb.segValid[s];
        }
        cgi.Printf(
            "ragdolls: body %d (%s): %d bones, %d of %d points, %d of %d segments%s\n",
            num,
            cgi.TIKI_Name(model->tiki),
            n,
            numPoints,
            HR_P_COUNT,
            numSegs,
            HR_S_COUNT,
            living == CG_HR_DOWNED ? ", knocked down"
            : living == RD_FLINCH  ? ", flinching"
            : living           ? ", stunned"
            : fresh            ? ""
                               : ", dead a while"
        );
    }

    return true;
}

/*
=================
RD_Skin

The bones from where the physics has the parts (HitReact's README: Skinning), with the neck
taking most of the head's turn where it leaves the shoulders
=================
*/
static void RD_Skin(ragdoll_t *rd)
{
    float  rot[HRP_MAX_PARTS][3][3];
    vec3_t pos[HRP_MAX_PARTS], pos0[HRP_MAX_PARTS];
    vec3_t neckPos;
    bool   haveNeck = false;
    int    i, j;

    for (j = 0; j < rd->hb.numParts && j < HRP_MAX_PARTS; j++) {
        memcpy(rot[j], rd->hb.partRot[j], sizeof(rot[j])); // (rotations are the same in both spaces: z up)
        HR_PointToHost(rd->hb.partPos[j], pos[j]);
        HR_PointToHost(rd->hb.part0Pos[j], pos0[j]);
    }

    for (i = 0; i < rd->numBones; i++) {
        vec3_t rel;

        j = rd->hb.segPart[rd->boneSeg[i]];
        if (j < 0 || j >= rd->hb.numParts) {
            continue;
        }
        HR_MatMul(rot[j], rd->bone0Axis[i], rd->boneAxis[i]);
        VectorSubtract(rd->bone0Pos[i], pos0[j], rel);
        HR_MatVec(rot[j], rel, rd->bonePos[i]);
        VectorAdd(rd->bonePos[i], pos[j], rd->bonePos[i]);
        if (i == rd->neckBone) {
            VectorCopy(rd->bonePos[i], neckPos);
            haveNeck = true;
        }
    }

    // the neck as a joint of its own (RTCW's RD_NeckBones)
    if (haveNeck && rd->hb.segValid[HR_S_HEAD] && rd->segKeyBone[HR_S_HEAD] >= 0) {
        int    hb = rd->segKeyBone[HR_S_HEAD];
        int    pc = rd->hb.segPart[rd->boneSeg[rd->neckBone]];
        int    ph = rd->hb.segPart[HR_S_HEAD];
        float  rn[3][3];
        vec3_t rel, top;

        if (pc >= 0 && ph >= 0 && pc < rd->hb.numParts && ph < rd->hb.numParts) {
            HR_RotLerp(rot[pc], rot[ph], RD_NECK_SHARE, rn);
            VectorSubtract(rd->bone0Pos[hb], rd->bone0Pos[rd->neckBone], rel);
            HR_MatVec(rn, rel, top);
            VectorAdd(top, neckPos, top); // where the head sits
            for (i = 0; i < rd->numBones; i++) {
                if (rd->boneSeg[i] == HR_S_HEAD) {
                    HR_MatMul(rot[ph], rd->bone0Axis[i], rd->boneAxis[i]);
                    VectorSubtract(rd->bone0Pos[i], rd->bone0Pos[hb], rel);
                    HR_MatVec(rot[ph], rel, rd->bonePos[i]);
                    VectorAdd(rd->bonePos[i], top, rd->bonePos[i]);
                } else if (rd->boneOnNeck[i]) {
                    HR_MatMul(rn, rd->bone0Axis[i], rd->boneAxis[i]);
                    VectorSubtract(rd->bone0Pos[i], rd->bone0Pos[rd->neckBone], rel);
                    HR_MatVec(rn, rel, rd->bonePos[i]);
                    VectorAdd(rd->bonePos[i], neckPos, rd->bonePos[i]);
                }
            }
        }
    }
}

/*
=================
RD_SkinHalf

Taken in two: the bones as one of the halves has them (seg: a segment in it). The other half's go
with the bone they were joined to, as if it still were: their flesh isn't in this half, but the cloth
round the cut hangs on them too, and was drawn out between the two
=================
*/
static const int rdSegParent[HR_S_COUNT] = {
    -1, HR_S_TORSO, HR_S_CHEST, HR_S_CHEST, HR_S_LUPPER, HR_S_LFORE, HR_S_CHEST, HR_S_RUPPER, HR_S_RFORE,
    HR_S_TORSO, HR_S_LTHIGH, HR_S_LCALF, HR_S_TORSO, HR_S_RTHIGH, HR_S_RCALF
};

static int RD_HalfOf(ragdoll_t *rd, int seg)
{
    while (seg > 0 && !(rd->torn & (1 << seg))) {
        seg = rdSegParent[seg];
    }
    return seg;
}

static void RD_SkinHalf(ragdoll_t *rd, int seg, vec3_t (*axis)[3], vec3_t *pos)
{
    const int half = RD_HalfOf(rd, seg);

    for (int i = 0; i < rd->numBones; i++) {
        int    q = rd->boneSeg[i], j;
        vec3_t rel, p, p0;

        memcpy(axis[i], rd->boneAxis[i], sizeof(axis[i]));
        VectorCopy(rd->bonePos[i], pos[i]);
        if (RD_HalfOf(rd, q) == half) {
            continue;
        }
        while (q > 0 && RD_HalfOf(rd, q) != half) {
            q = rdSegParent[q];
        }
        if (RD_HalfOf(rd, q) != half) {
            q = half;
        }
        j = rd->hb.segPart[q];
        if (j < 0 || j >= rd->hb.numParts) {
            continue;
        }
        HR_PointToHost(rd->hb.partPos[j], p);
        HR_PointToHost(rd->hb.part0Pos[j], p0);
        HR_MatMul(rd->hb.partRot[j], rd->bone0Axis[i], axis[i]);
        VectorSubtract(rd->bone0Pos[i], p0, rel);
        HR_MatVec(rd->hb.partRot[j], rel, pos[i]);
        VectorAdd(pos[i], p, pos[i]);
    }
}

void CG_Ragdoll_TornMain(int entityNum, int seg)
{
    ragdoll_t *rd = RD_Find(entityNum);

    if (!rd || !rd->torn || seg >= HR_S_COUNT) {
        return;
    }
    if (seg >= 0) {
        rd->tornMain = seg;
    } else if (rd->tornMain < 0) {
        rd->tornMain = HR_S_TORSO; // (nothing said: his hips)
    }
}

qboolean CG_Ragdoll_TornPose(int entityNum, int seg, float scale, float *pose, int maxBones, vec3_t at)
{
    static vec3_t axis[RD_MAX_BONES][3], pos[RD_MAX_BONES];
    ragdoll_t    *rd = RD_Find(entityNum);

    if (!rd || !rd->torn || seg < 0 || seg >= HR_S_COUNT || rd->numBones > maxBones || scale < 0.0001f) {
        return qfalse;
    }
    RD_SkinHalf(rd, seg, axis, pos);
    VectorCopy(pos[rd->segKeyBone[seg] >= 0 ? rd->segKeyBone[seg] : 0], at);
    for (int i = 0; i < rd->numBones; i++) {
        for (int k = 0; k < 3; k++) {
            for (int r = 0; r < 3; r++) {
                pose[i * 12 + r * 3 + k] = axis[i][k][r];
            }
            pose[i * 12 + 9 + k] = (pos[i][k] - at[k]) / scale;
        }
    }
    return qtrue;
}

/*
==============================================================================

The frame

==============================================================================
*/

// what HitReact tells the game about the living (the dead have no events): to the server
static int  RD_GetUpAnimBegin(void *user);
static void RD_GetUpAnimAbort(void *user);

static void RD_HostEvent(void *user, int event, const float *args)
{
    ragdoll_t *rd = (ragdoll_t *)user;

    if (rd && rd->inUse && rd->living) {
        CG_HitReact_HostEvent(rd->entityNum, event, args);
    }
}

void CG_Ragdoll_Init(void)
{
    hrHost_t host;

    RD_Cvars();
    memset(&host, 0, sizeof(host));
    host.print = RD_HostPrint;
    host.event = RD_HostEvent;
    // (trace NULL: HitReact traces the level it was given; getUpPose NULL: with no animation for it
    // he gets up as physics, into the pose his body was made in, standing, as he was hit)
    host.getUpAnimBegin = RD_GetUpAnimBegin;
    host.getUpAnimAbort = RD_GetUpAnimAbort;
    HR_SetHost(&host);
    RD_Options();
    memset(rdBlasts, 0, sizeof(rdBlasts));
    memset(rdOrgan, 0, sizeof(rdOrgan));
    RD_ClearPoses();
    rdNumNotHuman = 0;
}

void CG_Ragdoll_FreeAll(void)
{
    for (int i = 0; i < RD_MAX_RAGDOLLS; i++) {
        RD_Free(&rdPool[i]);
    }
    for (int i = 0; i < RD_PENDING; i++) {
        rdPending[i].entityNum = -1;
    }
    memset(rdBlasts, 0, sizeof(rdBlasts));
    memset(rdOrgan, 0, sizeof(rdOrgan));
    RD_ClearPoses();
    rdNumNotHuman = 0;
    CG_PhysItem_FreeAll();
}

void CG_Ragdoll_Shutdown(void)
{
    CG_Physics_Shutdown();
    memset(rdTrack, 0, sizeof(rdTrack));
}

/*
=================
CG_Ragdoll_Frame

Before the physics steps: the clock, and bodies given back
=================
*/
static bool RD_StillDying(int entityNum);

// alive, or counted dead and still fighting it, and on the floor
static bool RD_LyingDown(const ragdoll_t *rd)
{
    return rd->living && !rd->flinch && !rd->hb.getUpStart && (rd->hb.downed || rd->neckLock || RD_StillDying(rd->entityNum));
}

void CG_Ragdoll_Frame(void)
{
    RD_Cvars();
    RD_Options();
    HR_SetTime(cg.time);

    for (int i = 0; i < RD_MAX_RAGDOLLS; i++) {
        ragdoll_t *rd = &rdPool[i];
        centity_t *cent;

        if (!rd->inUse) {
            continue;
        }
        cent = &cg_entities[rd->entityNum];
        if (cg.time < rd->lastSeen || cg.time - rd->lastSeen > (!rd->living ? RD_LOST_MS : RD_LyingDown(rd) ? RD_DOWN_LOST_MS : RD_LIVING_LOST_MS)) {
            RD_Free(rd); // long out of view (or time went back: a new map, a load)
        } else if (cent->currentValid && !(cent->currentState.eFlags & EF_DEAD) && !rd->living) {
            RD_Free(rd); // alive again (a player respawned), or someone else has his number
        } else if (rd->living && (!cg_ragdollLiving->integer || !cg_ragdolls->integer)) {
            RD_Free(rd); // (the living ragdolls turned off: back to his animation)
        }
    }
}

// a host direction into the library's frame
static void RD_DirToLib(const vec3_t in, vec3_t out)
{
    vec3_t zero = {0, 0, 0}, a, b;
    HR_PointToLib(in, a);
    HR_PointToLib(zero, b);
    VectorSubtract(a, b, out);
    VectorNormalize(out);
}

// v turned by deg about axis k (unit)
static void RD_Turn(float *v, const vec3_t k, float deg)
{
    float  c = cosf(DEG2RAD(deg)), s = sinf(DEG2RAD(deg)), d = DotProduct(k, v);
    vec3_t x, o;
    CrossProduct(k, v, x);
    for (int i = 0; i < 3; i++) {
        o[i] = v[i] * c + x[i] * s + k[i] * d * (1 - c);
    }
    VectorCopy(o, v);
}

/*
=================
RD_NeckLock

Shot through the neck, the spine missed: the blood to his brain cut off, he locks up. Every joint
holds the pose he was in, his head thrown back, a few twitches; then he folds, legs first, and
goes limp (RD_NeckDrive). He lives on a little, down, his heart pumping it out of his neck
(RD_OrganFrame), till the server has him die of it.
=================
*/
#define RD_NECK_LOCK_MS  650 // locked stiff where he stood...
#define RD_NECK_FADE_MS  600 // ...then he folds, his upper body slack by the end of this...
#define RD_NECK_SLACK    0.2f // ...and held this loosely as he lies dying
static void RD_NeckLock(ragdoll_t *rd)
{
    static float pos[HRP_MAX_PARTS * 3];
    vec3_t       up = {0, 0, 1}, fwd, lib_up, lib_fwd, side;
    int          head;

    if (!rd->hb.phys || rd->neckLock) {
        return;
    }
    if (!rd->living) {
        HR_DieAnimated(&rd->hb); // (a dead body: nothing of his own left in his legs either)
    }
    HRP_RagdollPose(rd->hb.phys, pos, rd->neckTarget);
    rd->neckSlack = 0;
    fwd[0] = cosf(DEG2RAD(rd->facingYaw));
    fwd[1] = sinf(DEG2RAD(rd->facingYaw));
    fwd[2] = 0;
    RD_DirToLib(up, lib_up);
    RD_DirToLib(fwd, lib_fwd);
    CrossProduct(lib_fwd, lib_up, side); // (his right: turning about it tips the face up)
    VectorNormalize(side);
    head = rd->hb.segPart[HR_S_HEAD];
    if (rd->hb.segValid[HR_S_HEAD] && head >= 0 && head < rd->hb.numParts) {
        for (int c = 0; c < 3; c++) {
            RD_Turn(rd->neckTarget + head * 9 + c * 3, side, 45.0f);
        }
    }
    rd->neckLock  = cg.time ? cg.time : 1;
    {
        // the nearer hand goes up for his throat (RD_NeckDrive), and gets nowhere
        vec3_t n, l, r;
        HR_GetPoint(&rd->hb, HR_P_NECK, n);
        HR_GetPoint(&rd->hb, HR_P_LWRIST, l);
        HR_GetPoint(&rd->hb, HR_P_RWRIST, r);
        // (his left as a rule: his right has the gun's grip, and its hand is at his cheek already when he aims)
        rd->neckWristAt = 0;
        rd->neckHand = Distance(n, l) > RD_In(4) || Distance(n, r) < RD_In(6) ? HR_S_LHAND : HR_S_RHAND;
        if (!rd->hb.segValid[rd->neckHand]) {
            rd->neckHand = 0;
        }
        {
            static cvar_t *reach;
            if (!reach) {
                reach = cgi.Cvar_Get("cg_ragdollNeckReach", "380", CVAR_ARCHIVE); // (ms; 0: locked up at once)
            }
            rd->neckReach = rd->neckHand ? (reach->integer > 0 ? (reach->integer < 480 ? reach->integer : 480) : 0) : 0;
            if (!rd->neckReach) {
                rd->neckHand = 0;
            }
        }
        rd->neckSpasm = rd->neckLock + rd->neckReach + 100 + rand() % 150;
    }
    if (cg_ragdollDebug->integer) {
        cgi.Printf("ragdolls: body %d shot through the neck: locks up\n", rd->entityNum);
    }
}

// his upper body, from the waist up: what the neck wound locks (his legs stay his own)
static bool RD_NeckUpper(int seg)
{
    return seg == HR_S_TORSO || seg == HR_S_CHEST || seg == HR_S_HEAD || seg == HR_S_LUPPER || seg == HR_S_LFORE
        || seg == HR_S_LHAND || seg == HR_S_RUPPER || seg == HR_S_RFORE || seg == HR_S_RHAND;
}

static void RD_NeckDrive(ragdoll_t *rd)
{
    static float lock[HRP_MAX_PARTS];
    int          t    = cg.time - rd->neckLock - rd->neckReach; // (from the lock, after the reach)
    int          hand = rd->neckHand, fore = 0, upper = 0;
    float        k;

    if (!rd->hb.phys || cg.time < rd->neckLock) {
        return;
    }
    if (hand) {
        fore  = hand == HR_S_LHAND ? HR_S_LFORE : HR_S_RFORE;
        upper = hand == HR_S_LHAND ? HR_S_LUPPER : HR_S_RUPPER;
    }
    if (hand && t < 0) {
        // his hand up for his throat, the rest of his upper body already stiffening: the arm is free of the
        // lock and drawn to the wound, too slowly to do him any good
        int    wrist = hand == HR_S_LHAND ? HR_P_LWRIST : HR_P_RWRIST;
        int    part  = rd->hb.segPart[hand];
        vec3_t n, w, v;
        float  dist;
        HR_GetPoint(&rd->hb, HR_P_NECK, n);
        HR_GetPoint(&rd->hb, wrist, w);
        VectorSubtract(n, w, v);
        dist = VectorNormalize(v);
        if (cg_ragdollDebug->integer > 1) {
            cgi.Printf("ragdolls: body %d reaching for his throat with his %s hand: %.1f in off, %d ms\n", rd->entityNum,
                hand == HR_S_LHAND ? "left" : "right", dist / RD_In(1), cg.time - rd->neckLock);
        }
        if (part >= 0 && part < rd->hb.numParts) {
            // steered: as fast as a man's hand goes up (some 90 inches a second), slowing as it gets there
            vec3_t want, now = {0, 0, 0}, add;
            float  speed = dist > RD_In(2) ? dist / 0.15f : 0;
            if (speed > RD_In(90)) {
                speed = RD_In(90);
            }
            VectorScale(v, speed, want);
            if (rd->neckWristAt && cg.time > rd->neckWristAt) {
                VectorSubtract(w, rd->neckWrist, now);
                VectorScale(now, 1000.0f / (cg.time - rd->neckWristAt), now);
            }
            VectorSubtract(want, now, add);
            VectorScale(add, 0.8f, add);
            HRP_RagdollAddVelocity(rd->hb.phys, part, add);
        }
        VectorCopy(w, rd->neckWrist);
        rd->neckWristAt = cg.time;
    } else if (hand) {
        // ...and locked where it got to
        static float pos[HRP_MAX_PARTS * 3], now[HRP_MAX_PARTS * 9];
        HRP_RagdollPose(rd->hb.phys, pos, now);
        for (int i = 0; i < rd->hb.numParts; i++) {
            int seg = rd->hb.partSeg[i];
            if (seg == hand || seg == fore || seg == upper) {
                memcpy(rd->neckTarget + i * 9, now + i * 9, sizeof(float) * 9);
            }
        }
        rd->neckHand = hand = 0;
    }

    // his upper body locked stiff, then giving: slack by the end, held only loosely as he lies there
    if (t < RD_NECK_LOCK_MS) {
        k = 0.9f;
    } else if (t < RD_NECK_LOCK_MS + RD_NECK_FADE_MS) {
        k = 0.9f * (1.0f - (float)(t - RD_NECK_LOCK_MS) / RD_NECK_FADE_MS);
        k = k < RD_NECK_SLACK ? RD_NECK_SLACK : k;
    } else {
        if (!rd->neckSlack) {
            static float pos[HRP_MAX_PARTS * 3];
            HRP_RagdollPose(rd->hb.phys, pos, rd->neckTarget); // (as it lies)
            rd->neckSlack = 1;
        }
        k = RD_NECK_SLACK;
    }
    for (int i = 0; i < rd->hb.numParts; i++) {
        int seg = rd->hb.partSeg[i];
        lock[i] = RD_NeckUpper(seg) && !(hand && (seg == hand || seg == fore || seg == upper)) ? k : 0;
    }
    HRP_RagdollLock(rd->hb.phys, rd->neckTarget, lock);

    // his legs are his own: staggering under him while the lock holds, then he goes down, and they kick
    // and push on the ground till his wound kills him
    if (rd->living) {
        HR_Living(&rd->hb, t < RD_NECK_LOCK_MS, t >= RD_NECK_LOCK_MS);
        if (t >= RD_NECK_LOCK_MS && rd->hb.eu == HR_EU_STAGGER) {
            rd->hb.eu = HR_EU_FALL; // (down, and no getting back up: a man with his neck shot through)
        }
    } else {
        // (a body made dead: no legs of his own to work, only the lock, then limp)
        HRP_RagdollDrive(rd->hb.phys, rd->neckTarget, lock, 1.0f);
    }
    if (cg.time >= rd->neckSpasm && t < RD_NECK_LOCK_MS + RD_NECK_FADE_MS) {
        // a twitch he can't help: an arm or a leg jerks
        static const int limbs[] = {HR_P_LELBOW, HR_P_RELBOW, HR_P_LWRIST, HR_P_RWRIST, HR_P_LKNEE, HR_P_RKNEE};
        vec3_t           at, v;
        HR_GetPoint(&rd->hb, limbs[rand() % 6], at);
        v[0] = crandom() * RD_In(40);
        v[1] = crandom() * RD_In(40);
        v[2] = random() * RD_In(25);
        HR_BodyShot(&rd->hb, at, v);
        rd->neckSpasm = cg.time + 180 + rand() % 320;
    }
}

// his neck wound hasn't killed him yet (the game may count him dead already): 1 still on his feet,
// locked up, 2 down
static int RD_NeckDying(int entityNum)
{
    const rdOrgan_t *o;
    if (entityNum <= 0 || entityNum >= MAX_GENTITIES) {
        return 0;
    }
    o = &rdOrgan[entityNum];
    if (!o->time || !o->neckAt || !(o->kinds & RD_ORG_NECK) || (o->kinds & (RD_ORG_BRAIN | RD_ORG_SPINE))
        || !o->until || cg.time >= o->until - 500) {
        return 0;
    }
    return cg.time - o->neckAt < 480 + RD_NECK_LOCK_MS ? 1 : 2;
}

// prone (bound to Z): down onto his belly, or back up (fgame g_hitreact.cpp G_HitReact_Prone)
void CG_QuickGrenade_f(void)
{
    cgi.SendClientCommand("brgrenade");
}

void CG_Prone_f(void)
{
    cgi.SendClientCommand("brprone");
}

// handtest <entity> <hands: 1 right, 2 left, 3 both> (g_hitreact_debug)
void CG_Ragdoll_HandTest_f(void)
{
    cgi.SendClientCommand(va("hrhandtest %d %d", atoi(cgi.Argv(1)), atoi(cgi.Argv(2))));
}

// organtest <entity> <organ bits> [1 rifle, 0 pistol round]: as if a round had just gone through those (g_hitreact_debug)
void CG_Ragdoll_OrganTest_f(void)
{
    int n = atoi(cgi.Argv(1)), kinds = atoi(cgi.Argv(2));
    if (cgi.Argv(1)[0] == 'a') {
        // a<k>: the k-th soldier in view, by entity number
        int k = atoi(cgi.Argv(1) + 1), seen = 0;
        n     = -1;
        for (int i = 1; i < MAX_GENTITIES && n < 0; i++) {
            centity_t *c = &cg_entities[i];
            dtiki_t   *t;
            if (!c->currentValid || (c->currentState.eType != ET_MODELANIM && c->currentState.eType != ET_MODELANIM_SKEL) || c->currentState.parent != ENTITYNUM_NONE) {
                continue;
            }
            t = cgi.R_Model_GetHandle(cgs.model_draw[c->currentState.modelindex]);
            if (t && Q_stristr(t->name, "models/human/") && ++seen == k) {
                n = i;
            }
        }
        if (n < 0) {
            cgi.Printf("organtest: no soldier %d\n", k);
            return;
        }
        cgi.Printf("organtest: soldier %d is entity %d\n", k, n);
    }
    if (cgi.Argc() < 3) {
        cgi.Printf("organtest <entity> <bits: 1 brain, 2 heart, 4 left lung, 8 right lung, 16 liver, 32 neck artery, 64 neck spine>\n");
        return;
    }
    CG_Ragdoll_Organ(n, kinds);
    cgi.SendClientCommand(va("hrorgantest %d %d %d", n, kinds, cgi.Argc() > 3 ? atoi(cgi.Argv(3)) : 1));
}


// when he's first heard after going down: once the game's own cry for the shot is over (up to 2 s of it;
// both at once were two men's voices out of one mouth). Shot through the neck he has none: gurgling at once
static int RD_FirstSound(int kinds)
{
    return (kinds & RD_ORG_NECK) ? 300 + rand() % 500 : 2100 + rand() % 900;
}

// the server has him down for good of his wound (fgame HR_Pin, "hrdown"): his wounds show for secs
void CG_Ragdoll_OrganDown(int entityNum, int kinds, float secs)
{
    rdOrgan_t *o;
    if (entityNum <= 0 || entityNum >= MAX_GENTITIES) {
        return;
    }
    o = &rdOrgan[entityNum];
    if (!o->time) {
        memset(o, 0, sizeof(*o));
    }
    if ((o->kinds & (RD_ORG_BRAIN | RD_ORG_SPINE)) && cg.time - o->time < 3000) {
        // (this client found the round went through his spine or his brain: dead there and then, whatever the
        // server's hit test made of it a moment before it heard)
        return;
    }
    o->time = cg.time ? cg.time : 1;
    o->kinds |= kinds;
    if (!o->downAt) {
        o->downAt    = o->time;
        o->nextSound = cg.time + RD_FirstSound(o->kinds);
    }
    o->until = cg.time + (int)(secs * 1000);
    if ((kinds & RD_ORG_NECK) && !o->neckAt) {
        // (the server found his throat before this client did: the lock-up and the pumping all the same)
        CG_Ragdoll_Organ(entityNum, RD_ORG_NECK);
    }
    if (cg_ragdollDebug->integer) {
        cgi.Printf("ragdolls: body %d down for good (organs %x), %.0f s to live\n", entityNum, kinds, secs);
    }
}

// when he went down for good of an organ wound (liver, both lungs, the neck's artery, the heart), 0 if not
int CG_Ragdoll_DownedSince(int entityNum)
{
    const rdOrgan_t *o;
    if (entityNum < 0 || entityNum >= MAX_GENTITIES) {
        return 0;
    }
    o = &rdOrgan[entityNum];
    if (!o->time || !o->downAt) {
        return 0;
    }
    return o->downAt;
}

// down for good of an organ wound, and his wound hasn't killed him yet, though the game counts him dead
// already (g_organKillDowned): his body goes on as a man down and dying, fighting to rise, till the last
// moment of it (made limp the moment the game called him dead, the dying barely moved)
static bool RD_StillDying(int entityNum)
{
    const rdOrgan_t *o;
    if (entityNum <= 0 || entityNum >= MAX_GENTITIES || !cg_ragdollDyingFight || !cg_ragdollDyingFight->integer) {
        return false;
    }
    o = &rdOrgan[entityNum];
    return o->time && o->downAt && o->until && cg.time < o->until - 1000
        && !(o->kinds & (RD_ORG_NECK | RD_ORG_BRAIN | RD_ORG_SPINE | RD_ORG_HEART)); // (no fight in a man shot through the brain, the spine or the heart)
}

void CG_Ragdoll_Organ(int entityNum, int kinds)
{
    rdOrgan_t *o;
    ragdoll_t *rd;

    if (entityNum < 0 || entityNum >= MAX_GENTITIES || !kinds) {
        return;
    }
    o = &rdOrgan[entityNum];
    if (!o->time) {
        memset(o, 0, sizeof(*o));
    }
    o->time = cg.time ? cg.time : 1;
    o->kinds |= kinds;
    {
        // down for good (as the server has it, g_hitreact.cpp HR_OrganShot): till when his wounds
        // show, dead or alive
        static cvar_t *neckT, *liverT, *lungsT;
        float          t   = 0;
        bool           both = (o->kinds & (RD_ORG_LUNG_L | RD_ORG_LUNG_R)) == (RD_ORG_LUNG_L | RD_ORG_LUNG_R);
        if (!neckT) {
            neckT  = cgi.Cvar_Get("g_organNeckTime", "20", CVAR_ARCHIVE);
            liverT = cgi.Cvar_Get("g_organLiverTime", "75", CVAR_ARCHIVE);
            lungsT = cgi.Cvar_Get("g_organLungsTime", "45", CVAR_ARCHIVE);
        }
        // (the rest the server tells us once he's down for good: "hrdown", CG_Ragdoll_OrganDown)
        (void)both;
        (void)liverT;
        (void)lungsT;
        if (kinds & RD_ORG_NECK) {
            t = neckT->value;
        } else if (kinds & RD_ORG_HEART) {
            t = 1.5f;
        }
        if (t > 0) {
            if (!o->downAt) {
                o->downAt    = o->time;
                o->nextSound = cg.time + RD_FirstSound(o->kinds);
            }
            int until = o->time + (int)(t * 1000);
            o->until  = o->until > until ? o->until : until;
        }
    }
    if (kinds & (RD_ORG_LUNG_L | RD_ORG_LUNG_R)) {
        o->nextCough = cg.time + 600 + rand() % 900;
    }
    if (kinds & RD_ORG_NECK) {
        o->neckAt   = o->time;
        o->nextPump = cg.time;
        rd          = RD_Find(entityNum);
        if (rd && rd->living) {
            RD_NeckLock(rd);
        }
    }
}

// (a dog growls and whines with its own voice, and never gurgles as a man does)
static bool RD_IsDog(int num)
{
    const centity_t *cent = &cg_entities[num];
    dtiki_t         *t    = cent->currentValid ? cgi.R_Model_GetHandle(cgs.model_draw[cent->currentState.modelindex]) : NULL;

    return t && (Q_stristr(t->name, "shepherd") || Q_stristr(t->name, "dog"));
}

// where his mouth is about, and which way he faces
static bool RD_Mouth(int num, vec3_t at, vec3_t fwd)
{
    centity_t *cent = &cg_entities[num];
    ragdoll_t *rd   = RD_Find(num);
    vec3_t     a    = {0, cent->lerpAngles[YAW], 0};

    if (!cent->currentValid) {
        return false;
    }
    AngleVectors(a, fwd, NULL, NULL);
    if (rd && rd->hb.hasPoint[HR_P_HEAD]) {
        vec3_t neck;
        HR_GetPoint(&rd->hb, HR_P_HEAD, at);
        if (rd->hb.hasPoint[HR_P_NECK]) {
            HR_GetPoint(&rd->hb, HR_P_NECK, neck);
            VectorSubtract(at, neck, fwd); // (lying, his face points the way his head goes from his neck)
            VectorNormalize(fwd);
        }
        return true;
    }
    if (CG_BrutalGore_Head(num, at, fwd)) {
        VectorMA(at, 4, fwd, at);
        return true;
    }
    AngleVectors(a, fwd, NULL, NULL);
    VectorMA(cent->lerpOrigin, 4, fwd, at);
    at[2] += RD_IsDog(num) ? 26 : 58;
    return true;
}

// the game's own German voices (main/sound/dialogue/generic/g): drawn-out groans, short gasps and
// cries of pain, long dying cries, frightened shouts (measured: misc/deathanims has no part in it)
static const char *rdGroans[] = {"pain/Hit_001g.WAV", "pain/Hit_003g.WAV", "pain/Hit_006g.WAV", "pain/Hit_009d.WAV",
    "pain/Hit_014g.WAV", "pain/Hit_015d.WAV", "pain/Hit_G_001a.WAV", "pain/Hit_G_003h.WAV", "pain/Hit_G_005a.WAV",
    "pain/Hit_G_008h.WAV", "pain/Hit_G_018a06.wav", "pain/den_damage_27.wav"};
static const char *rdGasps[] = {"pain/Hit_G_006h.WAV", "pain/Hit_G_018a01.wav", "pain/Hit_G_018a03.wav",
    "pain/Hit_G_018a11.wav", "pain/Hit_G_018b02.wav", "pain/Hit_G_018b03.wav", "pain/Hit_G_018b05.wav",
    "pain/Hit_G_018b06.wav", "pain/Hit_G_018b07.wav", "pain/Hit_G_018b09.wav", "pain/Hit_G_018b15.wav",
    "pain/Hit_G_018b16.wav"};
static const char *rdDying[] = {"death/Dth_001c13.wav", "death/Dth_001c31.wav", "death/Dth_001d04.wav",
    "death/Dth_001d13.wav", "death/Dth_001d14.wav", "death/Dth_001d17.wav", "death/Dth_001d20.wav",
    "death/Dth_001d21.wav", "death/Dth_001d25.wav", "death/Dth_001d30.wav", "death/den_death_27.WAV",
    "death/den_death_31.WAV"};
static const char *rdPanic[] = {"fear/Fer_003b.wav", "fear/Fer_001f.wav", "fear/Fer_005f.wav", "fear/Fer_002b.wav",
    "fear/Fer_006f.wav", "fear/Fer_002a.wav", "fear/Fer_008a.wav", "fear/Fer_006a.wav"};

static void RD_Voice(int num, const char *const *list, int count, float volume)
{
    static cvar_t *on;
    centity_t     *cent = &cg_entities[num];
    vec3_t         at, fwd;
    sfxHandle_t    h;

    if (!on) {
        on = cgi.Cvar_Get("cg_organVoices", "1", CVAR_ARCHIVE);
    }
    if (!on->integer || RD_IsDog(num) || !RD_Mouth(num, at, fwd)) {
        return; // (a dog, a German shepherd by its model's name, had a German soldier's voice)
    }
    // (only the other side speaks German)
    {
        dtiki_t *t = cent->currentValid ? cgi.R_Model_GetHandle(cgs.model_draw[cent->currentState.modelindex]) : NULL;
        if (!t || (!Q_stristr(t->name, "german") && !Q_stristr(t->name, "axis"))) {
            return;
        }
    }
    h = cgi.S_RegisterSound(va("sound/dialogue/generic/g/%s", list[rand() % count]), qfalse);
    if (h) {
        cgi.S_StartSound(at, num, CHAN_VOICE, h, volume, 160, 0.94f + random() * 0.1f, 1800, qfalse);
    }
    if (cg_ragdollDebug->integer) {
        cgi.Printf("ragdolls: body %d voice %s (%s)\n", num, h ? "plays" : "missing", (cent->currentState.eFlags & EF_DEAD) ? "dead" : "alive");
    }
}

// a wet gurgle from his throat (no speech, any side's man): the neck wound
static void RD_Gurgle(int num, float volume)
{
    static cvar_t *on;
    vec3_t         at, fwd;
    sfxHandle_t    h;

    if (!on) {
        on = cgi.Cvar_Get("cg_organVoices", "1", CVAR_ARCHIVE);
    }
    if (!on->integer || RD_IsDog(num) || !RD_Mouth(num, at, fwd)) {
        return;
    }
    h = cgi.S_RegisterSound(va("sound/brutalgore/neck_gurgle%d.wav", 1 + rand() % 2), qfalse);
    if (h) {
        cgi.S_StartSound(at, num, CHAN_VOICE, h, volume, 160, 0.9f + random() * 0.15f, 1400, qfalse);
    }
    if (cg_ragdollDebug->integer) {
        cgi.Printf("ragdolls: body %d gurgles (%s)\n", num, h ? "plays" : "missing");
    }
}

// down for good of his wound, alive or not as the game counts it: what he sounds like
static void RD_OrganSound(int n, rdOrgan_t *o)
{
    bool both = (o->kinds & (RD_ORG_LUNG_L | RD_ORG_LUNG_R)) == (RD_ORG_LUNG_L | RD_ORG_LUNG_R);
    float left = o->until ? (o->until - cg.time) / 1000.0f : 30.0f;
    int   gap;

    if (o->kinds & RD_ORG_NECK) {
        // the neck: no voice at all (his windpipe's full of blood), only wet gurgles, weaker and
        // further apart (misc/brutalgore/sounds, CC0); and no last cry
        float age = (cg.time - o->downAt) / 1000.0f;
        RD_Gurgle(n, age < 3 ? 1.0f : age < 10 ? 0.8f : 0.55f);
        // (never before the last is over: 1.2 s of it, played slower)
        o->nextSound = cg.time + 1400 + rand() % 1000 + (int)(cg.time - o->downAt) / 5;
        return;
    } else if (o->until && left < 2.0f && (cg_entities[n].currentState.eFlags & EF_DEAD)) {
        // the end: a last dying sound, then quiet (still alive to the game, he gets its own dying cry)
        RD_Voice(n, rdDying, sizeof(rdDying) / sizeof(rdDying[0]), 0.6f);
        gap = 600000;
    } else if (both) {
        // both lungs: gasping for air, fast and short
        RD_Voice(n, rdGasps, sizeof(rdGasps) / sizeof(rdGasps[0]), 0.8f);
        gap = 900 + rand() % 900;
    } else if (o->kinds & (RD_ORG_LIVER | RD_ORG_KIDNEY_L | RD_ORG_KIDNEY_R | RD_ORG_SPLEEN)) {
        // the liver (the kidneys, the spleen): groaning, now and then crying out in fear; quieter as he bleeds out
        if (rand() % 4 == 0) {
            RD_Voice(n, rdPanic, sizeof(rdPanic) / sizeof(rdPanic[0]), 0.9f);
        } else {
            RD_Voice(n, rdGroans, sizeof(rdGroans) / sizeof(rdGroans[0]), left < 15 ? 0.5f : 0.85f);
        }
        gap = 3000 + rand() % 4000;
    } else {
        gap = 600000; // (the heart: the game's own dying cry is his last)
    }
    o->nextSound = cg.time + gap;
}

// once a frame: what his wounds do to him while he lives (blood out of his mouth or his neck,
// trying to get up and failing)
static void RD_OrganFrame(void)
{
    for (int n = 0; n < MAX_GENTITIES; n++) {
        rdOrgan_t *o = &rdOrgan[n];
        centity_t *cent;
        vec3_t     at, fwd, d;

        if (!o->time) {
            continue;
        }
        cent = &cg_entities[n];
        // (alive, or dead of it as the game counts it while his wounds still show: g_organKillDowned)
        if (!cent->currentValid || cg.time < o->time || cg.time - o->time > 180000
            || ((cent->currentState.eFlags & EF_DEAD) && (!o->until || cg.time > o->until))) {
            o->time = 0;
            continue;
        }
        if (o->downAt && cg.time >= o->nextSound) {
            RD_OrganSound(n, o);
        }
        if ((o->kinds & (RD_ORG_LUNG_L | RD_ORG_LUNG_R)) && cg.time >= o->nextCough && RD_Mouth(n, at, fwd)) {
            // a lung: he coughs it up
            bool both = (o->kinds & (RD_ORG_LUNG_L | RD_ORG_LUNG_R)) == (RD_ORG_LUNG_L | RD_ORG_LUNG_R);
            VectorCopy(fwd, d);
            d[2] += 0.15f;
            VectorNormalize(d);
            CG_BB_Spurt(at, d, 70.0f + random() * 50.0f, 3 + rand() % 3, 0.45f);
            o->nextCough = cg.time + (both ? 900 : 1800) + rand() % 1500;
        }
        if ((o->kinds & RD_ORG_NECK) && cg.time >= o->nextPump) {
            // the artery: a jet with each beat of his heart, weaker as he bleeds out
            ragdoll_t *rd = RD_Find(n);
            float      f  = 1.0f - (cg.time - o->neckAt) / 20000.0f;
            if (f > 0.1f && rd && rd->hb.hasPoint[HR_P_NECK]) {
                HR_GetPoint(&rd->hb, HR_P_NECK, at);
                VectorSet(d, crandom() * 0.4f, crandom() * 0.4f, 1.0f);
                VectorNormalize(d);
                CG_BB_Spurt(at, d, (150.0f + random() * 80.0f) * f, 3 + rand() % 3, 0.25f);
            } else if (f > 0.1f && RD_Mouth(n, at, fwd)) {
                at[2] -= 6;
                CG_BB_Spurt(at, fwd, 160.0f * f, 3, 0.25f);
            }
            o->nextPump = cg.time + 650 + rand() % 250;
        }
        if ((o->kinds & (RD_ORG_LIVER | RD_ORG_NECK)) || (o->kinds & (RD_ORG_LUNG_L | RD_ORG_LUNG_R)) == (RD_ORG_LUNG_L | RD_ORG_LUNG_R)) {
            // down for good: he tries to push himself up, and can't (not with the neck: locked)
            ragdoll_t *rd = RD_Find(n);
            if (rd && !rd->neckLock && !(o->kinds & RD_ORG_NECK) && (rd->hb.downed || !rd->living) && cg.time >= o->nextTry
                && rd->hb.hasPoint[HR_P_CHEST] && (!o->until || cg.time < o->until - 3000)) {
                vec3_t v = {crandom() * RD_In(15), crandom() * RD_In(15), RD_In(70)};
                HR_GetPoint(&rd->hb, HR_P_CHEST, at);
                HR_BodyShot(&rd->hb, at, v);
                o->nextTry = cg.time + 1800 + rand() % 2500;
            } else if (!o->nextTry) {
                o->nextTry = cg.time + 1500;
            }
        }
    }
}

/*
=================
CG_Ragdoll_Think

After the physics has stepped: each body's muscles and his bones from where his parts are
=================
*/
/*
=================
RD_DeadPlace

Dead, or dying: his game body goes to where he lies. It stayed where he was shot, and a ragdoll made
anew (he'd been out of sight a while, or there were too many) lay there again
=================
*/
static void RD_DeadPlace(ragdoll_t *rd)
{
    centity_t *cent = &cg_entities[rd->entityNum];
    vec3_t     hips, d;

    if (cg.time >= rd->deadSentAt && rd->deadSentAt && cg.time - rd->deadSentAt < 400) {
        return;
    }
    HR_PointToHost(rd->hb.p[HR_P_PELVIS], hips);
    VectorSubtract(hips, cent->lerpOrigin, d);
    if (d[0] * d[0] + d[1] * d[1] < Square(RD_In(12.0f)) && d[2] > -RD_In(8.0f) && d[2] < RD_In(40.0f)) {
        return; // (there already)
    }
    if (CG_Physics_OnMover(hips)
        || (rd->deadSentAt && Distance(hips, rd->deadSent) < RD_In(6.0f) && cg.time - rd->deadSentAt < 3000)) {
        return; // (it has been told, and couldn't put him nearer)
    }
    rd->deadSentAt = cg.time;
    VectorCopy(hips, rd->deadSent);
    CG_HitReact_HostEvent(rd->entityNum, HR_EV_POSITION, hips);
}

/*
=================
RD_LiftOn

Lying half in a lift and half out of it as it goes down, with its roof (or the top of its door) come
down to him: it takes him in two. The joint nearest its edge goes, so both halves are still bodies of
their own, and the flesh is cut through there (CG_BrutalGore_Tear)
=================
*/
static void RD_LiftOn(ragdoll_t *rd)
{
    static const struct {
        int         seg, last;       // comes off the one it hangs from, with the segments up to this one
        int         out, in;         // the points either side of that joint
        const char *a, *b;           // the bones the flesh is cut between
        float       t;
    } cuts[] = {
        {HR_S_CHEST,  HR_S_RHAND, HR_P_PELVIS, HR_P_NECK,   "Spine1",  "Spine2",  0.2f},
        {HR_S_LTHIGH, HR_S_LFOOT, HR_P_PELVIS, HR_P_LKNEE,  "L Thigh", "L Calf",  0.12f},
        {HR_S_RTHIGH, HR_S_RFOOT, HR_P_PELVIS, HR_P_RKNEE,  "R Thigh", "R Calf",  0.12f},
        {HR_S_LCALF,  HR_S_LFOOT, HR_P_LKNEE,  HR_P_LANKLE, "L Thigh", "L Calf",  0.95f},
        {HR_S_RCALF,  HR_S_RFOOT, HR_P_RKNEE,  HR_P_RANKLE, "R Thigh", "R Calf",  0.95f},
    };
    vec3_t p[HR_P_COUNT], at, mins, maxs;

    if (rd->flinch || !rd->hb.phys || (rd->living && !RD_LyingDown(rd))) {
        return;
    }
    if (rd->tornAt && cg.time >= rd->tornAt && cg.time - rd->tornAt < 500) {
        return; // (just cut: the halves are on their way apart)
    }
    HR_PointToHost(rd->hb.p[HR_P_PELVIS], at);
    if (!CG_Physics_LiftNear(at, RD_In(50.0f))) {
        return;
    }
    for (int k = 0; k < HR_P_COUNT; k++) {
        HR_PointToHost(rd->hb.p[k], p[k]);
    }
    for (int c = 0; c < (int)ARRAY_LEN(cuts); c++) {
        int i = c, s = cuts[c].seg;
        if ((rd->torn & (1 << s)) || !rd->hb.segValid[s] || rd->hb.partSeg[rd->hb.segPart[s]] != s
            || !rd->hb.hasPoint[cuts[i].out] || !rd->hb.hasPoint[cuts[i].in]) {
            continue;
        }
        if (!CG_Physics_LiftShears(p[cuts[i].out], p[cuts[i].in], at)) {
            continue;
        }
        if ((s == HR_S_LTHIGH || s == HR_S_RTHIGH) && !(rd->torn & (1 << HR_S_CHEST)) && rd->hb.segValid[HR_S_CHEST]
            && rd->hb.partSeg[rd->hb.segPart[HR_S_CHEST]] == HR_S_CHEST && Distance(at, p[HR_P_PELVIS]) < RD_In(10.0f)) {
            i = 0; // (across his hips: in half, rather than one leg off and then the other)
            s = HR_S_CHEST;
        }
        if (!(cg_entities[rd->entityNum].currentState.eFlags & EF_DEAD)) {
            // (alive: that's the end of him, and next time round he's cut)
            if (cg.time - rd->deadSentAt > 300 || cg.time < rd->deadSentAt) {
                rd->deadSentAt = cg.time;
                cgi.SendClientCommand(va("hrcrush %d", rd->entityNum));
            }
            return;
        }
        if (!CG_BrutalGore_Tear(rd->entityNum, cuts[i].a, cuts[i].b, cuts[i].t, at, s)
            || !HRP_RagdollTear(rd->hb.phys, rd->hb.segPart[s])) {
            continue;
        }
        rd->torn |= 1 << s;
        {
            // each half to its own side, clear of what's coming down
            vec3_t apart, back;
            VectorSubtract(p[cuts[i].in], p[cuts[i].out], apart);
            apart[2] = 0;
            VectorNormalize(apart);
            VectorScale(apart, 45, apart);
            VectorScale(apart, -1, back);
            for (int j = 0; j < rd->hb.numParts; j++) {
                const int q = rd->hb.partSeg[j];
                HRP_RagdollAddVelocity(rd->hb.phys, j, q >= s && q <= cuts[i].last ? apart : back);
            }
        }
        if (rd->living) {
            // (no more fight in him)
            rdOrgan[rd->entityNum].until = cg.time;
        }
        if (cg_ragdollDebug->integer) {
            cgi.Printf("ragdolls: %d taken in two by a lift (%s)\n", rd->entityNum, cuts[i].b);
        }
        if (s == HR_S_CHEST) {
            rd->tornAt = cg.time;
            return; // (in half: that's enough of one go)
        }
    }
}

static int RD_ArmsOff(int num);

void CG_Ragdoll_Think(void)
{
    RD_OrganFrame();
    for (int i = 0; i < RD_MAX_RAGDOLLS; i++) {
        ragdoll_t *rd = &rdPool[i];

        if (!rd->inUse) {
            continue;
        }
        if (cg_ragdollDebug->integer && rd->hb.blasted && !rd->blastShown) {
            vec3_t hips;
            HR_GetPoint(&rd->hb, HR_P_PELVIS, hips);
            if (hips[2] - rd->deathOrigin[2] > rd->blastPeak) {
                rd->blastPeak = hips[2] - rd->deathOrigin[2];
            }
            if (cg.time - rd->startTime > 3000) {
                rd->blastShown = 1;
                cgi.Printf("ragdolls: body %d thrown by a blast: hips up to %.0f units (%.1f m) over where he stood\n", rd->entityNum, rd->blastPeak, rd->blastPeak * 0.01905f);
            }
        }
        if (!rd->builtShown && cg.time - rd->startTime > 3000) {
            vec3_t hips;
            rd->builtShown = 1;
            HR_PointToHost(rd->hb.p[HR_P_PELVIS], hips);
            cgi.Printf("ragdolls: body %d, made again lying there, moved %.1f units in 3 s (hips %.1f from his body)\n",
                       rd->entityNum, Distance(hips, rd->builtHips),
                       sqrtf(Square(hips[0] - cg_entities[rd->entityNum].lerpOrigin[0])
                             + Square(hips[1] - cg_entities[rd->entityNum].lerpOrigin[1])));
        }
        if (rd->living && rd->flinch) {
            centity_t *cent = &cg_entities[rd->entityNum];
            if (cent->currentValid && (cent->currentState.eFlags & EF_DEAD)) {
                // killed while flinching: the same body, now his death animation
                rd->living = rd->flinch = false;
                if (RD_DeathAnimOn()) {
                    RD_DeathAnimStartShot(rd, cg_ragdollDeathTime->value);
                } else {
                    HR_Killed(&rd->hb);
                }
            } else if (CG_HitReact_State(cent) != CG_HR_NONE || RD_FlinchDrive(rd)) {
                RD_Free(rd); // over (or the server stunned or downed him: that body is made anew)
                continue;
            }
        } else if (rd->living) {
            centity_t *cent = &cg_entities[rd->entityNum];
            int        st   = CG_HitReact_State(cent);

            if (cent->currentValid) {
                rd->lastState = st;
            } else {
                st = rd->lastState; // (out of the snapshots: as he was, or he got up unseen and was shot down again in sight)
            }
            if (rd->neckLock && (!(cent->currentValid && (cent->currentState.eFlags & EF_DEAD)) || RD_NeckDying(rd->entityNum))) {
                RD_NeckDrive(rd); // (his upper body locked up, his legs his own, till the wound kills him)
            } else if (cent->currentValid && (cent->currentState.eFlags & EF_DEAD) && RD_StillDying(rd->entityNum)) {
                // counted dead, still dying of his wound: down, and fighting to rise, as he was
                HR_Living(&rd->hb, 0, 1);
            } else if (cent->currentValid && (cent->currentState.eFlags & EF_DEAD)) {
                // killed while knocked about, down or getting up: the same body, now dying (no pop)
                rd->living = false;
                rd->flinch = false;
                if (rd->neckLock) {
                    // (his neck wound has killed him: limp)
                    HRP_RagdollLock(rd->hb.phys, NULL, NULL);
                    HR_Killed(&rd->hb);
                } else if (RD_DeathAnimOn() && !rd->hb.downed) {
                    RD_DeathAnimStartShot(rd, cg_ragdollDeathTime->value);
                } else {
                    HR_Killed(&rd->hb);
                }
            } else if (HR_Living(&rd->hb, st == CG_HR_STUNNED, st == CG_HR_DOWNED)) {
                RD_Free(rd); // himself again: back to his animation
                continue;
            }
        }
        if (cg_entities[rd->entityNum].currentValid && (cg_entities[rd->entityNum].currentState.eFlags & EF_DEAD)) {
            RD_DeadPlace(rd);
        } else if (cg_entities[rd->entityNum].currentValid && rd->living
            && ((rd->hb.downed && !rd->hb.getUpStart) || rd->neckLock)) {
            // alive but off his feet: his game body goes with him, all the way (left where he was
            // hit, it stood there in the way, and he was dragged back to it)
            centity_t *cent = &cg_entities[rd->entityNum];
            vec3_t     hips, d;
            HR_PointToHost(rd->hb.p[HR_P_PELVIS], hips);
            VectorSubtract(hips, cent->lerpOrigin, d);
            // (on a truck or a lift he's carried already: told a moment late where he was, he'd slide back)
            float slack = CG_Physics_OnMover(hips) ? 24.0f : 5.0f;
            if (d[0] * d[0] + d[1] * d[1] > Square(RD_In(slack)) || d[2] < -RD_In(8.0f) || d[2] > RD_In(40.0f)) {
                CG_HitReact_HostEvent(rd->entityNum, HR_EV_POSITION, hips);
            }
        }
        if (!rd->living || rd->neckLock || (rd->hb.downed && !rd->hb.getUpStart)) {
            // the dead aren't tethered: he lies where he was thrown (the tether, there for the living,
            // dragged him back along the floor towards where he died)
            vec3_t from;
            HR_PointToLib(rd->deathOrigin, from);
            for (int k = 0; k < 3; k++) {
                rd->hb.anchorOffset[k] = rd->hb.p[HR_P_PELVIS][k] - from[k];
            }
        }
        if (rd->neckLock && !rd->living) {
            RD_NeckDrive(rd);
        }
        if (rd->animDeath && !rd->living) {
            RD_DeathAnimDrive(rd);
        }
        RD_LiftOn(rd);
        HR_Settle(&rd->hb, 0, rd->deathOrigin);
        if (HR_Frame(&rd->hb, rd->deathOrigin, 0, NULL, RD_ArmsOff(rd->entityNum), 0)) {
            RD_Skin(rd);
        }
    }
}

/*
=================
RD_LivingOn

Can this living body be knocked about: living ragdolls on, the physics running, a person
(not our own body, not riding anything), and room among those fighting
=================
*/
static bool RD_LivingOn(centity_t *cent, refEntity_t *model, int state = CG_HR_STUNNED)
{
    if (!cg_ragdolls || !cg_ragdolls->integer || !cg_ragdollLiving->integer || !cg_ragdollActive->integer
        || !CG_Physics_Ready()) {
        return false;
    }
    if (cent->currentState.parent != ENTITYNUM_NONE || cent->currentState.number == cg.snap->ps.clientNum) {
        return false;
    }
    if (RD_IsNotHuman(model->tiki)) {
        return false;
    }
    if (state != CG_HR_DOWNED && HR_NumActive() >= cg_ragdollMaxActive->integer) {
        // (a man knocked down is one all the same: he stood there, stiff and out of the fight)
        return false;
    }
    return true;
}

// a 3x3 of rows (an axis each, with its length: the model's scale) eased from a to b
static void RD_LerpAxes(const float *a, const float *b, float f, float *out)
{
    vec3_t m[3], cr;
    float  len[3], hand;

    for (int k = 0; k < 3; k++) {
        len[k] = VectorLength(a + k * 3) * (1 - f) + VectorLength(b + k * 3) * f;
        for (int j = 0; j < 3; j++) {
            m[k][j] = a[k * 3 + j] * (1 - f) + b[k * 3 + j] * f;
        }
    }
    // back to a rotation, of the same handedness
    CrossProduct(m[0], m[1], cr);
    hand = DotProduct(cr, m[2]) < 0 ? -1.0f : 1.0f;
    VectorNormalize(m[0]);
    VectorMA(m[1], -DotProduct(m[1], m[0]), m[0], m[1]);
    VectorNormalize(m[1]);
    CrossProduct(m[0], m[1], m[2]);
    VectorScale(m[2], hand, m[2]);
    for (int k = 0; k < 3; k++) {
        VectorScale(m[k], len[k], out + k * 3);
    }
}

// seen alive just now, standing still (held by the server): if he dies, he's freshly dead
static void RD_TrackStill(rdTrack_t *t, centity_t *cent, refEntity_t *model)
{
    VectorCopy(cent->lerpOrigin, t->origin);
    VectorClear(t->vel);
    t->time = cg.time;
    t->tiki = model->tiki;
}

/*
=================
Getting up off the floor (cg_getUpAnim)

With the game's own animations: on his back, the wounded man's "floortoknees" and then
"kneestostand" for the weapon in his hands; on his front, "pronetocrouch", then up into what he
does next. Played where he lies, turned the way he lies (HitReact's getUpProne, getUpSitYaw),
from the pose the ragdoll left him in, joint by joint.
=================
*/
#define RD_GU_IN_MS     600    // out of the ragdoll's pose, into the animation
#define RD_GU_CROSS_MS  200    // from one animation into the next (they all but meet)
#define RD_GU_OUT_MS    450    // and into what the server has him doing
#define RD_GU_OUTLOW_MS 700    // ...from a crouch

static void RD_M3Mul(const float *a, const float *b, float *o);
static void RD_M3T(const float *a, float *o);
static void RD_V3M(const float *v, const float *m, float *o);

static float RD_Smooth(float f)
{
    f = f < 0 ? 0 : (f > 1 ? 1 : f);
    return f * f * (3 - 2 * f);
}

// a turn (rows) eased from a to b, the short way round
static void RD_TurnBetween(const float *a, const float *b, float f, float *out)
{
    float  at[9], d[9], turn[9], q[4], half, s, c;
    vec3_t v;

    RD_M3T(a, at);
    RD_M3Mul(at, b, d); // (out = a * d^f)
    // (by its biggest part: near a half turn the others are all but nothing)
    if (d[0] + d[4] + d[8] > 0) {
        q[3] = 1 + d[0] + d[4] + d[8];
        q[0] = d[5] - d[7];
        q[1] = d[6] - d[2];
        q[2] = d[1] - d[3];
    } else if (d[0] >= d[4] && d[0] >= d[8]) {
        q[0] = 1 + d[0] - d[4] - d[8];
        q[1] = d[1] + d[3];
        q[2] = d[2] + d[6];
        q[3] = d[5] - d[7];
    } else if (d[4] >= d[8]) {
        q[0] = d[1] + d[3];
        q[1] = 1 - d[0] + d[4] - d[8];
        q[2] = d[5] + d[7];
        q[3] = d[6] - d[2];
    } else {
        q[0] = d[2] + d[6];
        q[1] = d[5] + d[7];
        q[2] = 1 - d[0] - d[4] + d[8];
        q[3] = d[1] - d[3];
    }
    if (q[3] < 0) {
        for (int k = 0; k < 4; k++) {
            q[k] = -q[k];
        }
    }
    VectorCopy(q, v);
    s = VectorNormalize(v);
    if (s < 1e-6f) {
        memcpy(out, a, sizeof(float) * 9);
        return;
    }
    half = atan2f(s, q[3]) * f;
    s    = sinf(half);
    c    = cosf(half);
    v[0] *= s;
    v[1] *= s;
    v[2] *= s;
    turn[0] = 1 - 2 * (v[1] * v[1] + v[2] * v[2]);
    turn[1] = 2 * (v[0] * v[1] + c * v[2]);
    turn[2] = 2 * (v[0] * v[2] - c * v[1]);
    turn[3] = 2 * (v[0] * v[1] - c * v[2]);
    turn[4] = 1 - 2 * (v[0] * v[0] + v[2] * v[2]);
    turn[5] = 2 * (v[1] * v[2] + c * v[0]);
    turn[6] = 2 * (v[0] * v[2] + c * v[1]);
    turn[7] = 2 * (v[1] * v[2] - c * v[0]);
    turn[8] = 1 - 2 * (v[0] * v[0] + v[1] * v[1]);
    RD_M3Mul(a, turn, out);
}

// a whole pose eased from a to b at the joints: every bone keeps its length on the way
static void RD_BlendPose(const float *a, const float *b, float f, const int *parents, int n, float *out)
{
    static float na[RD_MAX_BONES * 12], nb[RD_MAX_BONES * 12], no[RD_MAX_BONES * 12];
    static float len[RD_MAX_BONES];

    for (int i = 0; i < n; i++) {
        const float la = VectorLength(a + i * 12), lb = VectorLength(b + i * 12);
        for (int k = 0; k < 9; k++) {
            na[i * 12 + k] = la > 1e-5f ? a[i * 12 + k] / la : 0;
            nb[i * 12 + k] = lb > 1e-5f ? b[i * 12 + k] / lb : 0;
        }
        for (int k = 9; k < 12; k++) {
            na[i * 12 + k] = a[i * 12 + k];
            nb[i * 12 + k] = b[i * 12 + k];
        }
        len[i] = la + (lb - la) * f;
    }
    for (int i = 0; i < n; i++) {
        const int p = parents[i];
        float    *o = no + i * 12;

        if (p < 0 || p >= i) {
            RD_TurnBetween(na + i * 12, nb + i * 12, f, o);
            for (int k = 9; k < 12; k++) {
                o[k] = na[i * 12 + k] + (nb[i * 12 + k] - na[i * 12 + k]) * f;
            }
            continue;
        }
        float at[9], bt[9], la[9], lb[9], l[9];
        float d[3], oa[3], ob[3];
        RD_M3T(na + p * 12, at);
        RD_M3T(nb + p * 12, bt);
        RD_M3Mul(na + i * 12, at, la);
        RD_M3Mul(nb + i * 12, bt, lb);
        RD_TurnBetween(la, lb, f, l);
        RD_M3Mul(l, no + p * 12, o);
        VectorSubtract(na + i * 12 + 9, na + p * 12 + 9, d);
        RD_V3M(d, at, oa);
        VectorSubtract(nb + i * 12 + 9, nb + p * 12 + 9, d);
        RD_V3M(d, bt, ob);
        for (int k = 0; k < 3; k++) {
            oa[k] += (ob[k] - oa[k]) * f;
        }
        RD_V3M(oa, no + p * 12, d);
        VectorAdd(no + p * 12 + 9, d, o + 9);
    }
    for (int i = 0; i < n; i++) {
        for (int k = 0; k < 9; k++) {
            out[i * 12 + k] = no[i * 12 + k] * len[i];
        }
        VectorCopy(no + i * 12 + 9, out + i * 12 + 9);
    }
}

static int rdGuParents[RD_MAX_BONES];

// one of his animations at a time (seconds), in its own space, on a skeleton of its own
static bool RD_GetUpSample(const ragdoll_t *rd, int anim, float secs, float *out)
{
    static char names[RD_MAX_BONES * RD_NAME_LEN];
    refEntity_t pose;
    const float len = cgi.Anim_Time(rd->tiki, anim);

    memset(&pose, 0, sizeof(pose));
    pose.tiki                = rd->tiki;
    pose.entityNumber        = ENTITYNUM_NONE;
    pose.scale               = rd->scale;
    pose.actionWeight        = 1;
    pose.frameInfo[0].index  = anim;
    pose.frameInfo[0].time   = secs < 0 ? 0 : (secs > len - 0.01f ? len - 0.01f : secs);
    pose.frameInfo[0].weight = 1;
    cgi.TIKI_SetRagdollPose(rd->tiki, ENTITYNUM_NONE, rd->scale, NULL, 0);
    cgi.ForceUpdatePose(&pose);
    return cgi.TIKI_GetSkeleton(rd->tiki, ENTITYNUM_NONE, rd->scale, RD_MAX_BONES, rdGuParents, names, RD_NAME_LEN, out)
        == rd->numBones;
}

// what he holds, as his animations are named
static int RD_GetUpAnimFor(const ragdoll_t *rd, const char *what)
{
    static const char *weapons[] = {"rifle", "mp40", "mp44", "thompson", "bar", "pistol", "grenade", "unarmed"};
    const entityState_t *s = &cg_entities[rd->entityNum].currentState;
    int                  a;

    for (int i = 0; i < MAX_FRAMEINFOS; i++) {
        const char *now = s->frameInfo[i].weight > 0 ? cgi.Anim_NameForNum(rd->tiki, s->frameInfo[i].index) : NULL;
        for (int k = 0; now && k < (int)ARRAY_LEN(weapons); k++) {
            const int l = strlen(weapons[k]);
            if (!Q_stricmpn(now, weapons[k], l) && now[l] == '_') {
                a = cgi.Anim_NumForName(rd->tiki, va("%s_%s", weapons[k], what));
                if (a >= 0) {
                    return a;
                }
            }
        }
    }
    for (int k = 0; k < (int)ARRAY_LEN(weapons); k++) {
        a = cgi.Anim_NumForName(rd->tiki, va("%s_%s", weapons[k], what));
        if (a >= 0) {
            return a;
        }
    }
    return -1;
}

static int RD_GetUpAnimBegin(void *user)
{
    static float first[RD_MAX_BONES * 12];
    static cvar_t *cg_getUpAnim;
    ragdoll_t   *rd = (ragdoll_t *)user;
    const int    key = rd ? rd->segKeyBone[HR_S_TORSO] : -1;
    float        yaw, s, c;

    if (!cg_getUpAnim) {
        cg_getUpAnim = cgi.Cvar_Get("cg_getUpAnim", "1", CVAR_ARCHIVE);
    }
    if (!cg_getUpAnim->integer || !rd || !rd->inUse || !rd->living || key < 0 || key >= rd->numBones) {
        return 0;
    }
    if (rd->hb.getUpProne) {
        rd->guAnim[0]  = RD_GetUpAnimFor(rd, "pronetocrouch");
        rd->guAnim[1]  = -1;
        rd->guFrom[0]  = 0;
        rd->guSpeed[0] = 0.75f;
    } else {
        rd->guAnim[0]  = RD_GetUpAnimFor(rd, "pain_floortoknees");
        rd->guAnim[1]  = RD_GetUpAnimFor(rd, "pain_kneestostand");
        rd->guFrom[0]  = 0.3f; // (it lies there a while first: he has already)
        rd->guSpeed[0] = 1.5f;
        rd->guSpeed[1] = 1.2f;
        if (rd->guAnim[1] < 0) {
            return 0;
        }
    }
    if (rd->guAnim[0] < 0 || !RD_GetUpSample(rd, rd->guAnim[0], rd->guFrom[0], first)) {
        return 0; // (none on this model: he gets up as physics)
    }
    rd->guMs[0] = (int)(1000 * Q_max(0.3f, (cgi.Anim_Time(rd->tiki, rd->guAnim[0]) - rd->guFrom[0]) / rd->guSpeed[0]));
    rd->guMs[1] = rd->guAnim[1] >= 0 ? (int)(1000 * Q_max(0.3f, cgi.Anim_Time(rd->tiki, rd->guAnim[1]) / rd->guSpeed[1])) : 0;
    rd->guOut   = rd->guAnim[1] >= 0 ? RD_GU_OUT_MS : RD_GU_OUTLOW_MS;
    rd->hb.getUpMs = rd->guMs[0] + rd->guMs[1] + (rd->guAnim[1] >= 0 ? 0 : rd->guOut);

    // where he stands for that: the animation's hips over his own
    yaw = DEG2RAD(rd->hb.getUpSitYaw);
    s   = sinf(yaw);
    c   = cosf(yaw);
    rd->guYaw       = yaw;
    rd->guOrigin[0] = rd->bonePos[key][0] - (first[key * 12 + 9] * c - first[key * 12 + 10] * s);
    rd->guOrigin[1] = rd->bonePos[key][1] - (first[key * 12 + 9] * s + first[key * 12 + 10] * c);
    memcpy(rd->guAxis, rd->boneAxis, sizeof(rd->guAxis));
    memcpy(rd->guPos, rd->bonePos, sizeof(rd->guPos));

    // his game body there with him, held till he's up
    cgi.SendClientCommand(va(
        "hrgetupyaw %d %.0f %.1f %.1f %d", rd->entityNum, AngleNormalize360(rd->hb.getUpSitYaw), rd->guOrigin[0], rd->guOrigin[1],
        rd->hb.getUpMs
    ));
    if (cg_ragdollDebug->integer) {
        cgi.Printf(
            "ragdolls: %d gets up with %s, %d ms\n", rd->entityNum, cgi.Anim_NameForNum(rd->tiki, rd->guAnim[0]), rd->hb.getUpMs
        );
    }
    return 1;
}

// killed or knocked down on his way up: the physics has him, from the pose he's drawn in
static void RD_GetUpAnimAbort(void *user)
{
    ragdoll_t *rd = (ragdoll_t *)user;
    float      axis[HRP_MAX_PARTS * 9], pos[HRP_MAX_PARTS * 3], axis0[HRP_MAX_PARTS * 9], pos0[HRP_MAX_PARTS * 3];
    bool       have[HRP_MAX_PARTS] = {false};

    if (!rd || !rd->inUse || !rd->hb.getUpAnimated) {
        return;
    }
    for (int s = 0; s < HR_S_COUNT; s++) {
        const int part = rd->hb.segPart[s], key = rd->segKeyBone[s];
        if (!rd->hb.segValid[s] || part < 0 || part >= rd->hb.numParts || key < 0 || key >= rd->numBones || have[part]) {
            continue;
        }
        have[part] = true;
        memcpy(axis + part * 9, rd->boneAxis[key], sizeof(float) * 9);
        memcpy(axis0 + part * 9, rd->bone0Axis[key], sizeof(float) * 9);
        VectorCopy(rd->bonePos[key], pos + part * 3);
        VectorCopy(rd->bone0Pos[key], pos0 + part * 3);
    }
    for (int j = 0; j < rd->hb.numParts; j++) {
        if (!have[j]) {
            return;
        }
    }
    HR_BodyFromBones(&rd->hb, axis, pos, axis0, pos0);
}

// a pose of the animation, from its own space into the model's as it's drawn this frame
static void RD_GetUpPlace(const ragdoll_t *rd, const refEntity_t *model, const vec3_t origin, float *bones)
{
    const float s = sinf(rd->guYaw), c = cosf(rd->guYaw);

    for (int i = 0; i < rd->numBones; i++) {
        for (int k = 0; k < 4; k++) {
            float *v = bones + i * 12 + k * 3;
            vec3_t w;
            w[0] = v[0] * c - v[1] * s;
            w[1] = v[0] * s + v[1] * c;
            w[2] = v[2];
            if (k == 3) {
                VectorAdd(w, origin, w);
                VectorSubtract(w, model->origin, w);
            }
            RD_ToModel(model, w, v);
        }
    }
}

static bool RD_ArmPose(centity_t *cent, refEntity_t *model, int num, int n, float *bones);
static bool RD_LimpArm(const refEntity_t *model, int num, int n, float *bones, bool holds = false);
static void RD_LimpRising(const refEntity_t *model, int num, int n, float *bones);

static bool RD_DrawGetUp(ragdoll_t *rd, centity_t *cent, refEntity_t *model)
{
    static float from[RD_MAX_BONES * 12], pose[RD_MAX_BONES * 12], next[RD_MAX_BONES * 12];
    static int   parents[RD_MAX_BONES];
    static char  names[RD_MAX_BONES * RD_NAME_LEN];
    const int    num = cent->currentState.number;
    const int    ms  = cg.time - rd->hb.getUpStart;
    const float  over = RD_Smooth(ms / (float)rd->hb.getUpMs);
    float        f;
    vec3_t       origin;

    // the animation
    if (rd->guAnim[1] < 0 || ms < rd->guMs[0]) {
        if (!RD_GetUpSample(rd, rd->guAnim[0], rd->guFrom[0] + ms * 0.001f * rd->guSpeed[0], pose)) {
            return false;
        }
    } else {
        if (!RD_GetUpSample(rd, rd->guAnim[1], (ms - rd->guMs[0]) * 0.001f * rd->guSpeed[1], pose)) {
            return false;
        }
        f = (ms - rd->guMs[0]) / (float)RD_GU_CROSS_MS;
        if (f < 1 && RD_GetUpSample(rd, rd->guAnim[0], 1000, next)) {
            RD_BlendPose(next, pose, RD_Smooth(f), rdGuParents, rd->numBones, pose);
        }
    }
    // (where he lay, and by the end where his game body stands: it may not have fitted there)
    origin[0] = rd->guOrigin[0] + (cent->lerpOrigin[0] - rd->guOrigin[0]) * over;
    origin[1] = rd->guOrigin[1] + (cent->lerpOrigin[1] - rd->guOrigin[1]) * over;
    origin[2] = cent->lerpOrigin[2];
    RD_GetUpPlace(rd, model, origin, pose);

    // out of the pose the ragdoll left him in
    if (ms < RD_GU_IN_MS) {
        for (int i = 0; i < rd->numBones; i++) {
            vec3_t rel;
            for (int k = 0; k < 3; k++) {
                RD_ToModel(model, rd->guAxis[i][k], from + i * 12 + k * 3);
            }
            VectorSubtract(rd->guPos[i], model->origin, rel);
            RD_ToModel(model, rel, from + i * 12 + 9);
        }
        RD_BlendPose(from, pose, RD_Smooth(ms / (float)RD_GU_IN_MS), rdGuParents, rd->numBones, pose);
    }

    // (a shot arm hangs all the while)
    RD_LimpRising(model, num, rd->numBones, pose);

    // and into what the server has him doing
    f = 1 - (rd->hb.getUpMs - ms) / (float)rd->guOut;
    if (f > 0) {
        cgi.TIKI_SetRagdollPose(model->tiki, num, model->scale, NULL, 0);
        cgi.ForceUpdatePose(model);
        if (cgi.TIKI_GetSkeleton(model->tiki, num, model->scale, RD_MAX_BONES, parents, names, RD_NAME_LEN, next) == rd->numBones) {
            RD_ArmPose(cent, model, num, rd->numBones, next);
            RD_BlendPose(pose, next, RD_Smooth(f), parents, rd->numBones, pose);
        }
    }

    // (in the world too: what lights him, and where the physics takes him over if he's shot now)
    for (int i = 0; i < rd->numBones; i++) {
        for (int k = 0; k < 3; k++) {
            RD_ToWorld(model, pose + i * 12 + k * 3, rd->boneAxis[i][k]);
        }
        RD_ToWorld(model, pose + i * 12 + 9, rd->bonePos[i]);
        VectorAdd(rd->bonePos[i], model->origin, rd->bonePos[i]);
    }
    cgi.TIKI_SetRagdollPose(model->tiki, num, model->scale, pose, rd->numBones);
    RD_LightingOrigin(rd, model);
    return true;
}

/*
=================
RD_DrawLiving

A living body drawn from the physics; coming to on his feet, or at the end of getting up off
the floor, eased back into the animation the server is playing for him
=================
*/
static qboolean RD_DrawLiving(ragdoll_t *rd, centity_t *cent, refEntity_t *model)
{
    static float anim[RD_MAX_BONES * 12];
    static int   parents[RD_MAX_BONES];
    static char  names[RD_MAX_BONES * RD_NAME_LEN];
    float       *o;
    float        a = 0;
    int          num = cent->currentState.number;

    rd->lastSeen = cg.time;
    rd->scale    = model->scale;
    if (rd->living) {
        rd->facingYaw = cent->lerpAngles[YAW];
    }
    VectorCopy(cent->lerpOrigin, rd->deathOrigin); // (the tether: his game body, which the server moves)

    if (!rd->flinch && rd->hb.getUpStart && rd->hb.getUpAnimated && RD_DrawGetUp(rd, cent, model)) {
        return qtrue;
    }

    if (rd->flinch) {
        RD_DeathAnimSample(rd, model); // (where his animation has him: the flinch chases it)
        a = (cg.time - rd->flinchStart - RD_FLINCH_MS) / (float)RD_FLINCH_BLEND;
    } else if (rd->hb.resetDrawn) {
        rd->hb.resetDrawn = 0; // (knocked down again on his way up: plain physics)
    } else if (rd->hb.recoverStart) {
        a = (cg.time - rd->hb.recoverStart) / (float)RD_RECOVER_MS;
    } else if (rd->hb.getUpStart) {
        a = (cg.time - rd->hb.getUpStart) / (float)RD_GETUP_MS;
        a = (a - RD_GETUP_BLEND) / (1.0f - RD_GETUP_BLEND);
    }
    a = a < 0 ? 0 : (a > 1 ? 1 : a);
    a = a * a * (3 - 2 * a);

    // the physics' bones, into his model's space as it's drawn this frame
    o = rdBones;
    for (int i = 0; i < rd->numBones; i++, o += 12) {
        vec3_t rel;
        for (int k = 0; k < 3; k++) {
            RD_ToModel(model, rd->boneAxis[i][k], o + k * 3);
        }
        VectorSubtract(rd->bonePos[i], model->origin, rel);
        RD_ToModel(model, rel, o + 9);
    }

    if (a > 0.001f) {
        int n;

        // the animation's pose (the same model space), and part of the way to it
        cgi.TIKI_SetRagdollPose(model->tiki, num, model->scale, NULL, 0);
        cgi.ForceUpdatePose(model);
        n = cgi.TIKI_GetSkeleton(model->tiki, num, model->scale, RD_MAX_BONES, parents, names, RD_NAME_LEN, anim);
        if (n == rd->numBones) {
            RD_ArmPose(cent, model, num, n, anim); // (as he fights on: mirrored, an arm hanging)
            o = rdBones;
            for (int i = 0; i < n; i++, o += 12) {
                const float *b = anim + i * 12;
                RD_LerpAxes(o, b, a, o);
                for (int k = 0; k < 3; k++) {
                    o[9 + k] = o[9 + k] * (1 - a) + b[9 + k] * a;
                }
            }
        }
    }
    cgi.TIKI_SetRagdollPose(model->tiki, num, model->scale, rdBones, rd->numBones);

    if (a < 0.5f) {
        // light him where he is, not where his game body stands
        RD_LightingOrigin(rd, model);
    }
    return qtrue;
}

/*
=================
CG_Ragdoll_Apply
=================
*/

/*
=================
Hand wounds' poses (fgame g_hitreact.cpp tells us, "hrpose <entity> <pose>")

1: shot through his shooting hand, he fights on with his pistol in the other: his whole animation
   drawn mirrored, left for right (cg_handMirror)
2: both hands shot: he surrenders, hands up, held in the scientist's surrender animation (the only
   one the game has), turned onto his own skeleton (cg_surrenderPose)
=================
*/
static struct {
    int pose;    // 0 none, 1 mirrored, 2 surrender
    int since;   // cg.time it began
    int set;     // our pose is on his skeleton
    int model;   // whose (a number is used again for another man)
} rdPose[MAX_GENTITIES];

// (rdPose: 1 his right arm shot: mirrored, that arm hanging. 2 surrendering. 3 his left arm hanging)
static struct {
    int    time;            // cg.time it was last moved (0: not hanging)
    int    arm;             // 0 his left, 1 his right
    vec3_t elbow, hand;     // world, now and the step before
    vec3_t elbow0, hand0;
    float  side;            // how much of his legs are his own, not mirrored (going sideways)
    int    sideTime;
} rdArm[MAX_GENTITIES];
static bool rdMirrorStale;

// the limbs with no strength in them, as HitReact wants them
static int RD_ArmsOff(int num)
{
    const int p = num > 0 && num < MAX_GENTITIES ? rdPose[num].pose : 0;
    return p == 1 ? HR_LIMB_RARM : p == 3 ? HR_LIMB_LARM : 0;
}

static int rdBorrowTried;
static void RD_ClearPoses(void)
{
    memset(rdPose, 0, sizeof(rdPose));
    memset(rdArm, 0, sizeof(rdArm));
    rdMirrorStale = true;
    rdBorrowTried = 0;
}

void CG_Ragdoll_SetPose(int entityNum, int pose)
{
    if (entityNum <= 0 || entityNum >= MAX_GENTITIES) {
        return;
    }
    if (rdPose[entityNum].pose != pose) {
        rdPose[entityNum].pose  = pose;
        rdPose[entityNum].since = cg.time ? cg.time : 1;
        rdPose[entityNum].model = cg_entities[entityNum].currentValid ? cg_entities[entityNum].currentState.modelindex : 0;
    }
    if (cg_ragdollDebug->integer) {
        cgi.Printf("ragdolls: body %d pose %s\n", entityNum, pose == 1 ? "mirrored (pistol in his other hand), right arm hanging" : pose == 3 ? "left arm hanging" : pose == 2 ? "surrendering" : "his own");
    }
}

// rows times rows: a[3x3] * b[3x3] (both as axis rows)
static void RD_M3Mul(const float *a, const float *b, float *o)
{
    float t[9];
    for (int r = 0; r < 3; r++) {
        for (int c = 0; c < 3; c++) {
            t[r * 3 + c] = a[r * 3 + 0] * b[0 * 3 + c] + a[r * 3 + 1] * b[1 * 3 + c] + a[r * 3 + 2] * b[2 * 3 + c];
        }
    }
    memcpy(o, t, sizeof(t));
}

static void RD_M3T(const float *a, float *o)
{
    float t[9];
    for (int r = 0; r < 3; r++) {
        for (int c = 0; c < 3; c++) {
            t[r * 3 + c] = a[c * 3 + r];
        }
    }
    memcpy(o, t, sizeof(t));
}

// row vector times rows
static void RD_V3M(const float *v, const float *m, float *o)
{
    float t[3];
    for (int c = 0; c < 3; c++) {
        t[c] = v[0] * m[0 * 3 + c] + v[1] * m[1 * 3 + c] + v[2] * m[2 * 3 + c];
    }
    VectorCopy(t, o);
}

// the bone on his other side: L for R, left for right (itself in the middle)
static int RD_PartnerBone(const char *names, int n, int b)
{
    char        want[RD_NAME_LEN];
    const char *nm = names + b * RD_NAME_LEN;
    if (!Q_stricmpn(nm, "tag_weapon", 10)) {
        return b; // (the weapon goes where his hand goes: its own tag, mirrored, is in his other hand)
    }
    const char *swaps[][2] = {{" L ", " R "}, {" R ", " L "}, {"left", "right"}, {"right", "left"}, {"Left", "Right"},
                              {"Right", "Left"}, {"_l", "_r"}, {"_r", "_l"}};
    for (int k = 0; k < 8; k++) {
        const char *at = strstr(nm, swaps[k][0]);
        if (!at) {
            continue;
        }
        if (k >= 6 && at[strlen(swaps[k][0])] != 0) {
            continue; // (_l, _r only at the end)
        }
        size_t pre = at - nm;
        Com_sprintf(want, sizeof(want), "%.*s%s%s", (int)pre, nm, swaps[k][1], at + strlen(swaps[k][0]));
        for (int i = 0; i < n; i++) {
            if (!Q_stricmp(names + i * RD_NAME_LEN, want)) {
                return i;
            }
        }
        break;
    }
    return b;
}

static struct {
    dtiki_t *tiki;
    int      n, mirrorAxis;
    int      partner[RD_MAX_BONES];
    float    fix[RD_MAX_BONES * 9]; // X_i = M_i0 R M_j0^T: keeps a mirrored bone a true turn
} rdMirrors[8];
static int rdMirrorAt;
#define rdMirror rdMirrors[rdMirrorAt]

static float rdPoseAnim[RD_MAX_BONES * 12], rdPoseOut[RD_MAX_BONES * 12], rdPoseRef[RD_MAX_BONES * 12];
static int   rdPoseParents[RD_MAX_BONES];
static char  rdPoseNames[RD_MAX_BONES * RD_NAME_LEN];

// his skeleton at rest (no animation), for the mirror's fixes
static bool RD_MirrorSetup(dtiki_t *tiki)
{
    refEntity_t ent;
    int         n, lt, rt;

    if (rdMirrorStale) {
        memset(rdMirrors, 0, sizeof(rdMirrors));
        rdMirrorStale = false;
    }
    for (int i = 0; i < 8; i++) {
        if (rdMirrors[i].tiki == tiki) {
            rdMirrorAt = i;
            return rdMirror.n > 0;
        }
    }
    rdMirrorAt    = (rdMirrorAt + 1) % 8;
    rdMirror.tiki = tiki;
    rdMirror.n    = 0;
    memset(&ent, 0, sizeof(ent));
    ent.tiki         = tiki;
    ent.entityNumber = ENTITYNUM_NONE;
    ent.scale        = 1;
    AxisClear(ent.axis);
    cgi.TIKI_SetRagdollPose(tiki, ENTITYNUM_NONE, 1, NULL, 0);
    cgi.ForceUpdatePose(&ent);
    n = cgi.TIKI_GetSkeleton(tiki, ENTITYNUM_NONE, 1, RD_MAX_BONES, rdPoseParents, rdPoseNames, RD_NAME_LEN, rdPoseRef);
    lt = RD_DumpFind(rdPoseNames, n, "L Thigh");
    rt = RD_DumpFind(rdPoseNames, n, "R Thigh");
    if (n <= 0 || lt < 0 || rt < 0) {
        return false;
    }
    // (his left-right line: where his thighs differ most)
    {
        float d[3];
        VectorSubtract(rdPoseRef + lt * 12 + 9, rdPoseRef + rt * 12 + 9, d);
        rdMirror.mirrorAxis = fabs(d[0]) > fabs(d[1]) ? (fabs(d[0]) > fabs(d[2]) ? 0 : 2) : (fabs(d[1]) > fabs(d[2]) ? 1 : 2);
    }
    for (int i = 0; i < n; i++) {
        float Rj[9], jt[9];
        int   j            = RD_PartnerBone(rdPoseNames, n, i);
        rdMirror.partner[i] = j;
        // X_i = M_i0 * R * M_j0^T
        memcpy(Rj, rdPoseRef + j * 12, sizeof(Rj));
        for (int r = 0; r < 3; r++) {
            Rj[r * 3 + rdMirror.mirrorAxis] = -Rj[r * 3 + rdMirror.mirrorAxis]; // M_j0 * R
        }
        RD_M3T(Rj, jt);
        RD_M3Mul(rdPoseRef + i * 12, jt, rdMirror.fix + i * 9);
        if (!Q_stricmpn(rdPoseNames + i * RD_NAME_LEN, "tag_weapon", 10)) {
            // a gun is the same on both sides: turned over across its own left-right line. (As his bones
            // are, by how the tag lies in the rest pose, it pointed some 25 degrees off)
            float *x = rdMirror.fix + i * 9;
            memset(x, 0, sizeof(float) * 9);
            x[0] = x[8] = 1;
            x[4]        = -1;
        }
    }
    rdMirror.n = n;
    if (cg_ragdollDebug->integer) {
        float worst = 0;
        for (int i = 0; i < n; i++) {
            const float *a = rdPoseRef + i * 12 + 9, *b = rdPoseRef + rdMirror.partner[i] * 12 + 9;
            float        e = 0;
            for (int k = 0; k < 3; k++) {
                float w = k == rdMirror.mirrorAxis ? -b[k] : b[k];
                e += (a[k] - w) * (a[k] - w);
            }
            worst = sqrtf(e) > worst ? sqrtf(e) : worst;
        }
        cgi.Printf("ragdolls: mirror for %s: %d bones, side axis %d, worst mismatch %.2f\n", tiki->name, n, rdMirror.mirrorAxis, worst);
        const char *show[] = {"Pelvis", "L Thigh", "R Thigh", "L Hand", "R Hand", "Head", "L Clavicle", "R Clavicle"};
        for (int k = 0; k < 8; k++) {
            int b = RD_DumpFind(rdPoseNames, n, show[k]);
            if (b >= 0) {
                const float *m = rdPoseRef + b * 12;
                cgi.Printf("ragdolls: rest %s at %.1f %.1f %.1f axes %.2f %.2f %.2f / %.2f %.2f %.2f / %.2f %.2f %.2f\n", show[k], m[9], m[10], m[11],
                           m[0], m[1], m[2], m[3], m[4], m[5], m[6], m[7], m[8]);
            }
        }
    }
    return true;
}

static void RD_PoseMirror(int n)
{
    // (his left-right line in this pose's space: the rest pose's space is the skeleton's own)
    int ax = 1;
    {
        int lt = RD_DumpFind(rdPoseNames, n, "L Thigh"), rt = RD_DumpFind(rdPoseNames, n, "R Thigh");
        if (lt >= 0 && rt >= 0) {
            float d[3];
            VectorSubtract(rdPoseAnim + lt * 12 + 9, rdPoseAnim + rt * 12 + 9, d);
            ax = fabs(d[0]) > fabs(d[1]) ? (fabs(d[0]) > fabs(d[2]) ? 0 : 2) : (fabs(d[1]) > fabs(d[2]) ? 1 : 2);
        }
    }
    for (int i = 0; i < n; i++) {
        int    j = rdMirror.partner[i];
        float  m[9];
        float *o = rdPoseOut + i * 12;
        memcpy(m, rdPoseAnim + j * 12, sizeof(m));
        for (int r = 0; r < 3; r++) {
            m[r * 3 + ax] = -m[r * 3 + ax];
        }
        RD_M3Mul(rdMirror.fix + i * 9, m, o);
        for (int k = 0; k < 3; k++) {
            o[9 + k] = rdPoseAnim[j * 12 + 9 + k] * (k == ax ? -1.0f : 1.0f);
        }
    }
}

// the scientist's surrender, on his bones: its turns, his own bone lengths
static bool RD_PoseSurrender(dtiki_t *tiki, float scale, int n, float secs)
{
    static dtiki_t *sci;
    static int      sciAnim = -2;
    static float    sciBones[RD_MAX_BONES * 12];
    static int      sciParents[RD_MAX_BONES];
    static char     sciNames[RD_MAX_BONES * RD_NAME_LEN];
    refEntity_t     ent;
    int             sn;
    float           len;

    if (sciAnim == -2) {
        qhandle_t h = cgi.R_RegisterModel("models/human/german_misc_scientist.tik");
        sci         = h ? cgi.R_Model_GetHandle(h) : NULL;
        sciAnim     = sci ? cgi.Anim_NumForName(sci, "scientist_surrender") : -1;
        if (cg_ragdollDebug->integer) {
            cgi.Printf("ragdolls: surrender animation %s\n", sciAnim >= 0 ? "found" : "missing");
        }
    }
    if (!sci || sciAnim < 0) {
        return false;
    }
    len = cgi.Anim_Time(sci, sciAnim);
    memset(&ent, 0, sizeof(ent));
    ent.tiki                = sci;
    ent.entityNumber        = ENTITYNUM_NONE;
    ent.scale               = 1;
    ent.actionWeight        = 1;
    ent.frameInfo[0].index  = sciAnim;
    ent.frameInfo[0].time   = secs < len - 0.02f ? secs : len - 0.02f; // (then held, hands up)
    ent.frameInfo[0].weight = 1;
    AxisClear(ent.axis);
    cgi.TIKI_SetRagdollPose(sci, ENTITYNUM_NONE, 1, NULL, 0);
    cgi.ForceUpdatePose(&ent);
    sn = cgi.TIKI_GetSkeleton(sci, ENTITYNUM_NONE, 1, RD_MAX_BONES, sciParents, sciNames, RD_NAME_LEN, sciBones);
    if (sn <= 0) {
        return false;
    }
    for (int i = 0; i < n; i++) {
        const float *mine = rdPoseAnim + i * 12;
        float       *o    = rdPoseOut + i * 12;
        int          p    = rdPoseParents[i], si = -1;
        for (int k = 0; k < sn; k++) {
            if (!Q_stricmp(sciNames + k * RD_NAME_LEN, rdPoseNames + i * RD_NAME_LEN)) {
                si = k;
                break;
            }
        }
        if (p < 0 || p >= i) {
            // the root: where the scientist's is
            if (si >= 0) {
                memcpy(o, sciBones + si * 12, sizeof(float) * 12);
                VectorScale(o + 9, scale, o + 9);
            } else {
                memcpy(o, mine, sizeof(float) * 12);
            }
            continue;
        }
        float lrot[9], pt[9], loff[3], d[3];
        // his own offset from his parent (bone lengths stay his)
        RD_M3T(rdPoseAnim + p * 12, pt);
        VectorSubtract(mine + 9, rdPoseAnim + p * 12 + 9, d);
        RD_V3M(d, pt, loff);
        if (si >= 0 && sciParents[si] >= 0) {
            float spt[9];
            RD_M3T(sciBones + sciParents[si] * 12, spt);
            RD_M3Mul(sciBones + si * 12, spt, lrot); // the scientist's turn from his parent
        } else {
            RD_M3Mul(mine, pt, lrot); // (his own: a tag, a piece of gear)
        }
        RD_M3Mul(lrot, rdPoseOut + p * 12, o);
        RD_V3M(loff, rdPoseOut + p * 12, d);
        VectorAdd(rdPoseOut + p * 12 + 9, d, o + 9);
    }
    return true;
}

// a living man with a hand wound's pose on him, or none (CG_Ragdoll_Apply, alive and not a ragdoll)
// v turned as the turn that takes the way a to the way b
static void RD_TurnTo(const vec3_t a, const vec3_t b, const float *v, float *out)
{
    vec3_t axis, t;
    float  c = DotProduct(a, b), s, d;

    CrossProduct(a, b, axis);
    s = VectorNormalize(axis);
    if (s < 0.0001f) {
        if (out != v) {
            VectorCopy(v, out);
        }
        return; // (the same way; straight back can't be, an arm that swings there does it over many frames)
    }
    CrossProduct(axis, v, t);
    d = DotProduct(axis, v) * (1 - c);
    for (int k = 0; k < 3; k++) {
        out[k] = v[k] * c + t[k] * s + axis[k] * d;
    }
}

// the bones from this one down, turned about its joint (what he holds only if holds: else his other hand has it)
static void RD_TurnLimb(float *bones, int n, int top, const vec3_t a, const vec3_t b, bool holds)
{
    vec3_t at;

    VectorCopy(bones + top * 12 + 9, at);
    for (int i = top; i < n; i++) {
        float *m = bones + i * 12;
        vec3_t v;
        int    p = i;
        while (p > top) {
            p = rdPoseParents[p];
        }
        if (p != top || (!holds && !Q_stricmpn(rdPoseNames + i * RD_NAME_LEN, "tag_weapon", 10))) {
            continue;
        }
        for (int k = 0; k < 3; k++) {
            VectorCopy(m + k * 3, v);
            RD_TurnTo(a, b, v, m + k * 3);
        }
        VectorSubtract(m + 9, at, v);
        RD_TurnTo(a, b, v, v);
        VectorAdd(at, v, m + 9);
    }
}

static void RD_KeepLength(const vec3_t from, vec3_t to, float len)
{
    vec3_t d;
    VectorSubtract(to, from, d);
    if (VectorNormalize(d) < 0.001f) {
        VectorSet(d, 0, 0, -1);
    }
    VectorMA(from, len, d, to);
}

/*
=================
RD_LimpArm

An arm that's been shot through: no strength in it. Two weights on a string, his elbow and his hand,
hang from his shoulder and swing as he moves, kept off his side and from bending backwards; his bones
(bones: model space, rdPoseNames and rdPoseParents as RD_PosedAs left them) go where they are.
=================
*/
static bool RD_LimpArm(const refEntity_t *model, int num, int n, float *bones, bool holds)
{
    const int   pose = num > 0 && num < MAX_GENTITIES ? rdPose[num].pose : 0;
    const int   arm  = pose == 1;
    const float unit = RD_In(1.0f);
    int         u, f, h, o, ms, steps;
    vec3_t      s, e, w, out, fwd, a, b, d;
    float       upper, lower;

    if (pose != 1 && pose != 3) {
        return false;
    }
    u = RD_DumpFind(rdPoseNames, n, arm ? "R UpperArm" : "L UpperArm");
    f = RD_DumpFind(rdPoseNames, n, arm ? "R Forearm" : "L Forearm");
    h = RD_DumpFind(rdPoseNames, n, arm ? "R Hand" : "L Hand");
    o = RD_DumpFind(rdPoseNames, n, arm ? "L UpperArm" : "R UpperArm");
    if (u < 0 || f <= u || h <= f || o < 0) {
        return false;
    }
#define RD_WORLD(bone, to)                           \
    RD_ToWorld(model, bones + (bone) * 12 + 9, to);  \
    VectorAdd(to, model->origin, to)
    RD_WORLD(u, s);
    RD_WORLD(f, e);
    RD_WORLD(h, w);
    RD_WORLD(o, d);
#undef RD_WORLD
    upper = Distance(s, e);
    lower = Distance(e, w);
    if (upper < 0.1f || lower < 0.1f) {
        return false;
    }
    VectorSubtract(s, d, out); // (away from his chest, level)
    out[2] = 0;
    if (VectorNormalize(out) < 0.1f) {
        VectorCopy(model->axis[1], out);
        VectorScale(out, arm ? -1.0f : 1.0f, out);
    }
    fwd[0] = arm ? -out[1] : out[1]; // (out to his right: ahead is a quarter turn to the left of it)
    fwd[1] = arm ? out[0] : -out[0];
    fwd[2] = 0;

    ms = cg.time - rdArm[num].time;
    if (!rdArm[num].time || rdArm[num].arm != arm || ms < 0 || ms > 300 || Distance(rdArm[num].elbow, s) > upper * 3) {
        // from where it is
        VectorCopy(e, rdArm[num].elbow);
        VectorCopy(e, rdArm[num].elbow0);
        VectorCopy(w, rdArm[num].hand);
        VectorCopy(w, rdArm[num].hand0);
        rdArm[num].arm = arm;
        ms             = 0;
    }
    steps = (ms + 7) / 8;
    for (int k = 0; k < steps; k++) {
        const float dt = ms * 0.001f / steps, keep = expf(-2.2f * dt), g = 386.0f * unit * dt * dt;
        float      *at[2] = {rdArm[num].elbow, rdArm[num].hand}, *was[2] = {rdArm[num].elbow0, rdArm[num].hand0};
        for (int i = 0; i < 2; i++) {
            for (int q = 0; q < 3; q++) {
                float now = at[i][q];
                at[i][q] += (now - was[i][q]) * keep - (q == 2 ? g : 0);
                was[i][q] = now;
            }
        }
        for (int i = 0; i < 3; i++) {
            float x;
            RD_KeepLength(s, at[0], upper);
            VectorSubtract(at[0], s, d);
            if ((x = DotProduct(d, out)) < 0.6f * unit) {
                VectorMA(at[0], 0.6f * unit - x, out, at[0]);
            }
            RD_KeepLength(at[0], at[1], lower);
            VectorSubtract(at[1], s, d);
            if ((x = DotProduct(d, out)) < 1.0f * unit) {
                VectorMA(at[1], 1.0f * unit - x, out, at[1]);
            }
            // (his elbow bends forwards only, and hangs a little bent)
            VectorSubtract(at[0], s, a);
            VectorSubtract(at[1], at[0], b);
            x = DotProduct(b, fwd) / lower - DotProduct(a, fwd) / upper;
            if (x < 0.12f) {
                VectorMA(at[1], (0.12f - x) * lower, fwd, at[1]);
            }
        }
        RD_KeepLength(s, at[0], upper);
        RD_KeepLength(at[0], at[1], lower);
    }
    rdArm[num].time = cg.time ? cg.time : 1;

    // his bones there (his shoulder may have moved since, within one frame: from it, not from where it was)
    RD_KeepLength(s, rdArm[num].elbow, upper);
    RD_KeepLength(rdArm[num].elbow, rdArm[num].hand, lower);
    VectorSubtract(rdArm[num].elbow, s, d);
    RD_ToModel(model, d, b);
    VectorSubtract(bones + f * 12 + 9, bones + u * 12 + 9, a);
    VectorNormalize(a);
    VectorNormalize(b);
    RD_TurnLimb(bones, n, u, a, b, holds);
    VectorSubtract(rdArm[num].hand, rdArm[num].elbow, d);
    RD_ToModel(model, d, b);
    VectorSubtract(bones + h * 12 + 9, bones + f * 12 + 9, a);
    VectorNormalize(a);
    VectorNormalize(b);
    RD_TurnLimb(bones, n, f, a, b, holds);
    return true;
}

/*
=================
RD_PosedAs

The pose the server has told us he's in, from his animation: into rdPoseOut, model space. How many
bones, 0 if it can't be done.
=================
*/
static int RD_PosedAs(centity_t *cent, refEntity_t *model, int num, int pose)
{
    static vec4_t quats[5];
    vec4_t       *own = model->bone_quat;
    int           n;

    if (pose == 1) {
        if (!RD_MirrorSetup(model->tiki)) {
            return 0;
        }
        // (where he aims, too: his chest, turned to his left at you, would be turned to his right)
        if (own) {
            for (int i = 0; i < 5; i++) {
                quats[i][0] = -own[i][0];
                quats[i][1] = own[i][1];
                quats[i][2] = -own[i][2];
                quats[i][3] = own[i][3];
            }
            // (up and down it's the same either way)
            model->bone_quat = quats;
        }
    }
    cgi.TIKI_SetRagdollPose(model->tiki, num, model->scale, NULL, 0);
    cgi.ForceUpdatePose(model);
    n = cgi.TIKI_GetSkeleton(model->tiki, num, model->scale, RD_MAX_BONES, rdPoseParents, rdPoseNames, RD_NAME_LEN, rdPoseAnim);
    model->bone_quat = own;
    if (n <= 0) {
        return 0;
    }
    if (pose == 1) {
        int   spine = RD_DumpFind(rdPoseNames, n, "Spine");
        float fwd, lft, want, step;

        if (rdMirror.n != n) {
            return 0;
        }
        RD_PoseMirror(n);
        // going sideways his legs are his own: mirrored, they ran the other way
        fwd  = DotProduct(rdTrack[num].vel, model->axis[0]);
        lft  = DotProduct(rdTrack[num].vel, model->axis[1]);
        want = fabs(lft) > 30 && fabs(lft) > fabs(fwd) ? 1.0f : 0.0f;
        step = (cg.time - rdArm[num].sideTime) / 250.0f;
        if (step < 0 || step > 2) {
            rdArm[num].side = want;
        } else {
            rdArm[num].side += Com_Clamp(-step, step, want - rdArm[num].side);
        }
        rdArm[num].sideTime = cg.time;
        if (rdArm[num].side > 0.01f && spine >= 0) {
            static float low[RD_MAX_BONES * 12];
            vec3_t       d;
            VectorSubtract(rdPoseAnim + spine * 12 + 9, rdPoseOut + spine * 12 + 9, d);
            for (int i = 0; i < n; i++) {
                int p = i;
                while (p > spine) {
                    p = rdPoseParents[p];
                }
                if (p == spine || !Q_stricmpn(rdPoseNames + i * RD_NAME_LEN, "tag_weapon", 10)) {
                    memcpy(low + i * 12, rdPoseOut + i * 12, sizeof(float) * 9);
                    VectorAdd(rdPoseOut + i * 12 + 9, d, low + i * 12 + 9);
                } else {
                    memcpy(low + i * 12, rdPoseAnim + i * 12, sizeof(float) * 12);
                }
            }
            for (int i = 0; i < n; i++) {
                float *o = rdPoseOut + i * 12;
                RD_LerpAxes(o, low + i * 12, rdArm[num].side, o);
                for (int k = 0; k < 3; k++) {
                    o[9 + k] += (low[i * 12 + 9 + k] - o[9 + k]) * rdArm[num].side;
                }
            }
        }
    } else if (pose == 3) {
        memcpy(rdPoseOut, rdPoseAnim, sizeof(float) * 12 * n);
    } else if (!RD_PoseSurrender(model->tiki, model->scale, n, (cg.time - rdPose[num].since) * 0.001f)) {
        return 0;
    }
    return n;
}

// getting up, by an animation of the game's that knows nothing of his arm
static void RD_LimpRising(const refEntity_t *model, int num, int n, float *bones)
{
    if ((rdPose[num].pose == 1 || rdPose[num].pose == 3)
        && cgi.TIKI_GetSkeleton(model->tiki, num, model->scale, RD_MAX_BONES, rdPoseParents, rdPoseNames, RD_NAME_LEN, rdPoseAnim) == n) {
        RD_LimpArm(model, num, n, bones, true);
    }
}

static bool RD_PoseWanted(int pose)
{
    static cvar_t *mirrorOn, *surrenderOn;

    if (!mirrorOn) {
        mirrorOn    = cgi.Cvar_Get("cg_handMirror", "1", CVAR_ARCHIVE);
        surrenderOn = cgi.Cvar_Get("cg_surrenderPose", "1", CVAR_ARCHIVE);
    }
    return pose && ((pose != 1 && pose != 3) || mirrorOn->integer) && (pose != 2 || surrenderOn->integer);
}

// for one coming out of the physics: his animation as it will be drawn then. (The skeletor is left with
// no pose of ours on it.)
static bool RD_ArmPose(centity_t *cent, refEntity_t *model, int num, int n, float *bones)
{
    const int pose = rdPose[num].pose;

    if (!RD_PoseWanted(pose) || RD_PosedAs(cent, model, num, pose) != n) {
        return false;
    }
    RD_LimpArm(model, num, n, rdPoseOut);
    memcpy(bones, rdPoseOut, sizeof(float) * 12 * n);
    return true;
}

static void RD_PoseOverride(centity_t *cent, refEntity_t *model, int num)
{
    int pose = rdPose[num].pose, n;

    if (cg.snap && num == cg.snap->ps.clientNum) {
        // the player himself (his world model: third person, and what hangs on his tags), lying
        // prone: the soldiers' prone animations on his bones, as his first-person body has them
        if (cg.predicted_player_state.stats[STAT_BRUTAL] & STAT_BRUTAL_PRONE) {
            const float *v   = cg.predicted_player_state.velocity;
            float        yaw = DEG2RAD(cg.predicted_player_state.viewangles[YAW]);
            float        fwd = v[0] * cosf(yaw) + v[1] * sinf(yaw), lft = -v[0] * sinf(yaw) + v[1] * cosf(yaw);
            const char  *a   = "rifle_prone_aim";
            float        sc  = model->tiki->load_scale * (model->scale > 0 ? model->scale : 1.0f);
            if (fabs(fwd) > 8 || fabs(lft) > 8) {
                a = fabs(fwd) >= fabs(lft) ? (fwd > 0 ? "rifle_prone_walk_forward" : "rifle_prone_walk_back")
                                           : (lft > 0 ? "rifle_prone_walk_left" : "rifle_prone_walk_right");
            }
            cgi.TIKI_SetRagdollPose(model->tiki, num, model->scale, NULL, 0);
            cgi.ForceUpdatePose(model);
            n = cgi.TIKI_GetSkeleton(model->tiki, num, model->scale, RD_MAX_BONES, rdPoseParents, rdPoseNames, RD_NAME_LEN, rdPoseAnim);
            if (n > 0 && sc > 0.0001f) {
                // (to the skeleton's own space, as Gore_GetPose gives bones, and back)
                for (int i = 0; i < n; i++) {
                    for (int k = 0; k < 3; k++) {
                        rdPoseAnim[i * 12 + 9 + k] = rdPoseAnim[i * 12 + 9 + k] / sc - model->tiki->load_origin[k];
                    }
                }
                if (CG_Ragdoll_BorrowPose(model->tiki, rdPoseAnim, n, a, cg.time * 0.001f)) {
                    for (int i = 0; i < n; i++) {
                        for (int k = 0; k < 3; k++) {
                            rdPoseAnim[i * 12 + 9 + k] = (rdPoseAnim[i * 12 + 9 + k] + model->tiki->load_origin[k]) * sc;
                        }
                    }
                    cgi.TIKI_SetRagdollPose(model->tiki, num, model->scale, rdPoseAnim, n);
                    rdPose[num].set = 1;
                    return;
                }
            }
        }
        if (rdPose[num].set) {
            cgi.TIKI_SetRagdollPose(model->tiki, num, model->scale, NULL, 0);
            rdPose[num].set = 0;
        }
        return;
    }
    if (pose && !rdPose[num].model) {
        rdPose[num].model = cent->currentState.modelindex;
    }
    if (pose && ((cent->currentState.eFlags & EF_DEAD) || rdPose[num].model != cent->currentState.modelindex)) {
        // (dead, or this number is someone else now: done with)
        rdPose[num].pose  = 0;
        rdPose[num].model = 0;
        pose              = 0;
    }
    if (!RD_PoseWanted(pose)) {
        pose = 0;
    }
    if (!pose) {
        if (rdPose[num].set) {
            cgi.TIKI_SetRagdollPose(model->tiki, num, model->scale, NULL, 0);
            rdPose[num].set = 0;
        }
        return;
    }
    n = RD_PosedAs(cent, model, num, pose);
    if (!n) {
        return;
    }
    RD_LimpArm(model, num, n, rdPoseOut);
    cgi.TIKI_SetRagdollPose(model->tiki, num, model->scale, rdPoseOut, n);
    rdPose[num].set = 1;
}


/*
=================
CG_Ragdoll_BorrowPose

The player's body lying prone (fgame g_hitreact.cpp G_HitReact_Prone): the player models have no
prone animations, the soldiers do (human_rifle.tik). Poses his bones (raw, as Gore_GetPose gives
them) in the soldier's prone animation: its turns, his own bone lengths. 0 if it can't.
=================
*/
static int RD_BorrowFrom(dtiki_t *tiki, float *raw, int n, refEntity_t *ent);

int CG_Ragdoll_BorrowPose(dtiki_t *tiki, float *raw, int n, const char *anim, float secs)
{
    static dtiki_t *donor;
    int            &tried = rdBorrowTried;
    refEntity_t     ent;
    int             a;
    float           len;

    if (!tried) {
        // ours first: the prone animations on every map (zz_brutalgore.pk3); then a soldier's
        qhandle_t h = cgi.R_RegisterModel("models/brutalgore/prone_donor.tik");
        donor       = h ? cgi.R_Model_GetHandle(h) : NULL;
        if (!donor || cgi.Anim_NumForName(donor, "rifle_prone_aim") < 0) {
            h     = cgi.R_RegisterModel("models/human/german_wehrmact_soldier.tik");
            donor = h ? cgi.R_Model_GetHandle(h) : NULL;
        }
        tried = 1;
        if (cg_ragdollDebug->integer) {
            cgi.Printf("ragdolls: prone animations from %s\n", donor ? donor->name : "nothing");
        }
    }
    a = donor ? cgi.Anim_NumForName(donor, anim) : -1;
    if (a < 0 && donor && !Q_stricmpn(anim, "rifle_", 6)) {
        // (the soldiers' animations come by map: whichever weapon's prone set this one has)
        static const char *other[] = {"mp40_", "thompson_", "mp44_", "bar_"};
        for (int k = 0; k < 4 && a < 0; k++) {
            a = cgi.Anim_NumForName(donor, va("%s%s", other[k], anim + 6));
        }
    }
    if (!donor || !tiki || n <= 0 || n > RD_MAX_BONES || a < 0) {
        if (cg_ragdollDebug->integer) {
            cgi.Printf("ragdolls: borrow %s: donor %d, n %d, no such animation\n", anim, donor ? 1 : 0, n);
        }
        return 0;
    }
    len = cgi.Anim_Time(donor, a);
    memset(&ent, 0, sizeof(ent));
    ent.tiki                = donor;
    ent.actionWeight        = 1;
    ent.frameInfo[0].index  = a;
    ent.frameInfo[0].time   = len > 0.01f ? fmodf(secs, len) : 0;
    ent.frameInfo[0].weight = 1;
    return RD_BorrowFrom(tiki, raw, n, &ent);
}

// the same from another man as he is drawn: his animations at the moment they are at (cg_playerbody.cpp)
int CG_Ragdoll_BorrowFrom(dtiki_t *tiki, float *raw, int n, const refEntity_t *man)
{
    static int    noTags[NUM_BONE_CONTROLLERS];
    static vec4_t noQuats[NUM_BONE_CONTROLLERS];
    refEntity_t   ent;

    if (!tiki || !man->tiki || n <= 0 || n > RD_MAX_BONES) {
        return 0;
    }
    for (int i = 0; i < NUM_BONE_CONTROLLERS; i++) {
        noTags[i] = -1;
        VectorClear(noQuats[i]);
        noQuats[i][3] = 1;
    }
    memset(&ent, 0, sizeof(ent));
    ent.tiki         = man->tiki;
    ent.actionWeight = man->actionWeight;
    ent.bone_tag     = noTags;
    ent.bone_quat    = noQuats;
    memcpy(ent.frameInfo, man->frameInfo, sizeof(ent.frameInfo));
    return RD_BorrowFrom(tiki, raw, n, &ent);
}

static int RD_BorrowFrom(dtiki_t *tiki, float *raw, int n, refEntity_t *ent)
{
    static float    dBones[RD_MAX_BONES * 12], mine[RD_MAX_BONES * 12], out[RD_MAX_BONES * 12];
    static int      dParents[RD_MAX_BONES], myParents[RD_MAX_BONES];
    static char     dNames[RD_MAX_BONES * RD_NAME_LEN], myNames[RD_MAX_BONES * RD_NAME_LEN];
    static dtiki_t *namedFor;
    static int      myN;
    dtiki_t        *donor = ent->tiki;
    int             dn;
    float           s, ds;

    if (namedFor != tiki) {
        myN      = cgi.TIKI_GetSkeleton(tiki, ENTITYNUM_NONE, 1, RD_MAX_BONES, myParents, myNames, RD_NAME_LEN, mine);
        namedFor = tiki;
    }
    if (myN != n) {
        if (cg_ragdollDebug->integer) {
            cgi.Printf("ragdolls: borrow from %s: his bones %d, pose %d\n", donor->name, myN, n);
        }
        return 0;
    }
    ent->entityNumber = ENTITYNUM_NONE;
    ent->scale        = 1;
    AxisClear(ent->axis);
    cgi.TIKI_SetRagdollPose(donor, ENTITYNUM_NONE, 1, NULL, 0);
    cgi.ForceUpdatePose(ent);
    dn = cgi.TIKI_GetSkeleton(donor, ENTITYNUM_NONE, 1, RD_MAX_BONES, dParents, dNames, RD_NAME_LEN, dBones);
    if (dn <= 0) {
        return 0;
    }
    // his raw bones into model space (scale 1), as the donor's are
    s  = tiki->load_scale;
    ds = donor->load_scale > 0.0001f ? donor->load_scale : 1;
    for (int i = 0; i < n; i++) {
        memcpy(mine + i * 12, raw + i * 12, sizeof(float) * 9);
        for (int k = 0; k < 3; k++) {
            mine[i * 12 + 9 + k] = (raw[i * 12 + 9 + k] + tiki->load_origin[k]) * s;
        }
    }
    for (int i = 0; i < n; i++) {
        int    p = myParents[i], di = -1;
        float *o = out + i * 12;
        for (int k = 0; k < dn; k++) {
            if (!Q_stricmp(dNames + k * RD_NAME_LEN, myNames + i * RD_NAME_LEN)) {
                di = k;
                break;
            }
        }
        if (p < 0 || p >= i) {
            if (di >= 0) {
                memcpy(o, dBones + di * 12, sizeof(float) * 12);
                VectorScale(o + 9, s / ds, o + 9);
            } else {
                memcpy(o, mine + i * 12, sizeof(float) * 12);
            }
            continue;
        }
        float lrot[9], pt[9], loff[3], d[3];
        RD_M3T(mine + p * 12, pt);
        VectorSubtract(mine + i * 12 + 9, mine + p * 12 + 9, d);
        RD_V3M(d, pt, loff);
        if (di >= 0 && dParents[di] >= 0) {
            float dpt[9];
            RD_M3T(dBones + dParents[di] * 12, dpt);
            RD_M3Mul(dBones + di * 12, dpt, lrot);
        } else {
            RD_M3Mul(mine + i * 12, pt, lrot);
        }
        RD_M3Mul(lrot, out + p * 12, o);
        RD_V3M(loff, out + p * 12, d);
        VectorAdd(out + p * 12 + 9, d, o + 9);
    }
    for (int i = 0; i < n; i++) {
        memcpy(raw + i * 12, out + i * 12, sizeof(float) * 9);
        for (int k = 0; k < 3; k++) {
            raw[i * 12 + 9 + k] = out[i * 12 + 9 + k] / s - tiki->load_origin[k];
        }
    }
    return 1;
}

// his game body is where it was, or has been put where he lies
static bool RD_SameMan(ragdoll_t *rd, const centity_t *cent)
{
    vec3_t hips;

    HR_GetPoint(&rd->hb, HR_P_PELVIS, hips);
    return Distance(rd->deathOrigin, cent->lerpOrigin) <= RD_In(RD_REUSE_DIST)
        || Distance(hips, cent->lerpOrigin) <= RD_In(RD_REUSE_DIST);
}

qboolean CG_Ragdoll_Apply(centity_t *cent, refEntity_t *model)
{
    entityState_t *s1  = &cent->currentState;
    int            num = s1->number;
    ragdoll_t     *rd;
    rdTrack_t     *t;
    float         *o;

    if (num < 0 || num >= MAX_GENTITIES || !model->tiki) {
        return qfalse;
    }

    t = &rdTrack[num];

    if (!(s1->eFlags & EF_DEAD)) {
        ragdoll_t *old = RD_Find(num);
        int        st  = CG_HitReact_State(cent);

        if (old && old->living && old->tiki == model->tiki
            && !(st == CG_HR_NONE && RD_LyingDown(old) && cg.time - old->lastSeen > 1500) // (up again, unseen)
            && ((cg.time >= old->lastSeen && cg.time - old->lastSeen < 500) // (his game body can jump after him)
                || RD_SameMan(old, cent))) {
            // alive in the physics: stunned, down or getting up (CG_Ragdoll_Think's HR_Living)
            RD_TrackStill(t, cent, model);
            return RD_DrawLiving(old, cent, model);
        }
        // alive: never drawn in a pose a ragdoll left on his number (a body gone while the
        // game was elsewhere: a load, a restart)
        if (!t->time || t->tiki != model->tiki || old) {
            if (old) {
                RD_Free(old);
            }
            cgi.TIKI_SetRagdollPose(model->tiki, num, model->scale, NULL, 0);
        }
        // shot and stunned, or knocked down: he becomes a living ragdoll (the server holds his
        // AI meanwhile, fgame g_hitreact.cpp)
        if (st != CG_HR_NONE && t->time && t->tiki == model->tiki && RD_LivingOn(cent, model, st)) {
            ragdoll_t *nrd = RD_Alloc();
            if (nrd && RD_Build(nrd, cent, model, true, st)) {
                VectorCopy(cent->lerpOrigin, nrd->deathOrigin);
                if (rdOrgan[num].time && rdOrgan[num].neckAt && cg.time - rdOrgan[num].neckAt < 2000) {
                    RD_NeckLock(nrd); // (shot through the neck a moment ago: the server's put him down)
                }
                RD_TrackStill(t, cent, model);
                return RD_DrawLiving(nrd, cent, model);
            }
            if (nrd) {
                nrd->inUse = false;
            }
            cgi.TIKI_SetRagdollPose(model->tiki, num, model->scale, NULL, 0);
        }
        // shot, and the server neither stunned nor knocked him down (cg_ragdollFlinchHits): a flinch
        if (st == CG_HR_NONE && cg_ragdollFlinch->integer && cg_ragdollActive->integer && t->time
            && t->tiki == model->tiki && RD_LivingOn(cent, model)) {
            bool hit = false;
            for (int i = 0; i < RD_PENDING; i++) {
                if (rdPending[i].entityNum == num && cg.time >= rdPending[i].time && cg.time - rdPending[i].time < RD_PENDING_MS) {
                    hit = true;
                }
            }
            if (hit) {
                ragdoll_t *nrd = RD_Alloc();
                if (nrd && RD_Build(nrd, cent, model, true, RD_FLINCH)) {
                    VectorCopy(cent->lerpOrigin, nrd->deathOrigin);
                    RD_TrackStill(t, cent, model);
                    return RD_DrawLiving(nrd, cent, model);
                }
                if (nrd) {
                    nrd->inUse = false;
                }
                cgi.TIKI_SetRagdollPose(model->tiki, num, model->scale, NULL, 0);
            }
        }
        // where he is and how he's moving, for when he dies
        if (t->time && t->tiki == model->tiki && cg.time > t->time && cg.time - t->time < 200) {
            float dt = (cg.time - t->time) * 0.001f;
            for (int k = 0; k < 3; k++) {
                t->vel[k] = t->vel[k] * 0.5f + 0.5f * (cent->lerpOrigin[k] - t->origin[k]) / dt;
            }
        } else {
            VectorClear(t->vel);
        }
        VectorCopy(cent->lerpOrigin, t->origin);
        t->time = cg.time;
        t->tiki = model->tiki;
        RD_PoseOverride(cent, model, num);
        return qfalse;
    }

    if (!CG_Physics_Ready() || !cg_ragdolls || !cg_ragdolls->integer) {
        return qfalse;
    }
    if (s1->parent != ENTITYNUM_NONE || num == cg.snap->ps.clientNum) {
        return qfalse; // (attached to something, or our own body in first person)
    }

    rd = RD_Find(num);
    if (rd && rd->living && (RD_StillDying(num) || (rd->neckLock && RD_NeckDying(num)))) {
        // (counted dead, still dying of his wound: CG_Ragdoll_Think keeps him at it)
    } else if (rd && rd->living) {
        // killed while in the physics, before CG_Ragdoll_Think saw it: the same body, now dying
        rd->living = false;
        rd->flinch = false;
        if (rd->neckLock) {
            // (his neck wound has killed him: limp)
            HRP_RagdollLock(rd->hb.phys, NULL, NULL);
            HR_Killed(&rd->hb);
        } else if (RD_DeathAnimOn() && !(rd->hb.downed)) {
            RD_DeathAnimStartShot(rd, cg_ragdollDeathTime->value);
        } else {
            HR_Killed(&rd->hb);
        }
    }
    if (rd && rd->tiki == model->tiki && cg.time >= rd->lastSeen && cg.time - rd->lastSeen < 500) {
        // the same man, seen a moment ago: however far a blast has thrown his body on the server (made
        // again there, he jumped to it)
        VectorCopy(cent->lerpOrigin, rd->deathOrigin);
    }
    if (rd && (rd->tiki != model->tiki || !RD_SameMan(rd, cent))) {
        RD_Free(rd); // someone else under his number
        rd = NULL;
    }

    if (!rd) {
        bool fresh;

        if (RD_IsNotHuman(model->tiki)) {
            return qfalse;
        }
        fresh = t->time && t->tiki == model->tiki && cg.time >= t->time && cg.time - t->time < RD_FRESH_MS;
        rd    = RD_Alloc();
        // (counted dead the moment he went down for good: down and dying, not limp)
        int neckSt = RD_NeckDying(num);
        if (!rd || !RD_Build(rd, cent, model, fresh, neckSt == 1 ? CG_HR_STUNNED : neckSt == 2 || RD_StillDying(num) ? CG_HR_DOWNED : CG_HR_NONE)) {
            if (rd) {
                rd->inUse = false;
            }
            cgi.TIKI_SetRagdollPose(model->tiki, num, model->scale, NULL, 0);
            return qfalse;
        }
        if (neckSt && rd->living) {
            RD_NeckLock(rd); // (his upper body locks up, his legs fight on)
        }
        t->time = 0;
    }

    rd->lastSeen = cg.time;
    rd->scale    = model->scale;

    if (rd->animDeath) {
        RD_DeathAnimSample(rd, model); // (the ragdoll's pose goes back on just below)
    }

    // the bones, from the world into his model's space as it's drawn this frame
    static vec3_t halfAxis[RD_MAX_BONES][3], halfPos[RD_MAX_BONES];
    vec3_t (*axis)[3] = rd->boneAxis;
    vec3_t *pos       = rd->bonePos;
    if (rd->torn && rd->tornMain >= 0) {
        RD_SkinHalf(rd, rd->tornMain, halfAxis, halfPos);
        axis = halfAxis;
        pos  = halfPos;
    }
    o = rdBones;
    for (int i = 0; i < rd->numBones; i++, o += 12) {
        vec3_t rel;
        for (int k = 0; k < 3; k++) {
            RD_ToModel(model, axis[i][k], o + k * 3);
        }
        VectorSubtract(pos[i], model->origin, rel);
        RD_ToModel(model, rel, o + 9);
    }
    cgi.TIKI_SetRagdollPose(model->tiki, num, model->scale, rdBones, rd->numBones);

    // light him where he lies, not where he stood
    RD_LightingOrigin(rd, model);

    return qtrue;
}

qboolean CG_Ragdoll_Has(int entityNum)
{
    return RD_Find(entityNum) ? qtrue : qfalse;
}

/*
==============================================================================

Hits

==============================================================================
*/

void CG_Ragdoll_Hit(int entityNum, const vec3_t point, const vec3_t dir, float speed)
{
    ragdoll_t *rd;
    vec3_t     vel;

    if (entityNum < 0 || entityNum >= MAX_GENTITIES || !CG_Physics_Ready()) {
        return;
    }

    VectorNormalize2(dir, vel);
    VectorScale(vel, speed, vel);
    // a shot down into a body on the floor can't push it through the floor
    if (vel[2] < 0) {
        vel[2] *= 0.3f;
    }

    rd = RD_Find(entityNum);
    if (rd && rd->living) {
        // alive: he braces against it, rocks with it; staggering, shoved the new way, clutching
        // the new wound
        VectorScale(vel, RD_LIVING_KNOCK, vel);
        HR_BodyShot(&rd->hb, point, vel);
        if (rd->flinch && cg.time - rd->flinchStart > 100) {
            rd->flinchStart = cg.time; // (shot again: flinches again)
        }
        if (rd->hb.stun) {
            HR_Rehit(&rd->hb);
        }
        if (rd->hb.phys) {
            HRP_RagdollWake(rd->hb.phys);
        }
        return;
    }
    if (rd) {
        if (rd->hb.settled && speed < RD_In(400.0f)) {
            return; // stopped for good: a bullet doesn't move it, a blast does
        }
        if (rd->hb.active && rd->hb.eu == HR_EU_STAGGER && speed < RD_In(400.0f)) {
            VectorScale(vel, 0.4f, vel); // dying on his feet: shoved, still fighting for them
        }
        HR_BodyShot(&rd->hb, point, vel);
        rd->hb.asleep     = 0;
        rd->hb.stillSteps = 0;
        if (rd->hb.phys) {
            HRP_RagdollWake(rd->hb.phys);
        }
        return;
    }

    // not a ragdoll yet: kept for a moment, in case this is the shot that kills him
    rdPending_t *pd = &rdPending[rdNextPending];
    rdNextPending   = (rdNextPending + 1) % RD_PENDING;
    pd->entityNum   = entityNum;
    pd->time        = cg.time;
    VectorCopy(point, pd->point);
    VectorCopy(vel, pd->vel);
}

// how hard a blast throws a body (cg_ragdollBlastThrow: 1 as before, which flung men far too high)
static float RD_BlastThrow(void)
{
    float k = cg_ragdollBlastThrow ? cg_ragdollBlastThrow->value : 0.4f;
    return k < 0.05f ? 0.05f : (k > 2 ? 2 : k);
}

void CG_Ragdoll_Explosion(const vec3_t origin, float radius, float strength)
{
    if (!CG_Physics_Ready()) {
        return;
    }
    CG_PhysItem_Explosion(origin, radius, strength);
    strength *= RD_BlastThrow(); // (a man is heavier than the loose things round him)
    for (int i = 0; i < RD_MAX_RAGDOLLS; i++) {
        ragdoll_t *rd = &rdPool[i];
        vec3_t     pelvis;

        if (!rd->inUse) {
            continue;
        }
        HR_GetPoint(&rd->hb, HR_P_PELVIS, pelvis);
        if (Distance(pelvis, origin) > radius) {
            continue;
        }
        HR_BodyBlast(&rd->hb, origin, radius, strength);
        rd->hb.settled    = 0;
        rd->hb.asleep     = 0;
        rd->hb.stillSteps = 0;
        if (rd->hb.settleBy < cg.time + 2500) {
            rd->hb.settleBy = cg.time + 2500;
        }
        if (rd->hb.phys) {
            HRP_RagdollWake(rd->hb.phys);
        }
    }
}

/*
=================
CG_Ragdoll_MoverNear

Is a body within this far of a brush model (cg_physworld.cpp)? With wake, any that had come to
rest there are woken: a lift going up under a corpse takes it along. Without, only bodies in sight
count.
=================
*/
qboolean CG_Ragdoll_MoverNear(const vec3_t origin, float radius, qboolean wake)
{
    qboolean found = CG_PhysItem_MoverNear(origin, radius, wake);

    for (int i = 0; i < RD_MAX_RAGDOLLS; i++) {
        ragdoll_t *rd = &rdPool[i];
        vec3_t     pelvis;

        if (!rd->inUse || (!wake && cg.time - rd->lastSeen > 100)) {
            continue;
        }
        HR_GetPoint(&rd->hb, HR_P_PELVIS, pelvis);
        if (Distance(pelvis, origin) > radius + RD_In(40.0f)) {
            continue;
        }
        found = qtrue;
        if (wake) {
            rd->hb.settled    = 0;
            rd->hb.asleep     = 0;
            rd->hb.stillSteps = 0;
            if (rd->hb.settleBy < cg.time + 1000) {
                rd->hb.settleBy = cg.time + 1000;
            }
            if (rd->hb.phys) {
                HRP_RagdollWake(rd->hb.phys);
            }
        }
    }
    return found;
}

/*
=================
CG_Ragdoll_BulletHit

Brutally MoHAA: the server's bullet-hit message (CGM_BRUTAL_GORE_HIT, cg_brutalgore.cpp) feeds
the bodies too. The round's push by its damage: a pistol's 30 or so about 195 in/s, a rifle's 100
300 in/s, kept under the 400 in/s that moves a settled corpse (only blasts do that).
=================
*/
void CG_Ragdoll_BulletHit(int entityNum, const vec3_t point, const vec3_t dir, int damage)
{
    float in = 150.0f + (damage > 0 ? damage : 30) * 1.5f;

    if (in > 360.0f) {
        in = 360.0f;
    }
    CG_Ragdoll_Hit(entityNum, point, dir, RD_In(in));
}

/*
=================
CG_Ragdoll_ExplosionEffect

Brutally MoHAA: an explosion the server tells us of (CG_MakeExplosionEffect) throws the bodies
near it. kind 0 grenade, 1 bazooka/panzerschreck, 2 heavy shell, 3 tank shell.
=================
*/
void CG_Ragdoll_ExplosionEffect(const vec3_t origin, int kind)
{
    static const float radius[4] = {280.0f, 330.0f, 420.0f, 420.0f}; // game units
    static const float speed[4]  = {520.0f, 620.0f, 760.0f, 760.0f}; // inches/s at the centre

    if (kind < 0 || kind > 3) {
        kind = 0;
    }
    CG_Ragdoll_Explosion(origin, radius[kind], RD_In(speed[kind]));
}

void CG_Ragdoll_Blasted(int entityNum, const vec3_t origin, float radius, float speed)
{
    speed *= RD_BlastThrow();
    if (entityNum < 0 || entityNum >= MAX_GENTITIES) {
        return;
    }
    rdBlasts[entityNum].time = cg.time ? cg.time : 1;
    VectorCopy(origin, rdBlasts[entityNum].origin);
    rdBlasts[entityNum].radius = radius;
    rdBlasts[entityNum].speed  = speed;
}

void CG_Ragdoll_SetKiller(int entityNum, const vec3_t killerOrigin)
{
    if (entityNum < 0 || entityNum >= MAX_GENTITIES) {
        return;
    }
    rdTrack[entityNum].killerTime = cg.time;
    VectorCopy(killerOrigin, rdTrack[entityNum].killer);
}

//
// rd_deathanims [tiki]: samples every death animation of a soldier's model and prints, ten times a
// second, how his body moves through it, so the active ragdoll can be shaped from what the game's
// animators made. Lines start with "DEATHANIM" so a log can be pulled apart afterwards.
//
static int RD_DumpFind(const char *names, int n, const char *want)
{
    for (int b = 0; b < n; b++) {
        const char *nm = names + b * RD_NAME_LEN;
        if (!Q_stricmpn(nm, "Bip01 ", 6) && !Q_stricmp(nm + 6, want)) {
            return b;
        }
    }
    return -1;
}

static float RD_DumpAngle(const float *a, const float *b, const float *c)
{
    vec3_t u, v;
    VectorSubtract(a, b, u);
    VectorSubtract(c, b, v);
    if (VectorNormalize(u) < 0.001f || VectorNormalize(v) < 0.001f) {
        return 0;
    }
    return 180.0f - RAD2DEG(acos(Q_clamp_float(DotProduct(u, v), -1, 1)));
}

void CG_Ragdoll_DumpDeathAnims_f(void)
{
    static int  parents[RD_MAX_BONES];
    static char names[RD_MAX_BONES * RD_NAME_LEN];
    const char *path = cgi.Argc() > 1 ? cgi.Argv(1) : "models/human/german_wehrmact_soldier.tik";
    dtiki_t    *tiki = cgi.TIKI_FindTiki(path);
    refEntity_t ent;
    int         na;

    if (!tiki) {
        cgi.Printf("DEATHANIM no tiki %s\n", path);
        return;
    }
    na = cgi.TIKI_NumAnims(tiki);
    cgi.Printf("DEATHANIM tiki %s anims %d\n", path, na);
    for (int a = 0; a < na; a++) {
        const char *an = cgi.Anim_NameForNum(tiki, a);
        bool        want;
        vec3_t      delta;
        float       len, ft;
        int         nf;

        if (!an) {
            continue;
        }
        want = !Q_stricmpn(an, "death_", 6) || Q_stristr(an, "kneestodeath") || !Q_stricmp(an, "diveongrenade_death")
            || (cgi.Argc() > 2 && Q_stristr(an, cgi.Argv(2)));
        if (!want) {
            continue;
        }
        len = cgi.Anim_Time(tiki, a);
        nf  = cgi.Anim_NumFrames(tiki, a);
        ft  = cgi.Anim_Frametime(tiki, a);
        VectorClear(delta); // Anim_Delta isn't wired in the client
        cgi.Printf("DEATHANIM anim %s len %.3f frames %d ft %.4f\n", an, len, nf, ft);
        for (float t = 0; t <= len + 0.001f; t += 0.1f) {
            int   n, pel, nek, hed, lth, lca, lft, rth, rca, rft, lua, lfa, lha, rua, rfa, rha;
            float tt = t > len ? len : t;

            memset(&ent, 0, sizeof(ent));
            ent.tiki         = tiki;
            ent.entityNumber = ENTITYNUM_NONE;
            ent.scale        = 1;
            ent.actionWeight = 1;
            ent.frameInfo[0].index  = a;
            ent.frameInfo[0].time   = tt;
            ent.frameInfo[0].weight = 1;
            AxisClear(ent.axis);
            cgi.TIKI_SetRagdollPose(tiki, ENTITYNUM_NONE, 1, NULL, 0);
            cgi.ForceUpdatePose(&ent);
            n = cgi.TIKI_GetSkeleton(tiki, ENTITYNUM_NONE, 1, RD_MAX_BONES, parents, names, RD_NAME_LEN, rdBones);
            pel = RD_DumpFind(names, n, "Pelvis");
            nek = RD_DumpFind(names, n, "Neck");
            hed = RD_DumpFind(names, n, "Head");
            lth = RD_DumpFind(names, n, "L Thigh");
            lca = RD_DumpFind(names, n, "L Calf");
            lft = RD_DumpFind(names, n, "L Foot");
            rth = RD_DumpFind(names, n, "R Thigh");
            rca = RD_DumpFind(names, n, "R Calf");
            rft = RD_DumpFind(names, n, "R Foot");
            lua = RD_DumpFind(names, n, "L UpperArm");
            lfa = RD_DumpFind(names, n, "L Forearm");
            lha = RD_DumpFind(names, n, "L Hand");
            rua = RD_DumpFind(names, n, "R UpperArm");
            rfa = RD_DumpFind(names, n, "R Forearm");
            rha = RD_DumpFind(names, n, "R Hand");
            if (pel < 0 || nek < 0 || hed < 0 || lth < 0 || lca < 0 || lft < 0 || rth < 0 || rca < 0 || rft < 0
                || lua < 0 || lfa < 0 || lha < 0 || rua < 0 || rfa < 0 || rha < 0) {
                cgi.Printf("DEATHANIM missing bones (%d)\n", n);
                break;
            }
#define RDP(b) (rdBones + (b) * 12 + 9)
            {
                const float *P = RDP(pel), *N = RDP(nek), *H = RDP(hed);
                vec3_t       up;
                float        tilt, head;
                VectorSubtract(N, P, up);
                VectorNormalize(up);
                tilt = RAD2DEG(acos(Q_clamp_float(up[2], -1, 1)));
                head = RAD2DEG(atan2(up[1], up[0]));
                cgi.Printf(
                    "DEATHANIM s %s %.1f pel %.1f %.1f %.1f head %.1f %.1f %.1f tilt %.0f dir %.0f "
                    "knee %.0f %.0f hip %.0f %.0f elbow %.0f %.0f lhand %.1f %.1f %.1f rhand %.1f %.1f %.1f "
                    "lfoot %.1f %.1f %.1f rfoot %.1f %.1f %.1f\n",
                    an, tt, P[0], P[1], P[2], H[0], H[1], H[2], tilt, head,
                    RD_DumpAngle(RDP(lth), RDP(lca), RDP(lft)), RD_DumpAngle(RDP(rth), RDP(rca), RDP(rft)),
                    RD_DumpAngle(N, P, RDP(lca)), RD_DumpAngle(N, P, RDP(rca)),
                    RD_DumpAngle(RDP(lua), RDP(lfa), RDP(lha)), RD_DumpAngle(RDP(rua), RDP(rfa), RDP(rha)),
                    RDP(lha)[0], RDP(lha)[1], RDP(lha)[2], RDP(rha)[0], RDP(rha)[1], RDP(rha)[2],
                    RDP(lft)[0], RDP(lft)[1], RDP(lft)[2], RDP(rft)[0], RDP(rft)[1], RDP(rft)[2]);
            }
#undef RDP
        }
    }
    cgi.Printf("DEATHANIM done\n");
}
