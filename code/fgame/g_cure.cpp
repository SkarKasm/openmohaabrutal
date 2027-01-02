/*
===========================================================================
Brutally MoHAA: the advanced medical system (the CURE menu on N)

Off unless g_cure is 1, which only the launchers that start the game with it set ("... advanced
medical.bat" in the game folder: +set g_cure 1). It isn't kept in the config, so the usual
launchers start the game without it.
Single player only.

Inspired by the CURE screen of Metal Gear Solid 3 (https://metalgear.fandom.com/wiki/CURE):
each wound the player takes is kept, and treated step by step with what he carries, while the
game goes on around him.

Wounds, from the damage he takes (Player::ArmorDamage):
  gunshot    a bullet; it may stay in him (pistol and submachine gun rounds more often than rifle
             rounds, which tend to go through) and must come out before the wound is closed
  shrapnel   a grenade, a shell, a rocket: one small metal fragment left in him (two from a close
             one), bleeding a little; blasts tear nothing of his body
  burn       fire
  fracture   a fall, or a heavy round through a limb: a broken leg slows him until it's splinted

What each one does until it's treated (and pain: each wound hurts; hurt enough, he moves slower,
until morphine):
  bleeding   health lost every second, by how bad it is: a round through the neck or the thigh
             can open an artery (about a hit point a second), most bleed far less
  dirt       an open wound not disinfected within two minutes is infected: it drains him slowly,
             until it's disinfected
  fracture   a broken leg: he moves at 60%

What he carries is a US Army company aidman's kit of 1944 (the Medical Department enlisted man's
pouches, Kit, Medical Private's 9712000, as med-dept.com lists it, with the morphine, sulfa and
splints the aidmen carried besides, and a suture set and dried plasma from the battalion aid
station's stores): small and large Carlisle first-aid dressings, compressed gauze bandage,
triangular bandage, adhesive plaster and stickbands, field tourniquet, iodine swabs, sulfanilamide
powder, sulfadiazine tablets, canteen water, morphine syrettes, the burn injury set, the eye
dressing set, wire ladder splints, the suture set, dried plasma, halazone tablets, emergency
medical tags and a pencil; bandage scissors, safety pins and forceps, which aren't used up.

A wound's steps, in the order MGS3's CURE gives a gunshot (out with it, disinfect, stop the
bleeding, close it, cover it), each taking a few seconds while the game goes on:
  1 extract       the bullet or fragments out with the forceps (if it stayed in)
  2 iodine        an iodine swab round the wound (the skin, not into it)
  3 sulfa         sulfanilamide powder sprinkled into it: no infection (one not done within two
                  minutes may be infected: it drains him slowly)
  4 stop          a heavy bleed: the tourniquet on an arm or a leg, a large dressing pressed on it
                  anywhere else
  5 suture        closes a deep wound (out with it, cleaned and the bleed stopped first)
  6 dress         covers it: a small Carlisle dressing (adhesive plaster on a graze, the eye
                  dressing on the head, a large one when no small is left). On a deep wound left
                  open it only slows the bleeding and soaks through in a minute
  7 splint        a fracture: the splint, held with a triangular bandage (a broken leg slows him
                  to 60% until it's splinted)
  8 burn          the burn injury set's ointment under a gauze bandage
And for the whole man:
  9 morphine      no pain for four minutes; a third syrette within five minutes is too much
  0 sulfa tablets eight sulfadiazine tablets with two sips of water: every infection cured
  P plasma        a unit of dried plasma: up to 30 health back of what he has bled
A wound with every step it needs done heals in 30 s and goes off the list.

The supplies come from the game's own health pickups (Health::PickupHealth), which still heal as
they always did: the canteen (25) gives water, iodine swabs and halazone; the first-aid box (50)
dressings, bandages, plaster, sulfa, a tourniquet and a suture set; the surgeon's pack (100) some
of everything. He starts with a GI's first-aid pouch: a small dressing, sulfa powder and tablets,
an iodine swab and a full canteen.

What he has and what is wrong with him are kept in the game's variables (brutal_cure), so they
go into saves and on from one level to the next. The client is told in a server command
(curestate) whenever it changes, and asks for a treatment with "cure <wound> <treatment>".
===========================================================================
*/

#include "g_local.h"
#include "player.h"
#include "g_cure.h"
#include "g_hitreact.h"
#include "actor.h"

extern Event EV_Actor_AIOff;
extern Event EV_Actor_AIOn;

#define CURE_MAX_WOUNDS 12

enum {
    CW_GUNSHOT,
    CW_SHRAPNEL,
    CW_BURN,
    CW_FRACTURE
};

enum {
    CF_LODGED   = 1,    // something still in it
    CF_DIRTY    = 2,    // no sulfa in it yet
    CF_INFECTED = 4,
    CF_HEAVY    = 8,    // a heavy bleed: stopped before it's closed
    CF_DEEP     = 16,   // needs closing
    CF_SUTURED  = 32,
    CF_DRESSED  = 64,
    CF_SPLINTED = 128,
    CF_BURNSET  = 256,
    CF_STOPPED  = 512,  // the heavy bleed stopped (tourniquet, pressure)
    CF_ARTERY   = 1024,
    CF_CLEANED  = 2048, // iodine round it
    CF_ROLLED   = 4096, // (infection decided)
    CF_INBONE   = 8192  // the round stopped in a bone: longer to get out
};

// what he carries (the client's list is in the same order: cg_cure.cpp)
enum {
    S_DRESS_S,
    S_DRESS_L,
    S_GAUZE,
    S_TRIANG,
    S_PLASTER,
    S_TOURNIQ,
    S_IODINE,
    S_SULFA_P,
    S_SULFA_T,
    S_WATER,
    S_MORPHINE,
    S_BURN,
    S_EYE,
    S_SPLINT,
    S_SUTURE,
    S_PLASMA,
    S_HALAZONE,
    S_EMT,
    S_COUNT
};

enum {
    CT_EXTRACT = 1,
    CT_IODINE,
    CT_SULFA,
    CT_STOP,
    CT_SUTURE,
    CT_DRESS,
    CT_SPLINT,
    CT_BURN,
    CT_WOUND_LAST = CT_BURN,
    CT_MORPHINE = 9,
    CT_TABLETS  = 10,
    CT_PLASMA   = 11
};

typedef struct {
    int   part;  // CP_* (g_cure.h)
    int   type;  // CW_*
    int   flags; // CF_*
    float bleed; // health a second
    float made;
    float dressedAt;
    float healAt; // every step done: off the list then
    int   organs; // what it went through (the client's BG_ORG_* bits)
} cureWound_t;

typedef struct {
    int         supplies[S_COUNT];
    int         numWounds;
    cureWound_t w[CURE_MAX_WOUNDS];
    int         busyWound, busyStep; // the treatment under way (busyWound -1 with a whole-man step: him)
    float       busyUntil;
    float       morphineUntil, morphineAt[3], tabletsUntil;
    float       bled; // health lost to bleeding, for the plasma
    float       lastThink, lastSent, lastSaved;
    bool        loaded, changed, busy;
    float       bleedOwed;
} cure_t;

static cure_t  kit; // the player's: what he carries, the step under way, when it was sent and saved

// the men he can treat: allies down and not dead (G_Cure_SaveAlly), each with his own wounds
#define CURE_MAX_PATIENTS 48
typedef struct {
    bool   used;
    int    ent, spawnId;
    bool   down;      // a casualty: down, out of the fight, dying unless treated
    bool   conscious; // (awake: he groans and moves; out cold: still)
    float  downAt;
    float  life;      // down: seconds of blood left at the rate his wounds bleed now
    float  bleed0;    // how fast he bled when he went down
    cure_t c;         // his wounds (the kit's fields unused)
} curePatient_t;
static curePatient_t curePats[CURE_MAX_PATIENTS];
static cure_t        cureNone;
static cure_t       *P = &cureNone;
#define cure (*P) // (the wounds worked on: the patient's)
static int           curePatient = -1; // the one the menu shows (index)
static bool          cureKilling;       // (letting one die: not saved again)
static cvar_t *g_cure;

static const int cureCap[S_COUNT] = {9, 9, 9, 9, 9, 9, 9, 9, 9, 8, 9, 9, 9, 9, 9, 9, 9, 1};

// how much of a blast's full force kills one of ours outright (g_cureBlastDirect: 0.8, the blast right on him)
static float Cure_BlastDirect(void)
{
    static cvar_t *cv;
    if (!cv) {
        cv = gi.Cvar_Get("g_cureBlastDirect", "0.8", CVAR_ARCHIVE);
    }
    return cv->value;
}

bool G_Cure_On(void)
{
    if (!g_cure) {
        g_cure = gi.Cvar_Get("g_cure", "0", CVAR_SERVERINFO | CVAR_ARCHIVE);
    }
    return g_cure->integer != 0 && g_gametype->integer == GT_SINGLE_PLAYER;
}

static void Cure_Save(void);
static void Cure_Load(void);

/*
===============
G_Cure_MissionStart

A whole mission's first level (Arzew, Omaha...), come to fresh: he starts it with a full kit, once.
The game's variables (kept in a save, and from level to level) remember which first level last
gave it, so loading a save of that level doesn't fill it again.
===============
*/
void G_Cure_MissionStart(const char *map, bool first)
{
    ScriptVariable *v;

    if (!first || !G_Cure_On()) {
        return;
    }
    v = game.Vars()->GetVariable("brutal_cure_from");
    if (v && !Q_stricmp(v->stringValue().c_str(), map)) {
        return;
    }
    if (!kit.loaded) {
        Cure_Load();
    }
    for (int i : {S_DRESS_S, S_DRESS_L, S_TOURNIQ, S_IODINE, S_SULFA_P, S_SULFA_T, S_WATER, S_MORPHINE, S_BURN, S_SPLINT,
                  S_SUTURE, S_PLASMA}) {
        kit.supplies[i] = cureCap[i];
    }
    kit.changed = true;
    Cure_Save();
    game.Vars()->SetVariable("brutal_cure_from", map);
    gi.Printf("cure: a new mission (%s): a full medical kit\n", map);
}

static int Cure_Part(int location)
{
    switch (location) {
    case HITLOC_HEAD:
    case HITLOC_HELMET:
        return CP_HEAD;
    case HITLOC_NECK:
        return CP_NECK;
    case HITLOC_TORSO_UPPER:
        return CP_CHEST;
    case HITLOC_TORSO_MID:
    case HITLOC_TORSO_LOWER:
    case HITLOC_PELVIS:
        return CP_BELLY;
    case HITLOC_L_ARM_UPPER:
    case HITLOC_L_ARM_LOWER:
    case HITLOC_L_HAND:
        return CP_LARM;
    case HITLOC_R_ARM_UPPER:
    case HITLOC_R_ARM_LOWER:
    case HITLOC_R_HAND:
        return CP_RARM;
    case HITLOC_L_LEG_UPPER:
    case HITLOC_L_LEG_LOWER:
    case HITLOC_L_FOOT:
        return CP_LLEG;
    case HITLOC_R_LEG_UPPER:
    case HITLOC_R_LEG_LOWER:
    case HITLOC_R_FOOT:
        return CP_RLEG;
    default:
        return CP_CHEST;
    }
}

static bool Cure_Limb(int part)
{
    return part == CP_LARM || part == CP_RARM || part == CP_LLEG || part == CP_RLEG;
}

// --- kept in the game's variables -------------------------------------------------------------

static void Cure_Save(void)
{
    str s = va("2 %d", S_COUNT);

    for (int i = 0; i < S_COUNT; i++) {
        s += va(" %d", kit.supplies[i]);
    }
    // (the player's own wounds were kept here; he has none now: the kit alone)
    s += " 0 0 0";
    game.Vars()->SetVariable("brutal_cure", s.c_str());
    kit.lastSaved = level.time;
}

static void Cure_Load(void)
{
    ScriptVariable *v = game.Vars()->GetVariable("brutal_cure");
    const char     *p;
    int             ver = 0, n = 0, used, count = 0;
    float           morph, tabs;

    memset(&kit, 0, sizeof(kit));
    kit.loaded    = true;
    kit.changed   = true;
    kit.busyWound = -1;
    kit.lastThink = level.time;
    if (!v) {
        // a GI's first-aid pouch, and a full canteen
        kit.supplies[S_DRESS_S] = 1;
        kit.supplies[S_SULFA_P] = 1;
        kit.supplies[S_SULFA_T] = 1;
        kit.supplies[S_IODINE]  = 1;

        return;
    }
    str s = v->stringValue();
    p     = s.c_str();
    if (sscanf(p, "%d %d%n", &ver, &count, &used) != 2 || ver != 2) {
        return;
    }
    p += used;
    for (int i = 0; i < count; i++) {
        int k = 0;
        if (sscanf(p, "%d%n", &k, &used) != 1) {
            return;
        }
        p += used;
        if (i < S_COUNT) {
            kit.supplies[i] = k;
        }
    }
    if (sscanf(p, "%f %f %d%n", &morph, &tabs, &n, &used) != 3) {
        return;
    }
    p += used;
    (void)morph;
    (void)tabs; // (the player's own wounds, from before: not kept any more)
}

// --- wounds -------------------------------------------------------------------------------------

static bool Cure_Open(const cureWound_t *w)
{
    return w->type == CW_GUNSHOT || w->type == CW_SHRAPNEL;
}

// what this wound still needs, as a bit for each treatment (1 << CT_*)
static int Cure_Needs(const cureWound_t *w)
{
    int need = 0;

    if (w->flags & CF_LODGED) {
        need |= 1 << CT_EXTRACT;
    }
    if (Cure_Open(w) && !(w->flags & CF_CLEANED)) {
        need |= 1 << CT_IODINE;
    }
    if (w->flags & (CF_DIRTY | CF_INFECTED)) {
        need |= 1 << CT_SULFA;
    }
    if ((w->flags & CF_HEAVY) && !(w->flags & CF_STOPPED)) {
        need |= 1 << CT_STOP;
    }
    if ((w->flags & CF_DEEP) && !(w->flags & CF_SUTURED)) {
        need |= 1 << CT_SUTURE;
    }
    if (w->type == CW_FRACTURE && !(w->flags & CF_SPLINTED)) {
        need |= 1 << CT_SPLINT;
    }
    if (w->type == CW_BURN && !(w->flags & CF_BURNSET)) {
        need |= 1 << CT_BURN;
    }
    if (Cure_Open(w) && !(w->flags & CF_DRESSED)) {
        need |= 1 << CT_DRESS;
    }
    return need;
}

static void Cure_AddWound(int part, int type, float damage, int mod)
{
    cureWound_t *w = NULL;

    // the same kind of wound on the same part, still open: worse, not another (each gunshot is its own)
    for (int i = 0; i < cure.numWounds; i++) {
        if (cure.w[i].part == part && cure.w[i].type == type && !cure.w[i].healAt && type != CW_GUNSHOT) {
            w = &cure.w[i];
            break;
        }
    }
    if (!w) {
        if (cure.numWounds >= CURE_MAX_WOUNDS) {
            int least = 0; // (the least of them makes room)
            for (int i = 1; i < cure.numWounds; i++) {
                if (cure.w[i].bleed < cure.w[least].bleed) {
                    least = i;
                }
            }
            w = &cure.w[least];
        } else {
            w = &cure.w[cure.numWounds++];
        }
        memset(w, 0, sizeof(*w));
        w->part = part;
        w->type = type;
        w->made = level.time;
    }
    w->healAt = 0;

    switch (type) {
    case CW_GUNSHOT:
    {
        // a rifle round tends to go through, a pistol or submachine gun round to stay (the damage is
        // the calibre here: a hard hit is a rifle's)
        bool  rifle = damage >= 35 || mod == MOD_FAST_BULLET;
        float bleed = 0.08f + damage * 0.006f;

        w->flags |= CF_DIRTY | CF_DEEP;
        if (G_Random(1.0f) < (rifle ? 0.25f : 0.6f) && part != CP_HEAD) {
            w->flags |= CF_LODGED;
        }
        if ((part == CP_NECK || part == CP_LLEG || part == CP_RLEG) && G_Random(1.0f) < (part == CP_NECK ? 0.5f : 0.25f)) {
            w->flags |= CF_ARTERY | CF_HEAVY; // (carotid, femoral)
            bleed = 1.0f;
        } else if (part == CP_CHEST || part == CP_BELLY) {
            bleed *= 1.6f;
        }
        if (bleed >= 0.35f) {
            w->flags |= CF_HEAVY;
        }
        w->bleed += bleed;
        if (Cure_Limb(part) && rifle && G_Random(1.0f) < 0.3f) {
            Cure_AddWound(part, CW_FRACTURE, damage, mod);
        }
        break;
    }
    case CW_SHRAPNEL:
        // a small fragment, in him: a little bleeding, never deep or heavy
        w->flags |= CF_DIRTY | CF_LODGED;
        w->flags &= ~(CF_CLEANED | CF_ROLLED);
        w->bleed += 0.03f;
        if (w->bleed > 0.1f) {
            w->bleed = 0.1f;
        }
        break;
    case CW_BURN:
        w->flags &= ~CF_BURNSET;
        break;
    case CW_FRACTURE:
        w->flags &= ~CF_SPLINTED;
        w->bleed += 0.02f;
        break;
    }
    w->flags &= ~CF_DRESSED; // (a new wound under it: off it comes)
    w->dressedAt = 0;
    kit.changed = true;
}

// the player heals by the game's own health pickups: his wounds go on the HUD's silhouette, not here
void G_Cure_Damage(Player *p, float damage, int mod, int location)
{
    (void)p, (void)damage, (void)mod, (void)location;
}

// --- the men he can treat -----------------------------------------------------------------------

static int Cure_SpawnId(Entity *e)
{
    return (int)(e->edict->spawntime * 1000.0f) + 1;
}

// one of ours (an ally of the player's: his team, in single player), not the player
static bool Cure_Ally(Entity *e)
{
    Player *pl = (Player *)G_GetEntity(0);
    return e && e->IsSubclassOfActor() && pl && pl->IsSubclassOfPlayer() && ((Sentient *)e)->m_Team == pl->m_Team;
}

// his record (made if need be); NULL: no room
static curePatient_t *Cure_Patient(Actor *a, bool make)
{
    curePatient_t *free = NULL, *oldest = NULL;

    for (int i = 0; i < CURE_MAX_PATIENTS; i++) {
        curePatient_t *q = &curePats[i];
        if (q->used && q->ent == a->entnum && q->spawnId == Cure_SpawnId(a)) {
            return q;
        }
        if (!q->used && !free) {
            free = q;
        }
        if (q->used && !q->down && (!oldest || q->c.lastThink < oldest->c.lastThink)) {
            oldest = q; // (a man on his feet, longest since he was hit, makes room)
        }
    }
    if (!make) {
        return NULL;
    }
    if (!free) {
        free = oldest;
    }
    if (!free) {
        return NULL;
    }
    memset(free, 0, sizeof(*free));
    free->used    = true;
    free->ent     = a->entnum;
    free->spawnId = Cure_SpawnId(a);
    return free;
}

static void Cure_Wound(float damage, int mod, int location);

// an ally hit: his wounds, as the player's were (Sentient::ArmorDamage)
void G_Cure_ActorDamage(Actor *a, float damage, int mod, int location)
{
    curePatient_t *q;

    if (!G_Cure_On() || !a || damage <= 0 || a->IsDead() || !Cure_Ally(a) || !(q = Cure_Patient(a, true))) {
        return;
    }
    if (!kit.loaded) {
        Cure_Load();
    }
    P = &q->c;
    Cure_Wound(damage, mod, location);
    q->c.lastThink = level.time;
    if (q->down) {
        q->life -= damage * 0.5f; // (shot again, down: it costs him)
    }
    P = &cureNone;
}

static void Cure_Wound(float damage, int mod, int location)
{
    switch (mod) {
    case MOD_BULLET:
    case MOD_FAST_BULLET:
    case MOD_SHOTGUN:
    case MOD_AAGUN:
        Cure_AddWound(Cure_Part(location), CW_GUNSHOT, damage, mod);
        break;
    case MOD_EXPLOSION:
    case MOD_EXPLODEWALL:
    case MOD_GRENADE:
    case MOD_ROCKET:
    case MOD_LANDMINE:
    {
        // a blast tears nothing of him (his body takes no blast wounds: cgame BG_Blast): it leaves a
        // small metal fragment or two in him, which bleed a little and must come out
        int n = damage >= 40 ? 2 : 1;
        for (int i = 0; i < n; i++) {
            int part = location >= 0 && i == 0 ? Cure_Part(location) : (int)G_Random(CP_COUNT - 0.01f);
            Cure_AddWound(part, CW_SHRAPNEL, 0, mod);
        }
        break;
    }
    case MOD_FIRE:
    case MOD_ON_FIRE:
        Cure_AddWound(location >= 0 ? Cure_Part(location) : CP_CHEST, CW_BURN, damage, mod);
        break;
    case MOD_FALLING:
        if (damage >= 20) {
            Cure_AddWound(G_Random(1.0f) < 0.5f ? CP_LLEG : CP_RLEG, CW_FRACTURE, damage, mod);
        }
        break;
    default:
        break;
    }
}

// --- treatment ----------------------------------------------------------------------------------

static const struct {
    float       secs;
    const char *name;
} cureTreat[] = {
    {0,    ""             },
    {4.0f, "extract"      },
    {1.5f, "iodine"       },
    {1.5f, "sulfa powder" },
    {2.0f, "stop bleeding"},
    {4.0f, "suture"       },
    {2.0f, "dress"        },
    {3.0f, "splint"       },
    {2.0f, "burn dressing"},
    {1.0f, "morphine"     },
    {2.0f, "sulfa tablets"},
    {8.0f, "plasma"       },
};

// the supplies a step on this wound would use (-1: none), and a second one
static void Cure_Uses(const cureWound_t *w, int step, int *a, int *b)
{
    *a = *b = -1;
    switch (step) {
    case CT_IODINE:
        *a = S_IODINE;
        break;
    case CT_SULFA:
        *a = S_SULFA_P;
        break;
    case CT_STOP:
        *a = Cure_Limb(w->part) ? S_TOURNIQ : S_DRESS_L; // (a pressure dressing where no tourniquet goes)
        break;
    case CT_SUTURE:
        *a = S_SUTURE;
        break;
    case CT_DRESS:
        if (kit.supplies[S_DRESS_S] > 0 && !(w->flags & CF_ARTERY)) {
            *a = S_DRESS_S;
        } else {
            *a = S_DRESS_L;
        }
        break;
    case CT_SPLINT:
        *a = S_SPLINT; // (the splint set: the wire splint and the bandage it's tied on with)
        break;
    case CT_BURN:
        *a = S_BURN; // (its own gauze in the set)
        break;
    case CT_MORPHINE:
        *a = S_MORPHINE;
        break;
    case CT_TABLETS:
        *a = S_SULFA_T; // (taken with a swallow from his canteen)
        break;
    case CT_PLASMA:
        *a = S_PLASMA;
        break;
    }
}

// why this step can't be done now (NULL: it can)
static const char *Cure_Refuse(int wi, int step)
{
    int a, b;

    if (step >= CT_MORPHINE) {
        cureWound_t none;
        memset(&none, 0, sizeof(none));
        Cure_Uses(&none, step, &a, &b);
        if (kit.supplies[a] <= 0 || (b >= 0 && kit.supplies[b] < (b == S_WATER ? 2 : 1))) {
            return "none left";
        }
        if (step == CT_PLASMA && cure.bled < 1) {
            return "he has lost no blood";
        }
        return NULL;
    }
    if (wi < 0 || wi >= cure.numWounds) {
        return "no wound";
    }
    const cureWound_t *w = &cure.w[wi];
    if (!(Cure_Needs(w) & (1 << step))) {
        return "not needed";
    }
    Cure_Uses(w, step, &a, &b);
    if ((a >= 0 && kit.supplies[a] <= 0) || (b >= 0 && kit.supplies[b] <= 0)) {
        return "none left";
    }
    if ((step == CT_SUTURE || step == CT_DRESS) && (w->flags & CF_LODGED)) {
        return "take it out first";
    }
    if (step == CT_SUTURE && (w->flags & CF_HEAVY) && !(w->flags & CF_STOPPED)) {
        return "stop the bleeding first";
    }
    if (step == CT_SUTURE && !(w->flags & CF_CLEANED)) {
        return "clean it first";
    }
    return NULL;
}

static void Cure_Finish(Player *p, curePatient_t *q, int wi, int step)
{
    int a, b;

    if (Cure_Refuse(wi, step)) {
        return;
    }
    if (step >= CT_MORPHINE) {
        cureWound_t none;
        memset(&none, 0, sizeof(none));
        Cure_Uses(&none, step, &a, &b);
        kit.supplies[a]--;
        if (b >= 0) {
            kit.supplies[b] -= b == S_WATER ? 2 : 1;
        }
        if (step == CT_MORPHINE) {
            // too much: a third syrette within five minutes
            int recent = 0;
            for (int i = 0; i < 3; i++) {
                if (cure.morphineAt[i] && level.time - cure.morphineAt[i] < 300) {
                    recent++;
                }
            }
            memmove(&cure.morphineAt[1], &cure.morphineAt[0], sizeof(float) * 2);
            cure.morphineAt[0] = level.time;
            cure.morphineUntil = level.time + 240;
            if (recent >= 2) {
                q->life -= 30; // (it slows his breathing: it shortens what time he has)
                gi.SendServerCommand(p->edict - g_entities, "print \"" HUD_MESSAGE_YELLOW "Too much morphine for him\n\"");
            }
        } else if (step == CT_TABLETS) {
            cure.tabletsUntil = level.time + 600;
            for (int i = 0; i < cure.numWounds; i++) {
                cure.w[i].flags &= ~CF_INFECTED;
            }
        } else {
            // (the blood he lost, made up: more time to treat him)
            float back = cure.bled < 30 ? cure.bled : 30;
            cure.bled -= back;
            q->life += 60;
        }
        kit.changed = true;
        return;
    }

    cureWound_t *w = &cure.w[wi];
    Cure_Uses(w, step, &a, &b);
    if (a >= 0) {
        kit.supplies[a]--;
    }
    if (b >= 0) {
        kit.supplies[b]--;
    }
    switch (step) {
    case CT_EXTRACT:
        w->flags &= ~CF_LODGED;
        w->bleed *= 1.15f; // (it bleeds the more for it)
        break;
    case CT_IODINE:
        w->flags |= CF_CLEANED;
        break;
    case CT_SULFA:
        w->flags &= ~(CF_DIRTY | CF_INFECTED);
        break;
    case CT_STOP:
        w->flags |= CF_STOPPED;
        w->bleed *= (w->flags & CF_ARTERY) && Cure_Limb(w->part) ? 0.0f : 0.25f;
        if (!Cure_Limb(w->part)) {
            w->flags |= CF_DRESSED; // (the pressure dressing is its dressing)
            w->dressedAt = level.time;
        }
        break;
    case CT_SUTURE:
        w->flags |= CF_SUTURED;
        w->bleed *= 0.3f;
        break;
    case CT_DRESS:
        w->flags |= CF_DRESSED;
        w->dressedAt = level.time;
        if (!(w->flags & CF_DEEP) || (w->flags & CF_SUTURED)) {
            w->bleed = 0;
        } else {
            w->bleed *= 0.5f;
        }
        break;
    case CT_SPLINT:
        w->flags |= CF_SPLINTED;
        w->bleed = 0;
        break;
    case CT_BURN:
        w->flags |= CF_BURNSET;
        break;
    }
    if (!Cure_Needs(w)) {
        w->healAt = level.time + 30;
        w->bleed  = 0;
    }
    kit.changed = true;
}

static int Cure_Pain(void)
{
    int pain = 0;

    for (int i = 0; i < cure.numWounds; i++) {
        const cureWound_t *w = &cure.w[i];
        if (w->healAt) {
            continue;
        }
        pain += w->type == CW_FRACTURE && !(w->flags & CF_SPLINTED) ? 2 : 1;
        if (w->flags & CF_INFECTED) {
            pain++;
        }
    }
    return pain;
}

static void Cure_Send(Player *p)
{
    curePatient_t *q = curePatient >= 0 ? &curePats[curePatient] : NULL;
    str            s = va("curestate %d", S_COUNT);

    P = q ? &q->c : &cureNone;
    for (int i = 0; i < S_COUNT; i++) {
        s += va(" %d", kit.supplies[i]);
    }
    s += va(" %d %d %.1f %d %d %d %d", kit.busy ? kit.busyWound : -2, kit.busy ? kit.busyStep : 0,
            kit.busy ? kit.busyUntil - level.time : 0.0f,
            cure.morphineUntil > level.time ? (int)(cure.morphineUntil - level.time) : 0, Cure_Pain(), (int)cure.bled,
            cure.numWounds);
    for (int i = 0; i < cure.numWounds; i++) {
        const cureWound_t *w = &cure.w[i];
        s += va(" %d %d %d %d %d %d %d", w->part, w->type, w->flags, (int)(w->bleed * 100 + 0.5f), Cure_Needs(w),
                w->healAt ? (int)(w->healAt - level.time + 0.99f) : -1, w->organs & 0x1fff);
    }
    // (who it is: his entity, the seconds he has left, awake or not; -1: nobody near)
    s += va(" %d %d %d", q ? q->ent : -1, q && q->down ? (int)q->life : -1, q ? (int)q->conscious : 0);
    gi.SendServerCommand(p->edict - g_entities, "%s", s.c_str());
    kit.lastSent = level.time;
    P = &cureNone;
}

// the nearest man down he can reach to treat (index), -1: none
static int Cure_Nearest(Player *p)
{
    int   best = -1;
    float bestD = 170; // (his body may have rolled a way off where he fell)

    for (int i = 0; i < CURE_MAX_PATIENTS; i++) {
        curePatient_t *q = &curePats[i];
        Entity        *e;
        if (!q->used || !q->down || !(e = G_GetEntity(q->ent)) || Cure_SpawnId(e) != q->spawnId) {
            continue;
        }
        float d = (e->origin - p->origin).length();
        if (d < bestD) {
            bestD = d;
            best  = i;
        }
    }
    return best;
}


/*
===============
Your men (g_squadCarry, g_squadOrders)

Those of ours still on their feet near you when a level ends go with you into the next (the game's variables,
kept from level to level and in a save, hold them): they join you there once you're on your feet and free to
move, behind you. A level that takes its own men on (m5l1a to m5l1b) is left to do it. B (brutalorder) has
all of ours hold their fire, and fire at will again.
===============
*/
#define SQUAD_MAX 6
struct squadMan_t {
    str    model, head, skin;
};
static squadMan_t squadPending[SQUAD_MAX];
static int        squadNumPending = -1; // (-1: not read for this level yet)
static float      squadSteadySince = -1;
static str        squadOwnCarry;        // (the game's own carried man at the level's start: changed, it took its own)
static bool       squadHold;
static int        squadHeld[MAX_GENTITIES]; // (the spawn ids of those we stopped, so we start only those again)

static bool Squad_On(void)
{
    static cvar_t *cv;
    if (!cv) {
        cv = gi.Cvar_Get("g_squadCarry", "1", CVAR_ARCHIVE);
    }
    return cv->integer != 0 && g_gametype->integer == GT_SINGLE_PLAYER;
}

static bool Squad_OrdersOn(void)
{
    static cvar_t *cv;
    if (!cv) {
        cv = gi.Cvar_Get("g_squadOrders", "1", CVAR_ARCHIVE);
    }
    return cv->integer != 0 && g_gametype->integer == GT_SINGLE_PLAYER;
}

// a level's name without its folder and .bsp
static str Squad_Map(const char *name)
{
    const char *b = strrchr(name, '/');
    char        n[MAX_QPATH];
    Q_strncpyz(n, b ? b + 1 : name, sizeof(n));
    size_t len = strlen(n);
    if (len > 4 && !Q_stricmp(n + len - 4, ".bsp")) {
        n[len - 4] = 0;
    }
    return str(n);
}

static str Squad_OwnCarry(void)
{
    ScriptVariable *v = game.Vars()->GetVariable("friendly1model");
    return v ? v->stringValue() : str("");
}

// the level's start: who came with you from the last one
void G_Squad_LevelStart(void)
{
    squadNumPending  = 0;
    squadSteadySince = -1;
    squadHold        = false;
    memset(squadHeld, 0, sizeof(squadHeld));
    squadOwnCarry = Squad_OwnCarry();
    if (!Squad_On()) {
        return;
    }
    ScriptVariable *to = game.Vars()->GetVariable("brutal_squad_to"), *v = game.Vars()->GetVariable("brutal_squad");
    ScriptVariable *came = game.Vars()->GetVariable("brutal_squad_arrived");
    if (!to || !v || (came && came->intValue())) {
        return; // (none, or they're here already: a save of this level, made after they came)
    }
    str map = Squad_Map(level.mapname.c_str());
    if (Q_stricmp(Squad_Map(to->stringValue().c_str()).c_str(), map.c_str())) {
        return; // (they were for another level: a save loaded, a level skipped)
    }
    str        s = v->stringValue();
    const char *p = s.c_str();
    while (*p && squadNumPending < SQUAD_MAX) {
        char f[3][MAX_QPATH];
        for (int k = 0; k < 3; k++) {
            const char *e = strchr(p, '|');
            if (!e) {
                e = p + strlen(p);
            }
            Q_strncpyz(f[k], p, Q_min((int)(e - p) + 1, (int)sizeof(f[k])));
            p = *e ? e + 1 : e;
        }
        if (f[0][0]) {
            squadPending[squadNumPending].model = f[0];
            squadPending[squadNumPending].head  = f[1];
            squadPending[squadNumPending].skin  = f[2];
            squadNumPending++;
        }
    }
    gi.Printf("squad: %d of your men came with you to %s\n", squadNumPending, map.c_str());
}

// the level's end (G_BeginIntermission): who goes with you to the next
void G_Squad_LevelEnd(const char *next)
{
    Player *pl = (Player *)G_GetEntity(0);
    str     s;
    int     n = 0;

    if (!Squad_On() || !pl || !pl->IsSubclassOfPlayer() || !next || !*next) {
        return;
    }
    if (!Q_stricmp(Squad_Map(next).c_str(), Squad_Map(level.mapname.c_str()).c_str())) {
        // (the level started over, as when you die: those who came with you come again)
        game.Vars()->SetVariable("brutal_squad_arrived", 0);
        return;
    }
    game.Vars()->SetVariable("brutal_squad_to", "");
    game.Vars()->SetVariable("brutal_squad_arrived", 0);
    if (Squad_OwnCarry() != squadOwnCarry) {
        gi.Printf("squad: this level takes its own men on\n");
        return;
    }
    for (int i = 0; i < globals.num_entities && n < SQUAD_MAX; i++) {
        gentity_t *ed = &g_entities[i];
        if (!ed->inuse || !ed->entity || !Cure_Ally(ed->entity)) {
            continue;
        }
        Actor *a = (Actor *)ed->entity;
        if (a->IsDead() || a->health <= 0 || G_HitReact_Downed(a) || a->GetVehicle() || a->GetTurret()) {
            continue;
        }
        curePatient_t *q = Cure_Patient(a, false);
        if ((q && q->down) || (a->origin - pl->origin).length() > 2000 || !a->model.length()) {
            continue;
        }
        s += va("%s|%s|%s|", a->model.c_str(), a->m_csHeadModel ? Director.GetString(a->m_csHeadModel).c_str() : "",
                a->m_csHeadSkin ? Director.GetString(a->m_csHeadSkin).c_str() : "");
        n++;
    }
    // (the next level's name as the level will have it: the bsp's name, without the folder or .bsp)
    str to = Squad_Map(next);
    game.Vars()->SetVariable("brutal_squad", s.c_str());
    game.Vars()->SetVariable("brutal_squad_to", to.c_str());
    gi.Printf("squad: %d of your men go with you to %s\n", n, to.c_str());
}

static void Squad_Arrive(Player *p)
{
    Vector fwd, right;
    AngleVectors(Vector(0, p->angles[1], 0), fwd, right, NULL);
    for (int i = 0; i < squadNumPending; i++) {
        // (behind you, side by side, where there's room for a man and floor under him)
        Vector spot = p->origin - fwd * (80 + 48 * (i / 2)) + right * ((i & 1) ? 44.0f : -44.0f);
        trace_t tr = G_Trace(p->origin + Vector(0, 0, 16), Vector(-16, -16, 0), Vector(16, 16, 72), spot + Vector(0, 0, 16), p,
                             MASK_PLAYERSOLID, false, "Squad_Arrive");
        spot = tr.endpos;
        tr   = G_Trace(spot, Vector(-16, -16, 0), Vector(16, 16, 72), spot - Vector(0, 0, 128), p, MASK_PLAYERSOLID, false, "Squad_Arrive");
        if (tr.startsolid || tr.fraction >= 1) {
            spot = p->origin; // (no room: at your back, they step off)
        } else {
            spot = tr.endpos;
        }
        Event ev;
        ev.AddString(squadPending[i].model);
        ev.AddString(squadPending[i].head);
        ev.AddString(squadPending[i].skin);
        ev.AddVector(spot);
        ev.AddVector(Vector(0, p->angles[1], 0));
        Director.ExecuteThread("global/brutal_squad.scr", "arrive", ev);
    }
    gi.SendServerCommand(0, "print \"" HUD_MESSAGE_YELLOW "%d of your men are with you\n\"", squadNumPending);
    squadNumPending = 0;
    game.Vars()->SetVariable("brutal_squad_arrived", 1);
}

void G_Squad_Think(Player *p)
{
    if (!p || g_gametype->integer != GT_SINGLE_PLAYER) {
        return;
    }
    if (squadNumPending > 0) {
        // (once you're on your feet on the ground, free, out of any vehicle or scene, for two seconds)
        const bool free = level.time > 3 && !level.playerfrozen && !level.cinematic && !p->GetVehicle() && !p->GetTurret()
                       && p->client && p->client->ps.groundEntityNum != ENTITYNUM_NONE && !p->IsDead();
        if (!free) {
            squadSteadySince = -1;
        } else if (squadSteadySince < 0) {
            squadSteadySince = level.time;
        } else if (level.time - squadSteadySince > 2) {
            Squad_Arrive(p);
        }
    }
    if (!Squad_OrdersOn() && !squadHold) {
        return;
    }
    for (int i = 0; i < globals.num_entities; i++) {
        gentity_t *ed = &g_entities[i];
        if (!ed->inuse || !ed->entity || !Cure_Ally(ed->entity)) {
            continue;
        }
        Actor    *a  = (Actor *)ed->entity;
        const int id = (int)(ed->spawntime * 1000.0f) + 1;
        if (squadHold) {
            if (a->m_bDesiredEnableEnemy || a->m_bEnableEnemy) {
                a->m_bDesiredEnableEnemy = false;
                a->UpdateEnableEnemy();
                if (squadHeld[i] != id) {
                    gi.DPrintf("squad: %d holds his fire\n", i);
                }
                squadHeld[i] = id;
            }
        } else if (squadHeld[i]) {
            if (squadHeld[i] == id) {
                a->m_bDesiredEnableEnemy = true;
                a->UpdateEnableEnemy();
            }
            squadHeld[i] = 0;
        }
    }
}

// "brutalorder": hold fire, or fire at will
static bool Squad_Order(void)
{
    if (!Squad_OrdersOn()) {
        gi.SendServerCommand(0, "print \"Orders to your men are off: tick them in the launcher's options or Mod Features.\n\"");
        return true;
    }
    squadHold = !squadHold;
    gi.Printf("squad: hold fire %d\n", squadHold ? 1 : 0);
    gi.SendServerCommand(0, "print \"" HUD_MESSAGE_YELLOW "%s\n\"", squadHold ? "Your men: hold your fire" : "Your men: fire at will");
    return true;
}

qboolean G_Cure_ClientCommand(gentity_t *ent, const char *cmd)
{
    if (!Q_stricmp(cmd, "brutalorder")) {
        return Squad_Order();
    }
    Player *p;

    if (!Q_stricmp(cmd, "curehit")) {
        return qtrue; // (the player's own wounds: not kept any more)
    }
    if (!Q_stricmp(cmd, "curegive")) {
        // (cheats: a full kit, for testing)
        if (G_Cure_On() && sv_cheats->integer) {
            if (!kit.loaded) {
                Cure_Load();
            }
            for (int i = 0; i < S_COUNT; i++) {
                kit.supplies[i] = cureCap[i] < 5 ? cureCap[i] : 5;
            }
            kit.changed = true;
        }
        return qtrue;
    }
    if (Q_stricmp(cmd, "cure")) {
        return qfalse;
    }
    if (!G_Cure_On() || !ent || !ent->entity || !ent->entity->IsSubclassOfPlayer()) {
        return qtrue;
    }
    p = (Player *)ent->entity;
    if (!kit.loaded) {
        Cure_Load();
    }
    if (!kit.busy) {
        curePatient = Cure_Nearest(p);
    }
    if (gi.Argc() >= 3 && !p->IsDead() && !kit.busy && curePatient >= 0) {
        int         wi = atoi(gi.Argv(1)), step = atoi(gi.Argv(2));
        const char *why;

        P = &curePats[curePatient].c;
        if (step >= CT_EXTRACT && step <= CT_PLASMA) {
            why = Cure_Refuse(wi, step);
            if (!why) {
                kit.busy      = true;
                kit.busyWound = step >= CT_MORPHINE ? -1 : wi;
                kit.busyStep  = step;
                kit.busyUntil = level.time + cureTreat[step].secs
                               * (step == CT_EXTRACT && wi >= 0 && (cure.w[wi].flags & CF_INBONE) ? 2.0f : 1.0f);
            } else {
                gi.SendServerCommand(ent - g_entities, "print \"" HUD_MESSAGE_YELLOW "%s: %s\n\"", cureTreat[step].name, why);
            }
        }
        P = &cureNone;
    }
    Cure_Send(p); // ("cure" alone: just tell me)
    return qtrue;
}

void G_Cure_Pickup(Player *p, int amount)
{
    // (only what treats something: the gauze, triangular bandage, plaster, water, eye dressing, halazone and tags of
    //  the real kit are left out, or are part of the sets that use them)
    //                                    Ds Dl Ga Tr Pl To Io SP ST Wa Mo Bu Ey Sp Su Pl Ha Em
    static const int canteen[S_COUNT]  = {0, 0, 0, 0, 0, 0, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    static const int firstaid[S_COUNT] = {2, 1, 0, 0, 0, 1, 0, 1, 1, 0, 0, 0, 0, 0, 1, 0, 0, 0};
    static const int surgeon[S_COUNT]  = {3, 2, 0, 0, 0, 1, 2, 2, 1, 0, 2, 1, 0, 1, 2, 1, 0, 0};
    const int       *add;

    if (!G_Cure_On() || !p) {
        return;
    }
    if (!kit.loaded) {
        Cure_Load();
    }
    // the canteen gives what's liquid, the first-aid box what isn't, the surgeon's pack some of everything
    add = amount <= 25 ? canteen : amount <= 50 ? firstaid : surgeon;
    for (int i = 0; i < S_COUNT; i++) {
        kit.supplies[i] += add[i];
        if (kit.supplies[i] > cureCap[i]) {
            kit.supplies[i] = cureCap[i];
        }
    }
    kit.changed = true;
}

float G_Cure_SpeedScale(Player *p)
{
    (void)p;
    return 1.0f; // (his own wounds slow him no more: the health pickups heal him)
}

/*
=================
G_Cure_SaveAlly

One of ours would die of this. Unless it's a round through the head, he doesn't: he goes down,
out of the fight, and bleeds; treated in time (every wound's steps done) he gets up again with
every wound gone. Left, he dies when his blood runs out. Sentient::ArmorDamage asks, at health 0.
=================
*/
extern float g_brutalBlastShare; // weaputils.cpp

static bool Cure_IsBlast(int mod)
{
    return mod == MOD_EXPLOSION || mod == MOD_EXPLODEWALL || mod == MOD_GRENADE || mod == MOD_ROCKET || mod == MOD_LANDMINE
        || mod == MOD_AAGUN;
}

bool G_Cure_SaveAlly(Actor *a, Entity *attacker, int mod, int location)
{
    curePatient_t *q;
    float          bleed = 0;

    (void)attacker;
    if (cureKilling || !G_Cure_On() || !a || !Cure_Ally(a) || a->IsDead()) {
        return false;
    }
    if (mod == MOD_TELEFRAG || mod == MOD_LAVA) {
        return false; // (nothing left to save)
    }
    // Only a round through the head, one through the heart, or a blast right on him kills one of ours. A death
    // the level's script deals (no one shooting: the world) he lives through too, down and to be saved.
    const bool scripted = !attacker || attacker == world;
    if (!scripted) {
        if (location == HITLOC_HEAD || location == HITLOC_HELMET || G_HitReact_HeartShot(a)) {
            return false;
        }
        if (Cure_IsBlast(mod) && g_brutalBlastShare >= Cure_BlastDirect()) {
            return false;
        }
        if (mod == MOD_CRUSH) {
            return false;
        }
    }
    if (!(q = Cure_Patient(a, true))) {
        return false;
    }
    if (!q->c.numWounds) {
        // (killed by what made no wound of the medical menu's: a wound where it struck)
        P = &q->c;
        Cure_Wound(30, MOD_BULLET, location >= 0 ? location : HITLOC_TORSO_MID);
        P = &cureNone;
    }
    if (!q->down) {
        for (int i = 0; i < q->c.numWounds; i++) {
            bleed += q->c.w[i].bleed;
        }
        q->down      = true;
        q->downAt    = level.time;
        q->conscious = bleed < 0.9f && G_Random(1.0f) < 0.65f;
        // (as long as his blood lasts at this rate: a minute to three)
        q->life = 180.0f / (1.0f + bleed);
        if (q->life < 60) {
            q->life = 60;
        }
        q->bleed0 = bleed > 0.1f ? bleed : 0.1f;
        a->flags |= FL_NOTARGET; // (the hit reactions hold him down, his AI on: they must think to keep him there)
        G_HitReact_Casualty(a);
        gi.SendServerCommand(0, "print \"" HUD_MESSAGE_YELLOW "Man down: get to him with the medical kit (N)\n\"");
        kit.changed = true;
    }
    a->health = 1;
    return true;
}

// every wound treated: up he gets, his wounds gone
static void Cure_Revive(Actor *a, curePatient_t *q)
{
    a->health = a->max_health;
    a->flags &= ~FL_NOTARGET;
    G_HitReact_Revive(a);
    gi.SendServerCommand(0, "cureheal %d", a->entnum); // (the client's wounds on him, gone)
    gi.SendServerCommand(0, "print \"" HUD_MESSAGE_YELLOW "He's back on his feet\n\"");
    memset(q, 0, sizeof(*q));
    kit.changed = true;
}

void G_Cure_Think(Player *p)
{
    float dt;

    if (!G_Cure_On() || !p || !p->edict) {
        return;
    }
    if (!kit.loaded) {
        Cure_Load();
    }
    dt            = level.time - kit.lastThink;
    kit.lastThink = level.time;
    if (dt < 0 || dt > 1) {
        dt = 0; // (a new level, a load)
    }
    // the step under way: done, unless he moved off or the man is gone
    if (kit.busy) {
        curePatient_t *q = curePatient >= 0 ? &curePats[curePatient] : NULL;
        Entity        *e = q && q->used ? G_GetEntity(q->ent) : NULL;
        if (p->IsDead() || !e || !q->down || (e->origin - p->origin).length() > 200) {
            kit.busy    = false;
            kit.changed = true;
        } else if (level.time >= kit.busyUntil) {
            kit.busy = false;
            P        = &q->c;
            Cure_Finish(p, q, kit.busyWound, kit.busyStep);
            P           = &cureNone;
            kit.changed = true;
        }
    }
    for (int k = 0; k < CURE_MAX_PATIENTS; k++) {
        curePatient_t *q = &curePats[k];
        Entity        *e;
        float          loss = 0;
        int            open = 0;

        if (!q->used) {
            continue;
        }
        e = G_GetEntity(q->ent);
        if (!e || Cure_SpawnId(e) != q->spawnId || !e->IsSubclassOfActor() || ((Actor *)e)->IsDead()) {
            memset(q, 0, sizeof(*q)); // (gone, or dead after all)
            continue;
        }
        P = &q->c;
        for (int i = 0; i < cure.numWounds; i++) {
            cureWound_t *w = &cure.w[i];
            loss += w->bleed;
            if ((w->flags & CF_DIRTY) && !(w->flags & CF_ROLLED) && level.time - w->made > 120) {
                w->flags |= CF_ROLLED;
                if (cure.tabletsUntil <= level.time && G_Random(1.0f) < ((w->flags & CF_CLEANED) ? 0.3f : 0.6f)) {
                    w->flags |= CF_INFECTED;
                }
                kit.changed = true;
            }
            if (Cure_Needs(w)) {
                open++;
            }
        }
        cure.bled += loss * dt * 10; // (as the plasma counts it)
        P = &cureNone;
        if (!q->down) {
            // (on his feet: his wounds are the game's health; the record goes when he's been unhurt a while)
            if (level.time - q->c.lastThink > 120) {
                memset(q, 0, sizeof(*q));
            }
            continue;
        }
        if (!open) {
            Cure_Revive((Actor *)e, q);
            continue;
        }
        // down: his time runs out, faster the more he bleeds (held while he's being treated)
        if (!(kit.busy && curePatient == k)) {
            q->life -= dt * (0.4f + 0.6f * Q_min(loss / q->bleed0, 1.5f)); // (slower as his bleeding is stopped)
        }
        if (q->life <= 0) {
            Actor *a = (Actor *)e;
            memset(q, 0, sizeof(*q));
            a->flags &= ~FL_NOTARGET;
            cureKilling = true;
            a->Damage(world, world, a->health + 1, a->origin, vec_zero, vec_zero, 0, DAMAGE_NO_ARMOR | DAMAGE_NO_KNOCKBACK,
                      MOD_NONE);
            cureKilling = false;
            kit.changed = true;
        }
    }
    if (!kit.busy) {
        curePatient = Cure_Nearest(p);
    }
    if (kit.changed || level.time - kit.lastSent > (kit.busy ? 0.25f : 1.0f)) {
        if (kit.changed || level.time - kit.lastSaved > 5) {
            Cure_Save();
        }
        kit.changed = false;
        Cure_Send(p);
    }
}

void G_Cure_NewGame(void)
{
    memset(&kit, 0, sizeof(kit));
    memset(curePats, 0, sizeof(curePats));
    memset(&cureNone, 0, sizeof(cureNone));
    curePatient = -1;
}
