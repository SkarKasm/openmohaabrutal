/*
===========================================================================
Brutally MoHAA: the advanced medical menu on N (the server's side is fgame/g_cure.cpp)

Only with g_cure 1: the game started by one of the advanced medical launchers (fgame/g_cure.cpp). The
game goes on while it's open: he can still be shot, and he still walks with W A S D.

Left: his own body, as it stands now (the world model the game draws for him, his pose this
moment), turning with the left and right arrows, every wound marked on it where it is. Right: his
wounds (up and down pick one), what each still needs, and everything he carries.

Keys while it's open, the rest go to the game as ever:
  up / down          pick a wound          left / right   turn him
  1 to 8             a step on that wound  9 morphine     0 sulfa tablets     P plasma
  N                  close
===========================================================================
*/

#include "cg_local.h"
#include "cg_xray.h"
#include "../client/keycodes.h"

#define CC_MAX_WOUNDS 12
#define CC_SUPPLIES   18

typedef struct {
    int part, type, flags, bleed, needs, heal, organs;
} ccWound_t;

static struct {
    int       supplies[CC_SUPPLIES];
    int       busyWound, busyStep;
    float     busyLeft;
    int       busyAt; // cg.time the server said so
    int       morphine, pain, bled;
    int       numWounds;
    ccWound_t w[CC_MAX_WOUNDS];
    int       known; // cg.time of the last word from the server
    int       patient;   // the man the kit is for: his entity (-1: nobody near)
    int       life;      // the seconds he has left (-1: not down)
    int       conscious;
} cc;

// where each round went in him (cgame cg_brutalgore.cpp BG_Shot, his own body): in the rest pose, by bone
#define CC_MAX_TRACKS 16
typedef struct {
    int   time;
    int   bone, bone2;            // bone2 -1: one stretch only
    float entry[3], exit[3], entry2[3], exit2[3];
    int   exited, inBone, calibre, location, organs;
} ccTrack_t;
static ccTrack_t ccTracks[CC_MAX_TRACKS];
static int       ccNumTracks;
static qboolean  ccXRay = qtrue;

static qboolean ccOpen;
static int      ccSel;

// the step under way, as the hands show it (cg_cureanim.cpp): which, on which part, from when, how long
static struct {
    int   step, wound, part, start, seed;
    float secs;
    int   test;         // cureanimtest: shown on its own, looped (0 none; the step's seconds from test)
    float testT;        // its t if fixed (below 0: running)
    int   tour, tourAt, tourShot;   // cureanimtest tour: every step in turn, a picture of each (the cloud's review)
    int   patient;                  // cureanimtest's man (the server's word doesn't change him)
} ccAnim;
// cureanimtest tour: step, part, t of each picture
static const struct { int step, part; float t; } ccTour[] = {
    {1, 2, 0.15f}, {1, 2, 0.45f}, {1, 2, 0.8f}, {1, 5, 0.45f}, {2, 7, 0.3f}, {2, 7, 0.7f}, {3, 3, 0.3f}, {3, 3, 0.7f},
    {4, 4, 0.2f}, {4, 4, 0.6f}, {4, 2, 0.6f}, {5, 6, 0.3f}, {5, 6, 0.6f}, {5, 6, 0.95f}, {6, 5, 0.2f}, {6, 5, 0.6f},
    {6, 2, 0.7f}, {7, 7, 0.25f}, {7, 7, 0.8f}, {8, 2, 0.3f}, {8, 2, 0.8f}, {9, 7, 0.3f}, {9, 7, 0.6f}, {10, 0, 0.2f},
    {10, 0, 0.7f}, {11, 4, 0.25f}, {11, 4, 0.7f},
};
// (as fgame/g_cure.cpp's cureTreat)
static const float ccStepSecs[] = {0, 4.0f, 1.5f, 1.5f, 2.0f, 4.0f, 2.0f, 3.0f, 2.0f, 1.0f, 2.0f, 8.0f};
static float    ccYaw;
static cvar_t  *g_cure;

// (as fgame/g_cure.cpp)
static const char *ccParts[] = {"Head", "Neck", "Chest", "Belly", "Left arm", "Right arm", "Left leg", "Right leg"};
static const char *ccTypes[] = {"Gunshot", "Shrapnel", "Burn", "Fracture"};
static const char *ccSupplyNames[CC_SUPPLIES] = {
    "First-aid dressing, small (Carlisle)",
    "First-aid dressing, large (Carlisle)",
    NULL, // (gauze bandage: in the burn set)
    NULL, // (triangular bandage: in the splint set)
    NULL, // (adhesive plaster: a small dressing does)
    "Field tourniquet",
    "Iodine swabs",
    "Sulfanilamide powder, shaker envelope",
    "Sulfadiazine tablets, 8-tablet dose",
    NULL, // (canteen water: his own canteen)
    "Morphine syrette, 1/2 grain",
    "Burn injury set (ointment, gauze)",
    NULL, // (eye dressing set: a small dressing does)
    "Splint set (wire splint, bandage)",
    "Suture set (aid station)",
    "Dried plasma, 250 cc (aid station)",
    NULL, // (halazone tablets)
    NULL, // (emergency medical tags)
};
static const char *ccOrgans[] = {"brain", "heart", "left lung", "right lung", "liver", "neck vessels", "spine", "left kidney",
                                  "right kidney", "spleen", "gut", "groin", "spine"};
static const char *ccSteps[] = {"", "extract", "iodine", "sulfa powder", "stop bleeding", "suture", "dress", "splint", "burn dressing", "morphine", "sulfa tablets", "plasma"};
enum {
    CCF_LODGED   = 1,
    CCF_INFECTED = 4,
    CCF_DEEP     = 16,
    CCF_ARTERY   = 1024,
    CCF_INBONE   = 8192
};

static qboolean CC_On(void)
{
    if (!g_cure) {
        g_cure = cgi.Cvar_Get("g_cure", "0", 0);
    }
    return g_cure->integer && cgs.gametype == GT_SINGLE_PLAYER;
}

void CG_Cure_PlayerShot(int bone, const float *entry, const float *exit, int bone2, const float *entry2,
                        const float *exit2, int exited, int inBone, int calibre, int location, int organs)
{
    ccTrack_t *t;

    if (!CC_On()) {
        return;
    }
    if (ccNumTracks == CC_MAX_TRACKS) {
        memmove(&ccTracks[0], &ccTracks[1], sizeof(ccTrack_t) * (CC_MAX_TRACKS - 1));
        ccNumTracks--;
    }
    t = &ccTracks[ccNumTracks++];
    memset(t, 0, sizeof(*t));
    t->time  = cg.time;
    t->bone  = bone;
    t->bone2 = bone2;
    VectorCopy(entry, t->entry);
    VectorCopy(exit, t->exit);
    if (bone2 >= 0) {
        VectorCopy(entry2, t->entry2);
        VectorCopy(exit2, t->exit2);
    }
    t->exited   = exited;
    t->inBone   = inBone;
    t->calibre  = calibre & 7;
    t->location = location;
    t->organs   = organs;
    // the server's wound is told what the round did: stayed in or went through, a bone in its way, what it
    // tore (fgame g_cure.cpp)
    cgi.SendClientCommand(va("curehit %d %d %d %d %d", location, exited ? 0 : 1, inBone, organs, t->calibre));
}

void CG_Cure_Init(void)
{
    g_cure = cgi.Cvar_Get("g_cure", "0", 0);
    ccOpen = qfalse;
    memset(&cc, 0, sizeof(cc));
    cc.busyWound = -2;
    cc.patient   = -1;
}

void CG_Cure_Healed(int entityNum)
{
    CG_BrutalGore_Heal(entityNum);
}

qboolean CG_Cure_Open(void)
{
    return ccOpen;
}

void CG_Cure_f(void)
{
    if (!CC_On()) {
        ccOpen = qfalse;
        cgi.Printf("The advanced medical system is off: tick it in the launcher's options or in Options > Mod Features (or: g_cure 1).\n");
        return;
    }
    if (!ccOpen && (CG_XRay_Active() || !cg.snap)) {
        return;
    }
    ccOpen = !ccOpen;
    if (ccOpen) {
        cgi.SendClientCommand("cure"); // (tell me now)
    }
}

// the server's word: "curestate <count> <supplies...> <busy wound> <busy step> <busy left> <morphine> <pain> <bled> <n> (<part> <type> <flags> <bleed> <needs> <heal>)..."
void CG_Cure_State(void)
{
    int a = 1, n, count = atoi(cgi.Argv(a++));

    for (int i = 0; i < count; i++) {
        int v = atoi(cgi.Argv(a++));
        if (i < CC_SUPPLIES) {
            cc.supplies[i] = v;
        }
    }
    cc.busyWound = atoi(cgi.Argv(a++));
    cc.busyStep  = atoi(cgi.Argv(a++));
    cc.busyLeft  = atof(cgi.Argv(a++));
    cc.busyAt    = cg.time;
    cc.morphine  = atoi(cgi.Argv(a++));
    cc.pain      = atoi(cgi.Argv(a++));
    cc.bled      = atoi(cgi.Argv(a++));
    n            = atoi(cgi.Argv(a++));
    cc.numWounds = 0;
    for (int i = 0; i < n && i < CC_MAX_WOUNDS && a + 6 < cgi.Argc(); i++) {
        ccWound_t *w = &cc.w[cc.numWounds++];
        w->part  = atoi(cgi.Argv(a++));
        w->type  = atoi(cgi.Argv(a++));
        w->flags = atoi(cgi.Argv(a++));
        w->bleed = atoi(cgi.Argv(a++));
        w->needs = atoi(cgi.Argv(a++));
        w->heal  = atoi(cgi.Argv(a++));
        w->organs = atoi(cgi.Argv(a++));
    }
    // a step begun: its hands (the server says how long is left; from that, when it began)
    if (cc.busyWound != -2 && cc.busyStep > 0 && cc.busyStep < 12 && !ccAnim.test) {
        if (ccAnim.step != cc.busyStep || ccAnim.wound != cc.busyWound || cg.time - ccAnim.start > (int)(ccAnim.secs * 1000) + 500) {
            float secs = ccStepSecs[cc.busyStep];
            if (cc.busyStep == 1 && cc.busyWound >= 0 && cc.busyWound < cc.numWounds && (cc.w[cc.busyWound].flags & CCF_INBONE)) {
                secs *= 2; // (out of the bone: twice as long)
            }
            ccAnim.step  = cc.busyStep;
            ccAnim.wound = cc.busyWound;
            ccAnim.part  = cc.busyWound >= 0 && cc.busyWound < cc.numWounds ? cc.w[cc.busyWound].part : 2;
            ccAnim.secs  = secs;
            ccAnim.start = cg.time - (int)(Q_max(0.0f, secs - cc.busyLeft) * 1000);
            ccAnim.seed  = cc.busyWound * 31 + cc.busyStep * 7 + cc.patient;
        }
    } else if (!ccAnim.test) {
        ccAnim.step = 0;
    }
    cc.patient   = a + 2 < cgi.Argc() ? atoi(cgi.Argv(a)) : -1;
    if (ccAnim.test && ccAnim.patient > 0) {
        cc.patient = ccAnim.patient;
    }
    cc.life      = a + 2 < cgi.Argc() ? atoi(cgi.Argv(a + 1)) : -1;
    cc.conscious = a + 2 < cgi.Argc() ? atoi(cgi.Argv(a + 2)) : 0;
    if (ccSel >= cc.numWounds) {
        ccSel = cc.numWounds ? cc.numWounds - 1 : 0;
    }
    cc.known = cg.time;
}

qboolean CG_Cure_Key(int key, qboolean down)
{
    int step = 0;

    if (!ccOpen) {
        return qfalse;
    }
    if (!CC_On() || CG_XRay_Active()) {
        ccOpen = qfalse;
        return qfalse;
    }
    switch (key) {
    case K_UPARROW:
    case K_DOWNARROW:
    case K_LEFTARROW:
    case K_RIGHTARROW:
    case 'n':
    case 'N':
    case 'p':
    case 'P':
    case 'x':
    case 'X':
        break;
    default:
        if (key >= '0' && key <= '9') {
            break;
        }
        return qfalse; // (moving, shooting: the game's as ever)
    }
    if (!down) {
        return qtrue;
    }
    switch (key) {
    case K_UPARROW:
        ccSel = ccSel > 0 ? ccSel - 1 : 0;
        return qtrue;
    case K_DOWNARROW:
        ccSel = ccSel + 1 < cc.numWounds ? ccSel + 1 : ccSel;
        return qtrue;
    case K_LEFTARROW:
        ccYaw -= 30;
        return qtrue;
    case K_RIGHTARROW:
        ccYaw += 30;
        return qtrue;
    case 'n':
    case 'N':
        ccOpen = qfalse;
        return qtrue;
    case 'x':
    case 'X':
        ccXRay = !ccXRay;
        return qtrue;
    case 'p':
    case 'P':
        step = 11;
        break;
    case '0':
        step = 10;
        break;
    default:
        step = key - '0';
        break;
    }
    cgi.SendClientCommand(va("cure %d %d", ccSel, step));
    return qtrue;
}

/*
=================
CG_CureAnimTest_f

cureanimtest <step 1-11> <part 0-7> [t 0-1] [entity]: the medical menu open on that man (or the nearest one
down, or anyone in sight), showing that step's hands on its own, looped (or held at t). No argument: off.
=================
*/
void CG_CureAnimTest_f(void)
{
    if (cgi.Argc() < 3) {
        ccAnim.test = 0;
        ccAnim.step = 0;
        ccOpen      = qfalse;
        return;
    }
    if (!Q_stricmp(cgi.Argv(1), "tour")) {
        ccAnim.tour     = 1;
        ccAnim.tourAt   = cg.time;
        ccAnim.tourShot = 0;
        ccAnim.test     = 1;
        ccAnim.seed     = 5;
        cc.patient = ccAnim.patient = atoi(cgi.Argv(2));
        ccOpen          = qtrue;
        return;
    }
    ccAnim.step  = atoi(cgi.Argv(1));
    ccAnim.part  = atoi(cgi.Argv(2));
    ccAnim.testT = cgi.Argc() > 3 ? atof(cgi.Argv(3)) : -1;
    ccAnim.secs  = ccAnim.step > 0 && ccAnim.step < 12 ? ccStepSecs[ccAnim.step] : 2;
    ccAnim.start = cg.time;
    ccAnim.seed  = 5;
    ccAnim.test  = 1;
    if (cgi.Argc() > 4) {
        cc.patient = ccAnim.patient = atoi(cgi.Argv(4));
    }
    ccOpen = qtrue;
}

static void CC_Box(float x, float y, float w, float h, const float *c)
{
    cgi.R_SetColor(c);
    cgi.R_DrawBox(x, y, w, h);
}

// where on him each part is, as he stands (units, his own axes: forward, left, up)
static const float ccSpot[8][3] = {
    {3, 0, 66}, {2, 0, 58}, {4, 0, 49}, {4, 0, 37}, {0, 13, 44}, {0, -13, 44}, {1, 5, 18}, {1, -5, 18},
};

// near a man who is down, with the menu closed: a line saying so
void CG_Cure_Hint(void)
{
    if (ccOpen || !CC_On() || !cg.snap || cc.patient <= 0 || cc.life < 0 || cg.time - cc.known > 2500 || CG_XRay_Active()) {
        return;
    }
    float  k = cgs.glconfig.vidHeight / 720.0f, c[4] = {1, 0.85f, 0.4f, 0.95f};
    vec2_t sc;
    const char *says = va("Man down, %s: N to treat him (about %d s left)", cc.conscious ? "awake" : "out cold", cc.life);
    k     = k < 1 ? 1 : k;
    sc[0] = sc[1] = k;
    cgi.R_SetColor(c);
    cgi.R_DrawString(cgs.media.objectiveFont, says,
                     (cgs.glconfig.vidWidth / k - cgi.UI_FontStringWidth(cgs.media.objectiveFont, says, -1)) * 0.5f,
                     cgs.glconfig.vidHeight / k * 0.62f, -1, sc);
    cgi.R_SetColor(NULL);
}

qboolean CG_Cure_Draw2D(void)
{
    BgPerfTimer perf(BG_PERF_MEDICAL);
    float       k, W, H, fx, fy, fw, fh, x, y, lh;
    vec2_t      sc;
    char        line[256];
    refEntity_t body;
    refdef_t    rd;
    vec3_t      fwd = {-1, 0, 0}, left = {0, -1, 0}, up = {0, 0, 1}, cam;
    const float back[4] = {0, 0, 0, 0.72f}, frame[4] = {0.15f, 0.15f, 0.12f, 0.9f};
    float       fovY = 34;
    int         i, kn;
    qboolean    figure = qfalse;

    if (!ccOpen) {
        return qfalse;
    }
    if (!CC_On() || CG_XRay_Active() || !cg.snap) {
        ccOpen = qfalse;
        return qfalse;
    }
    W = cgs.glconfig.vidWidth;
    H = cgs.glconfig.vidHeight;
    k = H / 720.0f;
    if (k < 1) {
        k = 1;
    }
    sc[0] = sc[1] = k;
    lh    = 17;

    // his body, in a window of its own, the wounds on it (drawn in its scene: the 2D can't come
    // after a 3D scene in the 2D phase, it isn't seen)
    fw = 330 * k;
    fh = 470 * k;
    fx = 30 * k;
    fy = 140 * k;
    CC_Box(fx - 4 * k, fy - 4 * k, fw + 8 * k, fh + 8 * k, frame);
    CC_Box(fx, fy, fw, fh, back);
    VectorSet(cam, 150, 0, 36);
    // the step under way: how far through it, how close the view has come in on it
    float animT = -1, zoom = 0;
    if (ccAnim.tour) {
        // (each picture held 2.5 s, taken 1.5 s in)
        int k = (cg.time - ccAnim.tourAt) / 2500;
        if (k >= (int)ARRAY_LEN(ccTour)) {
            ccAnim.tour = ccAnim.test = ccAnim.step = 0;
            ccOpen = qfalse;
            return qfalse;
        }
        ccAnim.step  = ccTour[k].step;
        ccAnim.part  = ccTour[k].part;
        ccAnim.testT = ccTour[k].t;
        ccAnim.secs  = ccStepSecs[ccAnim.step];
        if (ccAnim.tourShot <= k && cg.time - ccAnim.tourAt - k * 2500 > 1500) {
            ccAnim.tourShot = k + 1;
            cgi.SendConsoleCommand(va("screenshotJPEG ca_%02d_s%02d_p%d_t%02d\n", k, ccAnim.step, ccAnim.part, (int)(ccAnim.testT * 100)));
        }
    }
    // (cg_cureAnim 0: no treatment animations, the menu's figure as it was)
    static cvar_t *cureAnim = cgi.Cvar_Get("cg_cureAnim", "1", CVAR_ARCHIVE);
    if (ccAnim.step > 0 && (ccAnim.test || cureAnim->integer)) {
        float sec = (cg.time - ccAnim.start) * 0.001f;
        if (ccAnim.test && ccAnim.testT >= 0) {
            sec = ccAnim.testT * ccAnim.secs;
        } else if (ccAnim.test) {
            sec = fmodf(sec, ccAnim.secs + 1.0f) - 0.5f; // (looped, a breath at each end)
            sec = Q_max(0.0f, Q_min(sec, ccAnim.secs));
        }
        if (sec <= ccAnim.secs + 0.05f) {
            animT = sec / ccAnim.secs;
            zoom  = Q_min(1.0f, Q_min(sec / 0.35f, (ccAnim.secs - sec) / 0.3f + 0.15f));
            zoom  = ccAnim.test && ccAnim.testT >= 0 ? 1.0f : Q_max(0.0f, zoom);
        }
    }
    if (cc.patient > 0 && CG_BrutalGore_Figure(cc.patient, &body)) {
        // him, standing as the menu shows a man (he lies as he fell out there): his model in its first pose,
        // his wounds marked on it
        int idle = -1;
        static const char *stands[] = {"idle", "stand_alert", "rifle_stand_alert", "stand_idle"};
        for (int s = 0; s < 4 && idle < 0; s++) {
            idle = cgi.Anim_NumForName(body.tiki, stands[s]);
        }
        memset(body.frameInfo, 0, sizeof(body.frameInfo));
        body.frameInfo[0].index  = idle >= 0 ? idle : 0;
        body.frameInfo[0].weight = 1;
        body.frameInfo[0].time   = 0;
        body.actionWeight        = 0;
        body.bone_tag            = NULL;
        body.bone_quat           = NULL;
        body.goreBones           = NULL;
        body.goreDraw            = NULL;
        body.goreMode            = 0; // (GORE_DRAW_NONE)
        body.renderfx &= ~(RF_FIRST_PERSON | RF_THIRD_PERSON | RF_DEPTHHACK);
        body.entityNumber = ENTITYNUM_NONE;
        body.scale        = body.scale > 0 ? body.scale : 1;
        ccXRay            = qfalse; // (his own body seen through: the kill cam's, not here yet)
        vec3_t           yaw = {0, ccYaw, 0};
        static qhandle_t marker;

        if (!marker) {
            marker = cgi.R_RegisterShader("brutalgore/marker");
        }
        AnglesToAxis(yaw, body.axis);
        VectorClear(body.origin);
        VectorClear(body.oldorigin);
        body.renderfx |= RF_FULLBRIGHT;
        memset(&rd, 0, sizeof(rd));
        rd.x       = (int)fx;
        rd.y       = (int)fy;
        rd.width   = (int)fw;
        rd.height  = (int)fh;
        rd.fov_y   = fovY;
        rd.fov_x   = RAD2DEG(2.0f * atanf(tanf(DEG2RAD(fovY * 0.5f)) * fw / fh));
        rd.time    = cg.time;
        rd.rdflags = RDF_NOWORLDMODEL | RDF_NOFLARES;
        rd.farplaneColorOverride[0] = rd.farplaneColorOverride[1] = rd.farplaneColorOverride[2] = -1;
        VectorCopy(cam, rd.vieworg);
        VectorCopy(fwd, rd.viewaxis[0]);
        VectorCopy(left, rd.viewaxis[1]);
        VectorCopy(up, rd.viewaxis[2]);
        cgi.R_ClearScene();
        cgi.R_AddRefEntityToScene(&body, ENTITYNUM_NONE);
        qboolean got[8];
        vec3_t   spot[8];
        CG_PlayerBody_FigureSpots(&body, spot, got);
        if (animT >= 0) {
            // the medic's hands at it, the view in close (cg_cureanim.cpp)
            vec3_t org, ax[3];
            CG_CureAnim_Add(&body, ccAnim.part, ccAnim.step, animT, ccAnim.secs, cam, ccAnim.seed);
            if (CG_CureAnim_View(&body, ccAnim.part, ccAnim.step, cam, zoom, org, ax)) {
                VectorCopy(org, rd.vieworg);
                AxisCopy(ax, rd.viewaxis);
            }
        }
        for (i = 0; i < cc.numWounds && zoom < 0.05f; i++) {
            const ccWound_t *w  = &cc.w[i];
            const float     *at = ccSpot[w->part < 8 && w->part >= 0 ? w->part : 2];
            float            sy = DEG2RAD(ccYaw), cs = cosf(sy), sn = sinf(sy);
            refEntity_t      m;

            memset(&m, 0, sizeof(m));
            m.reType = RT_SPRITE;
            int              part = w->part < 8 && w->part >= 0 ? w->part : 2;
            if (got[part]) {
                VectorCopy(spot[part], m.origin);
            } else {
                m.origin[0] = at[0] * cs - at[1] * sn;
                m.origin[1] = at[0] * sn + at[1] * cs;
                m.origin[2] = at[2];
            }
            m.origin[0] += 10; // (towards the eye: in front of him)
            m.origin[2] += (i % 3) * 1.5f; // (two on one part side by side)
            VectorCopy(m.origin, m.oldorigin);
            m.radius       = i == ccSel ? 3.2f : 2.2f;
            m.customShader = marker;
            m.renderfx     = RF_DEPTHHACK | RF_FULLBRIGHT;
            m.scale        = 1;
            AxisClear(m.axis);
            if (w->heal >= 0) {
                m.shaderRGBA[0] = 90, m.shaderRGBA[1] = 230, m.shaderRGBA[2] = 90; // healing
            } else if (w->bleed >= 35) {
                m.shaderRGBA[0] = 255, m.shaderRGBA[1] = 25, m.shaderRGBA[2] = 25;
            } else if (w->bleed > 0) {
                m.shaderRGBA[0] = 255, m.shaderRGBA[1] = 130, m.shaderRGBA[2] = 25;
            } else {
                m.shaderRGBA[0] = 255, m.shaderRGBA[1] = 230, m.shaderRGBA[2] = 80;
            }
            m.shaderRGBA[3] = 255;
            cgi.R_AddRefEntityToScene(&m, ENTITYNUM_NONE);
        }
        // the rounds' ways through him, seen through his skin (X)
        if (ccXRay) {
            static qhandle_t glass;
            if (!glass) {
                glass = cgi.R_RegisterShader("brutalgore/xray");
            }
            cgi.R_ClearScene();
            {
                // his bones and organs, as the kill cam shows a man's; with no wound yet, his body as glass
                refEntity_t x = body;
                if (!CG_BrutalGore_PlayerXRay(&x, cam)) {
                    body.customShader = glass;
                    cgi.R_AddRefEntityToScene(&body, ENTITYNUM_NONE);
                }
            }
            // (the marks again, the scene having been cleared)
            for (i = 0; i < cc.numWounds; i++) {
                const ccWound_t *w    = &cc.w[i];
                int              part = w->part < 8 && w->part >= 0 ? w->part : 2;
                refEntity_t      m;
                if (!got[part]) {
                    continue;
                }
                memset(&m, 0, sizeof(m));
                m.reType = RT_SPRITE;
                VectorCopy(spot[part], m.origin);
                m.origin[0] += 10;
                m.origin[2] += (i % 3) * 1.5f;
                VectorCopy(m.origin, m.oldorigin);
                m.radius       = i == ccSel ? 2.2f : 1.4f;
                m.customShader = marker;
                m.renderfx     = RF_DEPTHHACK | RF_FULLBRIGHT;
                m.scale        = 1;
                AxisClear(m.axis);
                m.shaderRGBA[0] = 255, m.shaderRGBA[1] = 255, m.shaderRGBA[2] = 255, m.shaderRGBA[3] = 120;
                cgi.R_AddRefEntityToScene(&m, ENTITYNUM_NONE);
            }
            for (int t = 0; t < ccNumTracks; t++) {
                const ccTrack_t *tr = &ccTracks[t];
                for (int seg = 0; seg < 2; seg++) {
                    vec3_t a, b, d;
                    int    bn = seg ? tr->bone2 : tr->bone;
                    float  len;
                    if (bn < 0 || !CG_BrutalGore_PlayerPoint(bn, seg ? tr->entry2 : tr->entry, body.origin, body.axis, a)
                        || !CG_BrutalGore_PlayerPoint(bn, seg ? tr->exit2 : tr->exit, body.origin, body.axis, b)) {
                        continue;
                    }
                    VectorSubtract(b, a, d);
                    len = VectorLength(d);
                    for (float u = 0; u <= len; u += 1.2f) {
                        refEntity_t m;
                        memset(&m, 0, sizeof(m));
                        m.reType = RT_SPRITE;
                        VectorMA(a, len > 0 ? u / len : 0, d, m.origin);
                        VectorCopy(m.origin, m.oldorigin);
                        m.radius       = tr->calibre == 1 ? 0.45f : 0.7f;
                        m.customShader = marker;
                        m.renderfx     = RF_DEPTHHACK | RF_FULLBRIGHT;
                        m.scale        = 1;
                        AxisClear(m.axis);
                        // pistol and SMG yellow, rifle red, shotgun orange, mounted gun purple
                        m.shaderRGBA[0] = tr->calibre == 4 ? 170 : 255;
                        m.shaderRGBA[1] = tr->calibre == 1 ? 220 : tr->calibre == 3 ? 140 : 40;
                        m.shaderRGBA[2] = tr->calibre == 4 ? 255 : 40;
                        m.shaderRGBA[3] = 255;
                        cgi.R_AddRefEntityToScene(&m, ENTITYNUM_NONE);
                    }
                    if (seg == (tr->bone2 >= 0 ? 1 : 0)) {
                        // where it ended: the round itself, grey, if it stayed in (bigger, lodged in bone)
                        refEntity_t m;
                        memset(&m, 0, sizeof(m));
                        m.reType = RT_SPRITE;
                        VectorCopy(b, m.origin);
                        VectorCopy(m.origin, m.oldorigin);
                        m.radius       = tr->exited ? 0.6f : tr->inBone ? 1.6f : 1.2f;
                        m.customShader = marker;
                        m.renderfx     = RF_DEPTHHACK | RF_FULLBRIGHT;
                        m.scale        = 1;
                        AxisClear(m.axis);
                        if (tr->exited) {
                            m.shaderRGBA[0] = 120, m.shaderRGBA[1] = 0, m.shaderRGBA[2] = 0;
                        } else {
                            m.shaderRGBA[0] = 190, m.shaderRGBA[1] = 190, m.shaderRGBA[2] = 200;
                        }
                        m.shaderRGBA[3] = 255;
                        cgi.R_AddRefEntityToScene(&m, ENTITYNUM_NONE);
                    }
                }
            }
        }
        figure = qtrue;
    } else {
        float c[4] = {0.8f, 0.8f, 0.8f, 1};
        cgi.R_SetColor(c);
        cgi.R_DrawString(cgs.media.objectiveFont, cc.patient > 0 ? "(he isn't in sight)" : "Nobody near you is down.", fx / k + 10, fy / k + 10, -1, sc);
        cgi.R_DrawString(cgs.media.objectiveFont, cc.patient > 0 ? "" : "Get to a man who is down and press N.", fx / k + 10, fy / k + 30, -1, sc);
    }

    // the wounds, the selected one's steps
    x = 380;
    y = 140;
    CC_Box((x - 10) * k, (y - 10) * k, (W / k - x - 20) * k, 470 * k + 8 * k, back);
    {
        float c[4] = {1, 0.85f, 0.4f, 1};
        cgi.R_SetColor(c);
        if (cc.patient > 0) {
            Com_sprintf(line, sizeof(line), "MEDIC  -  he is %s%s   pain %d%s   (the game goes on: you can still be shot)",
                        cc.conscious ? "awake" : "out cold", cc.life >= 0 ? va(", about %d s left", cc.life) : "", cc.pain,
                        cc.morphine > 0 ? va(", morphine %d s", cc.morphine) : "");
        } else {
            Com_sprintf(line, sizeof(line), "MEDIC  -  nobody near you is down");
        }
        cgi.R_DrawString(cgs.media.objectiveFont, line, x, y, -1, sc);
    }
    y += lh * 1.5f;
    if (!cc.numWounds) {
        float c[4] = {0.8f, 0.8f, 0.8f, 1};
        cgi.R_SetColor(c);
        cgi.R_DrawString(cgs.media.objectiveFont, cc.patient > 0 ? "No wounds." : "", x, y, -1, sc);
        y += lh;
    }
    for (i = 0; i < cc.numWounds; i++) {
        const ccWound_t *w = &cc.w[i];
        float            c[4] = {0.92f, 0.92f, 0.92f, 1};

        if (i == ccSel) {
            const float hl[4] = {0.35f, 0.3f, 0.1f, 0.7f};
            CC_Box((x - 4) * k, (y - 1) * k, (W / k - x - 30) * k, lh * k, hl);
        }
        char torn[96] = "";
        for (int o = 0; o < 13; o++) {
            if (w->organs & (1 << o)) {
                Q_strcat(torn, sizeof(torn), va("%s%s", torn[0] ? ", " : ", through the ", ccOrgans[o]));
            }
        }
        Com_sprintf(line, sizeof(line), "%d  %s, %s%s%s%s%s%s", i + 1, ccParts[w->part >= 0 && w->part < 8 ? w->part : 2],
                    ccTypes[w->type >= 0 && w->type < 4 ? w->type : 0],
                    w->flags & CCF_LODGED ? (w->flags & CCF_INBONE ? ", still in, in the bone" : ", still in") : "", torn,
                    w->flags & CCF_ARTERY ? ", artery" : "", w->flags & CCF_INFECTED ? ", infected" : "",
                    w->heal >= 0 ? va(", healing (%d s)", w->heal) : w->bleed ? va(", bleeding %.2f/s", w->bleed * 0.01f) : "");
        cgi.R_SetColor(c);
        cgi.R_DrawString(cgs.media.objectiveFont, line, x, y, -1, sc);
        y += lh;
    }
    if (ccSel < cc.numWounds) {
        const ccWound_t *w = &cc.w[ccSel];
        char             need[256] = "";
        float            c[4]      = {1, 0.85f, 0.4f, 1};
        for (int s = 1; s <= 8; s++) {
            if (w->needs & (1 << s)) {
                Q_strcat(need, sizeof(need), va("%s%d %s", need[0] ? "   " : "", s, ccSteps[s]));
            }
        }
        y += lh * 0.5f;
        cgi.R_SetColor(c);
        cgi.R_DrawString(cgs.media.objectiveFont, va("Wound %d needs:  %s", ccSel + 1, need[0] ? need : "nothing, it's healing"), x, y, -1, sc);
        y += lh;
    }
    if (cc.busyWound != -2 && cc.busyStep > 0) {
        float left = cc.busyLeft - (cg.time - cc.busyAt) * 0.001f;
        float c[4] = {0.5f, 1, 0.5f, 1};
        cgi.R_SetColor(c);
        cgi.R_DrawString(cgs.media.objectiveFont,
                         va("Working: %s%s  (%.1f s)", ccSteps[cc.busyStep < 12 ? cc.busyStep : 0],
                            cc.busyWound >= 0 ? va(" on wound %d", cc.busyWound + 1) : "", left > 0 ? left : 0.0f),
                         x, y, -1, sc);
        y += lh;
    }

    // what he carries
    y += lh * 0.6f;
    {
        float c[4] = {1, 0.85f, 0.4f, 1};
        cgi.R_SetColor(c);
        cgi.R_DrawString(cgs.media.objectiveFont, "Aidman's kit (US Army, 1944):", x, y, -1, sc);
        y += lh;
    }
    for (i = 0, kn = 0; i < CC_SUPPLIES; i++) {
        float c[4] = {0.85f, 0.85f, 0.85f, 1};
        float col  = (kn % 2) ? 300 : 0;
        if (!ccSupplyNames[i]) {
            continue;
        }
        if (!cc.supplies[i]) {
            c[0] = c[1] = c[2] = 0.45f;
        }
        cgi.R_SetColor(c);
        cgi.R_DrawString(cgs.media.objectiveFont, va("%d  %s", cc.supplies[i], ccSupplyNames[i]), x + col, y, -1, sc);
        if (kn++ % 2) {
            y += lh;
        }
    }
    if (kn % 2) {
        y += lh;
    }
    {
        float c[4] = {0.6f, 0.6f, 0.6f, 1};
        cgi.R_SetColor(c);
        cgi.R_DrawString(cgs.media.objectiveFont, "always with you: forceps and bandage scissors", x, y, -1, sc);
        y += lh * 1.4f;
        c[0] = c[1] = c[2] = 0.8f;
        cgi.R_SetColor(c);
        cgi.R_DrawString(cgs.media.objectiveFont, "Up/Down: wound   1-8: treat it   9: morphine   0: sulfa tablets   P: plasma", x, y, -1, sc);
        y += lh;
        cgi.R_DrawString(cgs.media.objectiveFont, "Left/Right: turn him   N: close   Treat every wound and he gets up, all of them gone", x, y, -1, sc);
    }
    if (figure) {
        cgi.R_SetColor(NULL);
        cgi.R_RenderScene(&rd); // (last: nothing 2D after it)
        return qtrue;
    }
    cgi.R_SetColor(NULL);
    return qtrue;
}
