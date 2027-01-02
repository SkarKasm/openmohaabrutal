/*
===========================================================================
Brutally MoHAA: the sniper kill cam (cg_xrayKill)

A shot of the player's from a scoped rifle that kills an enemy (the server says so: BG_CALIBRE_XRAY
in the hit) stops the clock, and is shown as a film would, in cuts:
  XR_MUZZLE  the player himself, from in front of his rifle, as it goes off
  XR_FLY1    the bullet from its side, the ground tearing past behind it
  XR_FLY2    from behind it, the man it is meant for coming nearer
  XR_NEAR    from beside him, wherever there is a clear sight of him, as it comes in
  XR_BODY    he is seen through, his bones and what is in him (Gore_XRay), as it goes in and out
  XR_LINGER  still seen through, and round to where it came out
  XR_AFTER   his wound really cut, in slow motion; and back to the scope.

A bullet that goes on and kills another behind him: after the first one's XR_BODY it is followed out of
him (XR_FLY2 again if the next is some way off) into the next, XR_NEAR and XR_BODY, and so on; the
last one has the rest.

The time: com_killCam (common.c), how fast the game's clock goes. Everything here runs on the real one.
The clock stops before the game has shown the shot itself, so the rifle's sound is played here, and
what its fire animation does is left out when the clock goes on (CG_XRay_Mutes).
The bullet: the shape of the lead in the game's own .30-06 round, the one put into the
Springfield (models/ammo/springfieldclip), read when it is first needed: nothing of it is in here.
===========================================================================
*/

#include "cg_local.h"
#include "cg_gore.h"
#include "cg_xray.h"

#include <math.h>

static int xrGlowKnown[MAX_MODELS]; // CG_XRay_GlowModel

enum { XR_OFF, XR_MUZZLE, XR_FLY1, XR_FLY2, XR_NEAR, XR_BODY, XR_LINGER, XR_AFTER };

#define XR_BEFORE   18.0f   // the bullet is this far short of where it hit him when he's first seen through
#define XR_LONGSHOT 75.0f   // metres: a kill from further off is a good one
#define XR_BREAKS   10      // sound/brutalgore/bone_break1.wav and on
#define XR_BEHIND   27.0f   // and this far past it when it's out of him
#define XR_SLOW     0.12f   // how slow the clock goes at the end
#define XR_FIRES    0.12f   // into XR_MUZZLE: the shot
#define XR_MEN      4       // the most one bullet is followed through
#define XR_FAR      150.0f  // the next one is further off than this: the bullet is seen on its way
#define XR_CHIPS    260
#define XR_PUFFS    240
#define XR_SIDES    28
#define XR_ALONG    22      // rings it is drawn with
#define XR_RINGS    12      // and those its shape is kept in

// seconds each takes
static const float xrSeconds[] = {0, 1.45f, 1.25f, 1.25f, 0.75f, 2.3f, 1.3f, 1.4f};

enum { CHIP_BONE, CHIP_MEAT, CHIP_STREAK, CHIP_SPARK };

typedef struct {
    vec3_t pos, vel;
    float  life, life0, size, grow, drag, turn, alpha;
    byte   rgb[3];
} xrPuff_t;

typedef struct {
    vec3_t pos, vel, axis;
    float  life, size, spin;
    byte   rgb[3];
    int    kind;
} xrChip_t;

// one the bullet killed
typedef struct {
    int      entityNum;
    vec3_t   point, shotDir;
    int      damage, location, calibre;
    qboolean wounded;
    qboolean lives;         // it only cost him an arm or a leg
    float    gap;           // from where it hit the one before
    char     caption[80];
    qboolean stops;         // the round stays in him (CG_BrutalGore_XRayReach): no one after him
    xrStruct_t structs[12]; // what it meets in him, in order (cg_xrayInspect)
    int        numStructs, structsShown;
    int        vessels;     // the arteries it tears (BG_VES_*: 1 great, 2 brachial, 4 femoral, 8 small)
    float    stopAlong;     // how far past where it hit him it stops
    int      bones;         // bones it broke on its way
} xrMan_t;

static struct {
    int      phase;
    xrMan_t  men[XR_MEN];
    int      numMen, man;   // how many, and which it has got to
    // the way to him, from where it hits him: seen from behind from there on, from beside him, and
    // him seen through; and how far past that it's out of him
    float    chase, near, before, behind;
    int      entityNum;
    vec3_t   start, hit, dir, side, up;
    float    dist;      // start to hit
    float    t;         // seconds into the phase
    float    total;     // and since it began
    int      lastMs;
    int      heldButtons;
    qboolean released;
    // as of this frame
    vec3_t   bullet;
    float    spin;
    vec3_t   muzzle;        // of his rifle, as his own model holds it
    float    muzzleSide;    // which side of that the camera is on
    qboolean fired, entered, left;
    float    camAlong, camSide, camUp;  // where the camera stands to watch him be hit
    float    lastHit;       // how far along the last thing it went through was
    qboolean rocket;        // not a bullet: a rocket, and he isn't seen through (CG_XRay_Rocket)
    float    wide;          // how much further off the camera is than from a bullet
    int      rocketEntity, rocketIndex;
    int      smokePhase;
    vec3_t   smokeAt;
    float    bored;     // how far past the start of the X-ray the bullet had got last frame
    float    slowFor;   // the inspection: real seconds left at the organ or bone it has just met
    int      flash;
    qboolean shown;     // one worth a kill cam (cg_xrayBest): known when all he hit have been told of
} xr;

static xrChip_t xrChips[XR_CHIPS];
static int      xrNextChip;
static xrPuff_t xrPuffs[XR_PUFFS];
static int      xrNextPuff;

// the rifle's own fire animation, shown here already
static struct {
    int entity, until, lastFire;
} xrMute;

static cvar_t *cg_xrayKill, *cg_xrayChance, *cg_xrayMinDist, *cg_xraySpeed, *cg_blastCam, *cg_xrayBest, *cg_xrayRest;
static cvar_t *cg_xrayInspect; // the anatomy inspection: slows at each organ and bone the round meets, and names it

static qboolean XB_Active(void);
static void     XB_Stop(void);
static qboolean XB_Watches(int entityNum);
static void     XB_Direct(int entityNum, const vec3_t origin, float dist);
static void     XB_Reset(void);

#define XP_MAX 8

static struct {
    qboolean on;
    int      ent;
    int      n;
    vec3_t   muzzle, point[XP_MAX], dir[XP_MAX];
    float    len[XP_MAX], leave[XP_MAX];
    int      calibre[XP_MAX];
    qboolean struck[XP_MAX];
    float    t, speed, done;
    int      lastMs, heldButtons;
} xp;
static void     XR_Impact(void);

static struct {
    qboolean  tried;
    int       rings;
    float     z[XR_RINGS], r[XR_RINGS], v[XR_RINGS]; // along it (units, the tip forward), how thick, its texture's row
    float     u0, u1;
    qhandle_t shader, glow, white, mist, trail, flash;
} xrBullet;

/*
=================
XR_LoadBullet

springfield_round.skd's surface material1 is the lead as far as it shows: six sided rings from the
neck of the case to the tip. Their sizes are taken, evened round, and what is hidden in the case
(the rest of the shank, the base) carried on from them.
=================
*/
static void XR_AddRing(float z, float r, float v)
{
    if (xrBullet.rings < XR_RINGS) {
        xrBullet.z[xrBullet.rings]   = z;
        xrBullet.r[xrBullet.rings]   = r;
        xrBullet.v[xrBullet.rings++] = v;
    }
}

static int XR_Int(const byte *p)
{
    int i;
    memcpy(&i, p, 4);
    return LittleLong(i);
}

static float XR_Float(const byte *p)
{
    float f;
    memcpy(&f, p, 4);
    return LittleFloat(f);
}

static qboolean XR_ReadBullet(const byte *d, int len)
{
    int   surfs, ofs, s, i, k, n = 0, groups = 0;
    float p[64][5]; // x y z u v
    struct {
        float z, v, r, lo[2], hi[2];
    } g[16];

    if (len < 148 || memcmp(d, "SKMD", 4)) {
        return qfalse;
    }
    surfs = XR_Int(d + 72);
    ofs   = XR_Int(d + 84);
    for (s = 0; s < surfs; s++) {
        int verts, at;
        if (ofs < 0 || ofs > len - 100) {
            return qfalse;
        }
        verts = XR_Int(d + ofs + 72);
        at    = ofs + XR_Int(d + ofs + 84);
        if (!Q_stricmpn((const char *)d + ofs + 4, "material1", 10) && verts >= 8 && verts <= 64) {
            for (i = 0; i < verts; i++) {
                int weights, morphs;
                if (at < 0 || at > len - 28) {
                    return qfalse;
                }
                p[i][3] = XR_Float(d + at + 12);
                p[i][4] = XR_Float(d + at + 16);
                weights = XR_Int(d + at + 20);
                morphs  = XR_Int(d + at + 24);
                if (weights < 1 || weights > 8 || morphs < 0 || morphs > 8 || at + 28 + morphs * 16 + weights * 20 > len) {
                    return qfalse;
                }
                at += 28 + morphs * 16;
                for (k = 0; k < 3; k++) {
                    p[i][k] = XR_Float(d + at + 8 + k * 4);
                }
                at += weights * 20;
            }
            n = verts;
            break;
        }
        ofs += XR_Int(d + ofs + 96);
    }
    if (!n) {
        return qfalse;
    }
    // its rings: the points at one height
    xrBullet.u0 = 1;
    xrBullet.u1 = 0;
    for (i = 0; i < n; i++) {
        for (k = 0; k < groups && fabs(g[k].z - p[i][2]) > 0.15f; k++) {}
        if (k == groups) {
            if (groups == 16) {
                return qfalse;
            }
            g[groups].z     = p[i][2];
            g[groups].v     = p[i][4];
            g[groups].lo[0] = g[groups].hi[0] = p[i][0];
            g[groups].lo[1] = g[groups].hi[1] = p[i][1];
            groups++;
        }
        for (s = 0; s < 2; s++) {
            g[k].lo[s] = Q_min(g[k].lo[s], p[i][s]);
            g[k].hi[s] = Q_max(g[k].hi[s], p[i][s]);
        }
        xrBullet.u0 = Q_min(xrBullet.u0, p[i][3]);
        xrBullet.u1 = Q_max(xrBullet.u1, p[i][3]);
    }
    if (groups < 4) {
        return qfalse;
    }
    for (i = 0; i < groups; i++) { // from the back
        for (k = i + 1; k < groups; k++) {
            if (g[k].z < g[i].z) {
                __typeof__(g[0]) t = g[i];
                g[i]                = g[k];
                g[k]                = t;
            }
        }
        g[i].r = 0.25f * (g[i].hi[0] - g[i].lo[0] + g[i].hi[1] - g[i].lo[1]);
    }
    {
        // (the first ring is the mouth of the case: the shank goes on straight through it)
        const float scale = 0.52f, shank = g[1].r, tip = g[groups - 1].z, back = g[0].z - 1.1f;
        XR_AddRing((back - tip) * scale, 0, g[0].v);
        XR_AddRing((back - tip) * scale, shank * 0.80f * scale, g[0].v);
        XR_AddRing((back + 0.55f - tip) * scale, shank * scale, g[0].v);
        for (i = 1; i < groups - 1; i++) {
            XR_AddRing((g[i].z - tip) * scale, g[i].r * scale, g[i].v);
        }
        // (an ogive: a round nose, not a cone, between the last ring and the tip)
        for (k = 1; k < 4; k++) {
            float f = k / 4.0f, z = g[groups - 2].z + f * (tip - g[groups - 2].z);
            XR_AddRing((z - tip) * scale, g[groups - 2].r * (1 - f * f) * scale, g[groups - 2].v + f * (g[groups - 1].v - g[groups - 2].v));
        }
        XR_AddRing(0, 0, g[groups - 1].v);
    }
    return qtrue;
}

static void XR_LoadBullet(void)
{
    void *buf = NULL;
    long  len;

    if (xrBullet.tried) {
        return;
    }
    xrBullet.tried = qtrue;
    len            = cgi.FS_ReadFile("models/ammo/springfieldclip/springfield_round.skd", &buf, qtrue);
    if (len > 0 && buf) {
        xrBullet.rings = 0;
        if (!XR_ReadBullet((const byte *)buf, (int)len)) {
            xrBullet.rings = 0;
        }
    }
    if (buf) {
        cgi.FS_FreeFile(buf);
    }
    if (!xrBullet.rings) {
        // no such model: a plain round of that size
        XR_AddRing(-2.6f, 0, 0.4f);
        XR_AddRing(-2.6f, 0.17f, 0.4f);
        XR_AddRing(-2.3f, 0.21f, 0.38f);
        XR_AddRing(-0.9f, 0.21f, 0.2f);
        XR_AddRing(-0.4f, 0.14f, 0.12f);
        XR_AddRing(0, 0, 0.05f);
        xrBullet.u0 = 0.06f;
        xrBullet.u1 = 0.16f;
    }
}

/*
=================
CG_XRay_Init / CG_XRay_Stop
=================
*/
void CG_XRay_Init(void)
{
    memset(xrGlowKnown, 0, sizeof(xrGlowKnown));
    cg_xrayKill    = cgi.Cvar_Get("cg_xrayKill", "1", CVAR_ARCHIVE);       // 0: no kill cam
    cg_xrayChance  = cgi.Cvar_Get("cg_xrayChance", "1", CVAR_ARCHIVE);     // how many of the kills have one (0 to 1)
    cg_xrayBest    = cgi.Cvar_Get("cg_xrayBest", "1", CVAR_ARCHIVE);       // 1: the good kills (XR_Good), and some of the rest; 0: all alike
    cg_xrayRest    = cgi.Cvar_Get("cg_xrayRest", "0.25", CVAR_ARCHIVE);    // how many of the rest (0 to 1)
    cg_xrayMinDist = cgi.Cvar_Get("cg_xrayMinDist", "250", CVAR_ARCHIVE);  // none nearer than this
    cg_xrayInspect = cgi.Cvar_Get("cg_xrayInspect", "1", CVAR_ARCHIVE);
    cg_xraySpeed   = cgi.Cvar_Get("cg_xraySpeed", "1", CVAR_ARCHIVE);      // 2: it goes twice as fast
    cg_blastCam    = cgi.Cvar_Get("cg_blastCam", "1", CVAR_ARCHIVE);       // kills by drums and rockets: 0 none, 2 grenades too
    XB_Reset();
    memset(&xrBullet, 0, sizeof(xrBullet));
    xrBullet.shader = cgi.R_RegisterShader("brutalgore/bullet");
    xrBullet.glow   = cgi.R_RegisterShader("brutalgore/bulletglow");
    xrBullet.white  = cgi.R_RegisterShader("brutalgore/bloodrope");
    xrBullet.mist   = cgi.R_RegisterShader("brutalgore/bloodmist");
    xrBullet.trail  = cgi.R_RegisterShader("brutalgore/bullettrail");
    xrBullet.flash  = cgi.R_RegisterShader("brutalgore/muzzleflash");
    CG_BrutalGore_BlastsHeld(qtrue);
    memset(&xr, 0, sizeof(xr));
    memset(&xrMute, 0, sizeof(xrMute));
    xrMute.entity = ENTITYNUM_NONE;
    cgi.Cvar_Set("com_killCam", "0");
}

void CG_XRay_Stop(void)
{
    xp.on = qfalse;
    XB_Stop();
    if (xr.phase == XR_OFF) {
        return;
    }
    xr.phase = XR_OFF;
    if (xr.rocket) {
        CG_BrutalGore_BlastsHeld(qfalse);
    } else {
        xrMute.until = cg.time + 300;
    }
    memset(xrChips, 0, sizeof(xrChips));
    memset(xrPuffs, 0, sizeof(xrPuffs));
    cgi.Cvar_Set("com_killCam", "0");
}

qboolean CG_XRay_GlowModel(int modelindex)
{
    // 0 not looked at, 1 no, 2 yes (looked at again on each level: CG_XRay_Init)
    int        *known = xrGlowKnown;
    const char *name;

    if (modelindex <= 0 || modelindex >= MAX_MODELS) {
        return qfalse;
    }
    if (!known[modelindex]) {
        // War Chest Restored's sniper glint (global/sniperglint.scr): a searchlight's glow on the sniper's
        // left hand, scaled up to thirty times by how far he is from the player, so that it shows from far
        // off. The kill cam's camera goes right up to him: there it filled the view white
        name              = CG_ConfigString(CS_MODELS + modelindex);
        known[modelindex] = name && strstr(name, "searchlight.tik") ? 2 : 1;
    }
    return known[modelindex] == 2;
}

qboolean CG_XRay_Active(void)
{
    return xr.phase != XR_OFF || XB_Active() || xp.on ? qtrue : qfalse;
}

// the clock is stopped, the bullet on its way: what the game shows where it hit him waits
qboolean CG_XRay_Holds(void)
{
    return xr.phase != XR_OFF && xr.phase != XR_AFTER ? qtrue : qfalse;
}

// the player is seen from outside: his own model is drawn, all of it (cg_playerbody.cpp). In every
// shot: the last ones look back to where he stands.
qboolean CG_XRay_ShowsPlayer(void)
{
    return CG_XRay_Active();
}

// the man it is about: drawn as finely as can be, however many others are near
qboolean CG_XRay_IsTarget(int entityNum)
{
    int i;

    if (XB_Watches(entityNum)) {
        return qtrue;
    }
    for (i = 0; xr.phase != XR_OFF && i < xr.numMen; i++) {
        if (xr.men[i].entityNum == entityNum) {
            return qtrue;
        }
    }
    return qfalse;
}

// an entity's animation is about to do something: is it the shot that was shown here?
qboolean CG_XRay_Mutes(int entityNum, dtiki_t *tiki, int anim, qboolean entry)
{
    if (!tiki || entityNum < 0 || entityNum >= MAX_GENTITIES || !cg.snap
        || cg_entities[entityNum].currentState.parent != cg.snap->ps.clientNum || cgi.Anim_NumForName(tiki, "fire") != anim) {
        return qfalse;
    }
    if (xrMute.entity == entityNum && (xr.phase != XR_OFF || (cg.time < xrMute.until && cg.time > xrMute.until - 2000))) {
        return qtrue;
    }
    if (entry) {
        xrMute.lastFire = cgi.Milliseconds();
    }
    return qfalse;
}

// what skips it: use or jump. Not the trigger or the sights: he shoots on through it, where he was aiming.
static int XR_Buttons(void)
{
    usercmd_t cmd;

    memset(&cmd, 0, sizeof(cmd));
    if (!cgi.GetUserCmd(cgi.GetCurrentCmdNumber(), &cmd)) {
        return 0;
    }
    return (cmd.buttons & BUTTON_USE) | (cmd.upmove > 0 ? 1 << 30 : 0);
}

static void XR_Sound(const char *name, float volume, float pitch)
{
    sfxHandle_t h = cgi.S_RegisterSound(name, qfalse);
    if (h) {
        cgi.S_StartSound(cg.SoundOrg, ENTITYNUM_NONE, CHAN_AUTO, h, volume, 400, pitch, 4000, qfalse);
    }
}

// how much of the way between two points is clear
static float XR_Clear(const vec3_t from, const vec3_t to, float size)
{
    vec3_t  mins, maxs;
    trace_t tr;

    VectorSet(mins, -size, -size, -size);
    VectorSet(maxs, size, size, size);
    CG_Trace(&tr, from, mins, maxs, to, xr.entityNum, MASK_SOLID | CONTENTS_FENCE, qfalse, qfalse, "kill cam");
    return tr.startsolid ? 0 : tr.fraction;
}

// where the camera stands from something: along the shot, to the side, up
static void XR_At(const vec3_t from, float along, float side, float up, vec3_t out)
{
    VectorMA(from, along, xr.dir, out);
    VectorMA(out, side, xr.side, out);
    VectorMA(out, up, xr.up, out);
}

// from where he is seen best: either side of him, level or from above, nothing between
static void XR_PickPlace(void)
{
    static const float ups[] = {5, 13, -4}, alongs[] = {0, 12, -13};
    float              best = -1, first = xr.man ? (xr.camSide > 0 ? 1 : -1) : random() < 0.5f ? 1 : -1;
    int                u, a, s;

    for (u = 0; u < 3; u++) {
        for (a = 0; a < 3; a++) {
            for (s = 0; s < 2; s++) {
                vec3_t eye, at;
                float  side = (s ? -first : first) * 31 * xr.wide, score = -0.12f * u - 0.1f * a - (xr.man ? 0.5f : 0.02f) * s; // (the same side of the line from one man to the next)

                XR_At(xr.hit, alongs[a] * xr.wide, side, ups[u] * xr.wide, eye);
                score += 3 * XR_Clear(xr.hit, eye, 3);
                XR_At(xr.hit, -XR_BEFORE, 0, 0, at);
                score += XR_Clear(eye, at, 0.5f);
                XR_At(xr.hit, 15, 0, 0, at);
                score += XR_Clear(eye, at, 0.5f);
                XR_At(xr.hit, 0, 0, 8, at);
                score += 0.5f * XR_Clear(eye, at, 0.5f);
                XR_At(xr.hit, 0, 0, -9, at);
                score += 0.5f * XR_Clear(eye, at, 0.5f);
                if (score > best) {
                    best        = score;
                    xr.camAlong = alongs[a] * xr.wide;
                    xr.camSide  = side;
                    xr.camUp    = ups[u] * xr.wide;
                }
            }
        }
    }
}

// the bullet's next man: how it gets to him, and where he is watched from
static void XR_Take(int i)
{
    const xrMan_t *m    = &xr.men[i];
    float          left = xr.dist, room;

    xr.man = i;
    if (i) {
        left = Q_max(m->gap - xr.behind, 4.0f); // (from where it was left, out of the last one)
    }
    xr.entityNum = m->entityNum;
    VectorCopy(m->point, xr.hit);
    if (!i) {
        xr.chase = left * 0.53f;
        xr.near  = Q_min(75.0f, left * 0.3f);
    } else if (left > XR_FAR) {
        xr.chase = left - 14;
        xr.near  = Q_min(75.0f, left * 0.3f);
    } else {
        xr.chase = xr.near = left;
    }
    xr.before = Q_min(XR_BEFORE, xr.near * 0.65f);
    if (xr.rocket) {
        xr.near   = Q_min(190.0f, left * 0.4f);
        xr.before = 3;
    }
    // (one close behind him: he has his share of the room between them)
    room      = i + 1 < xr.numMen ? xr.men[i + 1].gap * 0.6f : XR_BEHIND;
    xr.behind = Q_min(XR_BEHIND, room);
    xr.entered = xr.left = qfalse;
    xr.lastHit = xr.bored = 0;
    xr.flash              = 0;
    XR_PickPlace();
}

static void XR_AddMan(int entityNum, const vec3_t point, const vec3_t dir, int damage, int location, int calibre)
{
    static const char *kills[XR_MEN] = {"", "DOUBLE KILL   ", "TRIPLE KILL   ", "QUADRUPLE KILL   "};
    xrMan_t *m = &xr.men[xr.numMen];
    char     what[48];
    vec3_t   d;
    int      i, killed = 0;

    memset(m, 0, sizeof(*m));
    m->entityNum = entityNum;
    m->damage    = damage;
    m->location  = location;
    m->lives     = calibre & BG_CALIBRE_LIVES ? qtrue : qfalse;
    m->calibre   = calibre & ~(BG_CALIBRE_LIVES | BG_CALIBRE_LAST);
    for (i = 0; i < xr.numMen; i++) {
        killed += !xr.men[i].lives;
    }
    VectorCopy(point, m->point);
    VectorCopy(dir, m->shotDir);
    if (xr.numMen) {
        VectorSubtract(point, xr.men[xr.numMen - 1].point, d);
        m->gap = DotProduct(d, xr.dir);
    }
    CG_BrutalGore_XRayCaption(entityNum, point, xr.dir, location, m->lives, what, sizeof(what));
    VectorSubtract(point, xr.start, d);
    // a good kill: in the head or the testicles, the second of one bullet's, from far off, or the last of a fight
    if (!m->lives && (killed || (calibre & BG_CALIBRE_LAST) || strstr(what, "HEADSHOT") || strstr(what, "TESTICLE")
        || (VectorLength(d) + 30) * 0.0254f * 0.75f >= XR_LONGSHOT)) {
        xr.shown = qtrue;
    }
    Com_sprintf(m->caption, sizeof(m->caption), "%s%s   %d m", m->lives ? "" : kills[killed], what,
        (int)((VectorLength(d) + 30) * 0.0254f * 0.75f + 0.5f));
    // the round as a real one goes: through him, or stopped in him by the bones it broke
    if (!xr.rocket) {
        // what it meets in him, from where he is first seen through (CG_XRay_Body), for the inspection
        vec3_t from, d;
        VectorNormalize2(dir, d);
        VectorMA(point, -XR_BEFORE, d, from);
        m->numStructs = CG_BrutalGore_XRayStructures(entityNum, from, d, XR_BEFORE + XR_BEHIND, m->structs, ARRAY_LEN(m->structs));
    }
    if (!xr.rocket && CG_BrutalGore_XRayReach(entityNum, point, dir, damage, location, m->calibre, &m->stopAlong, &m->bones, &m->vessels)) {
        m->stops     = qtrue;
        m->stopAlong = Q_max(m->stopAlong, 1.0f);
        // (nothing past where it stops)
        while (m->numStructs && m->structs[m->numStructs - 1].along > m->stopAlong + XR_BEFORE + 1) {
            m->numStructs--;
        }
        Q_strcat(m->caption, sizeof(m->caption), m->bones > 1 ? va("   STOPPED BY %d BONES", m->bones)
                                                 : m->bones ? "   STOPPED BY BONE" : "   ROUND STAYED IN");
    }
    xr.numMen++;
}

// the same bullet, gone on into another: is he one more to follow it through?
static qboolean XR_Another(int entityNum, const vec3_t point, const vec3_t dir, int damage, int location, int calibre)
{
    vec3_t d;
    float  gap;

    // (all it hit is told of at once, before a frame of the kill cam has been shown)
    if (xr.phase == XR_OFF || xr.total > 0 || xr.numMen >= XR_MEN || CG_XRay_IsTarget(entityNum)
        || !CG_BrutalGore_XRayReady(entityNum) || (xr.numMen && xr.men[xr.numMen - 1].stops)) {
        return qfalse;
    }
    VectorSubtract(point, xr.men[xr.numMen - 1].point, d);
    gap = DotProduct(d, xr.dir);
    VectorMA(d, -gap, xr.dir, d);
    if (gap < 6 || VectorLength(d) > 4 + gap * 0.05f) {
        return qfalse;
    }
    XR_AddMan(entityNum, point, dir, damage, location, calibre);
    XR_Take(0); // (what is behind the first of them has changed)
    return qtrue;
}

// the player with room to be seen from in front of what he fires, if there is
static void XR_PlaceMuzzle(void)
{
    vec3_t eye, head;
    int    i;

    // (his left first: the bolt hand isn't in the way)
    for (i = 0; i < 2; i++) {
        xr.muzzleSide = i ? 1 : -1;
        XR_At(xr.muzzle, 24 * xr.wide, 30 * xr.wide * xr.muzzleSide, 5 * xr.wide, eye);
        XR_At(xr.muzzle, -26, 0, 2, head);
        if (XR_Clear(xr.muzzle, eye, 2) > 0.98f && XR_Clear(eye, head, 0.5f) > 0.75f) {
            xr.phase = XR_MUZZLE;
            return;
        }
    }
}

static void XR_Axes(void)
{
    vec3_t d;

    VectorSet(d, 0, 0, 1);
    if (fabs(xr.dir[2]) > 0.95f) {
        VectorCopy(cg.refdef.viewaxis[2], d);
    }
    CrossProduct(xr.dir, d, xr.side);
    VectorNormalize(xr.side);
    CrossProduct(xr.side, xr.dir, xr.up);
}

/*
=================
CG_XRay_Begin

The player's killing shot. False: no kill cam of it (off, too near, one is on already), and it is
cut into him there and then as any other.
=================
*/
qboolean CG_XRay_Begin(int entityNum, const vec3_t point, const vec3_t dir, int damage, int location, int calibre)
{
    vec3_t d;

    if (xr.phase != XR_OFF && xr.rocket) {
        return qfalse;
    }
    if (xp.on) {
        return qfalse;
    }
    if (xr.phase != XR_OFF) {
        return XR_Another(entityNum, point, dir, damage, location, calibre);
    }
    if (XB_Active() || !cg_xrayKill || !cg_xrayKill->integer || !cg.snap || cgs.gametype != GT_SINGLE_PLAYER
        || cg.demoPlayback || cg.snap->ps.stats[STAT_HEALTH] <= 0
        || (cg.snap->ps.pm_flags & (PMF_CAMERA_VIEW | PMF_INTERMISSION)) || random() >= cg_xrayChance->value
        || !CG_BrutalGore_XRayReady(entityNum)) {
        return qfalse;
    }
    VectorSubtract(point, cg.refdef.vieworg, d);
    if (VectorLength(d) < Q_max(cg_xrayMinDist->value, 80.0f)) {
        return qfalse;
    }
    memset(&xr, 0, sizeof(xr));
    memset(xrChips, 0, sizeof(xrChips));
    memset(xrPuffs, 0, sizeof(xrPuffs));
    XR_LoadBullet();
    xr.wide = 1;
    VectorCopy(point, xr.hit);
    VectorNormalize2(dir, xr.dir);
    xr.dist      = VectorLength(d) - 30;
    VectorMA(xr.hit, -xr.dist, xr.dir, xr.start);
    VectorCopy(xr.start, xr.bullet);

    XR_Axes();
    xr.shown = !cg_xrayBest->integer || random() < cg_xrayRest->value ? qtrue : qfalse;
    XR_AddMan(entityNum, point, dir, damage, location, calibre);
    XR_Take(0);
    xr.heldButtons = XR_Buttons();
    xr.lastMs      = cgi.Milliseconds();

    // his rifle's sound, if the game didn't get to it before the clock stopped
    xrMute.entity = CG_PlayerBody_Rifle();
    xr.phase      = XR_FLY1;
    if (CG_PlayerBody_Muzzle(xr.muzzle)) {
        XR_PlaceMuzzle();
    }
    return qtrue;
}

/*
=================
CG_XRay_Rocket

The player's rocket hit him itself, and killed him. It is over by the time that is known: the clock is
stopped, the rocket shown again from the launcher on its way to him as a bullet would be, and what its
blast did (CG_BrutalGore_BlastsHeld) waits till it gets there. From then on it's as any blast's (XB_*).
False: no such kill cam of it.
=================
*/
qboolean CG_XRay_Rocket(int entityNum, const vec3_t start, const vec3_t hit, int rocketEntity, int modelIndex)
{
    vec3_t at, view;

    if (xr.phase != XR_OFF || XB_Active() || !cg_blastCam || !cg_blastCam->integer || !cg.snap || cgs.gametype != GT_SINGLE_PLAYER
        || cg.demoPlayback || cg.snap->ps.stats[STAT_HEALTH] <= 0 || (cg.snap->ps.pm_flags & (PMF_CAMERA_VIEW | PMF_INTERMISSION))
        || random() >= cg_xrayChance->value || !CG_BrutalGore_Where(entityNum, at) || modelIndex <= 0 || modelIndex >= MAX_MODELS
        || !cgs.model_draw[modelIndex] || Distance(start, hit) < Q_max(cg_xrayMinDist->value, 200.0f)) {
        return qfalse;
    }
    memset(&xr, 0, sizeof(xr));
    memset(xrChips, 0, sizeof(xrChips));
    memset(xrPuffs, 0, sizeof(xrPuffs));
    xr.rocket       = qtrue;
    xr.wide         = 2.5f;
    xr.rocketEntity = rocketEntity;
    xr.rocketIndex  = modelIndex;
    xr.entityNum    = entityNum;
    VectorCopy(start, xr.start);
    VectorCopy(start, xr.bullet);
    VectorCopy(start, xr.muzzle);
    VectorCopy(hit, xr.hit);
    VectorSubtract(hit, start, xr.dir);
    xr.dist = VectorNormalize(xr.dir);
    if (XR_Clear(start, hit, 0) < 0.85f) {
        // (it didn't go straight there)
        memset(&xr, 0, sizeof(xr));
        return qfalse;
    }
    XR_Axes();
    xr.numMen           = 1;
    xr.men[0].entityNum = entityNum;
    VectorCopy(hit, xr.men[0].point);
    VectorCopy(xr.dir, xr.men[0].shotDir);
    XR_Take(0);
    xr.heldButtons = XR_Buttons();
    xr.lastMs      = cgi.Milliseconds();
    xrMute.entity  = ENTITYNUM_NONE;
    xr.phase       = XR_FLY1;
    // he is only shown firing it if he still stands where he did, and as he did
    AngleVectors(cg.refdefViewAngles, view, NULL, NULL);
    if (Distance(cg.predicted_player_state.origin, start) < 150 && DotProduct(view, xr.dir) > 0.93f) {
        if (CG_PlayerBody_Muzzle(at) && Distance(at, start) < 110) {
            VectorCopy(at, xr.muzzle);
            XR_PlaceMuzzle();
        }
    }

    // and those its blast kills besides him (CG_XRay_Blast)
    XB_Reset();
    XB_Direct(entityNum, hit, xr.dist);
    return qtrue;
}

qboolean CG_XRay_RocketFlies(void)
{
    return xr.phase != XR_OFF && xr.rocket ? qtrue : qfalse;
}

// the real one hangs in the air by him, and its smoke all along the way it came
qboolean CG_XRay_HidesEntity(const entityState_t *s)
{
    return xr.rocket && CG_XRay_Active() && s->number == xr.rocketEntity && s->modelindex == xr.rocketIndex ? qtrue : qfalse;
}

qboolean CG_XRay_HidesSmoke(const vec3_t at)
{
    vec3_t d;
    float  along;

    if (!CG_XRay_RocketFlies()) {
        return qfalse;
    }
    VectorSubtract(at, xr.start, d);
    along = DotProduct(d, xr.dir);
    VectorMA(d, -along, xr.dir, d);
    return along > -60 && along < xr.dist + 60 && VectorLength(d) < 60 ? qtrue : qfalse;
}

static float XR_Smooth(float t)
{
    t = t < 0 ? 0 : t > 1 ? 1 : t;
    return t * t * (3 - 2 * t);
}

// the wounds of those it has been through, up to and with this one, really cut
static void XR_Wound(int upTo)
{
    int i;

    for (i = 0; i < xr.numMen && i <= upTo; i++) {
        xrMan_t *m = &xr.men[i];
        if (!m->wounded) {
            m->wounded = qtrue;
            CG_BrutalGore_XRayWound(m->entityNum, m->point, m->shotDir, m->damage, m->location, m->calibre);
        }
    }
}

static void XR_Chip(const vec3_t at, int kind)
{
    static const byte rgb[4][3] = {{232, 214, 186}, {146, 20, 16}, {128, 10, 8}, {255, 196, 110}};
    static const float out[4] = {26, 16, 22, 30};
    xrChip_t *c = &xrChips[xrNextChip++ % XR_CHIPS];
    float     s = 0.7f + 0.3f * random();
    int       k;

    VectorCopy(at, c->pos);
    // (most of it goes on with the bullet, some comes back out at us)
    VectorScale(xr.dir, (kind == CHIP_SPARK || random() < 0.8f ? 1.0f : -0.5f) * (8 + (kind == CHIP_SPARK ? 90 : 34) * random()), c->vel);
    for (k = 0; k < 3; k++) {
        c->vel[k] += crandom() * out[kind];
        c->axis[k] = crandom();
        c->rgb[k]  = (byte)(rgb[kind][k] * s);
    }
    VectorNormalize(c->axis);
    c->kind = kind;
    c->life = kind == CHIP_SPARK ? 0.25f + 0.35f * random() : 1.6f + random() * 1.8f;
    c->size = kind == CHIP_BONE ? 0.14f + 0.5f * random() * random() : kind == CHIP_MEAT ? 0.12f + 0.3f * random() : 0.05f + 0.07f * random();
    c->spin = crandom() * 9;
}

static xrPuff_t *XR_Puff(const vec3_t at, float r, float g, float b, float alpha, float size, float grow, float life)
{
    xrPuff_t *p = &xrPuffs[xrNextPuff++ % XR_PUFFS];

    memset(p, 0, sizeof(*p));
    VectorCopy(at, p->pos);
    p->rgb[0] = (byte)r;
    p->rgb[1] = (byte)g;
    p->rgb[2] = (byte)b;
    p->alpha  = alpha;
    p->size   = size;
    p->grow   = grow;
    p->life = p->life0 = life;
    p->drag            = 3;
    p->turn            = random() * 360;
    return p;
}

// blood thrown out of him where the bullet went in, or came out
static void XR_Burst(float along, qboolean out)
{
    vec3_t at;
    int    i, k;

    VectorMA(xr.hit, along, xr.dir, at);
    for (i = 0; i < (out ? 9 : 5); i++) {
        xrPuff_t *p = XR_Puff(at, 122 + 30 * random(), 8, 6, out ? 0.34f : 0.28f, 0.5f + 0.7f * random(), out ? 5 + 4 * random() : 3 + 3 * random(), 0.7f + 0.7f * random());
        VectorScale(xr.dir, (out ? 1.0f : -0.7f) * (6 + 34 * random()), p->vel);
        for (k = 0; k < 3; k++) {
            p->vel[k] += crandom() * 8;
        }
    }
    for (i = 0; i < (out ? 46 : 22); i++) {
        XR_Chip(at, CHIP_STREAK);
    }
}

// the bullet went into a bone (or an organ) this far along
void CG_XRay_Struck(float along, qboolean bone)
{
    vec3_t at;
    int    i;

    if (xr.phase != XR_BODY || along <= xr.bored) {
        return;
    }
    VectorMA(xr.hit, along - XR_BEFORE, xr.dir, at);
    xr.lastHit = Q_max(xr.lastHit, along - XR_BEFORE);
    for (i = 0; i < (bone ? 26 : 12); i++) {
        XR_Chip(at, bone ? CHIP_BONE : CHIP_MEAT);
    }
    for (i = 0; i < 12; i++) {
        XR_Chip(at, CHIP_STREAK);
    }
    XR_Puff(at, 120, 9, 7, 0.4f, 0.8f, 5, 0.9f);
    if (bone && !xr.flash) {
        // (one break, not the last one again)
        static int last;
        last     = (last + 1 + rand() % (XR_BREAKS - 1)) % XR_BREAKS;
        xr.flash = 1;
        XR_Sound(va("sound/brutalgore/bone_break%d.wav", last + 1), 1.0f, 1.0f);
    }
}

// the shot: its sound, the powder's flash and smoke
static void XR_Fire(void)
{
    int i, k;

    xr.fired = qtrue;
    if (xr.rocket || cgi.Milliseconds() - xrMute.lastFire > 400) {
        CG_PlayerBody_RifleSound(xr.muzzle);
    }
    if (xr.phase != XR_MUZZLE) {
        XR_Sound("sound/brutalgore/xray_fly.wav", 0.8f, xr.rocket ? 0.6f : 1.0f);
        return;
    }
    if (xr.rocket) {
        // out of the back of the tube
        for (i = 0; i < 24; i++) {
            float     g = 120 + 60 * random();
            vec3_t    at;
            xrPuff_t *p;
            VectorMA(xr.muzzle, -64 - 14 * random(), xr.dir, at);
            p = XR_Puff(at, g, g * 0.96f, g * 0.9f, 0.16f + 0.12f * random(), 2 + 2 * random(), 14 + 10 * random(), 1.0f + 0.8f * random());
            VectorScale(xr.dir, -30 - 190 * random(), p->vel);
            for (k = 0; k < 3; k++) {
                p->vel[k] += crandom() * 26;
            }
        }
    }
    for (i = 0; i < 26; i++) {
        float     g = 150 + 60 * random();
        vec3_t    at;
        xrPuff_t *p;
        VectorMA(xr.muzzle, 1 + 7 * random(), xr.dir, at);
        p = XR_Puff(at, g, g * 0.97f, g * 0.92f, 0.13f + 0.10f * random(), 0.6f + 0.8f * random(), 4 + 4 * random(), 0.9f + 1.0f * random());
        // (most of it forward, a ring of it out to the sides)
        VectorScale(xr.dir, i & 3 ? 20 + 90 * random() : 6, p->vel);
        for (k = 0; k < 3; k++) {
            p->vel[k] += crandom() * (i & 3 ? 9 : 34);
        }
        p->drag = 4;
    }
    for (i = 0; i < 26; i++) {
        XR_Chip(xr.muzzle, CHIP_SPARK);
    }
}

static void XR_Out(void)
{
    xr.left = qtrue;
    XR_Burst(Q_max(xr.lastHit, 5.0f) + 1.5f, qtrue);
    XR_Sound("sound/brutalgore/xray_out.wav", 1.0f, 1.0f);
}

static float XR_Seconds(void)
{
    // (hardly any way to the next one: he is there at once)
    return xr.phase == XR_NEAR && xr.near < 45 ? 0.4f : xr.phase == XR_NEAR && xr.rocket ? 1.0f : xrSeconds[xr.phase];
}

static void XR_Next(void)
{
    int next = xr.man + 1;

    xr.t = 0;
    if (xr.rocket && xr.phase == XR_NEAR) {
        XR_Impact();
        return;
    }
    if (xr.phase == XR_BODY && next < xr.numMen && !xr.men[xr.man].stops) {
        // out of him, and on into the one behind
        if (xr.entered && !xr.left) {
            XR_Out();
        }
        XR_Wound(xr.man);
        while (next < xr.numMen && !CG_BrutalGore_XRayReady(xr.men[next].entityNum)) {
            XR_Wound(next);
            if (next + 1 < xr.numMen) {
                xr.men[next + 1].gap += xr.men[next].gap;
            }
            next++;
        }
        if (next < xr.numMen) {
            XR_Take(next);
            xr.phase = xr.chase > xr.near ? XR_FLY2 : XR_NEAR;
            XR_Sound("sound/brutalgore/xray_fly.wav", 0.7f, 0.85f);
            return;
        }
    }
    xr.phase++;
    switch (xr.phase) {
    case XR_FLY1:
        XR_Sound("sound/brutalgore/xray_fly.wav", 0.8f, xr.rocket ? 0.6f : 1.0f);
        break;
    case XR_NEAR:
        XR_Sound("sound/brutalgore/xray_fly.wav", 0.7f, xr.rocket ? 0.5f : 0.72f);
        break;
    case XR_AFTER:
        XR_Wound(xr.numMen);
        break;
    }
}

// the rocket's smoke, left in the air behind it: some of it there already when a shot begins
static void XR_Puffed(const vec3_t at, float age)
{
    float     g = 128 + 50 * random();
    xrPuff_t *p = XR_Puff(at, g, g * 0.98f, g * 0.95f, 0.20f + 0.08f * random(), 2.2f + 1.2f * random() + age * 7, 8, 1.0f);
    int       k;

    p->life -= age;
    for (k = 0; k < 3; k++) {
        p->vel[k] = crandom() * 5;
    }
}

static void XR_Smoke(void)
{
    vec3_t tail, at, d;
    float  way;
    int    i, n;

    VectorMA(xr.bullet, -21, xr.dir, tail);
    if (xr.smokePhase != xr.phase) {
        if (xr.phase != XR_MUZZLE) {
            memset(xrPuffs, 0, sizeof(xrPuffs));
            for (i = 0; i < 34; i++) {
                VectorMA(tail, -i * 7.0f, xr.dir, at);
                XR_Puffed(at, i * 0.026f);
            }
        }
        xr.smokePhase = xr.phase;
        VectorCopy(tail, xr.smokeAt);
        return;
    }
    VectorSubtract(tail, xr.smokeAt, d);
    way = DotProduct(d, xr.dir);
    if (way < 5) {
        return;
    }
    n = Q_min((int)(way / 5), 3);
    for (i = 1; i <= n; i++) {
        VectorMA(xr.smokeAt, way * i / n, xr.dir, at);
        XR_Puffed(at, 0);
    }
    VectorCopy(tail, xr.smokeAt);
}

// the view, and the ears, taken to there
static void XR_View(const vec3_t eye, const vec3_t look, float roll, float fov)
{
    vec3_t fwd, angles;

    VectorSubtract(look, eye, fwd);
    if (VectorNormalize(fwd) < 0.01f) {
        VectorCopy(cg.refdef.viewaxis[0], fwd);
    }
    VectorCopy(eye, cg.refdef.vieworg);
    vectoangles(fwd, angles);
    angles[ROLL] = roll;
    AnglesToAxis(angles, cg.refdef.viewaxis);
    CG_XRay_SetFov(fov);
    cg.zoomSensitivity = 0; // (his aim stays where it was)
    VectorCopy(eye, cg.SoundOrg);
    AxisCopy(cg.refdef.viewaxis, cg.SoundAxis);
}

/*
===========================================================================
The kill cam of a blast (cg_blastCam): a drum the player shot, or his rocket, killed someone.

Nothing is stopped or seen through: the game goes on, very slowly, and what the blast does to them
is what is shown.
  XB_BOOM    all of it from some way off, the blast and those it caught
  XB_MAN     close by the one it hurt worst, wherever he is flung (and then another, if there is one)
  XB_AFTER   further off again, as the clock gets back to its pace
===========================================================================
*/
enum { XB_OFF, XB_BOOM, XB_MAN, XB_AFTER };

#define XB_MEN 12

static struct {
    int    phase;
    int    ents[XB_MEN], damage[XB_MEN], num;
    int    shown;               // how many of them have been seen close to
    int    man;                 // the one now
    vec3_t origin;
    vec3_t focus;               // what is looked at, following him
    float  yaw, turn, dist, up; // where from: which way from that, and how far it goes round
    float  clear;               // how much of the way there is free
    float  t, total, rate;
    float  direct;              // it hit the first of them itself, from so far
    qboolean flown;             // and was shown on its way
    qboolean gun;               // no blast: shot (CG_XRay_Kill), one man only
    int      scene;             // which of xbScenes, 0: none
    int    lastMs, heldButtons;
    int    nextTime;            // of the game's: none before this
} xb;

static const float xbSeconds[] = {0, 1.25f, 2.4f, 1.5f};
static const float xbGunSeconds[] = {0, 0, 2.3f, 1.0f};

/*
The gun kill cam, as Max Payne has it (XP_*): before he is seen falling (XB_MAN), the player's last rounds
into him are shown on their way from the muzzle, the clock stopped, the camera after the first of them,
the others behind it, each striking him where it did. Their wounds are cut already: the blood comes as
each gets there.
*/

static void XB_StartGun(int entityNum, int scene);
static void XR_AddBullet(void);
static float xrScale = 1; // the round's size, as drawn
static void XR_MoveChip(xrChip_t *c, float dt);
static void XR_MovePuff(xrPuff_t *p, float dt);

// the men a mission has in a scene of their own: what is said of them (g_hitreact.cpp HR_SCENE_*, in its order)
static const struct {
    const char *says, *sound;
} xbScenes[] = {
    {NULL,                        NULL},
    {"ROYALE WITH CHEESE",        "sound/mechanics/Mec_WaterFlush_01.wav"},
    {"DEAD MAN'S HAND",           NULL},
    {"SIGNAL LOST",               NULL},
    {"BACK IN THE BOX",           NULL},
    {"NEVER WOKE UP",             NULL},
    {"SMOKING KILLS",             NULL},
    {"INTERROGATION OVER",        NULL},
    {"WORKPLACE ACCIDENT",        NULL},
    {"BACK TO THE DRAWING BOARD", NULL},
    {"PEER REVIEW",               NULL},
    {"PENCILS DOWN",              NULL},
    {"LAST CALL",                 NULL},
    {"PAPERS, PLEASE",            NULL},
};

static float XB_Clear(const vec3_t from, const vec3_t to, float size)
{
    vec3_t  mins, maxs;
    trace_t tr;

    VectorSet(mins, -size, -size, -size);
    VectorSet(maxs, size, size, size);
    CG_Trace(&tr, from, mins, maxs, to, xb.num ? xb.ents[xb.man] : ENTITYNUM_NONE, MASK_SOLID, qfalse, qfalse, "blast cam");
    return tr.startsolid ? 0 : tr.fraction;
}

static void XB_Eye(float yaw, float dist, float up, vec3_t eye)
{
    VectorCopy(xb.focus, eye);
    eye[0] += cos(yaw) * dist;
    eye[1] += sin(yaw) * dist;
    eye[2] += up;
}

// from which way round it's seen best: base, the way it would like to look from, turned by want at most
static void XB_Pick(float base, float want, float dist, float up, float turn)
{
    float best = -100;
    int   i;

    xb.dist = dist;
    for (i = 0; i < 16; i++) {
        float  a = base + i * (float)M_PI / 8, off = fabs(AngleSubtract(RAD2DEG(a), RAD2DEG(base))), score;
        float  way = random() < 0.5f ? -1 : 1, h = i & 1 ? up * 1.8f : up;
        vec3_t eye, end;

        XB_Eye(a, dist, h, eye);
        XB_Eye(a + way * turn, dist, h, end);
        score = 3 * XB_Clear(xb.focus, eye, 5) + 1.5f * XB_Clear(xb.focus, end, 5) - fabs(off - want) / 90.0f + 0.1f * random();
        // (not in the fire)
        if (xb.phase == XB_MAN && Distance(eye, xb.origin) < 70) {
            score -= 1;
        }
        if (score > best) {
            best    = score;
            xb.yaw  = a;
            xb.turn = way * turn;
            xb.up   = h;
        }
    }
    xb.clear = 1;
}

static float XB_YawTo(const vec3_t from, const vec3_t to)
{
    return atan2(to[1] - from[1], to[0] - from[0]);
}

// the middle of all it killed, and how far apart they and the blast are
static float XB_Middle(vec3_t mid)
{
    vec3_t at;
    float  far = 0;
    int    i, n = 1;

    VectorCopy(xb.origin, mid);
    for (i = 0; i < xb.num; i++) {
        if (CG_BrutalGore_Where(xb.ents[i], at)) {
            VectorAdd(mid, at, mid);
            far = Q_max(far, Distance(at, xb.origin));
            n++;
        }
    }
    VectorScale(mid, 1.0f / n, mid);
    return far;
}

static qboolean XB_NextMan(void)
{
    vec3_t at;
    int    i, best = -1;

    if (xb.shown >= 2) {
        return qfalse;
    }
    for (i = 0; i < xb.num; i++) {
        if (xb.damage[i] >= 0 && CG_BrutalGore_Where(xb.ents[i], at) && (best < 0 || xb.damage[i] > xb.damage[best])) {
            best = i;
        }
    }
    if (best < 0) {
        return qfalse;
    }
    xb.man          = best;
    xb.damage[best] = -1; // (seen)
    xb.shown++;
    xb.phase = XB_MAN;
    CG_BrutalGore_Where(xb.ents[best], xb.focus);
    // on the side it tore open, but not out of the blast itself
    XB_Pick(XB_YawTo(xb.focus, xb.origin), 50, 118, 16, DEG2RAD(38));
    return qtrue;
}

/*
=================
CG_XRay_Blast

A blast of the player's killed him. The first starts the kill cam, any others of it are added.
=================
*/
void CG_XRay_Blast(int entityNum, const vec3_t origin, int damage, qboolean grenade, float direct)
{
    vec3_t at;
    int    i;
    // (his rocket is being shown on its way: this one is seen when it gets there)
    const qboolean waits = CG_XRay_RocketFlies();

    if (!cg_blastCam || !cg_blastCam->integer || (grenade && cg_blastCam->integer < 2) || (xr.phase != XR_OFF && !waits) || !cg.snap
        || cgs.gametype != GT_SINGLE_PLAYER || cg.demoPlayback || !CG_BrutalGore_Where(entityNum, at)) {
        return;
    }
    for (i = 0; (xb.phase != XB_OFF || waits) && i < xb.num; i++) {
        if (xb.ents[i] == entityNum) {
            return;
        }
    }
    if (xb.phase == XB_OFF && !waits) {
        if (cg.snap->ps.stats[STAT_HEALTH] <= 0 || (cg.snap->ps.pm_flags & (PMF_CAMERA_VIEW | PMF_INTERMISSION))
            || (cg.time < xb.nextTime && xb.nextTime - cg.time < 10000) || random() >= cg_xrayChance->value) {
            return;
        }
        memset(&xb, 0, sizeof(xb));
        xb.phase = XB_BOOM;
        VectorCopy(origin, xb.origin);
        xb.heldButtons = XR_Buttons();
        xb.lastMs      = cgi.Milliseconds();
    }
    if (xb.num < XB_MEN) {
        xb.ents[xb.num]     = entityNum;
        xb.damage[xb.num++] = direct > 0 ? 100000 : damage; // (the one it hit itself is shown first)
        if (direct > 0) {
            xb.direct = direct;
        }
    }
}

/*
=================
CG_XRay_Kill

The player shot him with a gun that has no scope, and this kill is to be seen (g_hitreact.cpp HR_KillCam: every
so many of them, or one with a scene of his own): from close by him as he falls, slowed. The game goes on: the
player's aim stays where it was, and he can go on shooting.
=================
*/
static qboolean XP_Start(int entityNum)
{
    int    i, k, n, cal[XP_MAX], times[XP_MAX], pick[XP_MAX];
    vec3_t pts[XP_MAX], dirs[XP_MAX];

    memset(&xp, 0, sizeof(xp));
    // (his rounds of the last second and a half, oldest first: the killing one is the last)
    n = CG_BrutalGore_RecentHits(entityNum, cg.time - 1500, pts, dirs, cal, times, XP_MAX);
    if (n <= 0) {
        return qfalse;
    }
    // The camera rides the round that killed him. Behind it come only the rest of the same burst: rounds that
    // hit him no more than 160 ms apart, an automatic's rate (Thompson, MP40, StG 44, BAR, the Brens, the PPSh),
    // or the other pellets of the same shell. A man killed by the fifth of five aimed shots gets the fifth alone.
    pick[0] = n - 1;
    xp.n    = 1;
    {
        static const char *autos[] = {"thompson", "mp40", "bar", "stg", "mp44", "sten", "ppsh", "bren", "mg42", "mg34", "30cal", "breda"};
        const char        *gun     = cg.snap ? CG_ConfigString(CS_WEAPONS + cg.snap->ps.activeItems[1]) : "";
        qboolean           burst   = qfalse;
        for (i = 0; i < (int)ARRAY_LEN(autos) && gun; i++) {
            burst |= Q_stristr(gun, autos[i]) != NULL;
        }
        for (k = n - 2; k >= 0 && xp.n < XP_MAX; k--) {
            // (the same shell's pellets, or the round before in the same burst: one miss between is still the burst)
            int gap = times[pick[xp.n - 1]] - times[k];
            if (gap > 20 && (!burst || gap > 200)) {
                break;
            }
            pick[xp.n++] = k;
        }
    }
    {
        // (in the order the camera shows them: the killing round first, then the burst trailing it)
        vec3_t p2[XP_MAX], d2[XP_MAX];
        int    c2[XP_MAX], t2[XP_MAX];
        for (i = 0; i < xp.n; i++) {
            VectorCopy(pts[pick[i]], p2[i]);
            VectorCopy(dirs[pick[i]], d2[i]);
            c2[i] = cal[pick[i]];
            t2[i] = times[pick[i]];
        }
        for (i = 0; i < xp.n; i++) {
            VectorCopy(p2[i], pts[i]);
            VectorCopy(d2[i], dirs[i]);
            cal[i]   = c2[i];
            times[i] = t2[i];
        }
    }
    if (!CG_PlayerBody_Muzzle(xp.muzzle)) {
        VectorCopy(cg.refdef.vieworg, xp.muzzle);
    }
    for (i = 0; i < xp.n; i++) {
        VectorCopy(pts[i], xp.point[i]);
        VectorSubtract(pts[i], xp.muzzle, xp.dir[i]);
        xp.len[i] = VectorNormalize(xp.dir[i]);
        if (xp.len[i] < 1) {
            VectorCopy(dirs[i], xp.dir[i]);
            xp.len[i] = 1;
        }
        xp.calibre[i] = cal[i];
        // (spaced as they were fired, slowed as the rest of it; at least a little apart)
        xp.leave[i]   = i ? Q_max(xp.leave[i - 1] + 0.1f, (times[0] - times[i]) * 0.0012f) : 0;
    }
    // (the first of them takes a second or so to get to him, near or far)
    xp.speed = xp.len[0] / Q_min(Q_max(xp.len[0] / 420.0f, 0.65f), 1.4f);
    // (seen from a little way out of the barrel: not from inside his hand)
    xp.t = Q_min(60.0f, xp.len[0] * 0.25f) / xp.speed;
    if (cgi.Cvar_Get("developer", "0", 0)->integer) {
        Com_Printf("gun kill cam: following the round that killed him, %d of his last %d hits behind it\n", xp.n - 1, n - 1);
    }
    xp.on    = qtrue;
    xp.ent   = entityNum;
    xp.lastMs      = cgi.Milliseconds();
    xp.heldButtons = XR_Buttons();
    XR_LoadBullet();
    XR_Sound("sound/brutalgore/xray_fly.wav", 0.7f, 1.3f);
    return qtrue;
}

static void XP_Stop(qboolean fall)
{
    int ent = xp.ent;

    xp.on = qfalse;
    memset(xrChips, 0, sizeof(xrChips));
    memset(xrPuffs, 0, sizeof(xrPuffs));
    cgi.Cvar_Set("com_killCam", "0");
    if (fall && CG_BrutalGore_Where(ent, xb.focus)) {
        XB_StartGun(ent, 0);
    }
}

static void XP_Frame(void)
{
    vec3_t eye, look, at, side, up = {0, 0, 1};
    float  dt, fov, along;
    int    now = cgi.Milliseconds(), buttons, i, k, left = 0;

    dt        = (now - xp.lastMs) * 0.001f;
    xp.lastMs = now;
    dt        = dt < 0 ? 0 : dt > 0.05f ? 0.05f : dt;
    if (cgi.Cvar_Get("paused", "0", 0)->integer) {
        dt = 0;
    }
    dt *= cg_xraySpeed->value < 0.25f ? 0.25f : cg_xraySpeed->value > 4 ? 4 : cg_xraySpeed->value;
    buttons = XR_Buttons();
    if (cg.snap->ps.stats[STAT_HEALTH] <= 0 || (cg.snap->ps.pm_flags & (PMF_CAMERA_VIEW | PMF_INTERMISSION))
        || (xp.t > 0.25f && (buttons & ~xp.heldButtons))) {
        XP_Stop(qfalse);
        return;
    }
    xp.heldButtons &= buttons;
    xp.t += dt;
    xr.spin += dt * 14;

    // each one there yet: the blood, the bits of him
    for (i = 0; i < xp.n; i++) {
        along = (xp.t - xp.leave[i]) * xp.speed;
        if (!xp.struck[i] && along >= xp.len[i]) {
            xp.struck[i] = qtrue;
            if (cgi.Cvar_Get("cg_bloodFX", "1", CVAR_ARCHIVE)->integer) {
                CG_BB_Impact(xp.point[i], xp.dir[i], xp.ent, 40);
            }
            VectorCopy(xp.dir[i], xr.dir);
            for (k = 0; k < 14; k++) {
                XR_Chip(xp.point[i], CHIP_MEAT);
            }
            XR_Puff(xp.point[i], 120, 9, 7, 0.45f, 0.8f, 6, 0.9f);
            XR_Sound(va("sound/brutalgore/bone_break%d.wav", 1 + rand() % XR_BREAKS), 0.5f, 1.4f);
        }
        if (!xp.struck[i]) {
            left++;
        }
    }
    if (!left && !xp.done) {
        xp.done = xp.t;
    }
    if (xp.done && xp.t - xp.done > 0.7f) {
        XP_Stop(qtrue);
        return;
    }

    // after the first of them, from behind it; once it's in him, from his side as the rest come
    along = Q_min(xp.t * xp.speed, xp.len[0]);
    CrossProduct(xp.dir[0], up, side);
    VectorNormalize(side);
    if (!xp.struck[0]) {
        VectorMA(xp.muzzle, along, xp.dir[0], at);
        VectorMA(at, -16, xp.dir[0], eye);
        VectorMA(eye, 5, side, eye);
        eye[2] += 3;
        VectorMA(at, 26, xp.dir[0], look);
        fov = 62 - 12 * Q_min(along / xp.len[0], 1.0f);
    } else {
        float f = Q_min((xp.t - xp.len[0] / xp.speed) / 0.6f, 1.0f);
        f       = f * f * (3 - 2 * f);
        VectorCopy(xp.point[0], look);
        VectorMA(look, -16 - 44 * f, xp.dir[0], eye);
        VectorMA(eye, 5 + 40 * f, side, eye);
        eye[2] += 3 + 8 * f;
        fov = 50;
    }
    {
        // not through a wall
        trace_t tr;
        vec3_t  mins = {-2.5f, -2.5f, -2.5f}, maxs = {2.5f, 2.5f, 2.5f};
        CG_Trace(&tr, look, mins, maxs, eye, xp.ent, MASK_SOLID, qfalse, qfalse, "gun kill cam");
        if (!tr.startsolid && tr.fraction < 1) {
            VectorCopy(tr.endpos, eye);
        }
    }
    XR_View(eye, look, 0, fov);
    cgi.Cvar_Set("com_killCam", va("0.0001 %d", cg.clientFrame));
    for (k = 0; k < XR_CHIPS; k++) {
        XR_MoveChip(&xrChips[k], dt);
    }
    for (k = 0; k < XR_PUFFS; k++) {
        XR_MovePuff(&xrPuffs[k], dt);
    }
}

static void XP_Add(void)
{
    vec3_t dir;
    float  spin = xr.spin;
    int    i;

    VectorCopy(xr.dir, dir);
    for (i = 0; i < xp.n; i++) {
        float along = (xp.t - xp.leave[i]) * xp.speed;
        if (along < 0 || xp.struck[i]) {
            continue;
        }
        VectorMA(xp.muzzle, along, xp.dir[i], xr.bullet);
        VectorCopy(xp.dir[i], xr.dir);
        XR_Axes();
        xr.spin = spin + i * 1.3f;
        xrScale = xp.calibre[i] == BG_CALIBRE_PISTOL ? 0.8f : xp.calibre[i] == BG_CALIBRE_PELLET ? 0.55f : 1.0f;
        XR_AddBullet();
    }
    xrScale = 1;
    xr.spin = spin;
    VectorCopy(dir, xr.dir);
}

void CG_XRay_Kill(int entityNum, int scene)
{
    vec3_t at;

    if (scene < 0 || scene >= (int)ARRAY_LEN(xbScenes)) {
        scene = 0;
    }
    if (!cg.snap || cgs.gametype != GT_SINGLE_PLAYER || cg.demoPlayback || cg.snap->ps.stats[STAT_HEALTH] <= 0
        || (cg.snap->ps.pm_flags & (PMF_CAMERA_VIEW | PMF_INTERMISSION))) {
        return;
    }
    if (scene && xbScenes[scene].sound) {
        XR_Sound(xbScenes[scene].sound, 1, 1);
    }
    if (xr.phase != XR_OFF) {
        // (through a scope: he has that one, with his own words to it)
        for (int i = 0; scene && !xr.rocket && i < xr.numMen; i++) {
            if (xr.men[i].entityNum == entityNum) {
                Q_strncpyz(xr.men[i].caption, xbScenes[scene].says, sizeof(xr.men[i].caption));
            }
        }
        return;
    }
    if (xp.on || xb.phase != XB_OFF || (!scene && cg.time < xb.nextTime && xb.nextTime - cg.time < 10000)
        || !CG_BrutalGore_Where(entityNum, at)) {
        return;
    }
    if (!scene && XP_Start(entityNum)) {
        return; // (he is seen falling once its rounds have got there)
    }
    XB_StartGun(entityNum, scene);
}

static void XB_StartGun(int entityNum, int scene)
{
    memset(&xb, 0, sizeof(xb));
    xb.phase   = XB_MAN;
    xb.gun     = qtrue;
    xb.scene   = scene;
    xb.ents[0] = entityNum;
    xb.num     = 1;
    xb.shown   = 2; // (no other man after him)
    VectorCopy(cg.refdef.vieworg, xb.origin);
    xb.heldButtons = XR_Buttons();
    xb.lastMs      = cgi.Milliseconds();
}

static void XB_Direct(int entityNum, const vec3_t origin, float dist)
{
    VectorCopy(origin, xb.origin);
    xb.ents[0]   = entityNum;
    xb.damage[0] = 100000;
    xb.num       = 1;
    xb.direct    = dist;
    xb.flown     = qtrue;
}

// the rocket has got to him: the clock goes on, and all that its blast did is done
static void XR_Impact(void)
{
    xr.phase = XR_OFF;
    memset(xrChips, 0, sizeof(xrChips));
    memset(xrPuffs, 0, sizeof(xrPuffs));
    xb.phase       = XB_BOOM;
    xb.heldButtons = xr.heldButtons;
    xb.lastMs      = xr.lastMs;
    CG_BrutalGore_BlastsHeld(qfalse);
}

static void XB_Stop(void)
{
    if (xb.phase != XB_OFF) {
        xb.phase    = XB_OFF;
        xb.nextTime = cg.time + 2500;
        cgi.Cvar_Set("com_killCam", "0");
    }
}

static void XB_Frame(void)
{
    vec3_t eye, at;
    float  dt, f, fov, rate, clear, far;
    int    now, buttons;

    now       = cgi.Milliseconds();
    dt        = (now - xb.lastMs) * 0.001f;
    xb.lastMs = now;
    dt        = dt < 0 ? 0 : dt > 0.05f ? 0.05f : dt;
    if (cgi.Cvar_Get("paused", "0", 0)->integer) {
        dt = 0;
    }
    dt *= cg_xraySpeed->value < 0.25f ? 0.25f : cg_xraySpeed->value > 4 ? 4 : cg_xraySpeed->value;
    buttons = XR_Buttons();
    if (xb.total < 0.6f && !xb.flown && !xb.gun) {
        xb.heldButtons |= buttons; // (still shooting at the drum: not a wish to see no more)
    }
    if ((!xb.gun && !cg_blastCam->integer) || cg.snap->ps.stats[STAT_HEALTH] <= 0
        || (cg.snap->ps.pm_flags & (PMF_CAMERA_VIEW | PMF_INTERMISSION)) || (buttons & ~xb.heldButtons)) {
        XB_Stop();
        return;
    }
    xb.heldButtons &= buttons;

    if (xb.total == 0 && xb.gun) {
        // close by him: from the side he was shot from, from beside him, or past him at the player
        static const float from[] = {35, 80, 145};
        CG_BrutalGore_Where(xb.ents[0], xb.focus);
        XB_Pick(XB_YawTo(xb.focus, cg.refdef.vieworg), from[rand() % 3], 105, 12, DEG2RAD(46));
        XR_Sound("sound/brutalgore/xray_fly.wav", 0.6f, 0.6f);
    } else if (xb.total == 0) {
        // the whole of it, more or less from the side the player saw it from
        far = XB_Middle(xb.focus);
        xb.focus[2] += 10;
        far = Q_min(far * 1.3f + 125, 360.0f);
        XB_Pick(XB_YawTo(xb.focus, cg.refdef.vieworg), 40, far, far * 0.3f, DEG2RAD(16));
        XR_Sound("sound/brutalgore/xray_fly.wav", 0.8f, 0.5f);
    }
    xb.t += dt;
    xb.total += dt;
    if (xb.t >= (xb.gun ? xbGunSeconds : xbSeconds)[xb.phase]) {
        xb.t = 0;
        if (xb.phase == XB_AFTER) {
            XB_Stop();
            return;
        }
        if (!XB_NextMan()) {
            xb.phase = XB_AFTER; // (from where it was, back and up)
        }
    }

    f    = xb.t / (xb.gun ? xbGunSeconds : xbSeconds)[xb.phase];
    rate = xb.gun ? 0.2f : 0.16f;
    if (xb.phase == XB_BOOM) {
        // (the blast itself comes out at half its speed, then hangs there)
        rate = 0.5f + (0.12f - 0.5f) * XR_Smooth(xb.t / 0.45f);
        XB_Eye(xb.yaw + xb.turn * f, xb.dist * (1 - 0.14f * f), xb.up, eye);
        fov = 62;
    } else {
        // after him as he flies
        if (CG_BrutalGore_Where(xb.ents[xb.man], at)) {
            float k = 1 - exp(-9 * dt);
            VectorSubtract(at, xb.focus, at);
            VectorMA(xb.focus, k, at, xb.focus);
        }
        if (xb.phase == XB_MAN) {
            XB_Eye(xb.yaw + xb.turn * f, xb.dist * (1.08f - 0.24f * XR_Smooth(f)), xb.up, eye);
            fov = 54 - 6 * f;
        } else {
            rate = 0.2f + 0.75f * f * f;
            XB_Eye(xb.yaw + xb.turn * (1 + 0.3f * f), xb.dist * (0.84f + 1.1f * XR_Smooth(f)), xb.up + 45 * XR_Smooth(f), eye);
            fov = 48 + 14 * f;
        }
    }

    // not through a wall: in front of it at once, and gently back when it's past
    clear    = XB_Clear(xb.focus, eye, 4);
    xb.clear = clear < xb.clear ? clear : xb.clear + (clear - xb.clear) * (1 - exp(-3 * dt));
    xb.clear = Q_max(xb.clear, 0.12f);
    VectorSubtract(eye, xb.focus, at);
    VectorMA(xb.focus, xb.clear, at, eye);
    if (xb.phase == XB_BOOM) {
        // the shock of it
        float shake = 5 * exp(-4 * xb.t);
        eye[2] += shake * sin(xb.t * 61);
        eye[0] += shake * sin(xb.t * 47 + 1);
    }
    XR_View(eye, xb.focus, 0, fov);
    xb.rate = rate;
    cgi.Cvar_Set("com_killCam", va("%.3f %d", rate, cg.clientFrame));
}

static qboolean XB_Active(void)
{
    return xb.phase != XB_OFF ? qtrue : qfalse;
}

static qboolean XB_Watches(int entityNum)
{
    return xb.phase != XB_OFF && xb.num && xb.ents[xb.man] == entityNum ? qtrue : qfalse;
}

static void XB_Reset(void)
{
    memset(&xb, 0, sizeof(xb));
}

// how fast the clock goes (1: as always)
float CG_XRay_Rate(void)
{
    if (xb.phase != XB_OFF && xb.rate > 0) {
        return xb.rate;
    }
    return xr.phase != XR_OFF ? XR_SLOW : 1;
}

static const char *XB_Caption(void)
{
    static const char *kills[] = {"", "EXPLOSIVE KILL", "DOUBLE KILL", "TRIPLE KILL", "QUADRUPLE KILL"};
    if (xb.gun) {
        return xbScenes[xb.scene].says;
    }
    if (xb.direct > 0) {
        return va("DIRECT HIT   %s%s%d m", xb.num < 2 ? "" : xb.num < (int)ARRAY_LEN(kills) ? kills[xb.num] : va("%d KILLS", xb.num),
            xb.num < 2 ? "" : "   ", (int)(xb.direct * 0.0254f * 0.75f + 0.5f));
    }
    return xb.num < (int)ARRAY_LEN(kills) ? kills[xb.num] : va("%d KILLS", xb.num);
}

/*
=================
CG_XRay_Frame

Once a frame, with the player's own view worked out: the bullet moves on, and the view is taken
to wherever it is seen from.
=================
*/
void CG_XRay_Frame(void)
{
    BgPerfTimer perf(BG_PERF_KILLCAM);
    vec3_t  eye, look, from, mins = {-2.5f, -2.5f, -2.5f}, maxs = {2.5f, 2.5f, 2.5f};
    trace_t tr;
    float   dt, f, e, fov, roll = 0, side;
    int     now, buttons, k;

    if (xp.on) {
        XP_Frame();
        return;
    }
    if (XB_Active()) {
        XB_Frame();
        return;
    }
    if (xr.phase == XR_OFF) {
        return;
    }
    if (!xr.rocket && !xr.shown && xr.total <= 0) {
        // all this bullet hit is known now, and it isn't worth one: as any other shot, nothing has been shown yet
        XR_Wound(xr.numMen);
        xr.phase = XR_OFF;
        return;
    }
    now       = cgi.Milliseconds();
    dt        = (now - xr.lastMs) * 0.001f;
    xr.lastMs = now;
    dt        = dt < 0 ? 0 : dt > 0.05f ? 0.05f : dt;
    if (cgi.Cvar_Get("paused", "0", 0)->integer) {
        dt = 0;
    }
    dt *= cg_xraySpeed->value < 0.25f ? 0.25f : cg_xraySpeed->value > 4 ? 4 : cg_xraySpeed->value;
    buttons = XR_Buttons();
    if (!(xr.rocket ? cg_blastCam : cg_xrayKill)->integer || cg.snap->ps.stats[STAT_HEALTH] <= 0
        || (cg.snap->ps.pm_flags & (PMF_CAMERA_VIEW | PMF_INTERMISSION))
        || !(xr.rocket ? CG_BrutalGore_Where(xr.entityNum, eye) : CG_BrutalGore_XRayReady(xr.entityNum))
        || (xr.total > 0.25f && (buttons & ~xr.heldButtons))) {
        // over with, or he has seen enough (use or jump)
        if (!xr.fired) {
            XR_Fire();
        }
        if (!xr.rocket) {
            XR_Wound(xr.numMen);
        }
        CG_XRay_Stop();
        return;
    }
    xr.heldButtons &= buttons;
    if (xr.phase == XR_BODY && !xr.rocket && cg_xrayInspect->integer) {
        // the inspection: at each organ or bone the round gets to, it all but stops for a moment
        xrMan_t *m     = &xr.men[xr.man];
        vec3_t   from, d;
        float    along;
        VectorMA(xr.hit, -XR_BEFORE, xr.dir, from);
        VectorSubtract(xr.bullet, from, d);
        along = DotProduct(d, xr.dir);
        for (int i = 0; i < m->numStructs; i++) {
            if (!(m->structsShown & (1 << i)) && along >= m->structs[i].along) {
                m->structsShown |= 1 << i;
                xr.slowFor = 0.55f + 0.25f * m->structs[i].grave;
            }
        }
        if (xr.slowFor > 0) {
            xr.slowFor -= dt;
            dt *= 0.12f;
        }
    }
    xr.t += dt;
    xr.total += dt;
    xr.spin += dt * 14;

    if (!xr.fired && (xr.phase != XR_MUZZLE || xr.t >= XR_FIRES)) {
        XR_Fire();
    }
    if (xr.t >= XR_Seconds()) {
        if (xr.phase == XR_AFTER) {
            CG_XRay_Stop();
            return;
        }
        XR_Next();
        if (XB_Active()) {
            XB_Frame();
            return;
        }
    }

    // the bullet, the camera and what it looks at
    f    = xr.t / XR_Seconds();
    side = xr.camSide > 0 ? 1 : -1;
    switch (xr.phase) {
    case XR_MUZZLE:
        // (out of the barrel at once, then hanging in the air in front of it)
        e = (xr.t - XR_FIRES) / (xrSeconds[XR_MUZZLE] - XR_FIRES);
        e = e < 0 ? 0 : e;
        VectorMA(xr.muzzle, (13 * (1 - exp(-7 * e)) + 40 * e * e) * xr.wide, xr.dir, xr.bullet);
        XR_At(xr.muzzle, (24 + 6 * f) * xr.wide, (30 - 4 * f) * xr.wide * xr.muzzleSide, (5 - 1.5f * f) * xr.wide, eye);
        XR_At(xr.muzzle, (-13 + 17 * XR_Smooth(e)) * xr.wide, 0, 0, look);
        if (xr.fired) {
            // the shot shakes it
            float shake = 0.9f * exp(-7 * (xr.t - XR_FIRES));
            XR_At(look, 0, shake * sin(xr.t * 71), shake * sin(xr.t * 93 + 1), look);
        }
        VectorCopy(xr.muzzle, from);
        fov = 52 - 5 * f;
        break;
    case XR_FLY1:
        // from its side: it draws past us
        VectorMA(xr.start, xr.dist * (0.05f + 0.42f * f), xr.dir, xr.bullet);
        // (a rocket is thirty times as long)
        e = xr.rocket ? 4.5f : 1;
        XR_At(xr.bullet, (11 - 25 * f) * e, (11 - 2 * f) * side * e, (0.5f + 1.5f * f) * e, eye);
        XR_At(xr.bullet, (0.5f - 2 * f) * e, 0, 0, look);
        VectorCopy(xr.bullet, from);
        fov = 46;
        break;
    case XR_FLY2:
        // from behind it, and in on him
        VectorMA(xr.hit, -xr.chase + (xr.chase - xr.near) * (0.35f * f + 0.65f * f * f), xr.dir, xr.bullet);
        e = xr.rocket ? 4.2f : 1;
        XR_At(xr.bullet, (-15 + 5 * f) * e, (4.5f - 2.5f * f) * side * e, (3.4f - 1.4f * f) * e, eye);
        XR_At(xr.bullet, 26 * e, 0, 0, look);
        VectorCopy(xr.bullet, from);
        fov  = 64 - 14 * XR_Smooth(f);
        roll = 5 * sin(f * 2.4f) * side;
        break;
    default:
        {
            // beside him and a little before him, where it goes in; then slowly round towards where it comes out
            float s     = xr.phase == XR_NEAR ? 0 : xr.phase == XR_BODY ? 0.62f * f * f : xr.phase == XR_LINGER ? 0.62f + 0.38f * (1 - (1 - f) * (1 - f)) : 1;
            float a     = xr.phase == XR_AFTER ? XR_Smooth(f) : 0;
            float angle = DEG2RAD(-46 + 118 * s), away = fabs(xr.camSide) * (1 + 0.8f * a);
            // the one before him falls too: further off, to see them both
            float both = xr.man && xr.men[xr.man].gap < 160 ? xr.men[xr.man].gap * a : 0;
            away += both * 0.7f;

            if (xr.phase == XR_NEAR) {
                VectorMA(xr.hit, -xr.before - (xr.near - xr.before) * (1 - f) * (1 - 0.35f * f), xr.dir, xr.bullet);
            } else if (xr.phase == XR_BODY) {
                // slowest in the middle of him
                e = 0.5f + 0.5f * (0.45f * (2 * f - 1) + 0.55f * (2 * f - 1) * (2 * f - 1) * (2 * f - 1));
                {
                    float along = -xr.before + e * (xr.before + xr.behind);
                    if (xr.men[xr.man].stops) {
                        // (slowing hard as it goes, and still at the end of its way in him)
                        const float stop = xr.men[xr.man].stopAlong, sf = XR_Smooth(f * 1.25f);
                        along            = -xr.before + (stop + xr.before) * (1 - (1 - sf) * (1 - sf));
                    }
                    VectorMA(xr.hit, along, xr.dir, xr.bullet);
                }
            } else if (xr.men[xr.man].stops) {
                VectorMA(xr.hit, xr.men[xr.man].stopAlong, xr.dir, xr.bullet);
            } else {
                VectorMA(xr.hit, xr.behind + (xr.phase == XR_LINGER ? 260 * xr.t * xr.t : 1000), xr.dir, xr.bullet);
            }
            XR_At(xr.hit, xr.camAlong + away * sin(angle), away * cos(angle) * side, xr.camUp + 5 * a, eye);
            XR_At(xr.hit, (xr.phase == XR_NEAR ? -7 + 4 * f : -3 + 7 * s) - both * 0.5f, 0, 0, look);
            VectorCopy(xr.hit, from);
            fov = 50 - 5 * s + 9 * a;
        }
        break;
    }
    if (xr.phase == XR_BODY && !xr.entered && DotProduct(xr.bullet, xr.dir) >= DotProduct(xr.hit, xr.dir)) {
        xr.entered = qtrue;
        XR_Burst(-0.5f, qfalse);
    }
    if (xr.entered && !xr.left && !xr.men[xr.man].stops
        && (xr.phase != XR_BODY || DotProduct(xr.bullet, xr.dir) > DotProduct(xr.hit, xr.dir) + Q_max(xr.lastHit, 5.0f) + 3)) {
        XR_Out();
    }

    if (xr.rocket && xr.fired) {
        XR_Smoke();
    }

    // not through a wall: nearer, if there is one
    CG_Trace(&tr, from, mins, maxs, eye, xr.entityNum, MASK_SOLID, qfalse, qfalse, "kill cam");
    if (!tr.startsolid && tr.fraction < 1) {
        VectorCopy(tr.endpos, eye);
    }

    XR_View(eye, look, roll, fov);

    // the clock: next to stopped till the bullet is out of him. (said again every frame, with
    // something new in it: common.c lets the clock go by itself when this stops)
    cgi.Cvar_Set("com_killCam", va("%s %d", xr.phase == XR_AFTER ? va("%.3f", XR_SLOW) : "0.0001", cg.clientFrame));

    for (k = 0; k < XR_CHIPS; k++) {
        XR_MoveChip(&xrChips[k], dt);
    }
    for (k = 0; k < XR_PUFFS; k++) {
        XR_MovePuff(&xrPuffs[k], dt);
    }
}

/*
=================
CG_XRay_Body

Is he the one to be seen through now? The bullet's way into him, and how far along it is.
=================
*/
qboolean CG_XRay_Body(int entityNum, vec3_t from, vec3_t dir, float *len, vec3_t light)
{
    vec3_t d;

    if (xr.rocket || entityNum != xr.entityNum || xr.phase < XR_NEAR || xr.phase > XR_LINGER
        || (xr.phase == XR_NEAR && xr.t < XR_Seconds() - 0.4f)) {
        return qfalse;
    }
    VectorMA(xr.hit, -XR_BEFORE, xr.dir, from);
    VectorCopy(xr.dir, dir);
    VectorSubtract(xr.bullet, from, d);
    *len = xr.phase == XR_NEAR ? 0 : Q_max(Q_min(DotProduct(d, xr.dir), XR_BEFORE + XR_BEHIND + 20), 0.0f);
    // lit from over the camera's shoulder
    VectorScale(cg.refdef.viewaxis[0], -0.7f, light);
    VectorMA(light, 0.6f, cg.refdef.viewaxis[2], light);
    VectorMA(light, 0.35f, cg.refdef.viewaxis[1], light);
    VectorNormalize(light);
    return qtrue;
}

// (after CG_XRay_Struck has been told of all there is up to there)
void CG_XRay_BodyDone(float len)
{
    xr.bored = Q_max(xr.bored, len);
}

/*
=================
CG_XRay_Add

The bullet, the air it leaves behind it, the bits of bone, the smoke and the blood, into the scene.
=================
*/
// how thick the bullet is this far from its tip (z: 0 there, less behind it)
static void XR_MoveChip(xrChip_t *c, float dt)
{
    if (c->life > 0) {
        float drag = 1 - 1.3f * dt;
        c->life -= dt;
        VectorMA(c->pos, dt, c->vel, c->pos);
        VectorScale(c->vel, drag < 0 ? 0 : drag, c->vel);
        c->vel[2] -= 9 * dt;
    }
}

static void XR_MovePuff(xrPuff_t *p, float dt)
{
    if (p->life > 0) {
        float drag = 1 - p->drag * dt;
        p->life -= dt;
        p->size += p->grow * dt * (0.3f + 0.7f * Q_max(p->life, 0.0f) / p->life0);
        VectorMA(p->pos, dt, p->vel, p->pos);
        VectorScale(p->vel, drag < 0 ? 0 : drag, p->vel);
    }
}

static float XR_Thick(float z)
{
    int i;

    for (i = 1; i < xrBullet.rings; i++) {
        if (z <= xrBullet.z[i] && xrBullet.z[i] > xrBullet.z[i - 1]) {
            float f = (z - xrBullet.z[i - 1]) / (xrBullet.z[i] - xrBullet.z[i - 1]);
            return xrBullet.r[i - 1] + (f < 0 ? 0 : f) * (xrBullet.r[i] - xrBullet.r[i - 1]);
        }
    }
    return 0;
}

static void XR_AddBullet(void)
{
    static vec3_t pts[XR_ALONG][XR_SIDES + 1];
    static byte   rgba[XR_ALONG][XR_SIDES + 1][4];
    float         z[XR_ALONG], r[XR_ALONG], back = xrBullet.z[0];
    vec3_t        light, half, toEye, a, b;
    polyVert_t    verts[4];
    int           i, j, k;

    VectorSubtract(cg.refdef.vieworg, xr.bullet, toEye);
    VectorNormalize(toEye);
    VectorScale(cg.refdef.viewaxis[2], 0.75f, light);
    VectorMA(light, 0.45f, cg.refdef.viewaxis[1], light);
    VectorMA(light, 0.5f, toEye, light);
    VectorNormalize(light);
    VectorAdd(light, toEye, half);
    VectorNormalize(half);
    VectorCopy(xr.side, a);
    VectorCopy(xr.up, b);
    // its rings: the flat back, then evenly to the tip, closer together near that
    z[0] = back;
    r[0] = 0;
    for (i = 1; i < XR_ALONG; i++) {
        float f = (i - 1) / (float)(XR_ALONG - 2);
        z[i]    = back * (1 - f) * (1 - 0.35f * f);
        r[i]    = i == 1 ? xrBullet.r[1] : XR_Thick(z[i]);
    }
    // (a pistol's round is smaller: the gun kill cam's, XP_*)
    for (i = 0; i < XR_ALONG; i++) {
        z[i] *= xrScale;
        r[i] *= xrScale;
    }
    back *= xrScale;
    for (i = 0; i < XR_ALONG; i++) {
        // which way its side leans: the rings before and after it
        int   lo = i > 1 ? i - 1 : 1, hi = i < XR_ALONG - 1 ? i + 1 : i;
        float slope = (r[lo] - r[hi]) / Q_max(z[hi] - z[lo], 0.02f);
        for (j = 0; j <= XR_SIDES; j++) {
            float  ang = xr.spin + j * 2 * M_PI / XR_SIDES, d, s, rim, shade;
            vec3_t out, n;
            VectorScale(a, cos(ang), out);
            VectorMA(out, sin(ang), b, out);
            VectorMA(xr.bullet, z[i], xr.dir, pts[i][j]);
            VectorMA(pts[i][j], r[i], out, pts[i][j]);
            VectorMA(out, i < 1 ? -9.0f : i == XR_ALONG - 1 ? 3.0f : slope, xr.dir, n);
            VectorNormalize(n);
            d     = DotProduct(n, light);
            s     = DotProduct(n, half);
            rim   = 1 - fabs(DotProduct(n, toEye));
            shade = 0.36f + 0.64f * (d > 0 ? d : 0);
            shade = Q_min(shade + 0.25f * rim * rim * rim, 1.0f);
            rgba[i][j][0] = rgba[i][j][1] = rgba[i][j][2] = (byte)(255 * shade);
            rgba[i][j][3] = (byte)(210 * pow(s > 0 ? s : 0, 34));
        }
    }
    for (i = 0; i + 1 < XR_ALONG; i++) {
        for (j = 0; j < XR_SIDES; j++) {
            static const int ci[4] = {0, 1, 1, 0}, cj[4] = {0, 0, 1, 1};
            for (k = 0; k < 4; k++) {
                int ri = i + ci[k], rj = j + cj[k];
                VectorCopy(pts[ri][rj], verts[k].xyz);
                verts[k].st[0] = rj / (float)XR_SIDES;
                verts[k].st[1] = ri == 0 ? 0.01f : 0.02f + 0.97f * (1 - z[ri] / back);
                memcpy(verts[k].modulate, rgba[ri][rj], 4);
            }
            cgi.R_AddPolyToScene(xrBullet.shader, 4, verts, 0);
            if (xr.phase == XR_BODY) {
                // and in him: its near side again, faintly, through whatever is in front of it
                vec3_t e1, e2, n, to;
                VectorSubtract(verts[2].xyz, verts[0].xyz, e1);
                VectorSubtract(verts[3].xyz, verts[1].xyz, e2);
                CrossProduct(e1, e2, n);
                VectorSubtract(verts[0].xyz, xr.bullet, to);
                VectorMA(to, -DotProduct(to, xr.dir), xr.dir, to); // (out from its middle)
                if (DotProduct(n, to) < 0) {
                    VectorNegate(n, n);
                }
                if (DotProduct(n, toEye) > 0) {
                    for (k = 0; k < 4; k++) {
                        const byte *c        = rgba[i + ci[k]][j + cj[k]];
                        verts[k].modulate[0] = (byte)(c[0] * 0.38f + c[3] * 0.25f);
                        verts[k].modulate[1] = (byte)(c[1] * 0.21f + c[3] * 0.20f);
                        verts[k].modulate[2] = (byte)(c[2] * 0.11f + c[3] * 0.14f);
                        verts[k].modulate[3] = 255;
                    }
                    cgi.R_AddPolyToScene(xrBullet.glow, 4, verts, 0);
                }
            }
        }
    }
}

// the air torn open behind it: a thin ribbon that faces us, gone in a couple of yards
static void XR_AddTrail(void)
{
    vec3_t        back, toEye, side;
    polyVert_t    verts[4];
    const float  *from = xr.phase == XR_MUZZLE ? xr.muzzle : xr.start;
    float         len, step = 2.5f, thick = xrBullet.rings > 2 ? xrBullet.r[2] : 0.2f;
    int           i, k;

    VectorSubtract(xr.bullet, from, back);
    len = Q_min(DotProduct(back, xr.dir), 48.0f);
    for (i = 0; i * step < len; i++) {
        float  at[2] = {2.2f + i * step, 2.2f + Q_min((i + 1) * step, len)};
        vec3_t p[2];
        for (k = 0; k < 2; k++) {
            VectorMA(xr.bullet, -at[k], xr.dir, p[k]);
        }
        VectorSubtract(cg.refdef.vieworg, p[0], toEye);
        CrossProduct(xr.dir, toEye, side);
        if (VectorNormalize(side) < 0.001f) {
            continue;
        }
        for (k = 0; k < 4; k++) {
            int   e = k == 1 || k == 2, s = k < 2 ? 1 : -1;
            float t = at[e], w = thick * (1.1f + 0.045f * t) + 0.03f * sin(t * 0.7f + xr.spin), fade = 1 - Q_min(t / 50.0f, 1);
            VectorMA(p[e], s * w, side, verts[k].xyz);
            verts[k].st[0]       = 0.5f;
            verts[k].st[1]       = s > 0 ? 0.02f : 0.98f;
            verts[k].modulate[0] = 206;
            verts[k].modulate[1] = 212;
            verts[k].modulate[2] = 220;
            verts[k].modulate[3] = (byte)(74 * fade * fade);
        }
        cgi.R_AddPolyToScene(xrBullet.trail, 4, verts, 0);
    }
}

// a picture that faces us
static void XR_AddSprite(qhandle_t shader, const vec3_t at, float size, float turn, const byte *rgb, float alpha)
{
    polyVert_t verts[4];
    int        k;

    for (k = 0; k < 4; k++) {
        float a = DEG2RAD(turn + 45 + 90 * k);
        VectorMA(at, size * 1.414f * cos(a), cg.refdef.viewaxis[1], verts[k].xyz);
        VectorMA(verts[k].xyz, size * 1.414f * sin(a), cg.refdef.viewaxis[2], verts[k].xyz);
        verts[k].st[0] = k == 0 || k == 3 ? 1 : 0;
        verts[k].st[1] = k < 2 ? 0 : 1;
        VectorCopy(rgb, verts[k].modulate);
        verts[k].modulate[3] = (byte)(255 * (alpha < 0 ? 0 : alpha > 1 ? 1 : alpha));
    }
    cgi.R_AddPolyToScene(shader, 4, verts, 0);
}

static void XR_AddFlash(void)
{
    static const byte hot[3] = {255, 214, 150}, white[3] = {255, 246, 224};
    float             t = xr.t - XR_FIRES, f = 1 - t / 0.2f;
    vec3_t            at;

    if (xr.phase != XR_MUZZLE || !xr.fired || f <= 0) {
        return;
    }
    VectorMA(xr.muzzle, 2.5f, xr.dir, at);
    XR_AddSprite(xrBullet.flash, at, 12 + 6 * (1 - f), 17, hot, f);
    XR_AddSprite(xrBullet.flash, at, 6 + 3 * (1 - f), 61, white, f);
    VectorMA(at, 6, xr.dir, at);
    XR_AddSprite(xrBullet.flash, at, 7, 101, hot, f * 0.8f);
    cgi.R_AddLightToScene(at, 60 + 190 * f, 1.0f, 0.78f, 0.45f, 0);
}

static void XR_AddChip(const xrChip_t *c)
{
    polyVert_t verts[3];
    vec3_t     p[4], u, v, n, to;
    float      a, turn = c->spin * c->life, alpha = Q_min(c->life * 2, 1.0f);
    int        i, k;

    if (c->kind == CHIP_STREAK || c->kind == CHIP_SPARK) {
        // drawn out the way it flies
        float speed = VectorNormalize2(c->vel, u), len = 0.25f + speed * (c->kind == CHIP_SPARK ? 0.05f : 0.035f);
        VectorSubtract(cg.refdef.vieworg, c->pos, to);
        CrossProduct(u, to, v);
        if (VectorNormalize(v) < 0.001f) {
            return;
        }
        VectorMA(c->pos, c->size, v, verts[0].xyz);
        VectorMA(c->pos, -c->size, v, verts[1].xyz);
        VectorMA(c->pos, -len, u, verts[2].xyz);
        for (k = 0; k < 3; k++) {
            verts[k].st[0] = verts[k].st[1] = 0.5f;
            VectorCopy(c->rgb, verts[k].modulate);
            verts[k].modulate[3] = (byte)(255 * alpha);
        }
        cgi.R_AddPolyToScene(xrBullet.white, 3, verts, 0);
        return;
    }
    // a splinter: four sides, each with its own light
    PerpendicularVector(u, c->axis);
    CrossProduct(c->axis, u, v);
    for (k = 0; k < 3; k++) {
        static const float reach[3] = {1.0f, 0.55f, 0.8f};
        a = turn + k * 2.1f;
        VectorMA(c->pos, c->size * reach[k] * cos(a), u, p[k]);
        VectorMA(p[k], c->size * reach[k] * sin(a), v, p[k]);
    }
    VectorMA(c->pos, c->size * 0.7f, c->axis, p[3]);
    for (i = 0; i < 4; i++) {
        float lit;
        for (k = 0; k < 3; k++) {
            VectorCopy(p[(i + k) & 3], verts[k].xyz);
        }
        VectorSubtract(verts[1].xyz, verts[0].xyz, n);
        VectorSubtract(verts[2].xyz, verts[0].xyz, to);
        CrossProduct(n, to, n);
        VectorNormalize(n);
        lit = 0.4f + 0.6f * fabs(DotProduct(n, cg.refdef.viewaxis[2]) * 0.7f + DotProduct(n, cg.refdef.viewaxis[1]) * 0.7f);
        for (k = 0; k < 3; k++) {
            verts[k].st[0] = verts[k].st[1] = 0.5f;
            verts[k].modulate[0] = (byte)(c->rgb[0] * lit);
            verts[k].modulate[1] = (byte)(c->rgb[1] * lit);
            verts[k].modulate[2] = (byte)(c->rgb[2] * lit);
            verts[k].modulate[3] = (byte)(255 * alpha);
        }
        cgi.R_AddPolyToScene(xrBullet.white, 3, verts, 0);
    }
}

static void XR_AddRocket(void)
{
    static const byte hot[3] = {255, 190, 110}, white[3] = {255, 244, 214};
    refEntity_t       e;
    vec3_t            angles, tail;
    float             flick = 0.85f + 0.3f * random();

    memset(&e, 0, sizeof(e));
    e.reType = RT_MODEL;
    e.hModel = cgs.model_draw[xr.rocketIndex];
    e.tiki   = cgi.R_Model_GetHandle(e.hModel);
    if (e.tiki) {
        int idle       = cgi.Anim_NumForName(e.tiki, "idle");
        e.entityNumber = ENTITYNUM_NONE;
        e.parentEntity = ENTITYNUM_NONE;
        // (its own size: the game flies it at twice that, to be seen)
        e.scale               = 0.52f / (e.tiki->load_scale > 0 ? e.tiki->load_scale : 1.0f);
        e.frameInfo[0].index  = idle >= 0 ? idle : 0;
        e.frameInfo[0].weight = 1;
        e.actionWeight        = 1;
        memset(e.shaderRGBA, 255, 4);
        vectoangles(xr.dir, angles);
        angles[ROLL] = xr.spin * 9;
        AnglesToAxis(angles, e.axis);
        VectorCopy(xr.bullet, e.origin);
        VectorCopy(xr.bullet, e.oldorigin);
        VectorCopy(xr.bullet, e.lightingOrigin);
        cgi.R_AddRefEntityToScene(&e, ENTITYNUM_NONE);
    }
    VectorMA(xr.bullet, -18, xr.dir, tail);
    XR_AddSprite(xrBullet.flash, tail, 6.5f * flick, xr.spin * 40, hot, 0.9f);
    XR_AddSprite(xrBullet.flash, tail, 3.2f * flick, -xr.spin * 60, white, 1);
    cgi.R_AddLightToScene(tail, 150 * flick, 1.0f, 0.62f, 0.3f, 0);
}

void CG_XRay_Add(void)
{
    BgPerfTimer perf(BG_PERF_KILLCAM_DRAW);
    int i;

    if (xp.on) {
        XP_Add();
    } else if (xr.phase == XR_OFF) {
        return;
    } else if (xr.fired && xr.rocket) {
        XR_AddRocket();
    } else if (xr.fired && xr.phase != XR_AFTER) {
        XR_AddTrail();
        XR_AddBullet();
    }
    for (i = 0; i < XR_PUFFS; i++) {
        const xrPuff_t *p = &xrPuffs[i];
        if (p->life > 0) {
            float f = p->life / p->life0;
            XR_AddSprite(xrBullet.mist, p->pos, p->size, p->turn, p->rgb, p->alpha * Q_min(f * 1.6f, 1.0f));
        }
    }
    for (i = 0; i < XR_CHIPS; i++) {
        if (xrChips[i].life > 0) {
            XR_AddChip(&xrChips[i]);
        }
    }
    XR_AddFlash();
}

/*
=================
CG_XRay_Draw2D

In place of the HUD and the scope: the bars of a film, and what he hit from how far.
=================
*/
qboolean CG_XRay_Draw2D(void)
{
    float w = cgs.glconfig.vidWidth, h = cgs.glconfig.vidHeight, bar, black[4] = {0, 0, 0, 1}, shown = 0;
    const char *says = NULL;

    if (!CG_XRay_Active()) {
        return qfalse;
    }
    if (XB_Active()) {
        says  = XB_Caption();
        shown = xb.phase == XB_BOOM ? 0 : XR_Smooth(xb.phase == XB_MAN && (xb.shown == 1 || xb.gun) ? (xb.t - 0.3f) / 0.4f : 1);
    } else if (xr.phase >= XR_BODY) {
        says  = xr.men[xr.man].caption;
        shown = xr.phase == XR_BODY ? XR_Smooth((xr.t - 1.1f) / 0.4f) : 1;
    }
    bar = h * 0.1f * XR_Smooth(XB_Active() ? (xb.flown ? 1 : xb.total / 0.25f) : xr.total / 0.25f);
    cgi.R_SetColor(black);
    cgi.R_DrawBox(0, 0, w, bar);
    cgi.R_DrawBox(0, h - bar, w, bar);
    if (cgs.media.objectiveFont && cg_xrayInspect->integer && !XB_Active() && !xr.rocket && xr.phase >= XR_BODY) {
        // the inspection's findings so far: what it went through, what that did, how grave it is
        const xrMan_t *m        = &xr.men[xr.man];
        float          scale[2] = {cgs.uiHiResScale[0] * 1.25f, cgs.uiHiResScale[1] * 1.25f}, x = w * 0.04f, y = bar + h * 0.06f;
        float          lh       = 15 * scale[1] * 1.3f;
        static const char *graves[] = {"MINOR", "SERIOUS", "LIFE-THREATENING", "FATAL"};
        int                shown    = 0;
        for (int i = 0; i < m->numStructs; i++) {
            shown += (m->structsShown & (1 << i)) || xr.phase > XR_BODY;
        }
        shown += m->vessels && (xr.phase > XR_BODY || m->structsShown);
        if (shown) {
            // (a dark panel under the list, so it reads over bone and blood)
            float panel[4] = {0, 0, 0, 0.55f};
            cgi.R_SetColor(panel);
            cgi.R_DrawBox(x - 8 * scale[0], y - 4 * scale[1], w * 0.5f, lh * (shown + 1) + 4 * scale[1]);
            float head[4] = {0.8f, 0.85f, 0.9f, 0.95f};
            cgi.R_SetColor(head);
            cgi.R_DrawString(cgs.media.objectiveFont, "WOUND PATH", x / scale[0], y / scale[1], -1, scale);
            y += lh;
        }
        for (int i = 0; i < m->numStructs; i++) {
            const xrStruct_t *s = &m->structs[i];
            char              line[96];
            float             c[4];
            if (!(m->structsShown & (1 << i)) && xr.phase == XR_BODY) {
                continue;
            }
            if (s->organ) {
                // (gone on past it, or stopped in it: a vessel severed, a muscle torn)
                qboolean through = !m->stops || i + 1 < m->numStructs;
                const int kind = Gore_OrganKind(s->organ);
                Com_sprintf(line, sizeof(line), "%s   %s   %s", s->name,
                            !through ? "ROUND LODGED" : kind == 1 ? "SEVERED" : kind == 2 ? "TORN" : "PERFORATED", graves[s->grave & 3]);
            } else {
                Com_sprintf(line, sizeof(line), "%s   %s   %s", s->name, s->grave >= 2 ? "SHATTERED" : "BROKEN", graves[s->grave & 3]);
            }
            c[0] = 1, c[1] = s->grave >= 3 ? 0.35f : s->grave == 2 ? 0.55f : 0.85f, c[2] = s->grave >= 2 ? 0.35f : 0.6f, c[3] = 0.95f;
            cgi.R_SetColor(c);
            cgi.R_DrawString(cgs.media.objectiveFont, line, x / scale[0], y / scale[1], -1, scale);
            y += lh;
        }
        int named = 0;      // (Z-Anatomy's vessels are in the list by name: no line for them)
        for (int i = 0; i < m->numStructs; i++) {
            named |= m->structs[i].organ && Gore_OrganKind(m->structs[i].organ) == 1;
        }
        if (m->vessels && !named && (xr.phase > XR_BODY || m->structsShown)) {
            float c[4] = {1, 0.3f, 0.3f, 0.95f};
            cgi.R_SetColor(c);
            cgi.R_DrawString(cgs.media.objectiveFont,
                             m->vessels & 1   ? "GREAT VESSELS AT THE ROOT OF THE NECK TORN   LIFE-THREATENING BLEED"
                             : m->vessels & 4 ? "FEMORAL ARTERY TORN   LIFE-THREATENING BLEED"
                             : m->vessels & 2 ? "BRACHIAL ARTERY TORN   SERIOUS BLEED"
                                              : "SMALL ARTERY TORN   BLEEDING",
                             x / scale[0], y / scale[1], -1, scale);
        }
    }
    if (cgs.media.objectiveFont && says) {
        float c[4] = {0.92f, 0.94f, 0.97f, 0}, x, y, scale[2] = {cgs.uiHiResScale[0] * 1.9f, cgs.uiHiResScale[1] * 1.9f};
        c[3] = shown;
        x    = (w - cgi.UI_FontStringWidth(cgs.media.objectiveFont, says, -1) * scale[0]) * 0.5f;
        y    = h - bar * 0.78f;
        cgi.R_SetColor(c);
        cgi.R_DrawString(cgs.media.objectiveFont, says, x / scale[0], y / scale[1], -1, scale);
    }
    cgi.R_SetColor(NULL);
    return qtrue;
}
