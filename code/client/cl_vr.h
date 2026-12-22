/*
===========================================================================
Copyright (C) 2026 Brutally RealRTCW VR contributors

This file is part of OpenMoHAA source code, licensed under the GNU General
Public License version 2 or later; see COPYING.txt.
===========================================================================
*/

// cl_vr.h -- the engine's headset support (cl_vr.cpp), called from the client.
// Without USE_OPENXR every call is a no-op and the game runs on the monitor.

#ifndef __CL_VR_H__
#define __CL_VR_H__

#ifdef __cplusplus
extern "C" {
#endif

void     CL_VR_Init(void);            // before the renderer starts: sizes it for the headset
void     CL_VR_Shutdown(void);        // after the renderer is gone
void     CL_VR_InitSession(void);     // once the renderer has its GL context
void     CL_VR_ShutdownSession(void); // before the renderer destroys its GL context
void     CL_VR_BeginFrame(void);      // waits for the headset, samples head, hands, buttons
void     CL_VR_ProcessInput(void);    // controller -> game commands / menu input
void     CL_VR_ApplyCursor(void);     // the laser pointer moves the menu cursor
void     CL_VR_CreateCmd(usercmd_t *cmd);
qboolean CL_VR_RenderFrame(void); // both eyes and the 2D layer; qfalse: draw on the monitor
void     CL_VR_EndFrame(void);    // closes a frame that wasn't rendered
qboolean CL_VR_Active(void);

#ifdef __cplusplus
}
#endif

#endif // __CL_VR_H__
