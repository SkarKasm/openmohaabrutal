/*
===========================================================================
Copyright (C) 2026 Brutally RealRTCW VR contributors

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

// g_hitreact.cpp: hit reactions on living soldiers (server side). See g_hitreact.h.

#include "g_hitreact.h"
#include "actor.h"
#include "player.h"
#include "level.h"
#include "g_phys.h"
#include "g_spawn.h"
#include "game.h"
#include "g_cure.h"

// timings, from RealRTCW-VR (g_vrextras.c), in ms
#define HR_STUN_MS    1100 // shot and still on his feet: stunned this long...
#define HR_STUN_RAND  500  // ...plus up to this
#define HR_STUN_MAX   5000 // however many more hits, he comes to after this long
#define HR_STAGGER_MAX 3000 // after the stun, still reeling ("hrstagger"): at most this much longer
#define HR_DOWN_MS    2200 // knocked down: on the floor this long...
#define HR_DOWN_RAND  1500 // ...plus up to this
#define HR_GETUP_MS   3400 // then getting back up (the client's physics get-up), still not fighting
#define HR_DOWN_AGAIN 2500 // after getting up, not knocked straight back down
#define HR_SLACK      300  // the client's view of a state lags the server's by a snapshot or two

typedef struct {
    int   stunStart;    // when this run of stuns began
    int   stunUntil;    // stunned until then
    int   staggerUntil; // the stun's over but the client has him still reeling, until then
    int   downedAt;     // knocked down then (0: not down)
    int   getUpAt;      // and gets up then
    int   upAt;         // got up then (the get-up runs HR_GETUP_MS from here)
    int   getUpHold;    // held facing getUpYaw until then (the client's get-up turned him)
    float getUpYaw;
    int   getUpLen;     // how long this get-up takes, as the client said (0: HR_GETUP_MS)
    int   nextSay;      // cries out again no sooner than this
    int   passable;     // down: the player walks through his game body (his ragdoll is on the floor)
    int   spawnId;      // which actor this slot is for (an entity number is reused)
    int   organs;       // organs a round has gone through (g_organDamage, HR_ORG_*)
    int   pinned;       // down for good: liver, both lungs, an artery in the neck
    int   dieAt;        // dies then, of his wound (0: not of it)
    int   dieBy, dieMod; // who shot him, with what
    int   lungAt;       // one lung: impaired since then (slower, worse aim, tiring)
    float baseAccuracy, baseRunRate; // his own, before the lung
    float tireScale;    // how fast the lung (or kidney, or gut) wound tires him (1: g_organLungTire)
    int   pinAt;        // down for good then (a pistol round in the liver: fights on a few seconds first)
    float pinSecs;      // ...and dies this long after
    int   hands;        // shot through: 1 his right hand, 2 his left (g_handDisarm)
    int   limbs;        // shot through already: 1 right arm, 2 left arm, 4 right leg, 8 left leg (g_limbShots)
    int   limbAt;       // the last of them, when
    int   maimedAt;     // by a rifle's round, when
    int   handDue;      // a hand was hit this frame: drop, switch or give up (G_HitReact_Think)
    int   handAt;       // ...when, and when the client last said what a round went through: his hands wait for that
    int   wordAt;
    int   neckDue;      // the player's round met him at the neck: locked up now, not when the client's word comes (G_HitReact_Think)
    int   lefty;        // fights on with his pistol in his left hand (the client draws him mirrored)
    int   surrendered;  // gave up (both hands): when (a stand-in, his killer's a war criminal)
    int   crimeSent;
    int   runAt;        // surrendered: tries to get away then (g_surrenderFlee)
    int   running;      // since then (0: hands up)
    int   unseenAt;     // running: the player lost sight of him then
    float pending;      // g_organsOnly: damage held back till the client says what that round went through
    int   pendAt, pendBy, pendMod;
    float bled;         // how much his wounds have cost him (g_organBleedOut)
    float bloodLost;    // blood he has lost, mL (HR_Bleed; of HR_BLOOD_ML)
    float bleedFast;    // mL/s from torn arteries: it doesn't stop by itself
    float bleedSlow;    // mL/s from torn flesh and small vessels: it slows as it clots
    int   bleedTick;    // HR_Bleed last counted it then
    int   hemo;         // how far it's gone: 0, 1 weakened (30%), 2 collapsed (40%)
    int   muscles;      // the muscles torn (HR_MUS_*, the client's Z-Anatomy ones), and what they cost his aim and his legs
    float musAim, musRun;   // (1 or 0: nothing)
} hrState_t;

static hrState_t hrState[MAX_GENTITIES];
static cvar_t   *g_hitreact;
static cvar_t   *g_hitreact_debug;
static cvar_t   *hr_ragdolls, *hr_living, *hr_active; // the cgame's: does it draw the living as ragdolls
static cvar_t   *hr_items;        // the cgame's cg_itemPhysics
static cvar_t   *g_headshotKills;
static cvar_t   *g_organDamage;
// the organs' timings and penalties, all of them here (g_hitreact.h lists them)
static cvar_t   *g_organHeartMin, *g_organHeartMax, *g_organNeckTime, *g_organLiverTime, *g_organLungsTime;
static cvar_t   *g_organLungAim, *g_organLungSpeed, *g_organLungTire, *g_organKillDowned;

// what a round went through, as the client carved it (cg_brutalgore.cpp, "hrorgan")
#define HR_ORG_BRAIN  1
#define HR_ORG_HEART  2
#define HR_ORG_LUNG_L 4
#define HR_ORG_LUNG_R 8
#define HR_ORG_LIVER  16
#define HR_ORG_NECK   32  // the neck, the spine missed: an artery
#define HR_ORG_SPINE  64  // the spine in the neck
#define HR_ORG_KIDNEY_L 128
#define HR_ORG_KIDNEY_R 256
#define HR_ORG_SPLEEN 512
#define HR_ORG_GUT    1024 // the stomach or the intestines
#define HR_ORG_BALLS  2048
#define HR_ORG_BACK   4096 // the spine in his back

// the last round into each: who fired it (HR_HeadShot)
static struct {
    int time, by, mod;
    int rifle; // a full rifle round (rifle, machine gun), not a pistol's (pistol, SMG, shotgun pellet)
    int loc, locTime; // where the last hit was, when
    float blood;      // what a wound of it costs him (g_organBleedOut)
} hrShots[MAX_GENTITIES];
static cvar_t *g_organKidneyTime, *g_organAdrenalineMin, *g_organAdrenalineMax, *g_organRifleBleed;
static cvar_t *g_organsOnly, *g_organBleedOut, *g_killCam, *g_killCamKills, *g_sceneCam, *hr_gore;
static bool    hrPlain; // this damage is ours: taken as it is (G_HitReact_ByOrgans)
static cvar_t *g_handDisarm, *g_surrender, *g_surrenderFlee, *hr_warGrace, *g_limbShots;
extern Event   EV_Actor_AIOff;
static cvar_t   *hr_flinch; // the cgame's cg_ragdollFlinchHits: a shot is a flinch there, not a stun here

#define HR_STEP       18   // a step's height, for moving his body as a man walks

static int HR_Now(void)
{
    return level.inttime;
}

// which actor (an entity number is reused once he's gone)
static int HR_SpawnId(Actor *self)
{
    return (int)(self->edict->spawntime * 1000.0f) + 1;
}

// the actor's slot, cleared if the entity number belongs to someone else now
static hrState_t *HR_Slot(Actor *self)
{
    hrState_t *s;
    int        n = self->entnum;

    if (n < 0 || n >= MAX_GENTITIES) {
        return NULL;
    }
    s = &hrState[n];
    if (s->spawnId != HR_SpawnId(self)) {
        memset(s, 0, sizeof(*s));
        s->spawnId = HR_SpawnId(self);
    }
    return s;
}

static void HR_Debug(Actor *self, const char *what)
{
    if (g_hitreact_debug && g_hitreact_debug->integer) {
        gi.Printf("hitreact: %d %s (%d)\n", self->entnum, what, HR_Now());
    }
}

static void G_HitReact_ResetCams(void);

void G_HitReact_Init(void)
{
    g_hitreact       = gi.Cvar_Get("g_hitreact", "2", CVAR_ARCHIVE);
    g_hitreact_debug = gi.Cvar_Get("g_hitreact_debug", "0", 0);
    hr_ragdolls      = gi.Cvar_Get("cg_ragdolls", "1", CVAR_ARCHIVE);
    hr_living        = gi.Cvar_Get("cg_ragdollLiving", "1", CVAR_ARCHIVE);
    hr_active        = gi.Cvar_Get("cg_ragdollActive", "1", CVAR_ARCHIVE);
    hr_flinch        = gi.Cvar_Get("cg_ragdollFlinchHits", "0", CVAR_ARCHIVE);
    hr_items         = gi.Cvar_Get("cg_itemPhysics", "1", CVAR_ARCHIVE);
    g_headshotKills  = gi.Cvar_Get("g_headshotKills", "1", CVAR_ARCHIVE);
    g_organDamage    = gi.Cvar_Get("g_organDamage", "1", CVAR_ARCHIVE);
    g_organsOnly     = gi.Cvar_Get("g_organsOnly", "1", CVAR_ARCHIVE);
    g_organBleedOut  = gi.Cvar_Get("g_organBleedOut", "9", CVAR_ARCHIVE);
    g_killCam        = gi.Cvar_Get("g_killCam", "1", CVAR_ARCHIVE);
    g_killCamKills   = gi.Cvar_Get("g_killCamKills", "6", CVAR_ARCHIVE);
    g_sceneCam       = gi.Cvar_Get("g_sceneCam", "1", CVAR_ARCHIVE);
    hr_gore          = gi.Cvar_Get("cg_gore", "1", CVAR_ARCHIVE);
    G_HitReact_ResetCams();
    g_organHeartMin  = gi.Cvar_Get("g_organHeartMin", "0.5", CVAR_ARCHIVE);
    g_organHeartMax  = gi.Cvar_Get("g_organHeartMax", "1.5", CVAR_ARCHIVE);
    g_organNeckTime  = gi.Cvar_Get("g_organNeckTime", "20", CVAR_ARCHIVE);
    g_organLiverTime = gi.Cvar_Get("g_organLiverTime", "75", CVAR_ARCHIVE);
    g_organLungsTime = gi.Cvar_Get("g_organLungsTime", "45", CVAR_ARCHIVE);
    g_organLungAim   = gi.Cvar_Get("g_organLungAim", "0.5", CVAR_ARCHIVE);
    g_organLungSpeed = gi.Cvar_Get("g_organLungSpeed", "0.75", CVAR_ARCHIVE);
    g_organLungTire  = gi.Cvar_Get("g_organLungTire", "60", CVAR_ARCHIVE);
    // a man down for good (neck artery, liver, both lungs) is dead as the game counts it, at once: the
    // mission scripts, kill counts and death triggers go on; his body keeps bleeding, gasping and
    // fighting to rise (the client's) till his wound would have killed him. 0: alive till then
    g_organKillDowned = gi.Cvar_Get("g_organKillDowned", "1", CVAR_ARCHIVE);
    // the kidneys: a rifle round, down for good and dead within this; a pistol round, he buckles,
    // then fights on hurt and lives
    g_organKidneyTime = gi.Cvar_Get("g_organKidneyTime", "45", CVAR_ARCHIVE);
    // a pistol round (pistol, SMG) in the liver or spleen: he fights on this long before he goes
    // down; a rifle round puts him down at once and he bleeds out in g_organRifleBleed of the time
    g_organAdrenalineMin = gi.Cvar_Get("g_organAdrenalineMin", "3", CVAR_ARCHIVE);
    g_organAdrenalineMax = gi.Cvar_Get("g_organAdrenalineMax", "8", CVAR_ARCHIVE);
    g_organRifleBleed    = gi.Cvar_Get("g_organRifleBleed", "0.5", CVAR_ARCHIVE);
    // a hand shot through: he drops his weapon and fights on with his pistol in the other hand;
    // both hands: he gives up (g_surrender), and the game counts him dead (as g_organKillDowned)
    // the first round into an arm or a leg doesn't kill (G_HitReact_Limb); 0: by his health alone, as ever
    g_limbShots  = gi.Cvar_Get("g_limbShots", "1", CVAR_ARCHIVE);
    g_handDisarm = gi.Cvar_Get("g_handDisarm", "1", CVAR_ARCHIVE);
    g_surrender  = gi.Cvar_Get("g_surrender", "1", CVAR_ARCHIVE);
    g_surrenderFlee = gi.Cvar_Get("g_surrenderFlee", "1", CVAR_ARCHIVE);
    hr_warGrace  = gi.Cvar_Get("cg_warCrimeGrace", "2", CVAR_ARCHIVE);
    memset(hrState, 0, sizeof(hrState));
    memset(hrShots, 0, sizeof(hrShots));
}

static bool HR_Bullet(int mod)
{
    return mod == MOD_BULLET || mod == MOD_FAST_BULLET || mod == MOD_SHOTGUN;
}

// a soldier of the other side, one the level lets die
static bool HR_HeadTarget(Sentient *self)
{
    Player *player = (Player *)G_GetEntity(0);

    return g_headshotKills && g_headshotKills->integer && g_gametype->integer == GT_SINGLE_PLAYER && player
        && self->IsSubclassOfActor() && self->m_Team != player->m_Team && !self->IsDead() && self->health > 0
        && self->takedamage != DAMAGE_NO && !(self->flags & FL_GODMODE) && !((Actor *)self)->IsImmortal();
}

bool G_HitReact_HeadKills(Sentient *self, Entity *attacker, int mod, int location)
{
    return (location == HITLOC_HEAD || location == HITLOC_HELMET) && HR_Bullet(mod) && attacker
        && attacker->IsSubclassOfSentient() && ((Sentient *)attacker)->m_Team != self->m_Team && HR_HeadTarget(self);
}

void G_HitReact_ShotBy(Sentient *self, Entity *attacker, int mod)
{
    if (HR_Bullet(mod) && attacker && attacker->IsSubclassOfSentient() && self->entnum >= 0
        && self->entnum < MAX_GENTITIES) {
        Weapon *w = ((Sentient *)attacker)->GetActiveWeapon(WEAPON_MAIN);
        hrShots[self->entnum].time  = HR_Now();
        hrShots[self->entnum].by    = attacker->entnum;
        hrShots[self->entnum].mod   = mod;
        hrShots[self->entnum].blood = mod == MOD_SHOTGUN ? 0.6f
                                    : !w                 ? 3
                                    : w->GetWeaponClass() & (WEAPON_CLASS_PISTOL | WEAPON_CLASS_SMG) ? 1.5f
                                    : w->GetWeaponClass() & (WEAPON_CLASS_RIFLE | WEAPON_CLASS_MG)   ? 3
                                                                                                     : 10;
        hrShots[self->entnum].rifle = w && (w->GetWeaponClass() & (WEAPON_CLASS_RIFLE | WEAPON_CLASS_MG)) ? 1 : 0;
    }
}

// shot through the neck (now, or an organ wound there): he makes no sound with his voice, neither
// pain nor death (the stock scripts' "setsay"); the client gives him wet gurgles instead
bool G_HitReact_Mute(Actor *self)
{
    hrState_t *s;
    int        n = self->entnum;

    if (!g_organDamage || !g_organDamage->integer || n < 0 || n >= MAX_GENTITIES || self->m_bIsAnimal) {
        return false;
    }
    if (hrShots[n].loc == HITLOC_NECK && hrShots[n].locTime && HR_Now() - hrShots[n].locTime < 400) {
        return true;
    }
    s = &hrState[n];
    return s->spawnId == HR_SpawnId(self) && (s->organs & (HR_ORG_NECK | HR_ORG_SPINE));
}

// He has one voice, and a new cry cuts off the one before. Hit, he cried out twice: once for us
// (HR_PainGlobals) and, when he only flinched, once more for the stock pain script a moment later, each on
// its own clock, so the first was a blip. A cry of pain is let finish; a dying one always comes through.
bool G_HitReact_CriesAlready(Actor *self, const char *say)
{
    static int crySince[MAX_GENTITIES];
    static int cryId[MAX_GENTITIES];
    int        n = self->entnum, now = HR_Now();

    if (g_gametype->integer != GT_SINGLE_PLAYER || n < 0 || n >= MAX_GENTITIES || Q_stricmp(say, "pain_generic")) {
        return false;
    }
    if (cryId[n] == HR_SpawnId(self) && now >= crySince[n] && now - crySince[n] < 1500) {
        return true;
    }
    cryId[n]    = HR_SpawnId(self);
    crySince[n] = now;
    return false;
}

/*
===============
G_HitReact_Prone (g_prone)

Lying prone: the prone key (cgame "prone", Z) puts him down and takes him back up; jump stands
him up, crouch takes him to a crouch. Only on the ground, never in water, on a ladder or a gun.
Low: 20 units high, eyes at 16, crawling at g_proneSpeed of his pace, no jumping. Getting up
waits for room to stand.
===============
*/
static struct {
    int want, on;
} hrProne[MAX_CLIENTS];
static cvar_t *g_prone, *g_proneSpeed;

bool G_HitReact_Prone(Player *p, usercmd_t *ucmd, bool allowed)
{
    int c = p->edict ? (int)(p->edict - g_entities) : -1;

    if (!g_prone) {
        g_prone      = gi.Cvar_Get("g_prone", "1", CVAR_ARCHIVE);
        g_proneSpeed = gi.Cvar_Get("g_proneSpeed", "0.3", CVAR_ARCHIVE);
    }
    if (c < 0 || c >= MAX_CLIENTS) {
        return false;
    }
    if (!g_prone->integer || !allowed || p->IsDead() || p->waterlevel >= 2 || p->movetype == MOVETYPE_NOCLIP
        || (p->client->ps.pm_flags & (PMF_TURRET | PMF_CAMERA_VIEW))) {
        if (hrProne[c].on && p->maxs.z == PRONE_MAXS_Z) {
            p->maxs.z     = MAXS_Z; // (the same, when something else takes him out of it)
            p->viewheight = DEFAULT_VIEWHEIGHT;
        }
        hrProne[c].want = hrProne[c].on = 0;
        p->client->ps.stats[STAT_BRUTAL] = 0;
        return false;
    }
    if (hrProne[c].on && ucmd) {
        if (ucmd->upmove > 0) {
            hrProne[c].want = 0; // (jump: up)
        } else if (ucmd->upmove < 0) {
            hrProne[c].want = 0; // (crouch: up to a crouch)
        }
    }
    if (hrProne[c].want && !hrProne[c].on && p->groundentity) {
        hrProne[c].on = 1;
        if (g_hitreact_debug->integer) {
            gi.Printf("hitreact: player %d goes prone\n", c);
        }
    } else if (!hrProne[c].want && hrProne[c].on) {
        // up only if there's room
        Vector  mx = p->maxs;
        trace_t tr;
        mx.z       = ucmd && ucmd->upmove < 0 ? CROUCH_MAXS_Z : MAXS_Z;
        tr         = G_Trace(p->origin, p->mins, mx, p->origin, p, MASK_PLAYERSOLID, qtrue, "prone up");
        if (!tr.startsolid && !tr.allsolid) {
            hrProne[c].on = 0;
            // back to his standing (or crouching) size and eyes: left at pmove's prone 20, the player's
            // flags read that as the stock low view (PMF_VIEW_PRONE) and kept him there, every frame,
            // so he ran upright with his eyes on the ground until the legs state next set a height
            p->maxs.z     = mx.z;
            p->viewheight = ucmd && ucmd->upmove < 0 ? CROUCH_VIEWHEIGHT : DEFAULT_VIEWHEIGHT;
            if (g_hitreact_debug->integer) {
                gi.Printf("hitreact: player %d gets up\n", c);
            }
        } else {
            hrProne[c].want = 1;
        }
    }
    p->client->ps.stats[STAT_BRUTAL] = hrProne[c].on ? STAT_BRUTAL_PRONE : 0;
    if (hrProne[c].on && ucmd && ucmd->upmove > 0) {
        ucmd->upmove = 0;
    }
    return hrProne[c].on != 0;
}

/*
===============
G_HitReact_QuickGrenade ("brgrenade", G)

A grenade thrown at a key's press, with no trip to the weapon bar: out comes his grenade (whichever he
has), it's thrown as the fire button throws it (held a moment, let go: the game's own arm and fuse), and
back comes the gun he had. Without a grenade: a word, nothing else.
===============
*/
static struct {
    int stage; // 0 none, 1 drawing the grenade, 2 throwing, 3 putting it away
    int at;
    int prev;  // the weapon he had, by entity number (0: none)
} hrNade[MAX_CLIENTS];

static void HR_QuickGrenadeStart(Player *p)
{
    int     c = p->edict ? (int)(p->edict - g_entities) : -1;
    Weapon *w;

    if (c < 0 || c >= MAX_CLIENTS || hrNade[c].stage || p->IsDead() || p->GetTurret() || p->GetVehicle()) {
        return;
    }
    w = p->GetActiveWeapon(WEAPON_MAIN);
    if (w && (w->GetWeaponClass() & WEAPON_CLASS_GRENADE)) {
        hrNade[c].prev  = 0;
        hrNade[c].stage = 2; // (one in his hand already: throw it)
        hrNade[c].at    = HR_Now();
        return;
    }
    hrNade[c].prev  = w ? w->entnum : 0;
    hrNade[c].stage = 1;
    hrNade[c].at    = HR_Now();
    {
        Event *ev = new Event("useweaponclass");
        ev->AddString("grenade");
        p->ProcessEvent(ev);
    }
}

void G_HitReact_QuickGrenade(Player *p, usercmd_t *ucmd)
{
    int     c = p->edict ? (int)(p->edict - g_entities) : -1, now = HR_Now();
    Weapon *w;

    if (c < 0 || c >= MAX_CLIENTS || !hrNade[c].stage || !ucmd) {
        return;
    }
    if (p->IsDead() || now < hrNade[c].at) {
        hrNade[c].stage = 0;
        return;
    }
    w = p->GetActiveWeapon(WEAPON_MAIN);
    switch (hrNade[c].stage) {
    case 1:
        if (w && (w->GetWeaponClass() & WEAPON_CLASS_GRENADE) && w->GetState() == WEAPON_READY) {
            if (g_hitreact_debug->integer) {
                gi.Printf("hitreact: quick grenade: %s out, throwing\n", w->getName().c_str());
            }
            hrNade[c].stage = 2;
            hrNade[c].at    = now;
        } else if (now - hrNade[c].at > 1500) {
            // (nothing came out: he has none)
            hrNade[c].stage = 0;
            if (!w || !(w->GetWeaponClass() & WEAPON_CLASS_GRENADE)) {
                p->HUDPrint(va("%s\n", gi.LV_ConvertString("No grenades")));
            }
        }
        break;
    case 2:
        // held for a moment, then let go: thrown
        if (now - hrNade[c].at < 220) {
            ucmd->buttons |= BUTTON_ATTACKLEFT;
        } else {
            ucmd->buttons &= ~BUTTON_ATTACKLEFT;
            hrNade[c].stage = 3;
            hrNade[c].at    = now;
        }
        break;
    case 3:
        if (now - hrNade[c].at > 400 && (!w || !(w->GetWeaponClass() & WEAPON_CLASS_GRENADE) || w->GetState() == WEAPON_READY || now - hrNade[c].at > 2500)) {
            Entity *prev    = hrNade[c].prev ? G_GetEntity(hrNade[c].prev) : NULL;
            hrNade[c].stage = 0;
            if (prev && prev->isSubclassOf(Weapon) && ((Weapon *)prev)->GetOwner() == p && prev != w) {
                p->useWeapon((Weapon *)prev, WEAPON_MAIN);
                if (g_hitreact_debug->integer) {
                    gi.Printf("hitreact: quick grenade: thrown, back to %s\n", ((Weapon *)prev)->getName().c_str());
                }
            }
        }
        break;
    }
}

float G_HitReact_ProneSpeed(void)
{
    return g_proneSpeed ? g_proneSpeed->value : 0.3f;
}

// killed after he gave up, by the player (any way he did it), past the grace time
// (cg_warCrimeGrace): the client counts a war crime
// the player's kills with no more than 20 seconds from one to the next
static struct {
    int kills, lastAt;
} hrFight;

static bool HR_NobodyLeft(Entity *dead, int kills)
{
    Player *player = (Player *)G_GetEntity(0);
    int     i, num = SentientList.NumObjects();

    if (!player || kills < 3) {
        return false;
    }
    for (i = 1; i <= num; i++) {
        Sentient *o = SentientList.ObjectAt(i);
        if (o && o != dead && o->IsSubclassOfActor() && o->m_Team != player->m_Team && !o->IsDead() && o->health > 0
            && o->m_Enemy && (o->origin - player->origin).length() < 4000) {
            return false;
        }
    }
    return true;
}

bool G_HitReact_LastOfFight(Entity *dead)
{
    if (!HR_NobodyLeft(dead, hrFight.kills)) {
        return false;
    }
    hrFight.kills = 0; // (the next one takes a fight of its own)
    return true;
}

bool G_HitReact_WouldBeLast(Entity *dead)
{
    return HR_NobodyLeft(dead, hrFight.kills + 1);
}

/*
===============
The kill cams of guns without a scope (the client's CG_XRay_Kill, "hrcam")

Every sixth or seventh man the player kills (g_killCam), and some whom a mission put somewhere for a scene of
their own (g_sceneCam): those who don't patrol, but sit or sleep or wait for the player. By level and name, and
for the rest by what the stock scripts have them at: a card table, a seat at a radio, a cupboard. One scene is
shown once in a while: the others at the table can be shot while the first falls.
===============
*/
enum {
    HR_SCENE_NONE, HR_SCENE_TOILET, HR_SCENE_CARDS, HR_SCENE_RADIO, HR_SCENE_CLOSET, HR_SCENE_SLEEPER, HR_SCENE_SMOKER,
    HR_SCENE_INTERROGATOR, HR_SCENE_WORKER, HR_SCENE_PLANS, HR_SCENE_SCIENTIST, HR_SCENE_WRITER, HR_SCENE_DRUNK,
    HR_SCENE_CLERK, HR_SCENES
}; // (cg_xray.cpp xbScenes has them in this order)

static const struct {
    const char *map, *name;
    int         scene;
} hrScenes[] = {
    {"m1l3c", "toiletguy",        HR_SCENE_TOILET      },
    {"m1l3c", "lazydude1",        HR_SCENE_SLEEPER     },
    {"m1l2a", "patrol_g1",        HR_SCENE_CARDS       },
    {"m1l2a", "chairenemy",       HR_SCENE_INTERROGATOR},
    {"m1l2b", "smoker",           HR_SCENE_SMOKER      },
    {"m1l2b", "scolder",          HR_SCENE_SMOKER      },
    {"m2l2a", "suckyfatty",       HR_SCENE_CARDS       },
    {"m2l2a", "sledgehammerguy",  HR_SCENE_WORKER      },
    {"m2l2a", "welderguy1",       HR_SCENE_WORKER      },
    {"m2l2a", "welderguy2",       HR_SCENE_WORKER      },
    {"m2l2b", "sledgehammerguy",  HR_SCENE_WORKER      },
    {"m2l2b", "welderguy1",       HR_SCENE_WORKER      },
    {"m2l2b", "welderguy2",       HR_SCENE_WORKER      },
    {"m4l3",  "t1471",            HR_SCENE_CARDS       },
    {"m6l1c", "plansguy",         HR_SCENE_PLANS       },
    {"m6l2a", "radio1_operator",  HR_SCENE_RADIO       },
    {"m6l2a", "radio2_operator",  HR_SCENE_RADIO       },
    {"m6l2a", "radio3_operator",  HR_SCENE_RADIO       },
    {"m6l2a", "radio4_operator",  HR_SCENE_RADIO       },
    {"m6l3d", "german_geek",      HR_SCENE_SCIENTIST   },
    {"t3l1",  "patrol_g1",        HR_SCENE_CARDS       },
    {"e1l4",  "drunkguy",         HR_SCENE_DRUNK       },
    {"e1l4",  "clerk",            HR_SCENE_CLERK       },
    {"e2l2",  "cardguys",         HR_SCENE_CARDS       },
    {"e2l2",  "sleepers",         HR_SCENE_SLEEPER     },
    {"e2l2",  "tower_writer",     HR_SCENE_WRITER      },
    {"e3l3",  "closetnazi",       HR_SCENE_CLOSET      },
    {"e3l1",  "t24982403",        HR_SCENE_CLOSET      },
};

static struct {
    int kills, every;      // since the last one, and at how many the next is
    int lastAt;            // of any kind
    int sceneAt[HR_SCENES];
} hrCams;

static void G_HitReact_ResetCams(void)
{
    int kills = hrCams.kills, every = hrCams.every; // (it goes on counting from one level to the next)

    memset(&hrCams, 0, sizeof(hrCams));
    hrCams.kills = kills;
    hrCams.every = every;
}

static int HR_Scene(Sentient *self)
{
    const char *map = level.mapname.c_str(), *name = self->TargetName().c_str(), *slash;
    int         i;

    if (!name[0]) {
        return HR_SCENE_NONE;
    }
    slash = strrchr(map, '/');
    map   = slash ? slash + 1 : map;
    for (i = 0; i < (int)ARRAY_LEN(hrScenes); i++) {
        // (a level's variant has more after its name: a mod's m1l3c_r)
        if (!Q_stricmpn(map, hrScenes[i].map, strlen(hrScenes[i].map)) && !Q_stricmp(name, hrScenes[i].name)) {
            return hrScenes[i].scene;
        }
    }
    for (i = 0; i < globals.num_entities; i++) {
        Entity     *e = G_GetEntity(i);
        const char *n = e ? e->TargetName().c_str() : "";
        int         scene;

        scene = !Q_stricmp(n, "cardgame") ? HR_SCENE_CARDS
              : !Q_stricmp(n, "cabinet")  ? HR_SCENE_CLOSET
              : !Q_stricmp(n, "sit") && !Q_stricmpn(map, "m4l2", 4) ? HR_SCENE_RADIO
                                          : HR_SCENE_NONE;
        if (scene && !Q_stricmp(e->Target().c_str(), name)) {
            return scene;
        }
    }
    return HR_SCENE_NONE;
}

static void HR_KillCam(Sentient *self, Player *player)
{
    int     now = HR_Now(), scene = HR_SCENE_NONE, every;
    Weapon *w = player->GetActiveWeapon(WEAPON_MAIN);
    bool    scoped = w && w->GetZoom(), due;

    if (g_gametype->integer != GT_SINGLE_PLAYER || ((Actor *)self)->m_bIsAnimal) {
        return;
    }
    if (g_sceneCam && g_sceneCam->integer) {
        scene = HR_Scene(self);
        if (scene && hrCams.sceneAt[scene] && now >= hrCams.sceneAt[scene] && now - hrCams.sceneAt[scene] < 10000) {
            scene = HR_SCENE_NONE;
        }
    }
    every = g_killCamKills && g_killCamKills->integer > 0 ? g_killCamKills->integer : 1;
    if (hrCams.every < every || hrCams.every > every + 1) {
        hrCams.every = every + (G_Random() < 0.5f ? 0 : 1);
    }
    hrCams.kills++;
    // (a blast's has a cam of its own, and so has a scope's; not two in a row)
    due = g_killCam && g_killCam->integer && hrCams.kills >= hrCams.every && !scoped && HR_Bullet(self->means_of_death);
    if (hrCams.lastAt && now >= hrCams.lastAt && now - hrCams.lastAt < 1500) {
        return;
    }
    if (!scene && !due) {
        return;
    }
    if (due || scene) {
        hrCams.kills = 0;
        hrCams.every = every + (G_Random() < 0.5f ? 0 : 1);
    }
    hrCams.lastAt         = now ? now : 1;
    hrCams.sceneAt[scene] = now ? now : 1;
    self->edict->r.svFlags |= SVF_BROADCAST; // (the camera is by him: he is sent wherever he falls)
    gi.SendServerCommand(0, "hrcam %d %d", self->entnum, scene);
    HR_Debug((Actor *)self, va("kill cam, scene %d", scene));
}

/*
===============
g_organsOnly

A soldier has no health to shoot away: a round does what it does to the parts of him it went through. Those
the client knows, as it carves him, and it says so of every round ("hrorgan", with 0 for flesh alone); till
then what it would have done to his health is held back, and is done after all if no word comes of it (he
wasn't drawn: nobody saw what it hit). Scripts watch his health for a hit, so it still goes down by a little;
and those they gave next to none, to die of anything (at a card table, asleep), do.
===============
*/
bool G_HitReact_OrgansOnly(Sentient *self, Entity *attacker, int mod)
{
    hrState_t *s = self->IsSubclassOfActor() ? HR_Slot((Actor *)self) : NULL;

    if (s && s->surrendered) {
        return false; // (he doesn't think: nothing held back would ever be done to him)
    }
    return g_organsOnly && g_organsOnly->integer && g_organDamage->integer && hr_gore->integer && HR_Bullet(mod) && attacker
        && attacker->IsSubclassOfSentient() && ((Sentient *)attacker)->m_Team != self->m_Team && HR_HeadTarget(self)
        && !((Actor *)self)->m_bIsAnimal && self->health > 5;
}

float G_HitReact_ByOrgans(Sentient *self, Entity *attacker, int location, int mod, float damage)
{
    hrState_t *s;

    if (hrPlain || g_gametype->integer != GT_SINGLE_PLAYER || !self->IsSubclassOfActor() || damage <= 0
        || !(s = HR_Slot((Actor *)self))) {
        return damage;
    }
    if (!HR_Bullet(mod)) {
        // (what isn't a bullet does as ever, and more to one who has bled)
        return g_organsOnly && g_organsOnly->integer ? damage * (1 + s->bled * 0.2f) : damage;
    }
    if (!G_HitReact_OrgansOnly(self, attacker, mod) || G_HitReact_HeadKills(self, attacker, mod, location)) {
        return damage;
    }
    if (location == HITLOC_NECK && attacker->IsSubclassOfPlayer() && g_organDamage && g_organDamage->integer) {
        // (his throat: whatever the client's word, he is disabled the moment it lands. A soldier far off, or
        // one of many new men, waited for it, staggered and fought on, and emptied his gun at the player)
        s->neckDue = HR_Now() ? HR_Now() : 1;
    }
    s->pending += damage;
    s->pendAt  = HR_Now() ? HR_Now() : 1;
    s->pendBy  = attacker->entnum;
    s->pendMod = mod;
    return self->health > 7 && damage > 1 ? 1 : 0.01f;
}

// how long a round's damage is held for the client's word of what it went through: a man far off, or one
// of many new men at once, has his body made first (cg_brutalgore.cpp BG_ShotLater, up to 2 s), and his organs
// decide then. (At half a second, those rounds came off his health as plain damage, or were lost)
#define HR_WORD_WAIT 2500

static void HR_Held(Actor *self, hrState_t *s)
{
    Entity *by     = G_GetEntity(s->pendBy);
    float   damage = s->pending;
    Vector  dir;

    s->pending = 0;
    if (!by || damage <= 0) {
        return;
    }
    HR_Debug(self, va("no word of what it hit: %.0f off his health", damage));
    dir = self->origin - by->origin;
    dir.normalize();
    hrPlain = true;
    self->Damage(by, by, damage, self->centroid, dir, dir * -1, 0, DAMAGE_NO_KNOCKBACK | DAMAGE_BULLET, s->pendMod, HITLOC_GENERAL);
    hrPlain = false;
}

void G_HitReact_Died(Sentient *self, Entity *attacker)
{
    hrState_t *s;

    if (attacker && attacker->IsSubclassOfPlayer() && self->IsSubclassOfActor() && self->m_Team != ((Sentient *)attacker)->m_Team) {
        int now = HR_Now();
        if (now < hrFight.lastAt || now - hrFight.lastAt > 20000) {
            hrFight.kills = 0;
        }
        hrFight.kills++;
        hrFight.lastAt = now;
        HR_KillCam(self, (Player *)attacker);
    }

    if (!self->IsSubclassOfActor() || !(s = HR_Slot((Actor *)self)) || !s->surrendered || s->running || s->crimeSent) {
        return;
    }
    s->crimeSent = 1;
    if (attacker && attacker->IsSubclassOfPlayer()
        && HR_Now() - s->surrendered >= (int)(1000 * (hr_warGrace ? hr_warGrace->value : 2))) {
        gi.SendServerCommand(0, "hrcrime %d surrendered", self->entnum);
        HR_Debug((Actor *)self, "killed after he gave up: a war crime");
    }
}

/*
===============
G_HitReact_Limb (g_limbShots)

The player's round into an enemy's arm or leg. A rifle's did 60 to 80 of the usual 100 damage there, and
so killed many men outright, with a hole in the arm. The first into each limb leaves him alive, weakened:
a rifle's round in the arm costs him his weapon (as a hand: G_HitReact_Hand), in the leg puts him down, and
lame after. The next into the same limb counts as ever. Not a man at a mounted gun or in a vehicle: he
can't let go of that. (What it went on into past the arm, the client tells of: HR_OrganShot.)
===============
*/
static int HR_LimbBit(int location)
{
    switch (location) {
    case HITLOC_R_ARM_UPPER:
    case HITLOC_R_ARM_LOWER:
    case HITLOC_R_HAND:
        return 1;
    case HITLOC_L_ARM_UPPER:
    case HITLOC_L_ARM_LOWER:
    case HITLOC_L_HAND:
        return 2;
    case HITLOC_R_LEG_UPPER:
    case HITLOC_R_LEG_LOWER:
    case HITLOC_R_FOOT:
        return 4;
    case HITLOC_L_LEG_UPPER:
    case HITLOC_L_LEG_LOWER:
    case HITLOC_L_FOOT:
        return 8;
    default:
        return 0;
    }
}

float G_HitReact_Limb(Sentient *self, Entity *attacker, int location, int mod, float damage)
{
    hrState_t *s;
    Actor     *act;
    int        bit = HR_LimbBit(location), now = HR_Now();

    if (!bit || !g_limbShots || !g_limbShots->integer || g_gametype->integer != GT_SINGLE_PLAYER || !HR_Bullet(mod)
        || !self->IsSubclassOfActor() || !attacker || !attacker->IsSubclassOfPlayer()
        || ((Sentient *)attacker)->m_Team == self->m_Team || self->health <= 0) {
        return damage;
    }
    act = (Actor *)self;
    if (act->m_bIsAnimal || self->GetTurret() || self->GetVehicle() || act->CurrentThink() == THINK_MACHINEGUNNER
        || !(s = HR_Slot(act)) || s->surrendered || s->pinned) {
        return damage;
    }
    // (a shotgun's pellets come together: they are one shot)
    if ((s->limbs & bit) && (now < s->limbAt || now - s->limbAt > 150)) {
        return damage;
    }
    if (!(s->limbs & bit)) {
        s->limbs |= bit;
        s->limbAt = now;
        if (hrShots[self->entnum].rifle) {
            s->maimedAt = now;
            if (bit & 12) {
                act->m_fRunAnimRate *= 0.65f; // (lame from now on)
                s->baseRunRate *= 0.65f;
            }
            HR_Debug(act, bit & 3 ? "shot through the arm" : "shot through the leg");
        }
    }
    return damage > self->health * 0.6f ? self->health * 0.6f : damage;
}

bool G_HitReact_JustMaimed(Entity *ent)
{
    hrState_t *s;

    return ent->IsSubclassOfActor() && ent->health > 0 && (s = HR_Slot((Actor *)ent)) != NULL && s->maimedAt
        && s->maimedAt == HR_Now();
}

// a hand shot through, or by a rifle's round the arm (sentient.cpp, a hit he lives through): dealt with in G_HitReact_Think
// a round of the player's through his arm, whatever fired it: that arm is no use to him any more
static bool HR_ArmLost(Sentient *self, Entity *attacker)
{
    if (!g_limbShots || !g_limbShots->integer || !self->IsSubclassOfActor() || !attacker || !attacker->IsSubclassOfPlayer()) {
        return G_HitReact_JustMaimed(self);
    }
    return !((Actor *)self)->m_bIsAnimal && !self->GetTurret() && !self->GetVehicle()
        && ((Actor *)self)->CurrentThink() != THINK_MACHINEGUNNER;
}

void G_HitReact_Hand(Sentient *self, Entity *attacker, int location, int mod)
{
    hrState_t *s;
    int        bit = location == HITLOC_R_HAND ? 1 : location == HITLOC_L_HAND ? 2 : 0;

    if (self->entnum >= 0 && self->entnum < MAX_GENTITIES) {
        hrShots[self->entnum].loc     = location;
        hrShots[self->entnum].locTime = HR_Now();
        if (!bit && HR_ArmLost(self, attacker)) {
            bit = HR_LimbBit(location) & 3;
        }
    }

    if (!bit || !g_handDisarm || !g_handDisarm->integer || g_gametype->integer != GT_SINGLE_PLAYER
        || !self->IsSubclassOfActor() || !HR_Bullet(mod) || !attacker || !attacker->IsSubclassOfSentient()
        || ((Sentient *)attacker)->m_Team == self->m_Team || !(s = HR_Slot((Actor *)self)) || (s->hands & bit) || s->surrendered) {
        return;
    }
    s->hands |= bit;
    s->handDue = 1;
    s->handAt  = HR_Now();
}

/*
===============
HR_HeadShot

The client carved a round through his head, as it draws him ("hrhead"). If the server's own copy of
him was hit somewhere else by that round and he lived, he's dead now.
===============
*/
static void HR_HeadShot(int num)
{
    Entity   *e, *by;
    Sentient *self;
    Vector    dir;

    if (num <= 0 || num >= globals.num_entities || !(e = G_GetEntity(num)) || !e->IsSubclassOfActor()) {
        return;
    }
    self = (Sentient *)e;
    // (only of a round the server knows of, a moment ago)
    if (!HR_HeadTarget(self) || !hrShots[num].time || HR_Now() < hrShots[num].time
        || HR_Now() - hrShots[num].time > 1500) {
        return;
    }
    by = G_GetEntity(hrShots[num].by);
    if (!by || !by->IsSubclassOfSentient() || ((Sentient *)by)->m_Team == self->m_Team) {
        return;
    }
    hrShots[num].time = 0;
    HR_Debug((Actor *)self, "shot through the head");
    dir = self->origin - by->origin;
    dir.normalize();
    hrPlain = true;
    self->Damage(
        by, by, self->health + 1, self->origin + Vector(0, 0, self->maxs[2] - 8), dir, dir * -1, 0,
        DAMAGE_NO_KNOCKBACK | DAMAGE_BULLET, hrShots[num].mod, HITLOC_HEAD
    );
    hrPlain = false;
}


static void HR_KillNow(Sentient *self, Entity *by, int mod, int location, const char *why)
{
    Vector dir;

    HR_Debug((Actor *)self, why);
    dir = self->origin - by->origin;
    dir.normalize();
    hrPlain = true;
    self->Damage(
        by, by, self->health + 1, self->origin + Vector(0, 0, self->maxs[2] - 8), dir, dir * -1, 0,
        DAMAGE_NO_KNOCKBACK | DAMAGE_BULLET, mod, location
    );
    hrPlain = false;
}

static void HR_Stun(Actor *self, hrState_t *s);
static void HR_KnockDown(Actor *self, hrState_t *s);

static float HR_Secs(cvar_t *cv, float def)
{
    float v = cv ? cv->value : def;
    return v > 0.05f ? v : 0.05f;
}

// dies of it between lo and hi seconds from now (sooner if he was dying sooner already)
static void HR_DieIn(hrState_t *s, float lo, float hi)
{
    int at = HR_Now() + (int)(1000 * (lo + (hi > lo ? (hi - lo) * G_Random() : 0)));
    s->dieAt = s->dieAt && s->dieAt < at ? s->dieAt : at;
}

// what he holds falls from his hands
static void HR_DropWeapon(Actor *self)
{
    Weapon *w = self->GetActiveWeapon(WEAPON_MAIN);
    if (w) {
        w->Drop();
    }
}

// one lung: slower, worse aim, worse as he tires (g_organLungTire seconds to the worst of it)
static void HR_Lung(Actor *self, hrState_t *s)
{
    float tire = (HR_Now() - s->lungAt) / (1000.0f * HR_Secs(g_organLungTire, 60) * (s->tireScale > 0.05f ? s->tireScale : 1.0f));
    float aim  = g_organLungAim ? g_organLungAim->value : 0.5f, speed = g_organLungSpeed ? g_organLungSpeed->value : 0.75f;
    tire       = tire > 1 ? 1 : tire;
    // (at the start the penalties, tired out half as much again)
    aim   = aim * (1.0f - 0.5f * tire);
    speed = speed * (1.0f - 0.33f * tire);
    self->mAccuracy      = s->baseAccuracy * (aim < 0.05f ? 0.05f : aim);
    self->m_fRunAnimRate = s->baseRunRate * (speed < 0.2f ? 0.2f : speed);
}

// down and staying down: he tries, and can't get up; out of the fight, nothing in his hands
static void HR_Pin(Actor *self, hrState_t *s, const char *why)
{
    // (the client shows his wound for as long as it'd take to kill him)
    gi.SendServerCommand(0, "hrdown %d %d %.1f", self->entnum, s->organs, s->dieAt ? (s->dieAt - HR_Now()) / 1000.0f : 60.0f);
    if (g_organKillDowned && g_organKillDowned->integer) {
        Entity *by = G_GetEntity(s->dieBy);
        HR_DropWeapon(self);
        if (by) {
            hrShots[self->entnum].time = 0;
            s->dieAt                   = 0;
            HR_KillNow(self, by, s->dieMod, HITLOC_TORSO_MID, va("%s (counted dead now: g_organKillDowned)", why));
            return;
        }
    }
    HR_DropWeapon(self);
    int now = HR_Now();

    s->pinned = 1;
    if (!s->downedAt || s->upAt) {
        s->downedAt     = now;
        s->upAt         = 0;
        s->getUpHold    = 0;
        s->stunUntil    = 0;
        s->staggerUntil = 0;
        s->getUpYaw     = self->angles[YAW];
        self->velocity  = vec_zero;
    }
    s->getUpAt = now + 600000;
    HR_Debug(self, why);
}

/*
===============
Blood loss (g_bleed, g_bleedScale)

What a round tears open bleeds, by what it tore (the client's word, "hrorgan": the vessels beside his bones,
and how much flesh it went through). Torn flesh and small vessels bleed a few mL a second and slow as it
clots; a torn artery in the arm or the thigh bleeds hundreds of mL a minute and doesn't stop by itself. The
stages are the trauma courses' classes of haemorrhage (ATLS, 10th ed.): past 30% of his blood (class III)
he is weak and confused, aims worse and moves slower; past 40% (class IV) he collapses, and dies of it
(HR_Pin). The subclavian and axillary arteries, and the great vessels at the root of the neck: a few
seconds of shock on his feet, then down, bleeding out within the minute (most such wounds kill before help
comes: Demetriades et al., J Am Coll Surg 1999). A broken thigh bone: he can't stand.
The rates are rough figures from the wound ballistics and combat trauma literature (an untreated femoral
or brachial artery can kill in three to five minutes: Kelly et al., J Trauma 2008; TCCC guidelines);
docs/BRUTAL-GORE.md lists them. g_bleedScale speeds it all up or slows it.
===============
*/
#define HR_BLOOD_ML 5000.0f // an adult man's blood, mL
#define HR_VES_GREAT 1
#define HR_VES_BRACHIAL 2
#define HR_VES_FEMORAL 4
#define HR_VES_MINOR 8
#define HR_FRAC_FEMUR 16
#define HR_FRAC_HUMERUS 32

static cvar_t *g_bleed, *g_bleedScale;

static void HR_Vessels(Actor *self, hrState_t *s, int vessels, int cells, bool rifle)
{
    int now = HR_Now();

    if (!g_bleed) {
        g_bleed      = gi.Cvar_Get("g_bleed", "1", CVAR_ARCHIVE);
        g_bleedScale = gi.Cvar_Get("g_bleedScale", "1", CVAR_ARCHIVE);
    }
    if (!g_bleed->integer || self->IsDead()) {
        return;
    }
    if (!s->bleedTick) {
        s->bleedTick = now ? now : 1;
    }
    // torn flesh: by how much of him the round went through (a rifle round tears a wider track)
    s->bleedSlow += cells * (rifle ? 0.06f : 0.04f);
    if (vessels & HR_VES_MINOR) {
        s->bleedSlow += 6;
    }
    if (vessels & HR_VES_BRACHIAL) {
        s->bleedFast += 9 * (0.7f + 0.6f * G_Random());
    }
    if (vessels & HR_VES_FEMORAL) {
        s->bleedFast += 13 * (0.7f + 0.6f * G_Random());
    }
    if ((vessels & HR_VES_GREAT) && !s->pinned && !s->pinAt) {
        s->bleedFast += 40;
        s->pinAt   = now + 1500 + (int)(3500 * G_Random());
        s->pinSecs = 20 + 25 * G_Random();
        HR_Stun(self, s);
        HR_DropWeapon(self);
        HR_Debug(self, "the subclavian or the great vessels at the root of his neck: a few seconds on his feet");
    }
    if ((vessels & HR_FRAC_FEMUR) && !s->pinned) {
        HR_Pin(self, s, "his thigh bone broken: can't stand");
        return;
    }
    if ((vessels & HR_FRAC_HUMERUS) && !(s->hands & 3)) {
        HR_DropWeapon(self);
        HR_Debug(self, "the bone of his upper arm broken: drops his weapon");
    }
    if (g_hitreact_debug->integer && (vessels || cells)) {
        gi.Printf("hitreact: %d bleeds %.0f mL/s from arteries, %.1f from his wounds (lost %.0f mL)\n", self->entnum, s->bleedFast,
                  s->bleedSlow, s->bloodLost);
    }
}

// once a frame: what his wounds cost him since the last
static void HR_Bleed(Actor *self, hrState_t *s)
{
    int   now = HR_Now();
    float dt, k;

    if (!s->bleedTick || (s->bleedFast <= 0 && s->bleedSlow <= 0.01f) || !g_bleed || !g_bleed->integer) {
        return;
    }
    if (now < s->bleedTick) {
        s->bleedTick = now;
        return;
    }
    dt = (now - s->bleedTick) / 1000.0f;
    if (dt < 0.25f) {
        return;
    }
    s->bleedTick = now;
    k            = g_bleedScale->value > 0 ? g_bleedScale->value : 1;
    s->bloodLost += (s->bleedFast + s->bleedSlow) * dt * k;
    s->bleedSlow *= expf(-dt * k / 90.0f); // (it clots: down by two thirds in a minute and a half)
    if (s->hemo < 1 && s->bloodLost > HR_BLOOD_ML * 0.3f) {
        // class III: weak, confused, his aim and his legs going
        s->hemo = 1;
        if (!s->lungAt) {
            s->baseAccuracy = self->mAccuracy;
            s->baseRunRate  = self->m_fRunAnimRate;
        }
        self->mAccuracy      = s->baseAccuracy * 0.45f;
        self->m_fRunAnimRate = s->baseRunRate * 0.7f;
        HR_Debug(self, va("lost %.0f mL of blood: weak, his aim going", s->bloodLost));
    }
    if (s->hemo < 2 && s->bloodLost > HR_BLOOD_ML * 0.4f && !s->pinned) {
        // class IV: he collapses
        s->hemo = 2;
        HR_DieIn(s, 20, 60);
        HR_Pin(self, s, va("lost %.0f mL of blood: collapses", s->bloodLost));
    }
}

/*
===============
HR_OrganShot

g_organDamage: where the round went decides what it does to him, not only how much it took off.
The brain or the spine in the neck: dead at once. The heart: dead within a second. An artery in
the neck: he locks up and goes down, and dies of it within twenty seconds. The liver: down and
bleeding, out of the fight, alive. Both lungs: down, fighting for air, out of the fight. One lung:
he coughs blood (the client's) and fights on.
===============
*/
static void HR_Vessels(Actor *self, hrState_t *s, int vessels, int cells, bool rifle);

/*
===============
HR_Muscles

The muscles a round tore (the client's Z-Anatomy muscles, "hrorgan"'s fifth word): a torn arm's muscles shake
his aim, a torn thigh or calf slows him, the diaphragm or the muscles between the ribs leave him short of breath
and his aim with it. Each tear again, less each time; treated (G_HitReact_Revive), all of it is taken off.
===============
*/
#define HR_MUS_ARM_L  1
#define HR_MUS_ARM_R  2
#define HR_MUS_LEG_L  4
#define HR_MUS_LEG_R  8
#define HR_MUS_TRUNK  16
#define HR_MUS_BREATH 32

static void HR_Muscles(Actor *self, hrState_t *s, int muscles, bool rifle)
{
    float aim = 1, run = 1;

    if (!muscles || self->IsDead()) {
        return;
    }
    for (int bit = 1; bit <= HR_MUS_BREATH; bit <<= 1) {
        if (!(muscles & bit)) {
            continue;
        }
        const float more = s->muscles & bit ? 0.5f : 1.0f; // (torn there again: it costs him less)
        if (bit & (HR_MUS_ARM_L | HR_MUS_ARM_R)) {
            aim *= 1.0f - (rifle ? 0.28f : 0.18f) * more;
        } else if (bit & (HR_MUS_LEG_L | HR_MUS_LEG_R)) {
            run *= 1.0f - (rifle ? 0.25f : 0.15f) * more;
        } else if (bit & HR_MUS_BREATH) {
            aim *= 1.0f - 0.12f * more;
            run *= 1.0f - 0.10f * more;
        } else {
            aim *= 1.0f - 0.06f * more;
        }
    }
    s->muscles |= muscles;
    if (s->musAim <= 0) {
        s->musAim = s->musRun = 1;
    }
    if (s->musAim * aim < 0.25f) {
        aim = 0.25f / s->musAim;
    }
    if (s->musRun * run < 0.4f) {
        run = 0.4f / s->musRun;
    }
    s->musAim *= aim;
    s->musRun *= run;
    self->mAccuracy *= aim;
    self->m_fRunAnimRate *= run;
    if (s->lungAt) {
        s->baseAccuracy *= aim;     // (the lung's toll is worked out from these: it keeps the muscles' too)
        s->baseRunRate *= run;
    }
    HR_Debug(self, va("muscles torn (%x): aim x%.2f, legs x%.2f", muscles, s->musAim, s->musRun));
}

static void HR_OrganShot(int num, int kinds, int vessels = 0, int cells = 0, int muscles = 0)
{
    Entity    *e, *by;
    Actor     *self;
    hrState_t *s;
    int        now = HR_Now();

    if (!g_organDamage || !g_organDamage->integer || num <= 0 || num >= globals.num_entities
        || !(e = G_GetEntity(num)) || !e->IsSubclassOfActor()) {
        return;
    }
    self = (Actor *)e;
    if ((s = HR_Slot(self)) != NULL) {
        s->wordAt = now ? now : 1;
    }
    if (kinds < 0) {
        // (the client had no body of his to carve it into)
        if (!self->IsDead() && (s = HR_Slot(self)) != NULL && s->pending > 0) {
            HR_Held(self, s);
        }
        return;
    }
    if (!HR_HeadTarget(self) || !hrShots[num].time || now < hrShots[num].time || now - hrShots[num].time > HR_WORD_WAIT + 500) {
        if (g_hitreact_debug->integer) {
            gi.Printf("hitreact: %d organ hit %x not taken (target %d, shot %d ms ago)\n", num, kinds, HR_HeadTarget(self) ? 1 : 0, hrShots[num].time ? now - hrShots[num].time : -1);
        }
        return; // (only of a round the server knows of, a moment ago, from the other side)
    }
    by = G_GetEntity(hrShots[num].by);
    if (!by || !by->IsSubclassOfSentient() || ((Sentient *)by)->m_Team == self->m_Team || !(s = HR_Slot(self))) {
        return;
    }
    s->organs |= kinds;
    s->dieBy  = hrShots[num].by;
    s->dieMod = hrShots[num].mod;
    if (s->pending > 0) {
        // (carved: from here on it is what it hit that counts, and the blood he loses by it)
        s->pending = 0;
        s->bled += hrShots[num].blood;
    }
    HR_Vessels(self, s, vessels, cells, hrShots[num].rifle != 0);
    HR_Muscles(self, s, muscles, hrShots[num].rifle != 0);
    if (kinds & (HR_ORG_BRAIN | HR_ORG_SPINE)) {
        hrShots[num].time = 0;
        HR_KillNow(self, by, hrShots[num].mod, kinds & HR_ORG_BRAIN ? HITLOC_HEAD : HITLOC_NECK,
                   kinds & HR_ORG_BRAIN ? "shot through the brain" : "shot through the spine in his neck");
        return;
    }
    if (kinds & HR_ORG_HEART) {
        // a moment of shock on his feet, and he's dead
        HR_DieIn(s, HR_Secs(g_organHeartMin, 0.5f), HR_Secs(g_organHeartMax, 1.5f));
        HR_DropWeapon(self);
        HR_Stun(self, s);
        HR_Debug(self, "shot through the heart");
        return;
    }
    if (kinds & HR_ORG_NECK) {
        float t = HR_Secs(g_organNeckTime, 20);
        HR_DieIn(s, t * 0.75f, t);
        HR_Pin(self, s, "an artery in his neck: locks up, dies of it");
        return;
    }
    if (kinds & HR_ORG_BACK) {
        // the spine in his back: his legs are gone from under him
        HR_DieIn(s, 25, 60);
        HR_Pin(self, s, "shot through the spine in his back: down for good");
        return;
    }
    if (kinds & HR_ORG_BALLS) {
        // shot in the testicles: down there and then, and he isn't getting up
        HR_DieIn(s, 15, 30);
        HR_Pin(self, s, "shot in the testicles: down for good");
        return;
    }
    bool rifle = hrShots[num].rifle != 0;
    float rb   = g_organRifleBleed ? g_organRifleBleed->value : 0.5f;
    rb         = rb > 0.05f ? (rb < 1 ? rb : 1) : 0.05f;
    if ((s->organs & (HR_ORG_LUNG_L | HR_ORG_LUNG_R)) == (HR_ORG_LUNG_L | HR_ORG_LUNG_R)) {
        float t = HR_Secs(g_organLungsTime, 45);
        HR_DieIn(s, t * 0.8f, t);
        HR_Pin(self, s, "both lungs: down, can't breathe");
    } else if (kinds & (HR_ORG_LIVER | HR_ORG_SPLEEN)) {
        float t = HR_Secs(g_organLiverTime, 75);
        if (rifle) {
            // a rifle round bursts it: down at once, and he bleeds out sooner
            HR_DieIn(s, t * rb * 0.8f, t * rb);
            HR_Pin(self, s, kinds & HR_ORG_LIVER ? "the liver, a rifle round: down, bleeding out" : "the spleen, a rifle round: down, bleeding out");
        } else if (!s->pinAt && !s->pinned) {
            // a pistol round: the shock holds off a few seconds, he fights on, then goes down
            float lo = HR_Secs(g_organAdrenalineMin, 3), hi = HR_Secs(g_organAdrenalineMax, 8);
            s->pinAt   = now + (int)(1000 * (lo + (hi > lo ? (hi - lo) * G_Random() : 0)));
            s->pinSecs = t * (0.8f + 0.2f * G_Random());
            HR_Debug(self, kinds & HR_ORG_LIVER ? "the liver, a pistol round: fights on a few seconds" : "the spleen, a pistol round: fights on a few seconds");
        }
    } else if (kinds & (HR_ORG_KIDNEY_L | HR_ORG_KIDNEY_R)) {
        // the kidneys: the nerve shock buckles his legs at once
        float t = HR_Secs(g_organKidneyTime, 45);
        if (rifle) {
            HR_DieIn(s, t * 0.33f, t);
            HR_Pin(self, s, "a kidney, a rifle round: down, bleeding out");
        } else {
            HR_KnockDown(self, s);
            HR_Stun(self, s);
            if (!s->lungAt) {
                s->lungAt       = now ? now : 1;
                s->tireScale    = 2.0f; // (hurts, doesn't tire him like a lung)
                s->baseAccuracy = self->mAccuracy;
                s->baseRunRate  = self->m_fRunAnimRate;
                HR_Lung(self, s);
            }
            HR_Debug(self, "a kidney, a pistol round: buckles, fights on hurt");
        }
    } else if ((kinds & (HR_ORG_LUNG_L | HR_ORG_LUNG_R)) && !s->lungAt) {
        // impaired: fights on, slower and worse, coughing blood (the client's), tiring (a rifle
        // round's bleed, twice as fast)
        s->lungAt       = now ? now : 1;
        s->tireScale    = rifle ? 0.5f : 1.0f;
        s->baseAccuracy = self->mAccuracy;
        s->baseRunRate  = self->m_fRunAnimRate;
        HR_Lung(self, s);
        HR_Debug(self, "one lung: fights on, coughing blood");
    } else if (kinds & HR_ORG_GUT) {
        // the gut: it doubles him over, then he fights on, slower
        HR_Stun(self, s);
        if (!s->lungAt) {
            s->lungAt       = now ? now : 1;
            s->tireScale    = 3.0f;
            s->baseAccuracy = self->mAccuracy;
            s->baseRunRate  = self->m_fRunAnimRate;
            HR_Lung(self, s);
        }
        HR_Debug(self, "the gut: doubled over, fights on slower");
    }
    if (g_organsOnly && g_organsOnly->integer && g_organBleedOut && g_organBleedOut->value > 0 && !self->IsDead() && !s->pinned
        && s->bled >= g_organBleedOut->value) {
        HR_DieIn(s, 15, 40);
        HR_Pin(self, s, "too many wounds: down, bleeding out");
    }
}

/*
===============
Hands (g_handDisarm)

One hand shot through: he drops his weapon and fights on with his pistol in the other hand (his
right hand gone, the client draws him mirrored). Both: he gives up (HR_Surrender).
===============
*/
static const char *HR_Pistol(Actor *self)
{
    // (global/weapon.scr's names: it takes no model paths)
    if (strstr(self->model.c_str(), "italian") || strstr(self->model.c_str(), "it_")) {
        return "beretta";
    }
    if (self->m_Team == TEAM_AMERICAN) {
        return "colt 45";
    }
    return "walter p38";
}

static void HR_Surrender(Actor *self, hrState_t *s);

static void HR_Hands(Actor *self, hrState_t *s)
{
    s->handDue = 0;
    if (s->pinned || s->dieAt || s->pinAt) {
        HR_DropWeapon(self);
        HR_Debug(self, "a hand shot, and worse: no giving up");
        return;
    }
    if (s->hands == 3) {
        HR_Surrender(self, s);
        return;
    }
    {
        // (nothing that takes two hands; a pistol he has already he keeps. His model stays the one he
        // has: see GiveWeaponAsHeIs)
        Weapon *w = self->GetActiveWeapon(WEAPON_MAIN);
        if (!w || !(w->GetWeaponClass() & WEAPON_CLASS_PISTOL)) {
            HR_DropWeapon(self);
            self->GiveWeaponAsHeIs(HR_Pistol(self));
        }
    }
    s->lefty = (s->hands & 1) ? 1 : 0;
    // (1: mirrored, his right arm hanging. 3: as he is, his left arm hanging)
    gi.SendServerCommand(0, "hrpose %d %d", self->entnum, s->lefty ? 1 : 3);
    HR_Debug(self, s->lefty ? "his right hand shot: pistol in his left" : "his left hand shot: pistol in his right");
}

/*
===============
HR_Surrender

Both hands shot through: he gives up. The game counts him dead at once (as a man down for good,
g_organKillDowned): his death goes through the mission's scripts and the kill counts, and his body
is taken away. A man who looks just like him stands there in his place, hands up, out of the fight
(no AI, nobody's target); kill him, and that's a war crime (the client's count).
===============
*/
static void HR_Surrender(Actor *self, hrState_t *s)
{
    Entity    *by = G_GetEntity(hrShots[self->entnum].by);
    SpawnArgs  args;
    Listener  *l;
    Actor     *a;
    hrState_t *as;

    HR_DropWeapon(self);
    if (!g_surrender || !g_surrender->integer || !by) {
        return;
    }
    args.setArg("model", self->model.c_str());
    args.setArg("origin", va("%f %f %f", self->origin[0], self->origin[1], self->origin[2]));
    args.setArg("angle", va("%f", self->angles[YAW]));
    level.m_bScriptSpawn = true;
    l                    = args.Spawn();
    level.m_bScriptSpawn = false;
    if (!l || !l->isSubclassOf(Actor)) {
        HR_Debug(self, "both hands shot: no stand-in");
        return;
    }
    a = (Actor *)l;
    a->ProcessEvent(EV_Actor_AIOff);
    a->flags |= FL_NOTARGET;
    a->RemoveWeapons();
    if ((as = HR_Slot(a)) != NULL) {
        as->hands       = 3;
        as->surrendered = HR_Now() ? HR_Now() : 1;
        as->runAt       = as->surrendered + 2500 + (int)(G_Random() * 3500);
    }
    gi.SendServerCommand(0, "hrpose %d 2 %d", a->entnum, self->entnum); // (his wounds go onto it)
    HR_Debug(self, va("both hands shot: gives up (stand-in %d), counted dead now", a->entnum));
    // he goes from sight first: nobody sees him die
    self->hideModel();
    self->setSolidType(SOLID_NOT);
    hrShots[self->entnum].time = 0;
    HR_KillNow(self, by, hrShots[self->entnum].mod, HITLOC_R_HAND, "gave up");
    self->PostEvent(EV_Remove, 0.1f);
}

/*
===============
G_HitReact_Captive (g_surrenderFlee)

A man who gave up (HR_Surrender: his AI's off) makes a run for it a few seconds later, when the player
isn't aiming at him, or after ten seconds anyway: away from him, in the game's own panic run (from a
grenade, anim/runto_flee.scr). With nowhere to go, or nowhere further, he puts his hands up again and
tries again later. Out of sight and far enough he's gone. Shot as he runs, it's no war crime.
True: he runs, this frame, and Actor::Think has G_HitReact_CaptiveRun do it.
===============
*/
static bool HR_AimedAt(Actor *self, Player *p)
{
    Vector fwd, d = self->centroid - p->EyePosition();

    d.normalize();
    p->GetViewAngles().AngleVectorsLeft(&fwd);
    return fwd * d > 0.97f;
}

static bool HR_Bolt(Actor *self, hrState_t *s, Player *p)
{
    vec3_t from;
    vec2_t away;

    VectorCopy(p->origin, from);
    away[0] = self->origin[0] - from[0];
    away[1] = self->origin[1] - from[1];
    self->DoForceActivate();
    self->FindPathAway(from, away, 1536);
    if (!self->PathExists() || self->PathComplete()) {
        self->FindPathAway(from, away, 640);
    }
    return self->PathExists() && !self->PathComplete();
}

static void HR_HandsUp(Actor *self, hrState_t *s)
{
    int now = HR_Now();

    s->running     = 0;
    s->unseenAt    = 0;
    s->surrendered = now ? now : 1;
    s->runAt       = now + 4000 + (int)(G_Random() * 5000);
    self->ClearPath();
    self->velocity = vec_zero;
    gi.SendServerCommand(0, "hrpose %d 2", self->entnum);
}

bool G_HitReact_Captive(Actor *self)
{
    hrState_t *s;
    Entity    *e = G_GetEntity(0);
    Player    *p;
    int        now = HR_Now();

    if (g_gametype->integer != GT_SINGLE_PLAYER || !self->edict || self->IsDead() || self->health <= 0
        || !(s = HR_Slot(self)) || !s->surrendered || !e || !e->IsSubclassOfPlayer()) {
        return false;
    }
    if (s->dieAt && now >= s->dieAt) {
        Entity *by = G_GetEntity(s->dieBy);
        s->dieAt   = 0;
        if (by && by->IsSubclassOfSentient()) {
            HR_KillNow(self, by, s->dieMod, HITLOC_TORSO_UPPER, "dies of his wound");
            return false;
        }
    }
    if (s->running) {
        return true;
    }
    p = (Player *)e;
    if (!g_surrenderFlee || !g_surrenderFlee->integer || p->IsDead() || !s->runAt || now < s->runAt || s->pinned
        || (now < s->runAt + 6000 && HR_AimedAt(self, p))) {
        return false;
    }
    if (!HR_Bolt(self, s, p)) {
        s->runAt = now + 4000;
        HR_Debug(self, "gave up: nowhere to run");
        return false;
    }
    s->running = now ? now : 1;
    gi.SendServerCommand(0, "hrpose %d 0", self->entnum);
    HR_Debug(self, "gave up: makes a run for it");
    return true;
}

void G_HitReact_CaptiveRun(Actor *self)
{
    hrState_t *s   = HR_Slot(self);
    Player    *p   = (Player *)G_GetEntity(0);
    int        now = HR_Now();
    float      far2;

    if (!s || !p) {
        return;
    }
    far2 = (self->origin - p->origin).lengthSquared();
    if (far2 > Square(700)
        && !G_SightTrace(p->EyePosition(), vec_zero, vec_zero, self->centroid, p, self, MASK_CANSEE, qfalse, "HR captive")) {
        if (!s->unseenAt) {
            s->unseenAt = now;
        } else if (now - s->unseenAt > 4000) {
            HR_Debug(self, "gave up: got away");
            self->PostEvent(EV_Remove, 0);
            return;
        }
    } else {
        s->unseenAt = 0;
    }
    if (!self->PathExists() || self->PathComplete()) {
        // as far as that way went: on, or he's cornered
        if ((far2 > Square(1400) && !s->unseenAt) || !HR_Bolt(self, s, p)) {
            HR_Debug(self, "gave up: stops, hands up again");
            self->Anim_Stand();
            self->PostThink(false);
            HR_HandsUp(self, s);
            return;
        }
    }
    self->NoPoint();
    self->Anim_RunToFlee(ANIM_MODE_PATH_GOAL);
    self->FaceMotion();
    self->PostThink(false);
}

bool G_HitReact_LooseItem(Entity *ent)
{
    if (g_gametype->integer != GT_SINGLE_PLAYER || !hr_items || !hr_items->integer || !hr_ragdolls
        || !hr_ragdolls->integer) {
        return false;
    }
    ent->edict->s.eFlags |= EF_LOOSE_ITEM;
    return true;
}

// where the client's physics has a dropped thing: it's picked up there
static void HR_PlaceItem(gentity_t *ent)
{
    Entity *e;
    float   v[6];
    int     n, i;

    if (g_gametype->integer != GT_SINGLE_PLAYER || !ent || !ent->entity || gi.Argc() < 8) {
        return;
    }
    n = atoi(gi.Argv(1));
    if (n <= 0 || n >= globals.num_entities || !(e = G_GetEntity(n))) {
        return;
    }
    if (!(e->edict->s.eFlags & EF_LOOSE_ITEM) || e->edict->s.parent != ENTITYNUM_NONE) {
        return; // (picked up meanwhile)
    }
    for (i = 0; i < 6; i++) {
        v[i] = atof(gi.Argv(2 + i));
        if (!(fabs(v[i]) < 65536.0f)) {
            return;
        }
    }
    if (e->movetype != MOVETYPE_NONE) {
        e->setMoveType(MOVETYPE_NONE);
        e->velocity  = vec_zero;
        e->avelocity = vec_zero;
    }
    e->setAngles(Vector(v[3], v[4], v[5]));
    e->setOrigin(Vector(v[0], v[1], v[2]));
}

// can this actor be knocked about at all: a person, with the stock pain think, pain on
static bool HR_CanReact(Actor *self)
{
    if (!g_hitreact || g_hitreact->integer <= 0) {
        return false;
    }
    if (self->IsDead() || self->health <= 0 || self->m_bIsAnimal || self->IsImmortal()) {
        return false;
    }
    if (!self->m_bEnablePain || self->m_bNoLongPain) {
        return false; // (a scripted actor with pain off: the level script is driving him)
    }
    if (self->m_ThinkMap[THINKSTATE_PAIN] != THINK_PAIN) {
        return false; // (someone else's pain think: we can't hold him)
    }
    return true;
}

static bool HR_Blast(int mod)
{
    switch (mod) {
    case MOD_EXPLOSION:
    case MOD_EXPLODEWALL:
    case MOD_GRENADE:
    case MOD_ROCKET:
    case MOD_LANDMINE:
    case MOD_AAGUN:
        return true;
    default:
        return false;
    }
}

// one of ours saved from dying (g_cure.cpp G_Cure_SaveAlly): down, out of the fight, till he's treated
void G_HitReact_Casualty(Actor *self)
{
    hrState_t *s = HR_Slot(self);
    int        now = HR_Now();

    if (!s) {
        return;
    }
    s->dieAt  = 0;
    s->pinAt  = 0;
    s->pinned = 1;
    if (!s->downedAt || s->upAt) {
        s->downedAt = now;
        s->upAt     = 0;
    }
    s->getUpAt   = now + 600000;
    s->stunUntil = s->staggerUntil = 0;
    s->getUpYaw  = self->angles[YAW];
    self->velocity = vec_zero;
    HR_Debug(self, "down, saved: waits for the medic");
}

// treated: every wound gone, up he gets
void G_HitReact_Revive(Actor *self)
{
    hrState_t *s = HR_Slot(self);
    int        now = HR_Now(), id;
    bool       down;

    if (!s) {
        return;
    }
    if (s->lungAt) {
        self->mAccuracy = s->baseAccuracy; // (the lung's toll off him)
        self->m_fRunAnimRate = s->baseRunRate;
    }
    if (s->musAim > 0 && s->musRun > 0) {
        self->mAccuracy /= s->musAim; // (and the torn muscles')
        self->m_fRunAnimRate /= s->musRun;
    }
    if (s->lefty) {
        gi.SendServerCommand(0, "hrpose %d 0", self->entnum);
    }
    down = s->downedAt && !s->upAt;
    id   = s->spawnId;
    memset(s, 0, sizeof(*s));
    s->spawnId = id;
    if (down) {
        s->downedAt = now - HR_DOWN_MS;
        s->getUpAt  = now + 200; // (the client stands him up)
        s->getUpYaw = self->angles[YAW];
    }
    HR_Debug(self, "treated: getting up");
}

// shot through the heart (his organs as the hit reactions know them)
bool G_HitReact_HeartShot(Actor *self)
{
    hrState_t *s = HR_Slot(self);
    return s && (s->organs & HR_ORG_HEART);
}

bool G_HitReact_Downed(Actor *self)
{
    hrState_t *s = HR_Slot(self);
    return s && s->downedAt && !s->upAt;
}

static int HR_GetUpMs(const hrState_t *s)
{
    return s->getUpLen ? s->getUpLen + 100 : HR_GETUP_MS;
}

// knocked off his feet: on the floor a few seconds, then up again
static void HR_KnockDown(Actor *self, hrState_t *s)
{
    int now = HR_Now();

    if (g_hitreact->integer < 2 || s->downedAt || (s->upAt && now < s->upAt + HR_GetUpMs(s) + HR_DOWN_AGAIN)) {
        return;
    }
    s->downedAt     = now;
    s->getUpAt      = now + HR_DOWN_MS + (int)(G_Random() * HR_DOWN_RAND);
    s->upAt         = 0;
    s->stunUntil    = 0;
    s->staggerUntil = 0;
    s->getUpYaw     = self->angles[YAW];
    self->velocity  = vec_zero;
    HR_Debug(self, "knocked down");
}

// shot and still standing: stunned a moment, each hit keeps it going up to HR_STUN_MAX
static void HR_Stun(Actor *self, hrState_t *s)
{
    int now = HR_Now(), until;

    if (s->downedAt || (s->upAt && now < s->upAt + HR_GetUpMs(s))) {
        return; // (on the floor or getting up: the client's physics already has him)
    }
    if (s->stunUntil <= now) {
        s->stunStart = now;
    }
    until = now + HR_STUN_MS + (int)(G_Random() * HR_STUN_RAND);
    if (until > s->stunStart + HR_STUN_MAX) {
        until = s->stunStart + HR_STUN_MAX;
    }
    if (until > s->stunUntil) {
        s->stunUntil = until;
    }
    s->getUpYaw    = self->angles[YAW];
    self->velocity = vec_zero;
    HR_Debug(self, "stunned");
}

// the client's ragdoll is acting this out (single player: its cvars are ours to read)
bool G_HitReact_ClientActs(void)
{
    return g_gametype->integer == GT_SINGLE_PLAYER && hr_ragdolls && hr_ragdolls->integer && hr_living->integer
        && hr_active->integer;
}

/*
===============
G_HitReact_Owns

He's stunned, down or getting up as a ragdoll: the stock pain script must not play as well. It
had him sink to his knees, fall back and lie there on its own clock (moving his game body with
its animations) under a ragdoll doing something else, and he snapped into it when that was over.
===============
*/
bool G_HitReact_Owns(Actor *self)
{
    return G_HitReact_ClientActs() && G_HitReact_Holding(self);
}

// what the stock pain script does besides the animation (anim/pain.scr painglobals)
static void HR_PainGlobals(Actor *self, hrState_t *s, int location)
{
    int now = HR_Now();

    if (location == HITLOC_HEAD || location == HITLOC_HELMET) {
        self->ProcessEvent(Event("pophelmet"));
    }
    if (now >= s->nextSay && location != HITLOC_NECK && !(s->organs & (HR_ORG_NECK | HR_ORG_SPINE))) {
        if (!self->m_bDoAI) {
            // (he gave up: he doesn't think, so his face never moves on from the first moment of a cry, and
            // the client began it anew in every frame, a rattling noise from where he stood)
            s->nextSay = now + 1500 + (int)(G_Random() * 750);
            self->Sound("snd_den_pain_generic");
            return;
        }
        Event say("setsay");
        s->nextSay = now + 1000 + (int)(G_Random() * 750);
        say.AddString("pain_generic");
        self->ProcessEvent(say);
    }
}

void G_HitReact_Pain(Actor *self, Event *ev)
{
    hrState_t *s;
    Entity    *attacker;
    float      damage;
    int        mod;

    if (!HR_CanReact(self) || (s = HR_Slot(self)) == NULL || ev->NumArgs() < 9) {
        return;
    }
    attacker = ev->GetEntity(1);
    damage   = ev->GetFloat(2);
    mod      = ev->GetInteger(9);
    if (damage <= 0 || mod == MOD_NONE || mod == MOD_FALLING || mod == MOD_CRUSH || mod == MOD_CRUSH_EVERY_FRAME
        || mod == MOD_ON_FIRE) {
        return;
    }
    if (!attacker || attacker == self || !attacker->IsSubclassOfSentient()) {
        return;
    }
    // (a teammate's stray shot: the stock pain ignores it too, Actor::HandlePain)
    if (self->IsTeamMate(static_cast<Sentient *>(attacker))) {
        return;
    }
    if (G_HitReact_ClientActs()) {
        HR_PainGlobals(self, s, ev->NumArgs() >= 10 ? ev->GetInteger(10) : HITLOC_GENERAL);
    }
    if (HR_Blast(mod)) {
        HR_KnockDown(self, s);
        return;
    }
    if (G_HitReact_ClientActs() && ev->NumArgs() >= 10 && (damage * 2 > G_Random() * 100 || G_HitReact_JustMaimed(self))) {
        // shot in the leg: he goes down, as often as the stock script brought him to his knees
        switch (ev->GetInteger(10)) {
        case HITLOC_R_LEG_UPPER:
        case HITLOC_L_LEG_UPPER:
        case HITLOC_R_LEG_LOWER:
        case HITLOC_L_LEG_LOWER:
        case HITLOC_R_FOOT:
        case HITLOC_L_FOOT:
            HR_KnockDown(self, s);
            if (s->downedAt) {
                if (s->maimedAt == HR_Now()) {
                    s->getUpAt += 5000; // (not soon up again on that leg)
                }
                return;
            }
            break;
        default:
            break;
        }
    }
    if (G_HitReact_ClientActs() && hr_flinch && hr_flinch->integer) {
        // the client flinches him and eases him back into this: his own pain, not held
        return;
    }
    HR_Stun(self, s);
}

void G_HitReact_Killed(Actor *self)
{
    hrState_t *s = HR_Slot(self);

    if (s) {
        int id = s->spawnId;
        memset(s, 0, sizeof(*s));
        s->spawnId = id;
    }
    if (self->edict) {
        self->edict->s.eFlags &= ~(EF_HR_STUNNED | EF_HR_DOWNED);
    }
}

bool G_HitReact_Holding(Actor *self)
{
    hrState_t *s;
    int        now = HR_Now();

    if (self->IsDead() || (s = HR_Slot(self)) == NULL) {
        return false;
    }
    // (every time is 0 when not set: level time starts at 0, so "now < 0 + slack" must not count)
    return (s->stunUntil && now < s->stunUntil + HR_SLACK) || (s->staggerUntil && now < s->staggerUntil + HR_SLACK)
        || (s->downedAt && !s->upAt) || (s->upAt && now < s->upAt + HR_GetUpMs(s))
        || (s->getUpHold && now < s->getUpHold);
}

void G_HitReact_Think(Actor *self)
{
    hrState_t *s;
    int        now = HR_Now();
    int        flags;

    if (!self->edict) {
        return;
    }
    if (self->IsDead()) {
        // (EF_HR_DOWNED on the dead: laid where his ragdoll's hips are, HR_PlaceBody)
        self->edict->s.eFlags &= ~EF_HR_STUNNED;
        return;
    }
    if ((s = HR_Slot(self)) == NULL) {
        self->edict->s.eFlags &= ~(EF_HR_STUNNED | EF_HR_DOWNED);
        return;
    }
    if (s->pending > 0 && (now < s->pendAt || now - s->pendAt > HR_WORD_WAIT)) {
        HR_Held(self, s);
        if (self->IsDead()) {
            return;
        }
    }
    if (s->neckDue) {
        // the throat, as the server's hit test has it: the artery (the client's word may still make it the spine)
        s->neckDue = 0;
        if (!s->pinned && !(s->organs & (HR_ORG_NECK | HR_ORG_SPINE | HR_ORG_BRAIN)) && hrShots[self->entnum].time) {
            HR_OrganShot(self->entnum, HR_ORG_NECK);
            if (self->IsDead()) {
                return;
            }
        }
    }
    // (through his hand and into his throat: what else that round did comes first, he doesn't give up dying)
    if (s->handDue && (!hr_gore->integer || s->wordAt > s->handAt || now < s->handAt || now - s->handAt > 500)) {
        HR_Hands(self, s);
        if (self->IsDead()) {
            return;
        }
    }
    if (s->surrendered) {
        // hands up: no weapon, no moves (the client draws him so)
        if (self->GetActiveWeapon(WEAPON_MAIN)) {
            self->RemoveWeapons();
        }
        self->velocity = vec_zero;
    }
    HR_Bleed(self, s);
    if (self->IsDead()) {
        return;
    }
    if (s->pinAt && now >= s->pinAt && !s->pinned) {
        s->pinAt = 0;
        HR_DieIn(s, s->pinSecs * 0.9f, s->pinSecs);
        HR_Pin(self, s, "the shock's worn off: down, bleeding out");
        if (self->IsDead()) {
            return;
        }
    }
    if (!HR_CanReact(self)) {
        // off, or an actor we leave alone (pain off, scripted, animal...): never held
        if (s->passable && self->getContents() == CONTENTS_WEAPONCLIP) {
            self->setContentsSolid();
            self->link();
        }
        memset(s, 0, sizeof(*s));
        s->spawnId = HR_SpawnId(self);
        self->edict->s.eFlags &= ~(EF_HR_STUNNED | EF_HR_DOWNED);
        return;
    }

    if (s->dieAt && now >= s->dieAt) {
        Entity *by = G_GetEntity(s->dieBy);
        s->dieAt   = 0;
        if (by && by->IsSubclassOfSentient()) {
            HR_KillNow(self, by, s->dieMod, s->organs & HR_ORG_NECK ? HITLOC_NECK : HITLOC_TORSO_UPPER, "dies of his wound");
            return;
        }
    }
    if (s->lungAt && !s->pinned && (now - s->lungAt) % 1000 < 60) {
        HR_Lung(self, s); // (tiring)
    }
    if (s->pinned) {
        // out of the fight: he stays down (he tries, the client shows it)
        if (!s->downedAt || s->upAt) {
            s->downedAt = now;
            s->upAt     = 0;
        }
        s->getUpAt = now + 600000;
    }
    // time to get up: the client stands him up (HitReact's get-up), still held meanwhile
    if (s->downedAt && !s->upAt && now >= s->getUpAt) {
        s->upAt      = now;
        s->getUpHold = now + HR_GETUP_MS + 2000;
        s->getUpLen  = 0; // (the client may wait for him to lie still first)
        HR_Debug(self, "getting up");
    }
    if (s->upAt && now >= s->upAt + HR_GetUpMs(s) && now >= s->getUpHold) {
        s->downedAt = s->getUpAt = s->upAt = s->getUpHold = 0;
        HR_Debug(self, "up");
    }

    flags = self->edict->s.eFlags & ~(EF_HR_STUNNED | EF_HR_DOWNED);
    if (now < s->stunUntil) {
        flags |= EF_HR_STUNNED;
    }
    if (s->downedAt && !s->upAt) {
        flags |= EF_HR_DOWNED;
    }
    self->edict->s.eFlags = flags;

    // knocked down and lying there, alive: his game body (which follows the ragdoll,
    // HR_PlaceBody) doesn't stand in the player's way as an invisible man; bullets still find
    // him (MASK_SHOT has CONTENTS_WEAPONCLIP, the player's MASK_PLAYERSOLID doesn't). Solid
    // again once he's up and nobody stands inside him.
    if (s->downedAt && !s->upAt) {
        if (!s->passable && self->getContents() == CONTENTS_NOBOTCLIP) {
            self->setContents(CONTENTS_WEAPONCLIP);
            self->link(); // (the client only hears of it so: till he next moved, it still had the player walk into him)
            s->passable = 1;
            HR_Debug(self, "walk-through while down");
        }
    } else if (s->passable) {
        trace_t tr = G_Trace(self->origin, self->mins, self->maxs, self->origin, self, CONTENTS_BODY, qfalse, "HR passable");
        if (!tr.startsolid && !tr.allsolid) {
            if (self->getContents() == CONTENTS_WEAPONCLIP) {
                self->setContentsSolid();
                self->link();
            }
            s->passable = 0;
            HR_Debug(self, "solid again");
        }
    }

    if (G_HitReact_Holding(self)) {
        // held where he is, facing the way he was (or the way the get-up turned him)
        self->velocity[0] = self->velocity[1] = 0;
        if (self->velocity[2] > 0) {
            self->velocity[2] = 0;
        }
        if (s->getUpHold && now < s->getUpHold) {
            self->setAngles(Vector(0, s->getUpYaw, 0));
        }
        // and in pain, which keeps him from fighting or walking (Actor::Think_Pain holds the state)
        // (only if nothing has it at the pain level already; a higher level, the noclip
        // failsafe, still goes first)
        if (self->m_ThinkStates[THINKLEVEL_PAIN] != THINKSTATE_PAIN
            && self->m_ThinkStates[THINKLEVEL_KILLED] == THINKSTATE_VOID) {
            self->SetThinkState(THINKSTATE_PAIN, THINKLEVEL_PAIN);
        }
    }
}

/*
===============
Client commands from the cgame's HitReact (cg_hitreact.cpp)

"hrfell <entity>"              stunned and shoved over: knock him down
"hrdownpos <entity> <x> <y> <z>"  his body staggered, fell or was thrown to there: his game body
                               goes with it
"hrstagger <entity>"           the stun is over but he's still reeling: hold him a moment
"hrgetupyaw <entity> <yaw> [<x> <y> <ms>]"  getting up he faces this way, there, for that long

Single player only: in multiplayer every client runs its own ragdolls, and their positions
would fight. There the server's timers alone decide.
===============
*/
static Actor *HR_CommandTarget(gentity_t *ent, int argc, hrState_t **slot)
{
    Entity *e;
    Actor  *a;
    int     n;

    if (!g_hitreact || g_hitreact->integer <= 0 || g_gametype->integer != GT_SINGLE_PLAYER) {
        return NULL;
    }
    if (!ent || !ent->entity || gi.Argc() < argc) {
        return NULL;
    }
    n = atoi(gi.Argv(1));
    if (n <= 0 || n >= globals.num_entities) {
        return NULL;
    }
    e = G_GetEntity(n);
    if (!e || !e->IsSubclassOfActor()) {
        return NULL;
    }
    a = static_cast<Actor *>(e);
    if (a->IsDead() || a->health <= 0 || !HR_CanReact(a)) {
        return NULL;
    }
    *slot = HR_Slot(a);
    return *slot ? a : NULL;
}

// move his game body to (x, y), as a man walks: up a step, across, down; never off a ledge
static void HR_MoveTo(Actor *a, float x, float y, float maxDist)
{
    Vector  start = a->origin, up, across, down, to(x, y, a->origin[2]);
    trace_t tr;
    int     mask = MASK_PATHSOLID | CONTENTS_PLAYERCLIP | CONTENTS_MONSTERCLIP;

    if ((to - start).length() > maxDist) {
        return;
    }
    up = start;
    up[2] += HR_STEP;
    tr = G_Trace(start, a->mins, a->maxs, up, a, mask, qfalse, "HR_MoveTo up");
    if (tr.startsolid || tr.allsolid) {
        return;
    }
    up     = tr.endpos;
    across = to;
    across[2] = up[2];
    tr = G_Trace(up, a->mins, a->maxs, across, a, mask, qfalse, "HR_MoveTo across");
    if (tr.startsolid || tr.allsolid) {
        return;
    }
    across = tr.endpos;
    down   = across;
    down[2] -= HR_STEP + 24;
    tr = G_Trace(across, a->mins, a->maxs, down, a, mask, qfalse, "HR_MoveTo down");
    if (tr.startsolid || tr.allsolid || tr.fraction >= 1.0f) {
        return; // (nothing under him there: his body stays on this side of the ledge)
    }
    a->setOrigin(Vector(tr.endpos));
}

/*
===============
HR_PlaceBody

Off his feet, his game body is wherever the ragdoll's hips are (at), standing on the floor under
them: over a ledge, down stairs, across the yard from a blast. Not walked there: what is between
is no matter, the ragdoll went that way. If there's no room for him just there (against a wall),
the nearest place there is; none, or only on top of the player: he's asked again in a moment.
===============
*/
static void HR_PlaceBody(Actor *a, const Vector& at)
{
    static const float round[17][2] = {
        {0,   0  },
        {10,  0  }, {-10, 0  }, {0,   10 }, {0,   -10},
        {10,  10 }, {-10, 10 }, {10,  -10}, {-10, -10},
        {24,  0  }, {-24, 0  }, {0,   24 }, {0,   -24},
        {20,  20 }, {-20, 20 }, {20,  -20}, {-20, -20}
    };
    // (not other people, alive or dead: he may lie across them)
    const int mask   = CONTENTS_SOLID | CONTENTS_FENCE | CONTENTS_PLAYERCLIP | CONTENTS_MONSTERCLIP;
    Entity   *player = G_GetEntity(0);

    if (a->getContents() != CONTENTS_NOBOTCLIP) {
        player = NULL; // (down or dead, the player walks through him: he needn't keep clear)
    }
    for (int i = 0; i < 17; i++) {
        Vector  from(at[0] + round[i][0], at[1] + round[i][1], at[2] + HR_STEP), to = from;
        Vector  old = a->origin;
        trace_t tr;

        to[2] -= 512;
        tr = G_Trace(from, a->mins, a->maxs, to, a, mask, qfalse, "HR_PlaceBody");
        if (tr.startsolid || tr.allsolid || tr.fraction >= 1.0f) {
            continue;
        }
        if ((Vector(tr.endpos) - old).length() < 2) {
            if (a->IsDead() && a->edict) {
                a->edict->s.eFlags |= EF_HR_DOWNED;
            }
            return; // (there already)
        }
        if (player && !a->m_bNoPlayerCollision && tr.endpos[0] + a->maxs[0] >= player->absmin[0]
            && tr.endpos[0] + a->mins[0] <= player->absmax[0] && tr.endpos[1] + a->maxs[1] >= player->absmin[1]
            && tr.endpos[1] + a->mins[1] <= player->absmax[1] && tr.endpos[2] + a->maxs[2] >= player->absmin[2]
            && tr.endpos[2] <= player->absmax[2]) {
            continue; // (the player would be stuck in him)
        }
        if (player) {
            a->SafeSetOrigin(tr.endpos);
        } else {
            a->setOrigin(Vector(tr.endpos));
        }
        if (a->IsDead() && a->edict) {
            // (the client builds him again about this place, not his death animation's: after a
            // load, or back in sight)
            a->edict->s.eFlags |= EF_HR_DOWNED;
        }
        if (g_hitreact_debug && g_hitreact_debug->integer) {
            gi.Printf("hitreact: %d carried %.0f units to %.0f %.0f %.0f\n", a->entnum, (a->origin - old).length(),
                      a->origin[0], a->origin[1], a->origin[2]);
        }
        return;
    }
}

// there on foot; or, if the player, a ledge or a step was in the way, put there all the same (left
// behind, he was dragged back to where he'd been shot, and stood there unseen)
static void HR_GoTo(Actor *a, float x, float y, float maxDist)
{
    Vector to(x, y, 0);

    HR_MoveTo(a, x, y, maxDist);
    to[2] = a->origin[2];
    if ((to - a->origin).length() > 24) {
        HR_PlaceBody(a, to);
    }
}

// a dead man of the client's: his ragdoll lies somewhere else than where he was shot
static Actor *HR_DeadTarget(gentity_t *ent, int argc)
{
    Entity *e;
    int     n;

    if (!g_hitreact || g_hitreact->integer <= 0 || g_gametype->integer != GT_SINGLE_PLAYER || !ent || !ent->entity
        || gi.Argc() < argc || (n = atoi(gi.Argv(1))) <= 0 || n >= globals.num_entities) {
        return NULL;
    }
    e = G_GetEntity(n);
    if (!e || !e->IsSubclassOfActor() || !(e->edict->s.eFlags & EF_DEAD) || e->bindmaster
        || e->edict->s.parent != ENTITYNUM_NONE) {
        return NULL;
    }
    return static_cast<Actor *>(e);
}

qboolean G_HitReact_ClientCommand(gentity_t *ent, const char *cmd)
{
    hrState_t *s = NULL;
    Actor     *a;
    int        now = HR_Now();

    if (!Q_stricmp(cmd, "hrfell")) {
        if ((a = HR_CommandTarget(ent, 2, &s)) != NULL && !s->downedAt
            && ((s->stunUntil && now < s->stunUntil + 1000) || (s->staggerUntil && now < s->staggerUntil + 1000))) {
            s->staggerUntil = 0;
            HR_KnockDown(a, s);
        }
        return qtrue;
    }
    if (!Q_stricmp(cmd, "hrwarcrimes")) {
        // the client's tally of war crimes: kept in the game's variables, so a save keeps it
        if (g_gametype->integer == GT_SINGLE_PLAYER && gi.Argc() >= 2 && !strcmp(gi.Argv(1), "?")) {
            // (the client asks, once it's up: a count sent as he came in can arrive before it is)
            ScriptVariable *v = game.Vars()->GetVariable("brutal_warcrimes");
            gi.SendServerCommand(ent - g_entities, "hrwarcount %d", v ? v->intValue() : 0);
        } else if (g_gametype->integer == GT_SINGLE_PLAYER && gi.Argc() >= 2) {
            game.Vars()->SetVariable("brutal_warcrimes", atoi(gi.Argv(1)));
            if (g_hitreact_debug->integer) {
                gi.Printf("hitreact: war crimes now %s\n", gi.Argv(1));
            }
        }
        return qtrue;
    }
    if (!Q_stricmp(cmd, "hrhead")) {
        HR_HeadShot(gi.Argc() >= 2 ? atoi(gi.Argv(1)) : 0);
        return qtrue;
    }
    if (!Q_stricmp(cmd, "hrorgantest")) {
        // (g_hitreact_debug only: as if the player had just shot him through those organs)
        int n = gi.Argc() >= 3 ? atoi(gi.Argv(1)) : 0;
        if (g_hitreact_debug->integer && ent && ent->entity && n > 0 && n < MAX_GENTITIES) {
            Entity *t = n < globals.num_entities ? G_GetEntity(n) : NULL;
            gi.Printf("hitreact: organ test on %d (%s)\n", n, t ? t->getClassname() : "nothing");
            hrShots[n].time = HR_Now();
            hrShots[n].by   = ent->entity->entnum;
            hrShots[n].mod   = MOD_BULLET;
            hrShots[n].rifle = gi.Argc() >= 4 ? atoi(gi.Argv(3)) : 1;
            HR_OrganShot(n, atoi(gi.Argv(2)));
        }
        return qtrue;
    }
    if (!Q_stricmp(cmd, "hrfiretest")) {
        // (g_hitreact_debug only: the player's gun fires once, as from the fire button)
        if (g_hitreact_debug->integer && ent && ent->entity && ent->entity->IsSubclassOfPlayer()) {
            Player *pl = (Player *)ent->entity;
            Weapon *w  = pl->GetActiveWeapon(WEAPON_MAIN);
            gi.Printf("FIRETEST: %s\n", w ? w->getName().c_str() : "no weapon");
            if (w) {
                w->Fire(FIRE_PRIMARY);
            }
        }
        return qtrue;
    }
    if (!Q_stricmp(cmd, "hrtracetest")) {
        // (g_hitreact_debug only: a round from the player's eye at an entity's middle, as BulletAttack traces it)
        int first = gi.Argc() >= 2 ? atoi(gi.Argv(1)) : 0, n;
        for (n = first ? first : 1; n < (first ? first + 1 : globals.num_entities); n++) {
        Entity *t = n > 0 && n < globals.num_entities ? G_GetEntity(n) : NULL;
        if (!first && (!t || !t->IsSubclassOfActor())) {
            continue;
        }
        if (g_hitreact_debug->integer && ent && ent->entity && t && ent->entity->IsSubclassOfPlayer()) {
            Player *pl = (Player *)ent->entity;
            Vector  from = pl->EyePosition(), dir = t->centroid - from, to;
            float   dist = dir.normalize();
            trace_t tr;
            to = from + dir * (dist + 2048);
            gi.DeepShooter(pl->entnum);
            tr = G_Trace(from, vec_zero, vec_zero, to, pl, MASK_SHOT_TRIG, false, "hrtracetest", true);
            gi.DeepShooter(-1);
            gi.Printf("TRACETEST: at %d, %.0f units: hit %d (%s) at %.0f units, location %d\n", n, dist, tr.entityNum,
                      tr.ent && tr.ent->entity ? tr.ent->entity->getClassname() : "-", tr.fraction * (dist + 2048), tr.location);
        }
        }
        return qtrue;
    }
    if (!Q_stricmp(cmd, "hrstuntest")) {
        // (g_hitreact_debug only: as if the player had just shot him and he's still standing)
        int     n = gi.Argc() >= 2 ? atoi(gi.Argv(1)) : 0;
        Entity *t = n > 0 && n < globals.num_entities ? G_GetEntity(n) : NULL;
        if (g_hitreact_debug->integer && ent && ent->entity && t && t->IsSubclassOfActor() && !t->deadflag) {
            hrState_t *st = HR_Slot((Actor *)t);
            gi.Printf("hitreact: stun test on %d\n", n);
            hrShots[n].time = HR_Now();
            hrShots[n].by   = ent->entity->entnum;
            hrShots[n].mod  = MOD_BULLET;
            if (st) {
                HR_Stun((Actor *)t, st);
            }
        }
        return qtrue;
    }
    if (!Q_stricmp(cmd, "hrhandtest")) {
        // (g_hitreact_debug only: as if the player had just shot his hand: 1 right, 2 left, 3 both)
        int     n = gi.Argc() >= 3 ? atoi(gi.Argv(1)) : 0, b = gi.Argc() >= 3 ? atoi(gi.Argv(2)) : 0;
        Entity *t = n > 0 && n < globals.num_entities ? G_GetEntity(n) : NULL;
        if (g_hitreact_debug->integer && ent && ent->entity && t && t->IsSubclassOfSentient()) {
            gi.Printf("hitreact: hand test on %d (%s): %d\n", n, t->getClassname(), b);
            hrShots[n].time = HR_Now();
            hrShots[n].by   = ent->entity->entnum;
            hrShots[n].mod  = MOD_BULLET;
            if (b & 1) {
                G_HitReact_Hand((Sentient *)t, ent->entity, HITLOC_R_HAND, MOD_BULLET);
            }
            if (b & 2) {
                G_HitReact_Hand((Sentient *)t, ent->entity, HITLOC_L_HAND, MOD_BULLET);
            }
        }
        return qtrue;
    }
    if (!Q_stricmp(cmd, "hrblastwound")) {
        // a blast he lived through tore this much off him (the client's count of voxels): it bleeds
        int n = gi.Argc() >= 3 ? atoi(gi.Argv(1)) : 0;
        Entity *t = n > 0 && n < globals.num_entities ? G_GetEntity(n) : NULL;
        hrState_t *hs;
        if (t && t->IsSubclassOfActor() && !((Actor *)t)->IsDead() && !((Actor *)t)->m_bIsAnimal && (hs = HR_Slot((Actor *)t)) != NULL) {
            int cells = atoi(gi.Argv(2));
            HR_Vessels((Actor *)t, hs, 0, cells / 3, false); // (shrapnel and burns: a shallow wound over a wide one)
            // (torn wide open he's down; less, it's by chance, more likely the more it took)
            if (cells > 900 && !hs->pinned && G_Random() < (cells - 900) / 900.0f) {
                HR_DieIn(hs, 30, 90);
                HR_Pin((Actor *)t, hs, "torn open by a blast: down");
            }
        }
        return qtrue;
    }
    if (!Q_stricmp(cmd, "hrorgan")) {
        if (gi.Argc() >= 3) {
            HR_OrganShot(atoi(gi.Argv(1)), atoi(gi.Argv(2)), gi.Argc() >= 5 ? atoi(gi.Argv(3)) : 0, gi.Argc() >= 5 ? atoi(gi.Argv(4)) : 0,
                         gi.Argc() >= 6 ? atoi(gi.Argv(5)) : 0);
        }
        return qtrue;
    }
    if (!Q_stricmp(cmd, "brgrenade")) {
        if (g_gametype->integer == GT_SINGLE_PLAYER || 1) {
            if (ent && ent->entity && ent->entity->IsSubclassOfPlayer()) {
                HR_QuickGrenadeStart((Player *)ent->entity);
            }
        }
        return qtrue;
    }
    if (!Q_stricmp(cmd, "brprone")) {
        // the prone key (cgame "prone", bound to Z): down onto his belly, or back up
        int c = ent ? (int)(ent - g_entities) : -1;
        if (c >= 0 && c < MAX_CLIENTS) {
            hrProne[c].want = !hrProne[c].want;
        }
        return qtrue;
    }
    if (!Q_stricmp(cmd, "hritem")) {
        HR_PlaceItem(ent);
        return qtrue;
    }
    if (!Q_stricmp(cmd, "hrdownpos")) {
        if ((a = HR_CommandTarget(ent, 5, &s)) != NULL && s->downedAt) {
            // (down, or told to get up but still rolling)
            HR_PlaceBody(a, Vector(atof(gi.Argv(2)), atof(gi.Argv(3)), atof(gi.Argv(4))));
        } else if ((a = HR_CommandTarget(ent, 4, &s)) != NULL
            && ((s->downedAt && !s->upAt) || (s->stunUntil && now < s->stunUntil + 1500)
                || (s->staggerUntil && now < s->staggerUntil + 1500))) {
            HR_GoTo(a, atof(gi.Argv(2)), atof(gi.Argv(3)), 128);
        } else if ((a = HR_DeadTarget(ent, 5)) != NULL) {
            // (dead, or dying: his body where his ragdoll is. Left where he was shot, the ragdoll made
            // anew when he came back into sight lay there again)
            HR_PlaceBody(a, Vector(atof(gi.Argv(2)), atof(gi.Argv(3)), atof(gi.Argv(4))));
        }
        return qtrue;
    }
    if (!Q_stricmp(cmd, "hrcrush")) {
        // down across the edge of a lift as it comes down on him
        if ((a = HR_CommandTarget(ent, 2, &s)) != NULL && s->downedAt) {
            HR_Debug(a, "caught in a lift");
            a->Damage(world, world, a->health + 1000, a->origin, vec_zero, vec_zero, 0, DAMAGE_NO_ARMOR, MOD_CRUSH);
        }
        return qtrue;
    }
    if (!Q_stricmp(cmd, "hrstagger")) {
        if ((a = HR_CommandTarget(ent, 2, &s)) != NULL && !s->downedAt && s->stunUntil
            && now < s->stunUntil + HR_STAGGER_MAX) {
            int until = now + 500;
            if (until > s->stunUntil + HR_STAGGER_MAX) {
                until = s->stunUntil + HR_STAGGER_MAX;
            }
            if (until > s->staggerUntil) {
                s->staggerUntil = until;
            }
        }
        return qtrue;
    }
    if (!Q_stricmp(cmd, "hrgetupyaw")) {
        if ((a = HR_CommandTarget(ent, 3, &s)) != NULL && s->downedAt) {
            // (the get-up from now: the client may have waited for him to lie still)
            if (s->upAt) {
                s->upAt = now;
            }
            s->getUpYaw  = AngleNormalize360(atof(gi.Argv(2)));
            if (gi.Argc() >= 6) {
                // (by one of his animations: held till it's done)
                s->getUpLen = atoi(gi.Argv(5));
                s->getUpLen = s->getUpLen < 1000 ? 1000 : s->getUpLen > 8000 ? 8000 : s->getUpLen;
            }
            s->getUpHold = now + HR_GetUpMs(s) - (s->getUpLen ? 0 : 400);
            a->setAngles(Vector(0, s->getUpYaw, 0));
            if (gi.Argc() >= 5) {
                HR_GoTo(a, atof(gi.Argv(3)), atof(gi.Argv(4)), 96);
            }
        }
        return qtrue;
    }
    return qfalse;
}

/*
===============
G_HitReact_ClientBegin

He's in, on a new level or from a save: the client gets the war crime tally back ("hrwarcount").
A mission's first level starts the tally again, once: the game's variables (kept in a save, and
from level to level) remember which first level last did, so a save of it doesn't start it again.
===============
*/
void G_HitReact_ClientBegin(gentity_t *ent)
{
    ScriptVariable *v;
    int             n = 0;
    const char     *base;
    char            name[MAX_QPATH];
    size_t          len;

    if (g_gametype->integer != GT_SINGLE_PLAYER || !ent || !ent->client) {
        return;
    }
    base = strrchr(level.mapname.c_str(), '/');
    Q_strncpyz(name, base ? base + 1 : level.mapname.c_str(), sizeof(name));
    len = strlen(name);
    if (len > 4 && !Q_stricmp(name + len - 4, ".bsp")) {
        name[len -= 4] = 0;
    }
    // (a mission's first level: m1l1, or m3l1a where the first is in parts)
    if (len >= 3 && (name[len - 1] == 'a' || name[len - 1] == 'A') && name[len - 2] == '1'
        && (name[len - 3] == 'l' || name[len - 3] == 'L')) {
        len--;
    }
    const bool first = len >= 2 && name[len - 1] == '1' && (name[len - 2] == 'l' || name[len - 2] == 'L');
    G_Cure_MissionStart(name, first);
    G_Squad_LevelStart();
    if (first) {
        v = game.Vars()->GetVariable("brutal_warcrimes_from");
        if (!v || Q_stricmp(v->stringValue().c_str(), name)) {
            game.Vars()->SetVariable("brutal_warcrimes", 0);
            game.Vars()->SetVariable("brutal_warcrimes_from", name);
        }
    }
    v = game.Vars()->GetVariable("brutal_warcrimes");
    if (v) {
        n = v->intValue();
    }
    if (g_hitreact_debug && g_hitreact_debug->integer) {
        gi.Printf("hitreact: war crimes %d (map %s)\n", n, name);
    }
    gi.SendServerCommand(ent - g_entities, "hrwarcount %d", n);
}
