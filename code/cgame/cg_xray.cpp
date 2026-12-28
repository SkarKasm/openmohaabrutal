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

enum { XR_OFF, XR_MUZZLE, XR_FLY1, XR_FLY2, XR_NEAR, XR_BODY, XR_LINGER, XR_AFTER };

#define XR_BEFORE   18.0f   // the bullet is this far short of where it hit him when he's first seen through
#define XR_BEHIND   27.0f   // and this far past it when it's out of him
#define XR_SLOW     0.12f   // how slow the clock goes at the end
#define XR_FIRES    0.12f   // into XR_MUZZLE: the shot
#define XR_MEN      4       // the most one bullet is followed through
#define XR_FAR      150.0f  // the next one is further off than this: the bullet is seen on its way
#define XR_CHIPS    260
#define XR_PUFFS    90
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
    float    gap;           // from where it hit the one before
    char     caption[64];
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
    float    bored;     // how far past the start of the X-ray the bullet had got last frame
    int      flash;
} xr;

static xrChip_t xrChips[XR_CHIPS];
static int      xrNextChip;
static xrPuff_t xrPuffs[XR_PUFFS];
static int      xrNextPuff;

// the rifle's own fire animation, shown here already
static struct {
    int entity, until, lastFire;
} xrMute;

static cvar_t *cg_xrayKill, *cg_xrayChance, *cg_xrayMinDist, *cg_xraySpeed;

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
    cg_xrayKill    = cgi.Cvar_Get("cg_xrayKill", "1", CVAR_ARCHIVE);       // 0: no kill cam
    cg_xrayChance  = cgi.Cvar_Get("cg_xrayChance", "1", CVAR_ARCHIVE);     // how many of the kills have one (0 to 1)
    cg_xrayMinDist = cgi.Cvar_Get("cg_xrayMinDist", "250", CVAR_ARCHIVE);  // none nearer than this
    cg_xraySpeed   = cgi.Cvar_Get("cg_xraySpeed", "1", CVAR_ARCHIVE);      // 2: it goes twice as fast
    memset(&xrBullet, 0, sizeof(xrBullet));
    xrBullet.shader = cgi.R_RegisterShader("brutalgore/bullet");
    xrBullet.glow   = cgi.R_RegisterShader("brutalgore/bulletglow");
    xrBullet.white  = cgi.R_RegisterShader("brutalgore/bloodrope");
    xrBullet.mist   = cgi.R_RegisterShader("brutalgore/bloodmist");
    xrBullet.trail  = cgi.R_RegisterShader("brutalgore/bullettrail");
    xrBullet.flash  = cgi.R_RegisterShader("brutalgore/muzzleflash");
    memset(&xr, 0, sizeof(xr));
    memset(&xrMute, 0, sizeof(xrMute));
    xrMute.entity = ENTITYNUM_NONE;
    cgi.Cvar_Set("com_killCam", "0");
}

void CG_XRay_Stop(void)
{
    if (xr.phase == XR_OFF) {
        return;
    }
    xr.phase     = XR_OFF;
    xrMute.until = cg.time + 300;
    memset(xrChips, 0, sizeof(xrChips));
    memset(xrPuffs, 0, sizeof(xrPuffs));
    cgi.Cvar_Set("com_killCam", "0");
}

qboolean CG_XRay_Active(void)
{
    return xr.phase != XR_OFF ? qtrue : qfalse;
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

static int XR_Buttons(void)
{
    usercmd_t cmd;

    memset(&cmd, 0, sizeof(cmd));
    if (!cgi.GetUserCmd(cgi.GetCurrentCmdNumber(), &cmd)) {
        return 0;
    }
    return (cmd.buttons & (BUTTON_ATTACKLEFT | BUTTON_ATTACKRIGHT | BUTTON_USE)) | (cmd.upmove > 0 ? 1 << 30 : 0);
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
                float  side = (s ? -first : first) * 31, score = -0.12f * u - 0.1f * a - (xr.man ? 0.5f : 0.02f) * s; // (the same side of the line from one man to the next)

                XR_At(xr.hit, alongs[a], side, ups[u], eye);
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
                    xr.camAlong = alongs[a];
                    xr.camSide  = side;
                    xr.camUp    = ups[u];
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

    memset(m, 0, sizeof(*m));
    m->entityNum = entityNum;
    m->damage    = damage;
    m->location  = location;
    m->calibre   = calibre;
    VectorCopy(point, m->point);
    VectorCopy(dir, m->shotDir);
    if (xr.numMen) {
        VectorSubtract(point, xr.men[xr.numMen - 1].point, d);
        m->gap = DotProduct(d, xr.dir);
    }
    CG_BrutalGore_XRayCaption(entityNum, point, xr.dir, location, what, sizeof(what));
    VectorSubtract(point, xr.start, d);
    Com_sprintf(m->caption, sizeof(m->caption), "%s%s   %d m", kills[xr.numMen], what,
        (int)((VectorLength(d) + 30) * 0.0254f * 0.75f + 0.5f));
    xr.numMen++;
}

// the same bullet, gone on into another: is he one more to follow it through?
static qboolean XR_Another(int entityNum, const vec3_t point, const vec3_t dir, int damage, int location, int calibre)
{
    vec3_t d;
    float  gap;

    // (all it hit is told of at once, before a frame of the kill cam has been shown)
    if (xr.phase == XR_OFF || xr.total > 0 || xr.numMen >= XR_MEN || CG_XRay_IsTarget(entityNum)
        || !CG_BrutalGore_XRayReady(entityNum)) {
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

/*
=================
CG_XRay_Begin

The player's killing shot. False: no kill cam of it (off, too near, one is on already), and it is
cut into him there and then as any other.
=================
*/
qboolean CG_XRay_Begin(int entityNum, const vec3_t point, const vec3_t dir, int damage, int location, int calibre)
{
    vec3_t d, eye, head;
    int    i;

    if (xr.phase != XR_OFF) {
        return XR_Another(entityNum, point, dir, damage, location, calibre);
    }
    if (!cg_xrayKill || !cg_xrayKill->integer || !cg.snap || cgs.gametype != GT_SINGLE_PLAYER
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
    VectorCopy(point, xr.hit);
    VectorNormalize2(dir, xr.dir);
    xr.dist      = VectorLength(d) - 30;
    VectorMA(xr.hit, -xr.dist, xr.dir, xr.start);
    VectorCopy(xr.start, xr.bullet);

    VectorSet(d, 0, 0, 1);
    if (fabs(xr.dir[2]) > 0.95f) {
        VectorCopy(cg.refdef.viewaxis[2], d);
    }
    CrossProduct(xr.dir, d, xr.side);
    VectorNormalize(xr.side);
    CrossProduct(xr.side, xr.dir, xr.up);
    XR_AddMan(entityNum, point, dir, damage, location, calibre);
    XR_Take(0);
    xr.heldButtons = XR_Buttons();
    xr.lastMs      = cgi.Milliseconds();

    // his rifle's sound, if the game didn't get to it before the clock stopped
    xrMute.entity = CG_PlayerBody_Rifle();
    xr.phase      = XR_FLY1;
    if (CG_PlayerBody_Muzzle(xr.muzzle)) {
        // the side of him with room to stand (his left first: the bolt hand isn't in the way)
        for (i = 0; i < 2 && xr.phase == XR_FLY1; i++) {
            xr.muzzleSide = i ? 1 : -1;
            XR_At(xr.muzzle, 24, 30 * xr.muzzleSide, 5, eye);
            XR_At(xr.muzzle, -26, 0, 2, head);
            if (XR_Clear(xr.muzzle, eye, 2) > 0.98f && XR_Clear(eye, head, 0.5f) > 0.75f) {
                xr.phase = XR_MUZZLE;
            }
        }
    }
    return qtrue;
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
        xr.flash = 1;
        XR_Sound("sound/brutalgore/xray_hit.wav", 1.0f, 0.95f + 0.1f * random());
    }
}

// the shot: its sound, the powder's flash and smoke
static void XR_Fire(void)
{
    int i, k;

    xr.fired = qtrue;
    if (cgi.Milliseconds() - xrMute.lastFire > 400) {
        CG_PlayerBody_RifleSound(xr.muzzle);
    }
    if (xr.phase != XR_MUZZLE) {
        XR_Sound("sound/brutalgore/xray_fly.wav", 0.8f, 1.0f);
        return;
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
    return xr.phase == XR_NEAR && xr.near < 45 ? 0.4f : xrSeconds[xr.phase];
}

static void XR_Next(void)
{
    int next = xr.man + 1;

    xr.t = 0;
    if (xr.phase == XR_BODY && next < xr.numMen) {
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
        XR_Sound("sound/brutalgore/xray_fly.wav", 0.8f, 1.0f);
        break;
    case XR_NEAR:
        XR_Sound("sound/brutalgore/xray_fly.wav", 0.7f, 0.72f);
        break;
    case XR_AFTER:
        XR_Wound(xr.numMen);
        break;
    }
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
    vec3_t  eye, look, from, mins = {-2.5f, -2.5f, -2.5f}, maxs = {2.5f, 2.5f, 2.5f}, fwd;
    trace_t tr;
    float   dt, f, e, fov, roll = 0, side;
    int     now, buttons, k;

    if (xr.phase == XR_OFF) {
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
    if (!cg_xrayKill->integer || cg.snap->ps.stats[STAT_HEALTH] <= 0
        || (cg.snap->ps.pm_flags & (PMF_CAMERA_VIEW | PMF_INTERMISSION)) || !CG_BrutalGore_XRayReady(xr.entityNum)
        || (xr.total > 0.25f && (buttons & ~xr.heldButtons))) {
        // over with, or he has seen enough (fire, use or jump)
        if (!xr.fired) {
            XR_Fire();
        }
        XR_Wound(xr.numMen);
        CG_XRay_Stop();
        return;
    }
    xr.heldButtons &= buttons;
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
    }

    // the bullet, the camera and what it looks at
    f    = xr.t / XR_Seconds();
    side = xr.camSide > 0 ? 1 : -1;
    switch (xr.phase) {
    case XR_MUZZLE:
        // (out of the barrel at once, then hanging in the air in front of it)
        e = (xr.t - XR_FIRES) / (xrSeconds[XR_MUZZLE] - XR_FIRES);
        e = e < 0 ? 0 : e;
        VectorMA(xr.muzzle, 13 * (1 - exp(-7 * e)) + 40 * e * e, xr.dir, xr.bullet);
        XR_At(xr.muzzle, 24 + 6 * f, (30 - 4 * f) * xr.muzzleSide, 5 - 1.5f * f, eye);
        XR_At(xr.muzzle, -13 + 17 * XR_Smooth(e), 0, 0, look);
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
        XR_At(xr.bullet, 11 - 25 * f, (11 - 2 * f) * side, 0.5f + 1.5f * f, eye);
        XR_At(xr.bullet, 0.5f - 2 * f, 0, 0, look);
        VectorCopy(xr.bullet, from);
        fov = 46;
        break;
    case XR_FLY2:
        // from behind it, and in on him
        VectorMA(xr.hit, -xr.chase + (xr.chase - xr.near) * (0.35f * f + 0.65f * f * f), xr.dir, xr.bullet);
        XR_At(xr.bullet, -15 + 5 * f, (4.5f - 2.5f * f) * side, 3.4f - 1.4f * f, eye);
        XR_At(xr.bullet, 26, 0, 0, look);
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
                VectorMA(xr.hit, -xr.before + e * (xr.before + xr.behind), xr.dir, xr.bullet);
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
    if (xr.entered && !xr.left
        && (xr.phase != XR_BODY || DotProduct(xr.bullet, xr.dir) > DotProduct(xr.hit, xr.dir) + Q_max(xr.lastHit, 5.0f) + 3)) {
        XR_Out();
    }

    // not through a wall: nearer, if there is one
    CG_Trace(&tr, from, mins, maxs, eye, xr.entityNum, MASK_SOLID, qfalse, qfalse, "kill cam");
    if (!tr.startsolid && tr.fraction < 1) {
        VectorCopy(tr.endpos, eye);
    }

    VectorSubtract(look, eye, fwd);
    if (VectorNormalize(fwd) < 0.01f) {
        VectorCopy(xr.dir, fwd);
    }
    VectorCopy(eye, cg.refdef.vieworg);
    {
        vec3_t angles;
        vectoangles(fwd, angles);
        angles[ROLL] = roll;
        AnglesToAxis(angles, cg.refdef.viewaxis);
    }
    CG_XRay_SetFov(fov);
    cg.zoomSensitivity = 0; // (his aim stays where it was)
    VectorCopy(eye, cg.SoundOrg);
    AxisCopy(cg.refdef.viewaxis, cg.SoundAxis);

    // the clock: next to stopped till the bullet is out of him. (said again every frame, with
    // something new in it: common.c lets the clock go by itself when this stops)
    cgi.Cvar_Set("com_killCam", va("%s %d", xr.phase == XR_AFTER ? va("%.3f", XR_SLOW) : "0.0001", cg.clientFrame));

    for (k = 0; k < XR_CHIPS; k++) {
        xrChip_t *c = &xrChips[k];
        if (c->life > 0) {
            float drag = 1 - 1.3f * dt;
            c->life -= dt;
            VectorMA(c->pos, dt, c->vel, c->pos);
            VectorScale(c->vel, drag < 0 ? 0 : drag, c->vel);
            c->vel[2] -= 9 * dt;
        }
    }
    for (k = 0; k < XR_PUFFS; k++) {
        xrPuff_t *p = &xrPuffs[k];
        if (p->life > 0) {
            float drag = 1 - p->drag * dt;
            p->life -= dt;
            p->size += p->grow * dt * (0.3f + 0.7f * Q_max(p->life, 0.0f) / p->life0);
            VectorMA(p->pos, dt, p->vel, p->pos);
            VectorScale(p->vel, drag < 0 ? 0 : drag, p->vel);
        }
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

    if (entityNum != xr.entityNum || xr.phase < XR_NEAR || xr.phase > XR_LINGER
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

void CG_XRay_Add(void)
{
    int i;

    if (xr.phase == XR_OFF) {
        return;
    }
    if (xr.fired && xr.phase != XR_AFTER) {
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
    float w = cgs.glconfig.vidWidth, h = cgs.glconfig.vidHeight, bar, black[4] = {0, 0, 0, 1};

    if (xr.phase == XR_OFF) {
        return qfalse;
    }
    bar = h * 0.1f * XR_Smooth(xr.total / 0.25f);
    cgi.R_SetColor(black);
    cgi.R_DrawBox(0, 0, w, bar);
    cgi.R_DrawBox(0, h - bar, w, bar);
    if (cgs.media.objectiveFont && xr.phase >= XR_BODY) {
        float c[4] = {0.92f, 0.94f, 0.97f, 0}, x, y, scale[2] = {cgs.uiHiResScale[0] * 1.9f, cgs.uiHiResScale[1] * 1.9f};
        c[3] = xr.phase == XR_BODY ? XR_Smooth((xr.t - 1.1f) / 0.4f) : 1;
        x    = (w - cgi.UI_FontStringWidth(cgs.media.objectiveFont, xr.men[xr.man].caption, -1) * scale[0]) * 0.5f;
        y    = h - bar * 0.78f;
        cgi.R_SetColor(c);
        cgi.R_DrawString(cgs.media.objectiveFont, xr.men[xr.man].caption, x / scale[0], y / scale[1], -1, scale);
    }
    cgi.R_SetColor(NULL);
    return qtrue;
}
