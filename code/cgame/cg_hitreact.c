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

// cg_hitreact.c: the client half of hit reactions on living soldiers. See cg_hitreact.h.

#include "cg_local.h"
#include "cg_hitreact.h"

// HitReact's events (hitreact.h hrEvent_t; the same numbers, so this file needs no Jolt)
enum {
    CG_HR_EV_FELL = 1,  // stunned and shoved over: knock him down
    CG_HR_EV_POSITION,  // args[0..2]: where his body has got to: move his game body there
    CG_HR_EV_HOLD,      // the stun's over but he's still reeling: hold him a moment longer
    CG_HR_EV_GETUP_YAW  // args[0]: the yaw he gets up facing (degrees)
};

#define CG_HR_POS_MS  100 // at most this often per body: where he's got to
#define CG_HR_HOLD_MS 250 // and still reeling (the server holds him 500 ms per report)

static int cgHrLastPos[MAX_GENTITIES];
static int cgHrLastHold[MAX_GENTITIES];

int CG_HitReact_State(const centity_t *cent)
{
    int flags;

    if (!cent || !cent->currentValid || cent->currentState.eType != ET_MODELANIM) {
        return CG_HR_NONE;
    }
    flags = cent->currentState.eFlags;
    if (flags & EF_DEAD) {
        return CG_HR_NONE;
    }
    if (flags & EF_HR_DOWNED) {
        return CG_HR_DOWNED;
    }
    if (flags & EF_HR_STUNNED) {
        return CG_HR_STUNNED;
    }
    return CG_HR_NONE;
}

void CG_HitReact_HostEvent(int entityNum, int event, const float *args)
{
    if (entityNum <= 0 || entityNum >= MAX_GENTITIES) {
        return;
    }
    switch (event) {
    case CG_HR_EV_FELL:
        cgi.SendClientCommand(va("hrfell %d", entityNum));
        break;
    case CG_HR_EV_POSITION:
        if (!args || (cg.time >= cgHrLastPos[entityNum] && cg.time < cgHrLastPos[entityNum] + CG_HR_POS_MS)) {
            break;
        }
        cgHrLastPos[entityNum] = cg.time;
        cgi.SendClientCommand(va("hrdownpos %d %d %d %d", entityNum, (int)args[0], (int)args[1], (int)args[2]));
        break;
    case CG_HR_EV_HOLD:
        if (cg.time >= cgHrLastHold[entityNum] && cg.time < cgHrLastHold[entityNum] + CG_HR_HOLD_MS) {
            break;
        }
        cgHrLastHold[entityNum] = cg.time;
        cgi.SendClientCommand(va("hrstagger %d", entityNum));
        break;
    case CG_HR_EV_GETUP_YAW:
        if (args) {
            cgi.SendClientCommand(va("hrgetupyaw %d %.0f", entityNum, args[0]));
        }
        break;
    default:
        break;
    }
}

void CG_HitReact_Clear(void)
{
    memset(cgHrLastPos, 0, sizeof(cgHrLastPos));
    memset(cgHrLastHold, 0, sizeof(cgHrLastHold));
}
