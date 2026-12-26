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
//   g_hitreact_debug  1 prints each stun, knockdown and get-up

#pragma once

#include "g_local.h"

class Actor;
class Event;

void     G_HitReact_Init(void);                  // once per level, before any actor thinks
void     G_HitReact_Pain(Actor *self, Event *ev); // EV_Pain on an actor, before its own pain handling
void     G_HitReact_Killed(Actor *self);          // killed: whatever he was doing is over
void     G_HitReact_Think(Actor *self);           // every AI frame of a living actor
bool     G_HitReact_Holding(Actor *self);         // stunned, staggering, down or getting up: keep him in pain
bool     G_HitReact_ClientActs(void);             // single player, with the client's ragdolls on
bool     G_HitReact_Owns(Actor *self);            // ...and the client's ragdoll acts it out: no stock pain animation
bool     G_HitReact_Downed(Actor *self);          // on the floor (or getting up)
qboolean G_HitReact_ClientCommand(gentity_t *ent, const char *cmd); // hrfell, hrdownpos, hrstagger, hrgetupyaw
