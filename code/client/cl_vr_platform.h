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

// cl_vr_platform.h -- what the OpenXR code in cl_vr.cpp needs from the platform.
//
// cl_vr.cpp (session, swapchains, tracking, controllers, frame loop) is the same on
// every platform. Each platform supplies these few functions in its own file:
//   cl_vr_win32.cpp   Windows, desktop OpenGL (XR_KHR_opengl_enable)
//   (Quest: an Android file, OpenGL ES through XR_KHR_opengl_es_enable)
// and the build defines USE_OPENXR where one is compiled in.

#ifndef __CL_VR_PLATFORM_H__
#define __CL_VR_PLATFORM_H__

#ifdef USE_OPENXR

#    include "cl_vr_xr.h"

// load the OpenXR loader and return its xrGetInstanceProcAddr (NULL: no loader)
PFN_xrGetInstanceProcAddr VR_Plat_LoadLoader(void);
void                      VR_Plat_UnloadLoader(void);

// the graphics binding extension to enable (XR_KHR_OPENGL_ENABLE_EXTENSION_NAME, ...)
const char *VR_Plat_GraphicsExtension(void);

// extra structure chained to XrInstanceCreateInfo::next, or NULL
const void *VR_Plat_InstanceCreateNext(void);

// the graphics requirements call that must come before xrCreateSession, then the
// binding to chain to XrSessionCreateInfo::next (the renderer's GL context is current)
const void *VR_Plat_GraphicsBinding(XrInstance instance, XrSystemId systemId, PFN_xrGetInstanceProcAddr getProc);

// the swapchain's GL texture names
qboolean VR_Plat_SwapchainImages(
    XrSwapchain swapchain, PFN_xrEnumerateSwapchainImages enumerate, uint32_t maxImages, uint32_t *count, unsigned int *textures
);

// a GL entry point from the renderer's context
void *VR_Plat_GLProc(const char *name);

#endif // USE_OPENXR

#endif // __CL_VR_PLATFORM_H__
