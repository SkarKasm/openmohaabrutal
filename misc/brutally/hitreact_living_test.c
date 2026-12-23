// HitReact living-body check: the server timings of fgame/g_hitreact.cpp against HitReact.
// Build (Linux): gcc -O2 -ffp-contract=off -o hrtest hitreact_living_test.c <build>/libhitreact.a -lstdc++ -lm -lpthread
// Pass: each man comes to, and the server releases his AI 0 to 1.5 s later. Exit code: failures.
// The helpers below (skeleton, Build, Shoot) are from Brutally RealRTCW VR code/hitreact/test/hr_demo.c.

/*
===========================================================================

HitReact demo -- the library on its own, no game engine

Copyright (C) 2026 RealRTCW-VR contributors. GPL v3 or later (see hitreact.h).

===========================================================================
*/

// A floor, a wall, seven men standing in a row, and a script of what happens to each:
//
//   0 stunned    three chest shots: staggers, catches himself, comes to on his feet
//   1 gut shot   killed: doubled over, fights for his feet, gives out, writhes
//   2 chest shot killed: reels back, goes down
//   3 knockdown  knocked down, lies there, stood up by "the game" at 3.5 s, gets up as physics
//   4 headshot   killed: limp at once
//   5 blast      a grenade behind him: thrown, limp
//   6 leg shot   killed: hops on the shot leg, goes down
//
// It plays the part of a game: it owns the clock, says who is stunned or dead, moves its
// "game body" when HitReact says the body has staggered somewhere, and stands the knocked
// down man up. No trace callback: HitReact traces against the level it was given.
//
//   hr_demo [inches|metres|inches-yup|metres-zup] [timeline.txt] [frames.csv]
//
// HR_CATCHFALL=1 in the environment: the men catch their falls (HR_SetCatchFall).
// HR_DEMO_BACK=1: every shot comes from in front of them, so they go over backwards.
//
// inches: Z up, 1 unit an inch (Quake-engine games). metres: Y up, 1 unit a metre (Renegade,
// Unity, most physics engines); the same scene, converted on the way in and out. The two runs
// should tell the same story. frames.csv gets every point of every man each frame, in inches
// Z up whichever space the run used, for tools/hr_render.py.

#include <stdio.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "../../code/hitreact/hitreact.h"

#define NUM_MEN         4
#define FRAME_MS        16
#define STEP_MS         8           // realWeights: two 8 ms physics steps a frame
#define END_MS          12000
#define SPACING         150.0f      // inches between men (room to stagger)
#define KILL_PUSH       110.0f      // a dying man falls away from his killer this fast (inches/s)

static float hostScale = 1;         // host units per inch
static float shotDir = 1;           // +1 shots from behind the row (-X), -1 from in front
static int hostYUp;

// the scene is written in inches, Z up; these put it into the host's space and back
// (in and out may be the same)
static void ToHost( const float in[3], float out[3] ) {
	float x = in[0], y = in[1], z = in[2];

	if ( hostYUp ) {
		out[0] = x * hostScale;
		out[1] = z * hostScale;
		out[2] = -y * hostScale;
	} else {
		out[0] = x * hostScale;
		out[1] = y * hostScale;
		out[2] = z * hostScale;
	}
}

static void FromHost( const float in[3], float out[3] ) {
	float x = in[0], y = in[1], z = in[2];

	if ( hostYUp ) {
		out[0] = x / hostScale;
		out[1] = -z / hostScale;
		out[2] = y / hostScale;
	} else {
		out[0] = x / hostScale;
		out[1] = y / hostScale;
		out[2] = z / hostScale;
	}
}

typedef struct {
	const char  *name;
	float       home[3];            // where he stands (inches)
	hrBody_t    body;
	int         built;              // a HitReact body (else he's "animated", standing)
	int         dead;
	int         stunUntil;          // the game has him stunned until then
	int         downUntil;          // the game has him knocked down until then
	float       origin[3];          // the game's body for him (host space)
	float       shot[3];            // where the last bullet went in (host space)
	int         lastEu;
	int         himself;
	float       standAt[2];         // where he came to (inches), standing there in his animation
} man_t;

static man_t men[NUM_MEN] = {
	{ "stun 1" }, { "stun burst" }, { "blast down" }, { "stun shove" }

};

static FILE *timeline;
static int now;

static void Say( const char *fmt, ... ) __attribute__( ( format( printf, 1, 2 ) ) );
static void Say( const char *fmt, ... ) {
	va_list ap;
	fprintf( timeline, "%6.3f  ", now / 1000.0 );
	va_start( ap, fmt );
	vfprintf( timeline, fmt, ap );
	va_end( ap );
}

/*
==============================================================================

The skeleton: 21 points of a man 6 ft tall facing +X (his left is +Y), in inches

==============================================================================
*/
static const float standing[HR_P_COUNT][3] = {
	{ 0, 0, 38 },       // pelvis
	{ 0, 0, 50 },       // chest
	{ 0, 0, 60 },       // neck
	{ 0.5f, 0, 64 },    // head
	{ 0.5f, 0, 71 },    // top of the head
	{ 0, 7.5f, 58 }, { 0, 8.5f, 46.5f }, { 1, 8.5f, 35.5f }, { 1.5f, 8.5f, 31 },        // left arm
	{ 0, -7.5f, 58 }, { 0, -8.5f, 46.5f }, { 1, -8.5f, 35.5f }, { 1.5f, -8.5f, 31 },    // right arm
	{ 0, 4, 36 }, { 0.5f, 4, 20 }, { 0, 4, 3.5f }, { 6, 4, 0.8f },     // left leg
	{ 0, -4, 36 }, { 0.5f, -4, 20 }, { 0, -4, 3.5f }, { 6, -4, 0.8f }, // right leg
};

// killed: a push away from the shooter (at -X); the living get none
static void Build( man_t *m, int killed ) {
	float pts[HR_P_COUNT][3], o[3], p[3], push[3] = { KILL_PUSH * shotDir, 0, 0 }, hpush[3];
	unsigned char has[HR_P_COUNT];
	int k;

	for ( k = 0; k < HR_P_COUNT; k++ ) {
		p[0] = standing[k][0] + m->home[0];
		p[1] = standing[k][1] + m->home[1];
		p[2] = standing[k][2] + m->home[2];
		ToHost( p, pts[k] );
		has[k] = 1;
	}
	ToHost( m->home, o );
	memcpy( m->origin, o, sizeof( o ) );
	ToHost( push, hpush );
	// (vel: none, he was standing still)
	HR_BodySetSkeleton( &m->body, m, (int)( m - men ), pts[0], has, NULL, NULL, killed ? hpush : NULL, o );
	if ( !HR_BodyBuild( &m->body, 1 ) ) {
		fprintf( stderr, "couldn't build %s\n", m->name );
		exit( 1 );
	}
	m->built = 1;
}

// a bullet from -X at a height above his pelvis (inches), speed in inches/s; the game scales a living man's
// shove down (he's knocked about, not thrown)
static int Shoot( man_t *m, float height, float side, float speed, int killing ) {
	float p[3], v[3], hp[3], hv[3];

	p[0] = m->home[0] - 4 * shotDir;
	p[1] = m->home[1] + side;
	p[2] = m->home[2] + standing[HR_P_PELVIS][2] + height;
	if ( m->built ) {
		HR_GetPoint( &m->body, HR_P_PELVIS, hp );
		FromHost( hp, hp );
		p[0] = hp[0] - 4 * shotDir;     // (wherever he's staggered to)
		p[1] = hp[1] + side;
	}
	v[0] = speed * shotDir;
	v[1] = v[2] = 0;
	ToHost( p, hp );
	ToHost( v, hv );
	memcpy( m->shot, hp, sizeof( hp ) );
	if ( !m->built ) {
		Build( m, killing );
	}
	if ( m->body.living ) {
		hv[0] *= 0.25f, hv[1] *= 0.25f, hv[2] *= 0.25f;
	}
	return HR_BodyShot( &m->body, hp, hv );
}

static void HostPrint(const char *msg) { fprintf(timeline, "%6.3f    | %s", now / 1000.0, msg); }
/* The server side as in fgame/g_hitreact.cpp, in miniature */
#define HR_STUN_MS 1100
#define HR_STUN_MAX 5000
#define HR_STAGGER_MAX 3000
#define HR_DOWN_MS 2200
#define HR_GETUP_MS 3400
#define HR_SLACK 300
typedef struct { int stunStart, stunUntil, staggerUntil, downedAt, getUpAt, upAt, getUpHold; int himselfAt, releasedAt; int fell; } srv_t;
static srv_t srv[NUM_MEN];
static int Holding(srv_t *s) {
	return now < s->stunUntil + HR_SLACK || now < s->staggerUntil + HR_SLACK || (s->downedAt && !s->upAt) ||
		(s->upAt && now < s->upAt + HR_GETUP_MS) || now < s->getUpHold;
}
static void SrvStun(srv_t *s, int extra) {
	int until;
	if (s->downedAt) return;
	if (s->stunUntil <= now) s->stunStart = now;
	until = now + HR_STUN_MS + extra;
	if (until > s->stunStart + HR_STUN_MAX) until = s->stunStart + HR_STUN_MAX;
	if (until > s->stunUntil) s->stunUntil = until;
}
static void SrvKnockDown(srv_t *s, int extra) {
	if (s->downedAt) return;
	s->downedAt = now; s->getUpAt = now + HR_DOWN_MS + extra; s->upAt = 0; s->stunUntil = s->staggerUntil = 0;
}
static void HostEvent2(void *user, int event, const float *args) {
	man_t *m = user; srv_t *s = &srv[m - men];
	switch (event) {
	case HR_EV_FELL:
		Say("%-10s hrfell\n", m->name);
		if (!s->downedAt && (now < s->stunUntil + 1000 || now < s->staggerUntil + 1000)) { s->staggerUntil = 0; SrvKnockDown(s, 700); s->fell = 1; }
		break;
	case HR_EV_POSITION: memcpy(m->origin, args, sizeof(float) * 3); break;
	case HR_EV_HOLD:
		if (!s->downedAt && now < s->stunUntil + HR_STAGGER_MAX) { int u = now + 500; if (u > s->stunUntil + HR_STAGGER_MAX) u = s->stunUntil + HR_STAGGER_MAX; if (u > s->staggerUntil) s->staggerUntil = u; }
		break;
	case HR_EV_GETUP_YAW:
		Say("%-10s hrgetupyaw %.0f\n", m->name, args[0]);
		if (s->downedAt) { if (s->upAt) s->upAt = now; s->getUpHold = now + HR_GETUP_MS - 400; }
		break;
	}
}
static void SrvThink(srv_t *s) {
	if (s->downedAt && !s->upAt && now >= s->getUpAt) { s->upAt = now; s->getUpHold = now + HR_GETUP_MS + 2000; }
	if (s->upAt && now >= s->upAt + HR_GETUP_MS && now >= s->getUpHold) { s->downedAt = s->getUpAt = s->upAt = s->getUpHold = 0; }
}
int main(void) {
	hrHost_t host; hrOptions_t opt; float floorHull[8][3]; int i, step, fails = 0;
	timeline = stdout;
	memset(&host, 0, sizeof(host)); host.print = HostPrint; host.event = HostEvent2; HR_SetHost(&host);
	opt.gravity = 400; opt.active = 1; opt.euphoria = 1; opt.strength = 1; opt.maxActive = 12; opt.debug = 0; HR_SetOptions(&opt);
	HRP_Init(NULL); HRP_BeginWorld();
	{ float x0=-2000,x1=2000,y0=-2000,y1=2000,z0=-16,z1=0; int k=0; float xs[2]={x0,x1},ys[2]={y0,y1},zs[2]={z0,z1};
	  for (int a=0;a<2;a++) for (int b=0;b<2;b++) for (int c=0;c<2;c++){floorHull[k][0]=xs[a];floorHull[k][1]=ys[b];floorHull[k][2]=zs[c];k++;}
	  HRP_AddWorldHull(&floorHull[0][0], 8); }
	HRP_EndWorld();
	for (i = 0; i < NUM_MEN; i++) men[i].home[1] = (i - (NUM_MEN - 1) * 0.5f) * SPACING;
	for (now = 0; now <= 16000; now += FRAME_MS) {
		HR_SetTime(now);
		if (now == 496) {
			Shoot(&men[0], 14, 0, 75, 0); HR_Stun(&men[0].body); SrvStun(&srv[0], 200);
			Shoot(&men[1], 14, 2, 75, 0); HR_Stun(&men[1].body); SrvStun(&srv[1], 300);
			Shoot(&men[2], 10, 0, 600, 0); HR_KnockDown(&men[2].body); SrvKnockDown(&srv[2], 900);
			Shoot(&men[3], 20, 0, 75, 0); HR_Stun(&men[3].body); SrvStun(&srv[3], 100);
		}
		/* man 1: a burst every 300 ms for 2 s; man 3: hard shoves (blast-speed hits) */
		if (now > 496 && now < 2500 && (now - 496) % 304 == 0) { Shoot(&men[1], 12, (now/304)%2?3:-3, 300, 0); HR_Rehit(&men[1].body); SrvStun(&srv[1], 250); }
		if (now == 800 || now == 1008) { Shoot(&men[3], 30, 0, 1600, 0); HR_Rehit(&men[3].body); SrvStun(&srv[3], 100); }
		for (i = 0; i < NUM_MEN; i++) {
			man_t *m = &men[i]; hrBody_t *b = &m->body; srv_t *s = &srv[i];
			SrvThink(s);
			if (!s->releasedAt && now > 600 && !Holding(s)) { s->releasedAt = now; Say("%-10s server releases his AI\n", m->name); }
			if (!m->built) continue;
			if (b->living) {
				int hit = now < s->stunUntil, downed = s->downedAt && !s->upAt;
				if (HR_Living(b, hit, downed)) { Say("%-10s himself again\n", m->name); s->himselfAt = now; HR_BodyFree(b); m->built = 0; continue; }
			}
			HR_Settle(b, 0, m->origin); HR_Frame(b, m->origin, 0, NULL, 0, 0);
		}
		for (step = 0; step < FRAME_MS / STEP_MS; step++) HRP_Step(STEP_MS * 0.001f, opt.gravity);
	}
	for (i = 0; i < NUM_MEN; i++) {
		srv_t *s = &srv[i]; int gap = s->releasedAt - s->himselfAt;
		printf("RESULT %-10s himself %5d  AI released %5d  (released %+d ms after he came to)%s\n", men[i].name, s->himselfAt, s->releasedAt, gap, s->fell ? "  [shoved over]" : "");
		if (!s->himselfAt || !s->releasedAt || gap < -600 || gap > 1500) { printf("  FAIL\n"); fails++; }
	}
	return fails;
}
