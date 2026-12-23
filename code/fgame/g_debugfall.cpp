/*
===========================================================================
Copyright (C) 2026 Brutally MoHAA contributors

This file is part of OpenMoHAA source code (GPL-2.0-or-later, see COPYING).
===========================================================================
*/

// g_debugfall.cpp: a log of where actors stand at the start of a level, to find bodies that
// fall through the ground. g_debugfall 1: every 250 ms for the first g_debugfall_secs seconds
// (8), each actor's name, origin, velocity, ground entity and two fresh traces 256 units down
// from him, one cylindrical (as his movement traces) and one not.

#include "g_local.h"
#include "actor.h"
#include "g_debugfall.h"

static cvar_t *g_debugfall;
static cvar_t *g_debugfall_secs;
static int     stamp[MAX_GENTITIES]; // each actor once per 250 ms

void G_DebugFall_Init(void)
{
    g_debugfall      = gi.Cvar_Get("g_debugfall", "0", 0);
    g_debugfall_secs = gi.Cvar_Get("g_debugfall_secs", "8", 0);
    memset(stamp, 0, sizeof(stamp));
}

static void DF_Trace(Actor *a, qboolean cyl, const char *tag)
{
    Vector  start = a->origin, end = a->origin;
    trace_t tr;

    end[2] -= 256;
    tr = G_Trace(start, a->mins, a->maxs, end, a, MASK_PATHSOLID, cyl, "G_DebugFall");
    gi.Printf(
        "  %s: frac %.3f end z %.3f ss %d as %d ent %d normal (%.2f %.2f %.2f) dist %.2f surf 0x%x cont 0x%x\n",
        tag,
        tr.fraction,
        tr.endpos[2],
        tr.startsolid,
        tr.allsolid,
        tr.entityNum,
        tr.plane.normal[0],
        tr.plane.normal[1],
        tr.plane.normal[2],
        tr.plane.dist,
        tr.surfaceFlags,
        tr.contents
    );
}

void G_DebugFall_Think(Actor *a)
{
    if (!g_debugfall || !g_debugfall->integer || !a || !a->edict) {
        return;
    }
    if (level.inttime > g_debugfall_secs->value * 1000) {
        return;
    }
    int        slot = level.inttime / 250;
    if (stamp[a->entnum] == slot + 1) {
        return;
    }
    stamp[a->entnum] = slot + 1;

    gi.Printf(
        "debugfall %6d ms: %d '%s' org (%.3f %.3f %.3f) vel (%.1f %.1f %.1f) ground %d mins z %.1f maxs z %.1f "
        "solid %d contents 0x%x\n",
        level.inttime,
        a->entnum,
        a->TargetName().c_str(),
        a->origin[0],
        a->origin[1],
        a->origin[2],
        a->velocity[0],
        a->velocity[1],
        a->velocity[2],
        a->groundentity ? (int)(a->groundentity - g_entities) : -1,
        a->mins[2],
        a->maxs[2],
        a->edict->solid,
        a->edict->r.contents
    );
    DF_Trace(a, qtrue, "cyl  ");
    DF_Trace(a, qfalse, "box  ");
}
