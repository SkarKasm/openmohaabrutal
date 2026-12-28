/*
===========================================================================
Copyright (C) 2026 the OpenMoHAA team, Brutally MoHAA contributors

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


// cg_brutalguts.h -- Brutally MoHAA: guts spilling out of the dead (cg_brutalguts.cpp)

#pragma once

typedef struct {
    int          body;                      // cg_gore.cpp's
    const float *pose;
    vec3_t       origin, axis[3];
    float        scale, metres;             // game units and metres to a model unit
    qboolean     plenty;                    // all the loops, and long ones, however small the hole (the medic's patient)
    int          numCaps;                   // him as capsules (world space)
    vec3_t       a[24], b[24];
    float        r[24];
} gutsBody_t;

void CG_Guts_Clear(void);
void CG_Guts_Free(int body);
void CG_Guts_Body(const gutsBody_t *b);
