// Brutally MoHAA: the advanced medical system, the CURE menu on N (g_cure.cpp)
#pragma once

class Player;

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
void     G_Cure_Damage(Player *p, float damage, int mod, int location); // Player::ArmorDamage
void     G_Cure_Think(Player *p);                                       // Player::Think
void     G_Cure_Pickup(Player *p, int amount);                          // Health::PickupHealth
float    G_Cure_SpeedScale(Player *p);                                  // a broken leg, pain
qboolean G_Cure_ClientCommand(gentity_t *ent, const char *cmd);         // "cure <wound> <step>"
void     G_Cure_NewGame(void);                                          // each level's start: read again from the game's variables
