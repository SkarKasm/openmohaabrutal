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

// cg_hitreact.h: the client half of hit reactions on living soldiers.
//
// The server (fgame/g_hitreact.cpp) decides who is stunned and who is knocked down and says
// so in two eFlags bits. The client's active ragdolls (HitReact on Jolt, the ragdoll code)
// draw it: each frame, for an actor with either bit, the ragdoll code calls
//   HR_Living(body, CG_HitReact_State(cent) == CG_HR_STUNNED, CG_HitReact_State(cent) == CG_HR_DOWNED)
// as RealRTCW-VR's CG_Ragdoll_Apply does, and passes HitReact's events (its hrHost_t.event
// callback) to CG_HitReact_HostEvent, which reports them to the server.

#pragma once

#ifdef __cplusplus
extern "C" {
#endif

#define CG_HR_NONE    0
#define CG_HR_STUNNED 1 // shot and stunned, alive: staggering under the bullets
#define CG_HR_DOWNED  2 // knocked down, alive: on the floor (cleared when the server stands him up)

// what the server says this entity is doing (an actor alive: 0 for the dead and everyone else)
int  CG_HitReact_State(const centity_t *cent);

// HitReact's hrHost_t.event for a living body on this entity: event is HR_EV_FELL,
// HR_EV_POSITION, HR_EV_HOLD or HR_EV_GETUP_YAW (hitreact.h), args as HitReact gives them
void CG_HitReact_HostEvent(int entityNum, int event, const float *args);

// map change: forget the throttles
void CG_HitReact_Clear(void);

#ifdef __cplusplus
}
#endif
