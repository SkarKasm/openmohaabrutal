/*
===========================================================================
Brutally MoHAA: the sniper kill cam (cg_xrayKill)

A shot of the player's from a scoped rifle that kills an enemy (the server says so: BG_CALIBRE_XRAY
in the hit) stops the clock: the camera leaves the rifle with the bullet, follows it to the man,
swings to his side, and he is seen through, his bones and what is in him (Gore_XRay), as it goes
in and out. Then his wound is really cut, slow motion for a moment, and back to the scope.

The time: com_killCam (common.c), how fast the game's clock goes. Everything here runs on the real one.
The bullet: the shape and the texture of the lead in the game's own .30-06 round, the one put into the
Springfield (models/ammo/springfieldclip), read when it is first needed: nothing of it is in here.
===========================================================================
*/

#include "cg_local.h"
#include "cg_gore.h"
#include "cg_xray.h"

#include <math.h>

enum { XR_OFF, XR_FLY, XR_BODY, XR_AFTER };

#define XR_BEFORE   18.0f   // the bullet is this far short of where it hit him when he's first seen through
#define XR_BEHIND   27.0f   // and this far past it when he isn't any more
#define XR_BODY_S   2.6f    // seconds that takes
#define XR_AFTER_S  1.7f    // seconds of slow motion after it
#define XR_SLOW     0.12f   // how slow
#define XR_CHIPS    160
#define XR_SIDES    20
#define XR_RINGS    12

typedef struct {
    vec3_t pos, vel, axis;
    float  life, size, spin;
    byte   rgb[3];
} xrChip_t;

static struct {
    int      phase;
    int      entityNum;
    vec3_t   start, hit, dir, side, up;
    float    dist;      // start to hit
    float    t;         // seconds into the phase
    float    total;     // and since it began
    int      lastMs;
    int      heldButtons;
    qboolean released;
    // the hit itself, for when the bullet gets there
    vec3_t   point, shotDir;
    int      damage, location, calibre;
    qboolean wounded;
    // as of this frame
    vec3_t   bullet;
    float    spin;
    float    bored;     // how far past the start of the X-ray the bullet had got last frame
    int      flash;
    char     caption[64];
} xr;

static xrChip_t xrChips[XR_CHIPS];
static int      xrNextChip;

static cvar_t *cg_xrayKill, *cg_xrayChance, *cg_xrayMinDist, *cg_xraySpeed;

static struct {
    qboolean  tried;
    int       rings;
    float     z[XR_RINGS], r[XR_RINGS], v[XR_RINGS]; // along it (units, the tip forward), how thick, its texture's row
    float     u0, u1;
    qhandle_t shader, glow, white, mist;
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
    memset(&xr, 0, sizeof(xr));
    cgi.Cvar_Set("com_killCam", "0");
}

void CG_XRay_Stop(void)
{
    if (xr.phase == XR_OFF) {
        return;
    }
    xr.phase = XR_OFF;
    memset(xrChips, 0, sizeof(xrChips));
    cgi.Cvar_Set("com_killCam", "0");
}

qboolean CG_XRay_Active(void)
{
    return xr.phase != XR_OFF ? qtrue : qfalse;
}

// the clock is stopped, the bullet on its way: what the game shows where it hit him waits
qboolean CG_XRay_Holds(void)
{
    return xr.phase == XR_FLY || xr.phase == XR_BODY ? qtrue : qfalse;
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

/*
=================
CG_XRay_Begin

The player's killing shot. False: no kill cam of it (off, too near, one is on already), and it is
cut into him there and then as any other.
=================
*/
qboolean CG_XRay_Begin(int entityNum, const vec3_t point, const vec3_t dir, int damage, int location, int calibre)
{
    vec3_t  d, end[2], from, mins = {-3, -3, -3}, maxs = {3, 3, 3};
    trace_t tr;
    float   room[2];
    int     i;

    if (xr.phase != XR_OFF || !cg_xrayKill || !cg_xrayKill->integer || !cg.snap || cgs.gametype != GT_SINGLE_PLAYER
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
    XR_LoadBullet();
    VectorCopy(point, xr.point);
    VectorCopy(point, xr.hit);
    VectorCopy(dir, xr.shotDir);
    VectorNormalize2(dir, xr.dir);
    xr.entityNum = entityNum;
    xr.damage    = damage;
    xr.location  = location;
    xr.calibre   = calibre;
    xr.dist      = VectorLength(d) - 30;
    VectorMA(xr.hit, -xr.dist, xr.dir, xr.start);
    VectorCopy(xr.start, xr.bullet);

    // which side of him to watch from: the one with more room
    VectorSet(d, 0, 0, 1);
    if (fabs(xr.dir[2]) > 0.95f) {
        VectorCopy(cg.refdef.viewaxis[2], d);
    }
    CrossProduct(xr.dir, d, xr.side);
    VectorNormalize(xr.side);
    CrossProduct(xr.side, xr.dir, xr.up);
    VectorMA(xr.hit, -12, xr.dir, from);
    for (i = 0; i < 2; i++) {
        VectorMA(from, i ? -46 : 46, xr.side, end[i]);
        CG_Trace(&tr, from, mins, maxs, end[i], entityNum, MASK_SOLID, qfalse, qfalse, "kill cam");
        room[i] = tr.startsolid ? 0 : tr.fraction;
    }
    if (room[1] > room[0] + 0.05f || (fabs(room[1] - room[0]) <= 0.05f && rand() & 1)) {
        VectorNegate(xr.side, xr.side);
    }
    CG_BrutalGore_XRayCaption(entityNum, xr.hit, xr.dir, location, xr.caption, sizeof(xr.caption));
    Q_strcat(xr.caption, sizeof(xr.caption), va("   %d m", (int)((xr.dist + 30) * 0.0254f * 0.75f + 0.5f)));
    xr.heldButtons = XR_Buttons();
    xr.lastMs      = cgi.Milliseconds();
    xr.phase       = XR_FLY;
    XR_Sound("sound/brutalgore/xray_fly.wav", 0.8f, 1.0f);
    return qtrue;
}

static float XR_Smooth(float t)
{
    t = t < 0 ? 0 : t > 1 ? 1 : t;
    return t * t * (3 - 2 * t);
}

static float XR_FlySeconds(void)
{
    float s = 1.5f + xr.dist / 2600.0f;
    return s > 3.0f ? 3.0f : s;
}

static void XR_Wound(void)
{
    if (!xr.wounded) {
        xr.wounded = qtrue;
        CG_BrutalGore_XRayWound(xr.entityNum, xr.point, xr.shotDir, xr.damage, xr.location, xr.calibre);
    }
}

// where the camera stands from the bullet or the man: along the shot, to the side, up
static void XR_Offset(float along, float side, float up, vec3_t out)
{
    VectorScale(xr.dir, along, out);
    VectorMA(out, side, xr.side, out);
    VectorMA(out, up, xr.up, out);
}

static void XR_Chip(const vec3_t at, qboolean bone)
{
    xrChip_t *c = &xrChips[xrNextChip++ % XR_CHIPS];
    float     s = 0.7f + 0.3f * random(), out = bone ? 26 : 16;
    int       k;

    VectorCopy(at, c->pos);
    // (most of it goes on with the bullet, some comes back out at us)
    VectorScale(xr.dir, (random() < 0.8f ? 1.0f : -0.5f) * (8 + 34 * random()), c->vel);
    for (k = 0; k < 3; k++) {
        c->vel[k] += crandom() * out;
        c->axis[k] = crandom();
    }
    VectorNormalize(c->axis);
    c->life = 1.6f + random() * 1.6f;
    c->size = bone ? 0.16f + 0.5f * random() * random() : 0.12f + 0.3f * random();
    c->spin = crandom() * 9;
    c->rgb[0] = (byte)((bone ? 236 : 150) * s);
    c->rgb[1] = (byte)((bone ? 222 : 22) * s);
    c->rgb[2] = (byte)((bone ? 200 : 18) * s);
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
    for (i = 0; i < (bone ? 26 : 14); i++) {
        XR_Chip(at, bone);
    }
    if (bone && !xr.flash) {
        xr.flash = 1;
        XR_Sound("sound/brutalgore/xray_hit.wav", 1.0f, 0.95f + 0.1f * random());
    }
}

/*
=================
CG_XRay_Frame

Once a frame, with the player's own view worked out: the bullet moves on, and the view is taken
from behind it.
=================
*/
void CG_XRay_Frame(void)
{
    vec3_t  eye, look, off, off2, from, mins = {-3, -3, -3}, maxs = {3, 3, 3}, fwd;
    trace_t tr;
    float   dt, f, fov, scale;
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
        XR_Wound();
        CG_XRay_Stop();
        return;
    }
    xr.heldButtons &= buttons;
    xr.t += dt;
    xr.total += dt;
    xr.spin += dt * 14;

    if (xr.phase == XR_FLY && xr.t >= XR_FlySeconds()) {
        xr.phase = XR_BODY;
        xr.t     = 0;
        xr.bored = 0;
    }
    if (xr.phase == XR_BODY && xr.t >= XR_BODY_S) {
        xr.phase = XR_AFTER;
        xr.t     = 0;
        XR_Wound();
        XR_Sound("sound/brutalgore/xray_out.wav", 1.0f, 1.0f);
    }
    if (xr.phase == XR_AFTER && xr.t >= XR_AFTER_S) {
        CG_XRay_Stop();
        return;
    }

    // the bullet, the camera and what it looks at
    if (xr.phase == XR_FLY) {
        f = xr.t / XR_FlySeconds();
        VectorMA(xr.start, (1 - pow(1 - f, 2.1f)) * (xr.dist - XR_BEFORE), xr.dir, xr.bullet);
        // beside it as it leaves, round behind it, and out to his side as it gets there
        XR_Offset(-5, 11, 2, off);
        XR_Offset(-13, 3.5f, 2.6f, off2);
        scale = XR_Smooth(f / 0.32f);
        for (k = 0; k < 3; k++) {
            off[k] += (off2[k] - off[k]) * scale;
        }
        XR_Offset(-10, 29, 5, off2);
        scale = XR_Smooth((f - 0.62f) / 0.38f);
        for (k = 0; k < 3; k++) {
            off[k] += (off2[k] - off[k]) * scale;
        }
        VectorCopy(xr.bullet, from);
        VectorAdd(xr.bullet, off, eye);
        VectorMA(xr.bullet, 3 + 8 * scale, xr.dir, look);
        fov = 58 - 8 * scale;
    } else {
        float s = xr.phase == XR_BODY ? XR_Smooth(xr.t / XR_BODY_S) : 1, a = xr.phase == XR_AFTER ? XR_Smooth(xr.t / XR_AFTER_S) : 0;
        if (xr.phase == XR_BODY) {
            // slowest in the middle of him
            f = xr.t / XR_BODY_S;
            f = 0.5f + 0.5f * (0.45f * (2 * f - 1) + 0.55f * (2 * f - 1) * (2 * f - 1) * (2 * f - 1));
            VectorMA(xr.hit, -XR_BEFORE + f * (XR_BEFORE + XR_BEHIND), xr.dir, xr.bullet);
        } else {
            VectorMA(xr.hit, XR_BEHIND + 900 * xr.t, xr.dir, xr.bullet);
        }
        XR_Offset(-XR_BEFORE - 10 + 20 * s + 14 * a, 29 + 22 * a, 5 + 6 * a, off);
        VectorCopy(xr.hit, from);
        VectorAdd(xr.hit, off, eye);
        VectorMA(xr.hit, -XR_BEFORE + 11 + 9 * s + 4 * a, xr.dir, look);
        fov = 50 + 6 * a;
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
        angles[ROLL] = 0;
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

    if (xr.phase == XR_OFF || xr.phase == XR_AFTER || entityNum != xr.entityNum
        || (xr.phase == XR_FLY && xr.t < XR_FlySeconds() - 0.45f)) {
        return qfalse;
    }
    VectorMA(xr.hit, -XR_BEFORE, xr.dir, from);
    VectorCopy(xr.dir, dir);
    VectorSubtract(xr.bullet, from, d);
    *len = xr.phase == XR_BODY ? DotProduct(d, xr.dir) : 0;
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

The bullet, the air it leaves behind it, and the bits of bone, into the scene.
=================
*/
static void XR_AddBullet(void)
{
    static vec3_t pts[XR_RINGS][XR_SIDES + 1];
    static byte   rgba[XR_RINGS][XR_SIDES + 1][4];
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
    for (i = 0; i < xrBullet.rings; i++) {
        // which way its side leans: the rings before and after it
        int   lo = i > 0 ? i - 1 : 0, hi = i < xrBullet.rings - 1 ? i + 1 : i;
        float slope = (xrBullet.r[lo] - xrBullet.r[hi]) / Q_max(xrBullet.z[hi] - xrBullet.z[lo], 0.02f);
        for (j = 0; j <= XR_SIDES; j++) {
            float  ang = xr.spin + j * 2 * M_PI / XR_SIDES, d, s, shade;
            vec3_t out, n;
            // the rifling's marks: four, slanting along the shank
            int    groove = ((j % (XR_SIDES / 4)) == 0) && xrBullet.r[i] > 0.75f * xrBullet.r[2] && i > 1;
            VectorScale(a, cos(ang), out);
            VectorMA(out, sin(ang), b, out);
            VectorMA(xr.bullet, xrBullet.z[i], xr.dir, pts[i][j]);
            VectorMA(pts[i][j], xrBullet.r[i], out, pts[i][j]);
            VectorMA(out, i < 2 ? -3.0f : i == xrBullet.rings - 1 ? 3.0f : slope, xr.dir, n);
            VectorNormalize(n);
            d     = DotProduct(n, light);
            s     = DotProduct(n, half);
            shade = (0.34f + 0.66f * (d > 0 ? d : 0)) * (groove ? 0.55f : 1.0f);
            rgba[i][j][0] = (byte)(255 * shade);
            rgba[i][j][1] = (byte)(222 * shade);
            rgba[i][j][2] = (byte)(182 * shade);
            rgba[i][j][3] = (byte)(230 * pow(s > 0 ? s : 0, 26) * (groove ? 0.4f : 1.0f));
        }
    }
    for (i = 0; i + 1 < xrBullet.rings; i++) {
        for (j = 0; j < XR_SIDES; j++) {
            static const int ci[4] = {0, 1, 1, 0}, cj[4] = {0, 0, 1, 1};
            for (k = 0; k < 4; k++) {
                int   ri = i + ci[k], rj = j + cj[k];
                float u = fabs(((rj * 2) % (XR_SIDES * 2)) / (float)XR_SIDES - 1); // (there and back: no seam)
                VectorCopy(pts[ri][rj], verts[k].xyz);
                verts[k].st[0] = xrBullet.u0 + u * (xrBullet.u1 - xrBullet.u0);
                verts[k].st[1] = xrBullet.v[ri];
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
                        const byte *c   = rgba[i + ci[k]][j + cj[k]];
                        verts[k].modulate[0] = (byte)(c[0] * 0.55f + c[3] * 0.35f);
                        verts[k].modulate[1] = (byte)(c[1] * 0.38f + c[3] * 0.30f);
                        verts[k].modulate[2] = (byte)(c[2] * 0.22f + c[3] * 0.22f);
                        verts[k].modulate[3] = 255;
                    }
                    cgi.R_AddPolyToScene(xrBullet.glow, 4, verts, 0);
                }
            }
        }
    }
}

// the air torn open behind it: a ribbon that faces us, and rings of it let go as it went
static void XR_AddTrail(void)
{
    vec3_t     back, toEye, side;
    polyVert_t verts[4];
    float      len, step = 5;
    int        i, k;

    VectorSubtract(xr.bullet, xr.start, back);
    len = Q_min(DotProduct(back, xr.dir), 70.0f);
    for (i = 0; i * step < len; i++) {
        float  at[2] = {2.4f + i * step, 2.4f + Q_min((i + 1) * step, len)};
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
            float t = at[e], w = 0.12f + 0.012f * t + 0.05f * sin(t * 0.9f + xr.spin);
            VectorMA(p[e], s * w, side, verts[k].xyz);
            verts[k].st[0] = verts[k].st[1] = 0.5f;
            verts[k].modulate[0] = 214;
            verts[k].modulate[1] = 226;
            verts[k].modulate[2] = 238;
            verts[k].modulate[3] = (byte)(70 * (1 - Q_min(t / 72.0f, 1)));
        }
        cgi.R_AddPolyToScene(xrBullet.white, 4, verts, 0);
    }
}

void CG_XRay_Add(void)
{
    int i, k;

    if (xr.phase == XR_OFF) {
        return;
    }
    if (xr.phase != XR_AFTER || xr.t < 0.4f) {
        XR_AddTrail();
        XR_AddBullet();
    }
    for (i = 0; i < XR_CHIPS; i++) {
        const xrChip_t *c = &xrChips[i];
        polyVert_t      verts[3];
        vec3_t          u, v;
        float           a, turn;
        if (c->life <= 0) {
            continue;
        }
        turn = c->spin * c->life;
        PerpendicularVector(u, c->axis);
        CrossProduct(c->axis, u, v);
        for (k = 0; k < 3; k++) {
            static const float reach[3] = {1.0f, 0.55f, 0.8f};
            a = turn + k * 2.1f;
            VectorMA(c->pos, c->size * reach[k] * cos(a), u, verts[k].xyz);
            VectorMA(verts[k].xyz, c->size * reach[k] * sin(a), v, verts[k].xyz);
            verts[k].st[0] = verts[k].st[1] = 0.5f;
            verts[k].modulate[0] = c->rgb[0];
            verts[k].modulate[1] = c->rgb[1];
            verts[k].modulate[2] = c->rgb[2];
            verts[k].modulate[3] = (byte)(255 * Q_min(c->life * 2, 1.0f));
        }
        cgi.R_AddPolyToScene(xrBullet.white, 3, verts, 0);
    }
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
    bar = h * 0.1f * XR_Smooth(xr.total / 0.35f);
    cgi.R_SetColor(black);
    cgi.R_DrawBox(0, 0, w, bar);
    cgi.R_DrawBox(0, h - bar, w, bar);
    if (cgs.media.objectiveFont && xr.phase != XR_FLY) {
        float c[4] = {0.92f, 0.94f, 0.97f, 0}, x, y;
        c[3] = xr.phase == XR_BODY ? XR_Smooth((xr.t - 0.9f) / 0.4f) : 1;
        x    = (w - cgi.UI_FontStringWidth(cgs.media.objectiveFont, xr.caption, -1) * cgs.uiHiResScale[0]) * 0.5f;
        y    = h - bar * 0.72f;
        cgi.R_SetColor(c);
        cgi.R_DrawString(
            cgs.media.objectiveFont, xr.caption, x / cgs.uiHiResScale[0], y / cgs.uiHiResScale[1], -1, cgs.uiHiResScale
        );
    }
    cgi.R_SetColor(NULL);
    return qtrue;
}
