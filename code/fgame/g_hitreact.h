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

// g_hitreact.h: hit reactions on living soldiers (server side)
//
// Ported from Brutally RealRTCW VR (g_vrextras.c: G_VRX_Stun, G_VRX_KnockDown and the
// vrfell / vrdownpos / vrstagger / vrgetupyaw commands).
//
// A soldier shot and still alive is stunned for a moment: he doesn't fight or walk, and the
// client's active ragdoll (HitReact on Jolt) has him stagger under the bullets, catching
// himself, clutching the wound. Blown off his feet by a blast that doesn't kill him, or shoved
// over by the stagger (the client's HR_EV_FELL), he is knocked down: he lies there a few
// seconds and then gets up. The server only keeps the AI still and tells the clients who is
// stunned and who is down (EF_HR_STUNNED, EF_HR_DOWNED); the bodies are the client's.
//
// Cvars:
//   g_hitreact        0 off, 1 stun only, 2 stun and knockdown (default 2)
//   g_headshotKills   1 a round into an enemy's head kills him (0: four times the damage)
//   g_organDamage     1 where a round goes decides what it does (HR_OrganShot): brain, heart,
//                     lungs, liver, the neck's artery or spine (single player, enemies). 0: off
//   g_organsOnly      1 a bullet doesn't take an enemy's health: what it went through decides (and how much he
//                     has bled, g_organBleedOut). Blasts, blows and falls still do. 0: his health as well
//   g_organBleedOut   this much blood lost and he's down for good: a rifle's wound is 3, a pistol's 1.5, a
//                     pellet's 0.6, a heavy gun's 10 (9). 0: never
//   g_killCam         1 every so many of the player's kills with a gun with no scope are seen from close by, slowed
//   g_killCamKills    how many: this, or one more (6)
//   g_sceneCam        1 so are some men with a part of their own in a mission (HR_Scene)
//   g_surrenderFlee   1 a man who gave up makes a run for it when the player isn't aiming at him
//   g_organHeartMin/Max  seconds from a heart shot to death (0.5 to 1.5)
//   g_organNeckTime   the neck's artery: dead within this many seconds (20; three quarters at the soonest)
//   g_organLiverTime  the liver: down, bleeding out within this many seconds (75)
//   g_organLungsTime  both lungs: down, dead within this many seconds (45)
//   g_organLungAim    one lung: his aim times this (0.5), worse as he tires
//   g_organLungSpeed  one lung: his pace times this (0.75), slower as he tires
//   g_organLungTire   one lung: seconds till he's as tired as he gets (60)
//   cg_itemPhysics    1 what the dead drop is loose in the client's physics
//   g_hitreact_debug  1 prints each stun, knockdown and get-up

#pragma once

#include "g_local.h"

class Actor;
class Entity;
class Sentient;
class Event;

void     G_HitReact_Init(void);                  // once per level, before any actor thinks
void     G_HitReact_Pain(Actor *self, Event *ev); // EV_Pain on an actor, before its own pain handling
void     G_HitReact_Killed(Actor *self);          // killed: whatever he was doing is over
void     G_HitReact_Think(Actor *self);           // every AI frame of a living actor
bool     G_HitReact_Captive(Actor *self);         // gave up (his AI's off), and now runs for it (g_surrenderFlee)
void     G_HitReact_CaptiveRun(Actor *self);      // ...a frame of that
bool     G_HitReact_Holding(Actor *self);         // stunned, staggering, down or getting up: keep him in pain
bool     G_HitReact_ClientActs(void);             // single player, with the client's ragdolls on
bool     G_HitReact_Owns(Actor *self);            // ...and the client's ragdoll acts it out: no stock pain animation
bool     G_HitReact_Downed(Actor *self);          // on the floor (or getting up)
void     G_HitReact_Casualty(Actor *self);        // one of ours saved from dying: down till treated (g_cure.cpp)
void     G_HitReact_Revive(Actor *self);          // treated: up again, every wound gone
void     G_HitReact_ClientBegin(gentity_t *ent); // the war crime tally back to the client
bool     G_HitReact_HeartShot(Actor *self);      // shot through the heart
qboolean G_HitReact_ClientCommand(gentity_t *ent, const char *cmd); // hrfell, hrdownpos, hrstagger, hrgetupyaw, hrhead, hritem

// a round into an enemy's head kills him, whatever health he has left (g_headshotKills)
bool     G_HitReact_HeadKills(Sentient *self, Entity *attacker, int mod, int location);
void     G_HitReact_ShotBy(Sentient *self, Entity *attacker, int mod); // each hit, for hrhead: who shot him
class Player;
bool     G_HitReact_Prone(Player *p, usercmd_t *ucmd, bool allowed); // lying prone this frame (g_prone)
float    G_HitReact_ProneSpeed(void);
void     G_HitReact_QuickGrenade(Player *p, usercmd_t *ucmd); // G: the grenade thrown, the gun back
bool     G_HitReact_CriesAlready(Actor *self, const char *say); // still crying out from the last hit: not again over it
bool     G_HitReact_Mute(Actor *self); // shot through the neck: no voice (Actor::EventSetSayAnim)
// the player's first round into an arm or a leg of an enemy's doesn't kill him (g_limbShots): the damage it does
float    G_HitReact_Limb(Sentient *self, Entity *attacker, int location, int mod, float damage);
bool     G_HitReact_JustMaimed(Entity *ent); // this moment, by a rifle's round
// what a hit takes off his health: with g_organsOnly next to nothing, if the client is to say what it went through
float    G_HitReact_ByOrgans(Sentient *self, Entity *attacker, int location, int mod, float damage);
bool     G_HitReact_OrgansOnly(Sentient *self, Entity *attacker, int mod); // is it so for him
bool     G_HitReact_WouldBeLast(Entity *dead); // LastOfFight, asked beforehand
bool     G_HitReact_LastOfFight(Entity *dead); // the player's third kill or more in a row, and nobody is left to fight him
void     G_HitReact_Died(Sentient *self, Entity *attacker); // killed
void     G_HitReact_Hand(Sentient *self, Entity *attacker, int location, int mod); // a hand shot through (g_handDisarm)

// dropped: the client's physics has it (EF_LOOSE_ITEM, cg_physitem.cpp) if it can
bool     G_HitReact_LooseItem(Entity *ent);
