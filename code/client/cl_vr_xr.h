/*
===========================================================================
Copyright (C) 2026 Brutally RealRTCW VR contributors

This file is part of OpenMoHAA source code, licensed under the GNU General
Public License version 2 or later; see COPYING.txt.
===========================================================================
*/

// cl_vr_xr.h -- the OpenXR headers, set up for this platform (no prototypes: every
// entry point is fetched from the loader at run time).

#ifndef __CL_VR_XR_H__
#define __CL_VR_XR_H__

#ifdef _WIN32
#    ifndef WIN32_LEAN_AND_MEAN
#        define WIN32_LEAN_AND_MEAN
#    endif
#    include <windows.h>
#    include <unknwn.h> // openxr_platform.h's win32 section references IUnknown
#    define XR_USE_PLATFORM_WIN32
#    define XR_USE_GRAPHICS_API_OPENGL
#elif defined(__ANDROID__)
#    include <jni.h>
#    include <EGL/egl.h>
#    define XR_USE_PLATFORM_ANDROID
#    define XR_USE_GRAPHICS_API_OPENGL_ES
#endif

#define XR_NO_PROTOTYPES
#include <openxr/openxr.h>
#include <openxr/openxr_platform.h>

#endif // __CL_VR_XR_H__
