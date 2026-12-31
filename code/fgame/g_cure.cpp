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

static cure_t  cure;
static cvar_t *g_cure;

static const int cureCap[S_COUNT] = {9, 9, 9, 9, 9, 9, 9, 9, 9, 8, 9, 9, 9, 9, 9, 9, 9, 1};

bool G_Cure_On(void)
{
    if (!g_cure) {
        g_cure = gi.Cvar_Get("g_cure", "0", CVAR_SERVERINFO);
    }
    return g_cure->integer != 0 && g_gametype->integer == GT_SINGLE_PLAYER;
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
        s += va(" %d", cure.supplies[i]);
    }
    s += va(" %.1f %.1f %d", cure.morphineUntil > level.time ? cure.morphineUntil - level.time : 0.0f,
            cure.tabletsUntil > level.time ? cure.tabletsUntil - level.time : 0.0f, cure.numWounds);
    for (int i = 0; i < cure.numWounds; i++) {
        const cureWound_t *w = &cure.w[i];
        // (times kept as ages: level time starts again on a new level)
        s += va(" %d %d %d %.3f %.1f %.1f %.1f", w->part, w->type, w->flags, w->bleed, level.time - w->made,
                w->dressedAt ? level.time - w->dressedAt : -1.0f, w->healAt ? w->healAt - level.time : -1.0f);
    }
    game.Vars()->SetVariable("brutal_cure", s.c_str());
    cure.lastSaved = level.time;
}

static void Cure_Load(void)
{
    ScriptVariable *v = game.Vars()->GetVariable("brutal_cure");
    const char     *p;
    int             ver = 0, n = 0, used, count = 0;
    float           morph, tabs;

    memset(&cure, 0, sizeof(cure));
    cure.loaded    = true;
    cure.changed   = true;
    cure.busyWound = -1;
    cure.lastThink = level.time;
    if (!v) {
        // a GI's first-aid pouch, and a full canteen
        cure.supplies[S_DRESS_S] = 1;
        cure.supplies[S_SULFA_P] = 1;
        cure.supplies[S_SULFA_T] = 1;
        cure.supplies[S_IODINE]  = 1;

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
            cure.supplies[i] = k;
        }
    }
    if (sscanf(p, "%f %f %d%n", &morph, &tabs, &n, &used) != 3) {
        return;
    }
    p += used;
    cure.morphineUntil = morph > 0 ? level.time + morph : 0;
    cure.tabletsUntil  = tabs > 0 ? level.time + tabs : 0;
    for (int i = 0; i < n && i < CURE_MAX_WOUNDS; i++) {
        cureWound_t *w = &cure.w[cure.numWounds];
        float        age, dressed, heal;
        if (sscanf(p, "%d %d %d %f %f %f %f%n", &w->part, &w->type, &w->flags, &w->bleed, &age, &dressed, &heal, &used)
            != 7) {
            break;
        }
        p += used;
        w->made      = level.time - age;
        w->dressedAt = dressed >= 0 ? level.time - dressed : 0;
        w->healAt    = heal >= 0 ? level.time + heal : 0;
        cure.numWounds++;
    }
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
    cure.changed = true;
}

void G_Cure_Damage(Player *p, float damage, int mod, int location)
{
    if (!G_Cure_On() || !p || damage <= 0 || p->IsDead()) {
        return;
    }
    if (!cure.loaded) {
        Cure_Load();
    }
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
        if (cure.supplies[S_DRESS_S] > 0 && !(w->flags & CF_ARTERY)) {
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
        if (cure.supplies[a] <= 0 || (b >= 0 && cure.supplies[b] < (b == S_WATER ? 2 : 1))) {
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
    if ((a >= 0 && cure.supplies[a] <= 0) || (b >= 0 && cure.supplies[b] <= 0)) {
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

static void Cure_Finish(Player *p, int wi, int step)
{
    int a, b;

    if (Cure_Refuse(wi, step)) {
        return;
    }
    if (step >= CT_MORPHINE) {
        cureWound_t none;
        memset(&none, 0, sizeof(none));
        Cure_Uses(&none, step, &a, &b);
        cure.supplies[a]--;
        if (b >= 0) {
            cure.supplies[b] -= b == S_WATER ? 2 : 1;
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
                p->Damage(world, world, 20, p->origin, vec_zero, vec_zero, 0, DAMAGE_NO_ARMOR | DAMAGE_NO_KNOCKBACK, MOD_NONE);
                gi.SendServerCommand(p->edict - g_entities, "print \"" HUD_MESSAGE_YELLOW "Too much morphine\n\"");
            }
        } else if (step == CT_TABLETS) {
            cure.tabletsUntil = level.time + 600;
            for (int i = 0; i < cure.numWounds; i++) {
                cure.w[i].flags &= ~CF_INFECTED;
            }
        } else {
            float back = cure.bled < 30 ? cure.bled : 30;
            cure.bled -= back;
            p->health += back;
            if (p->health > p->max_health) {
                p->health = p->max_health;
            }
        }
        cure.changed = true;
        return;
    }

    cureWound_t *w = &cure.w[wi];
    Cure_Uses(w, step, &a, &b);
    if (a >= 0) {
        cure.supplies[a]--;
    }
    if (b >= 0) {
        cure.supplies[b]--;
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
    cure.changed = true;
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
    str s = va("curestate %d", S_COUNT);

    for (int i = 0; i < S_COUNT; i++) {
        s += va(" %d", cure.supplies[i]);
    }
    s += va(" %d %d %.1f %d %d %d %d", cure.busy ? cure.busyWound : -2, cure.busy ? cure.busyStep : 0,
            cure.busy ? cure.busyUntil - level.time : 0.0f,
            cure.morphineUntil > level.time ? (int)(cure.morphineUntil - level.time) : 0, Cure_Pain(), (int)cure.bled,
            cure.numWounds);
    for (int i = 0; i < cure.numWounds; i++) {
        const cureWound_t *w = &cure.w[i];
        s += va(" %d %d %d %d %d %d %d", w->part, w->type, w->flags, (int)(w->bleed * 100 + 0.5f), Cure_Needs(w),
                w->healAt ? (int)(w->healAt - level.time + 0.99f) : -1, w->organs & 0x1fff);
    }
    gi.SendServerCommand(p->edict - g_entities, "%s", s.c_str());
    cure.lastSent = level.time;
}

// the client found where the round went in him (its voxel body, cgame BG_Shot): the newest gunshot on
// that part is made to match. "curehit <location> <stayed> <in bone> <organs> <calibre>"
static void Cure_Hit(void)
{
    int part = Cure_Part(atoi(gi.Argv(1))), stayed = atoi(gi.Argv(2)), inBone = atoi(gi.Argv(3));
    int organs = atoi(gi.Argv(4));

    for (int i = cure.numWounds - 1; i >= 0; i--) {
        cureWound_t *w = &cure.w[i];
        if (w->type != CW_GUNSHOT || w->part != part || level.time - w->made > 1.5f || w->organs) {
            continue;
        }
        w->flags &= ~(CF_LODGED | CF_INBONE);
        if (stayed) {
            w->flags |= CF_LODGED | (inBone ? CF_INBONE : 0);
        }
        w->organs = organs ? organs : 1 << 30; // (told)
        // (1 brain, 2 heart, 4 8 lungs, 16 liver, 32 neck vessels, 512 spleen: a heavy bleed)
        if (organs & (2 | 4 | 8 | 16 | 32 | 512)) {
            w->flags |= CF_HEAVY;
            w->flags &= ~CF_STOPPED;
            if (w->bleed < 0.5f) {
                w->bleed = 0.5f;
            }
        }
        if (inBone && stayed && Cure_Limb(part)) {
            bool broken = false;
            for (int j = 0; j < cure.numWounds; j++) {
                broken |= cure.w[j].part == part && cure.w[j].type == CW_FRACTURE && !cure.w[j].healAt;
            }
            if (!broken) {
                Cure_AddWound(part, CW_FRACTURE, 30, MOD_BULLET);
            }
        }
        cure.changed = true;
        return;
    }
}

qboolean G_Cure_ClientCommand(gentity_t *ent, const char *cmd)
{
    Player *p;

    if (!Q_stricmp(cmd, "curehit")) {
        if (G_Cure_On() && gi.Argc() >= 6) {
            if (!cure.loaded) {
                Cure_Load();
            }
            Cure_Hit();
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
    if (!cure.loaded) {
        Cure_Load();
    }
    if (gi.Argc() >= 3 && !p->IsDead() && !cure.busy) {
        int         wi = atoi(gi.Argv(1)), step = atoi(gi.Argv(2));
        const char *why;

        if (step >= CT_EXTRACT && step <= CT_PLASMA) {
            why = Cure_Refuse(wi, step);
            if (!why) {
                cure.busy      = true;
                cure.busyWound = step >= CT_MORPHINE ? -1 : wi;
                cure.busyStep  = step;
                cure.busyUntil = level.time + cureTreat[step].secs
                               * (step == CT_EXTRACT && wi >= 0 && (cure.w[wi].flags & CF_INBONE) ? 2.0f : 1.0f);
            } else {
                gi.SendServerCommand(ent - g_entities, "print \"" HUD_MESSAGE_YELLOW "%s: %s\n\"", cureTreat[step].name, why);
            }
        }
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
    if (!cure.loaded) {
        Cure_Load();
    }
    // the canteen gives what's liquid, the first-aid box what isn't, the surgeon's pack some of everything
    add = amount <= 25 ? canteen : amount <= 50 ? firstaid : surgeon;
    for (int i = 0; i < S_COUNT; i++) {
        cure.supplies[i] += add[i];
        if (cure.supplies[i] > cureCap[i]) {
            cure.supplies[i] = cureCap[i];
        }
    }
    cure.changed = true;
}

float G_Cure_SpeedScale(Player *p)
{
    float k = 1.0f;

    if (!G_Cure_On() || !cure.loaded) {
        return 1.0f;
    }
    if (Cure_Pain() >= 3 && cure.morphineUntil <= level.time) {
        k = 0.85f;
    }
    for (int i = 0; i < cure.numWounds; i++) {
        const cureWound_t *w = &cure.w[i];
        if (w->type == CW_FRACTURE && !(w->flags & CF_SPLINTED) && (w->part == CP_LLEG || w->part == CP_RLEG)) {
            return 0.6f;
        }
    }
    return k;
}

void G_Cure_Think(Player *p)
{
    float dt, loss = 0;

    if (!G_Cure_On() || !p || !p->edict) {
        return;
    }
    if (!cure.loaded) {
        Cure_Load();
    }
    dt             = level.time - cure.lastThink;
    cure.lastThink = level.time;
    if (dt < 0 || dt > 1) {
        dt = 0; // (a new level, a load)
    }
    if (p->IsDead()) {
        if (cure.numWounds || cure.busy) {
            // (dead: what killed him goes with him; the supplies stay for the retry)
            cure.numWounds = 0;
            cure.busy      = false;
            cure.bled      = 0;
            cure.changed   = true;
        }
    } else {
        if (cure.busy && level.time >= cure.busyUntil) {
            cure.busy = false;
            Cure_Finish(p, cure.busyWound, cure.busyStep);
            cure.changed = true;
        }
        for (int i = 0; i < cure.numWounds; i++) {
            cureWound_t *w = &cure.w[i];

            loss += w->bleed;
            if ((w->flags & CF_DIRTY) && !(w->flags & CF_ROLLED) && level.time - w->made > 120) {
                // two minutes without sulfa in it: as often as not it's infected
                w->flags |= CF_ROLLED;
                if (cure.tabletsUntil <= level.time && G_Random(1.0f) < ((w->flags & CF_CLEANED) ? 0.3f : 0.6f)) {
                    w->flags |= CF_INFECTED;
                }
                cure.changed = true;
            }
            if (w->flags & CF_INFECTED) {
                loss += 0.03f;
            }
            if ((w->flags & CF_DRESSED) && (w->flags & CF_DEEP) && !(w->flags & CF_SUTURED)
                && level.time - w->dressedAt > 60) {
                // a dressing over an open wound: soaked through
                w->flags &= ~CF_DRESSED;
                w->bleed     = w->bleed * 2 + 0.05f;
                w->healAt    = 0;
                cure.changed = true;
            }
            if (w->healAt && level.time >= w->healAt) {
                cure.w[i] = cure.w[--cure.numWounds];
                if (cure.busy && cure.busyWound == cure.numWounds) {
                    cure.busyWound = i;
                } else if (cure.busy && cure.busyWound == i) {
                    cure.busy = false;
                }
                i--;
                cure.changed = true;
            }
        }
        cure.bleedOwed += loss * dt;
        if (cure.bleedOwed >= 1) {
            float d = floorf(cure.bleedOwed);
            cure.bleedOwed -= d;
            cure.bled += d;
            if (p->health - d <= 0) {
                p->Damage(world, world, d + 1, p->origin, vec_zero, vec_zero, 0, DAMAGE_NO_ARMOR | DAMAGE_NO_KNOCKBACK,
                          MOD_NONE);
            } else {
                p->health -= d;
            }
        }
    }
    if (cure.changed || level.time - cure.lastSent > (cure.busy ? 0.25f : 1.0f)) {
        if (cure.changed || level.time - cure.lastSaved > 5) {
            Cure_Save();
        }
        cure.changed = false;
        Cure_Send(p);
    }
}

void G_Cure_NewGame(void)
{
    memset(&cure, 0, sizeof(cure));
}
