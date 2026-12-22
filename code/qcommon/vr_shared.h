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

// vr_shared.h -- headset state shared by the engine (client/cl_vr.cpp) and the
// cgame / fgame modules.
//
// Ported from RealRTCW-VR (Brutally RealRTCW VR). The engine owns one vrShared_t
// (com_vr) and hands its address to cgame (clientGameImport_t::vr) and fgame
// (game_import_t::vr). Single player runs everything in one process, so the modules
// read live tracking data straight from it.
//
// Nothing in here is platform specific: the PC (OpenXR on Windows) and the Quest
// (OpenXR on Android) builds share this file and everything that reads it.

#ifndef __VR_SHARED_H__
#define __VR_SHARED_H__

#ifdef __cplusplus
extern "C" {
#endif

#define VR_PASS_FLAT    0       // no headset: normal monitor rendering
#define VR_PASS_EYE     1       // render the 3D world only, for vr->eye
#define VR_PASS_2D      2       // render 2D only (HUD, menus, cinematics) into the UI layer

#define VR_HAND_LEFT    0
#define VR_HAND_RIGHT   1

// refdef flag: this scene is the first person world view, the renderer gives it the
// current eye's frustum and eye offset (set by cgame in CG_DrawActive)
#define RDF_VRVIEW      0x0100

typedef struct vrShared_s {
    //
    // written by the engine every frame
    //
    int   active;      // a headset frame is being produced
    int   pass;        // VR_PASS_*
    int   eye;         // 0 = left, 1 = right during VR_PASS_EYE
    float worldScale;  // game units per metre
    int   rightHanded; // dominant hand is the right hand

    // Poses are in "play space": Quake axes (x forward, y left, z up), game units,
    // origin on the floor, already rotated by the artificial (thumbstick) turn. The
    // world yaw of anything in play space is its play space yaw + yawOffset, because
    // the engine sends weaponAngles as the usercmd angles.
    float hmdOrigin[3];
    float hmdAngles[3];
    float handOrigin[2][3]; // grip pose, indexed by VR_HAND_*
    float handAngles[2][3]; // the hand's pointing direction (aim pose)
    int   handValid[2];

    float weaponAngles[3]; // aim sent as the usercmd angles (play space)
    float eyeOffset[3];    // this eye from the head centre (forward, left, up; game units)

    int   menuPointer;     // a menu is up: hide the gun, show the laser pointer
    int   pointerVisible;  // pointerStart/End are valid
    float pointerStart[3]; // laser pointer, play space
    float pointerEnd[3];

    int gripDown[2];    // grip buttons held, indexed by VR_HAND_*
    int triggerDown[2]; // triggers held

    //
    // written by cgame every frame
    //
    int   cutscene;     // scripted camera active, head look is free
    int   flatCutscene; // ...and shown on a flat screen in front of the player (cl_vr.cpp)
    float yawOffset;    // play space yaw -> world yaw
    float eyeHeight;    // eye height above the player's origin used for the view
    int   zoomed;       // scope / binocular view active
    int   inTurret;     // on a fixed gun or in a vehicle: the gun follows the hand's aim
    float lean[2];      // world: head out over the body (room scale, wanted by cl_vr.cpp)

    // where the gun hand is in the world this frame, so the server fires from the
    // hand and not from the eyes (single player, the local client only)
    int   gunWorldValid;
    int   gunWorldTime;      // cg.time it was set at
    float gunWorldOrigin[3]; // muzzle, world
    float gunWorldAngles[3]; // aim, world

    //
    // haptics: cgame/fgame request a pulse, the engine plays and clears it
    //
    float hapticAmplitude[2]; // 0..1, indexed by VR_HAND_*
    int   hapticDuration[2];  // msec

    float weaponScale; // guns and hands drawn this size (1 = the flat game's models)
} vrShared_t;

#ifdef __cplusplus
}
#endif

#endif // __VR_SHARED_H__
