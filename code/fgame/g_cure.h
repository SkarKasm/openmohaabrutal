// Brutally MoHAA: the advanced medical system, the CURE menu on N (g_cure.cpp)
#pragma once

class Player;
class Actor;
class Entity;

// the parts of him a wound can be on (the client's figure has the same: cg_cure.cpp)
enum {
    CP_HEAD,
    CP_NECK,
    CP_CHEST,
    CP_BELLY,
    CP_LARM,
    CP_RARM,
    CP_LLEG,
    CP_RLEG,
    CP_COUNT
};

bool     G_Cure_On(void);
void     G_Cure_MissionStart(const char *map, bool first); // a new mission: a full kit
void     G_Cure_Damage(Player *p, float damage, int mod, int location); // Player::ArmorDamage
void     G_Squad_LevelStart(void);                                     // G_HitReact_ClientBegin
void     G_Squad_LevelEnd(const char *next);                           // G_BeginIntermission
void     G_Squad_Think(Player *p);                                      // Player::Think
void     G_Cure_Think(Player *p);                                       // Player::Think
void     G_Cure_Pickup(Player *p, int amount);                          // Health::PickupHealth
float    G_Cure_SpeedScale(Player *p);                                  // a broken leg, pain
qboolean G_Cure_ClientCommand(gentity_t *ent, const char *cmd);         // "cure <wound> <step>"
void     G_Cure_NewGame(void);
void     G_Cure_ActorDamage(Actor *a, float damage, int mod, int location); // an ally hit (Sentient::ArmorDamage)
bool     G_Cure_SaveAlly(Actor *a, Entity *attacker, int mod, int location); // an ally would die: down instead (true)                                          // each level's start: read again from the game's variables
