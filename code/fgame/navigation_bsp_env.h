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

// navigation_bsp_env.h: what the BSP loader (navigation_bsp*.cpp) needs from its host module.
//
// The server game builds its navigation mesh with it. Brutally MoHAA also builds it into the
// client game, where the ragdolls' physics world is made from the same triangles. There, the
// few game imports it uses are given by cgame (cg_physworld.cpp).

#pragma once

#ifdef CGAME_DLL

#    include "../cgame/cg_local.h"
#    include "../corepp/container.h"
#    include "../corepp/vector.h"

struct navBspImport_t {
    void *(*Malloc)(size_t size);
    void (*Free)(void *ptr);
    long (*FS_FOpenFile)(const char *qpath, fileHandle_t *file, qboolean uniqueFILE, qboolean quiet);
    size_t (*FS_Read)(void *buffer, size_t len, fileHandle_t fileHandle);
    int (*FS_Seek)(fileHandle_t f, long offset, int origin);
    void (*FS_FCloseFile)(fileHandle_t fileHandle);
};

// (named gi, so the loader's code is the same in both modules)
extern navBspImport_t navbsp_gi;
#    define gi navbsp_gi

#else

#    include "g_local.h"

#endif
