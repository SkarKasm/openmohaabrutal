/*
vr_stub.c -- a pretend headset for cloud tests (never shipped).

Builds the client with USE_OPENXR but no runtime, so a desktop run goes through
every VR code path the Quest takes: the usercmd built from the head and sticks,
room scale steps, the head offset the game traces from, the hands the view
model hangs off and the camera the renderer composes from the eye pose.

The head stands still at the tracking origin with a small sway, as someone
standing in the room does. vr_stubSway (engine units) and vr_stubStep (units a
frame forward, to imitate walking in the room) tune it. Only eye 0 is drawn,
into the window, so frames can still be captured.
*/
#include "vr_common.h"
#include "../qcommon/qcommon.h"
#include "../client/client.h"

static struct {
	qboolean  enabled, frameStarted;
	float     baseYaw;
	vrEyeView_t eye;
	vec3_t    lastOrigin;
	qboolean  lastValid;
	cvar_t   *offX, *offZ, *frameMs;
	qboolean  recentred;
	cvar_t   *sway, *step, *off, *pitch, *handFwd, *handDown, *handOut;
	int       t0;
} st;

static void VRS_Pose(void)
{
	const float t = (Sys_Milliseconds() - st.t0) * 0.001f;
	const float s = st.sway ? st.sway->value : 1.0f;

	VectorSet(st.eye.origin, s * sinf(t * 0.7f), s * 0.6f * sinf(t * 1.1f + 1.0f), s * 0.3f * sinf(t * 0.9f));
	// where the head is from an origin taken at app start (vr_stubX forward, vr_stubZ up, in
	// engine units): what a real headset gives when the player stood up or moved after launch;
	// a recentre takes it away, as VR_Recenter does on the Quest
	if (!st.recentred) {
		st.eye.origin[0] += st.offX ? st.offX->value : 0.0f;
		st.eye.origin[2] += st.offZ ? st.offZ->value : 0.0f;
	}
	if (st.step && st.step->value) {
		st.eye.origin[0] += st.step->value * (Sys_Milliseconds() - st.t0) / 16.0f;
	}
	{
		// looking down by vr_stubPitch degrees
		const float p = DEG2RAD(st.pitch ? st.pitch->value : 0.0f);
		VectorSet(st.eye.axis[0], cosf(p), 0, -sinf(p));
		VectorSet(st.eye.axis[1], 0, 1, 0);
		VectorSet(st.eye.axis[2], sinf(p), 0, cosf(p));
	}
	st.eye.tanLeft = -1.0f; st.eye.tanRight = 1.0f;
	st.eye.tanUp = 0.5625f; st.eye.tanDown = -0.5625f;
}

qboolean VR_Init(void)
{
	st.off = Cvar_Get("vr_stubOff", "0", CVAR_INIT);
	st.sway = Cvar_Get("vr_stubSway", "1", 0);
	st.step = Cvar_Get("vr_stubStep", "0", 0);
	st.pitch = Cvar_Get("vr_stubPitch", "0", 0);
	st.offX = Cvar_Get("vr_stubX", "0", 0);
	st.offZ = Cvar_Get("vr_stubZ", "0", 0);
	st.frameMs = Cvar_Get("vr_stubFrameMs", "0", 0); // pace frames like the headset's (14 for 72 Hz)
	st.handFwd = Cvar_Get("vr_stubHandFwd", "18", 0);
	st.handDown = Cvar_Get("vr_stubHandDown", "22", 0);
	st.handOut = Cvar_Get("vr_stubHandOut", "8", 0);
	st.enabled = st.off->integer ? qfalse : qtrue;
	st.t0 = Sys_Milliseconds();
	Com_Printf("VR stub: %s\n", st.enabled ? "pretend headset on" : "off");
	return st.enabled;
}
void     VR_Shutdown(void) { st.enabled = qfalse; }
qboolean VR_Enabled(void) { return st.enabled; }
void     VR_CreateSession(void) {}
void     VR_DestroySession(void) {}
void     VR_GetRenderResolution(int *w, int *h) { *w = 0; *h = 0; }
qboolean VR_BeginFrame(void)
{
	static int last;
	if (st.frameMs && st.frameMs->integer > 0) {
		int now = Sys_Milliseconds();
		if (last && now - last < st.frameMs->integer) Sys_Sleep(st.frameMs->integer - (now - last));
		last = Sys_Milliseconds();
	}
	VRS_Pose(); st.frameStarted = qtrue; return qtrue;
}
qboolean VR_PrepareEye(int eye)
{
	if (eye != 0) return qfalse;
	if (re.SetDefaultFramebuffer) re.SetDefaultFramebuffer(0);
	if (re.SetVRView) re.SetVRView(st.eye.origin, st.eye.axis, st.eye.tanLeft, st.eye.tanRight, st.eye.tanUp, st.eye.tanDown, st.baseYaw, 0);
	return qtrue;
}
void     VR_FinishEye(int eye) { if (re.SetVRView) re.SetVRView(NULL, NULL, 0, 0, 0, 0, 0, 0); }
qboolean VR_UseScreenLayer(void) { return clc.state != CA_ACTIVE || (Key_GetCatcher() & KEYCATCH_UI) ? qtrue : qfalse; }
void     VR_PrepareScreenLayer(void) {}
void     VR_FinishScreenLayer(void) {}
qboolean VR_WristPanelEnabled(void) { return qfalse; }
qboolean VR_WristPanelVisible(void) { return qfalse; }
void     VR_PrepareWristPanel(void) {}
void     VR_FinishWristPanel(void) {}
void     VR_SubmitFrame(void) { st.frameStarted = qfalse; }
void     VR_GetEyeView(int eye, vrEyeView_t *view) { if (view) *view = st.eye; }
void     VR_UpdateInput(void) {}

qboolean VR_GetInput(vrInput_t *in)
{
	vec3_t d;
	if (!st.enabled) return qfalse;
	Com_Memset(in, 0, sizeof(*in));
	VRS_Pose();
	if (st.lastValid) VectorSubtract(st.eye.origin, st.lastOrigin, d); else VectorClear(d);
	VectorCopy(st.eye.origin, st.lastOrigin);
	st.lastValid = qtrue;
	in->valid = qtrue;
	in->stepForward = d[0];
	in->stepRight = -d[1];
	in->headPitch = st.pitch ? st.pitch->value : 0.0f;
	in->offhandTracked = qtrue;
	in->weaponTracked = qtrue;
	return qtrue;
}
qboolean VR_GetWeaponAim(vec3_t out) { if (!st.enabled) return qfalse; VectorClear(out); return qtrue; }
qboolean VR_GetHeadOffset(vec3_t out, float *baseYaw) { if (!st.enabled) return qfalse; VectorCopy(st.eye.origin, out); if (baseYaw) *baseYaw = st.baseYaw; return qtrue; }
void     VR_SetClimbing(qboolean c) {}
void     VR_SetArmed(qboolean a) {}
qboolean VR_GetThrow(vec3_t v, float *b) { return qfalse; }
qboolean VR_GetClimbPull(vec3_t out) { return qfalse; }
// vr_stubWheel N: the wheel held open on the first page of guns, the Nth lit (cloud tests)
qboolean VR_GetWheel(int *sel, const char **names, int maxNames, int *count, int *page, int *pages)
{
	static char  buf[8][64];
	const char  *p = Cvar_VariableString("g_vrCarried");
	int          n = 0, want = Cvar_VariableIntegerValue("vr_stubWheel");

	if (!want) {
		return qfalse;
	}
	while (*p && n < 8 && n < maxNames) {
		int k = 0;
		const qboolean gun = *p == 'g';
		for (p++; *p && *p != '|'; p++) {
			if (k < 63) {
				buf[n][k++] = *p;
			}
		}
		buf[n][k] = 0;
		if (*p) {
			p++;
		}
		if (gun && k) {
			names[n] = buf[n];
			n++;
		}
	}
	*sel   = want - 1 < n ? want - 1 : -1;
	*count = n;
	if (page) {
		*page = 0;
	}
	if (pages) {
		*pages = 2;
	}
	return n > 0;
}
void VR_Haptic(int hand, float amplitude, int ms) {}
qboolean VR_ReloadHands(int mode, vrHands_t *hands) { return qfalse; }
static qboolean VRS_Hand(int hand, vec3_t off, vec3_t ang, float *baseYaw)
{
	if (!st.enabled) return qfalse;
	// In front of the chest, a forearm out: right hand on the right, left on the left
	VectorSet(off, st.eye.origin[0] + st.handFwd->value, st.eye.origin[1] + (hand ? -1.0f : 1.0f) * st.handOut->value, st.eye.origin[2] - st.handDown->value);
	VectorSet(ang, 10.0f, 0.0f, 0.0f);
	if (baseYaw) *baseYaw = st.baseYaw;
	return qtrue;
}
qboolean VR_GetWeaponPose(vec3_t o, vec3_t a, float *b) { return VRS_Hand(1, o, a, b); }
qboolean VR_GetHandPose(int hand, vec3_t o, vec3_t a, float *b) { return VRS_Hand(hand, o, a, b); }
void     VR_SetBaseYaw(float yaw) { st.baseYaw = yaw; }
void     VR_TraceRenderTimes(int a, int b) {}
void     VR_TraceSceneTimes(int a, int b) {}
void     VR_TraceViewTimes(int a, int b) {}
void     VR_TraceHudTimes(int a) {}
void     VR_TraceEvent(int which) {}
void     VR_TraceState(int a, int b, int c) {}
void     VR_TraceHudParts(int a, int b, int c, int d, int e) {}
void     VR_Recenter(const char *why)
{
	cvar_t *keep = Cvar_Get("vr_stubNoRecentre", "0", 0);
	Com_Printf("VR stub: recentre (%s)%s\n", why, keep->integer ? " ignored" : "");
	if (!keep->integer) { st.recentred = qtrue; st.lastValid = qfalse; }
}

/*
==================
VR_SetMuzzle / VR_GetMuzzle

Where the gun the player holds has its muzzle this frame, in the world, and the way its barrel
points: the cgame puts it here from the gun as it is drawn in the hand, and the game fires from it,
so a round leaves the barrel the player sees and goes where that barrel points (Brutally MoHAA).
Kept for 250 ms: a frame that drew no gun leaves the game to its own aim.
==================
*/
static struct {
	vec3_t org, dir;
	int    time;
	int    set;
} vrMuzzle;

void VR_SetMuzzle(const vec3_t org, const vec3_t dir)
{
	VectorCopy(org, vrMuzzle.org);
	VectorCopy(dir, vrMuzzle.dir);
	VectorNormalize(vrMuzzle.dir);
	vrMuzzle.time = Sys_Milliseconds();
	vrMuzzle.set  = 1;
}

qboolean VR_GetMuzzle(vec3_t org, vec3_t dir)
{
	if (!vrMuzzle.set || Sys_Milliseconds() - vrMuzzle.time > 250) {
		return qfalse;
	}
	VectorCopy(vrMuzzle.org, org);
	VectorCopy(vrMuzzle.dir, dir);
	return qtrue;
}
