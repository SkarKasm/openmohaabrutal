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

// cl_vr_win32.cpp -- OpenXR on Windows with desktop OpenGL (see cl_vr_platform.h).
// Ported from the Windows parts of RealRTCW-VR's client/cl_vr.c.

#include "client.h"

#if defined(USE_OPENXR) && defined(_WIN32)

#    include "cl_vr_platform.h"

static HMODULE xrLoader;

PFN_xrGetInstanceProcAddr VR_Plat_LoadLoader(void)
{
    static const char *names[] = {"openxr_loader.dll", "libopenxr_loader.dll"};
    int                i;

    for (i = 0; i < (int)ARRAY_LEN(names) && !xrLoader; i++) {
        xrLoader = LoadLibraryA(names[i]);
    }
    if (!xrLoader) {
        Com_Printf("VR: no OpenXR loader (openxr_loader.dll) found, running on the monitor\n");
        return NULL;
    }
    return (PFN_xrGetInstanceProcAddr)GetProcAddress(xrLoader, "xrGetInstanceProcAddr");
}

void VR_Plat_UnloadLoader(void)
{
    if (xrLoader) {
        FreeLibrary(xrLoader);
        xrLoader = NULL;
    }
}

const char *VR_Plat_GraphicsExtension(void)
{
    return XR_KHR_OPENGL_ENABLE_EXTENSION_NAME;
}

const void *VR_Plat_InstanceCreateNext(void)
{
    return NULL;
}

typedef PROC(WINAPI *vrWglGetProcAddress_t)(LPCSTR name);
typedef HGLRC(WINAPI *vrWglGetCurrentContext_t)(void);
typedef HDC(WINAPI *vrWglGetCurrentDC_t)(void);

const void *VR_Plat_GraphicsBinding(XrInstance instance, XrSystemId systemId, PFN_xrGetInstanceProcAddr getProc)
{
    static XrGraphicsBindingOpenGLWin32KHR      binding;
    XrGraphicsRequirementsOpenGLKHR             req = {XR_TYPE_GRAPHICS_REQUIREMENTS_OPENGL_KHR};
    PFN_xrGetOpenGLGraphicsRequirementsKHR      getReq = NULL;
    HMODULE                                     gl     = GetModuleHandleA("opengl32.dll");
    vrWglGetCurrentContext_t                    getContext;
    vrWglGetCurrentDC_t                         getDC;

    if (!gl) {
        Com_Printf("VR: opengl32.dll is not loaded\n");
        return NULL;
    }
    getContext = (vrWglGetCurrentContext_t)GetProcAddress(gl, "wglGetCurrentContext");
    getDC      = (vrWglGetCurrentDC_t)GetProcAddress(gl, "wglGetCurrentDC");
    if (!getContext || !getDC) {
        return NULL;
    }

    // mandatory before xrCreateSession
    if (XR_FAILED(getProc(instance, "xrGetOpenGLGraphicsRequirementsKHR", (PFN_xrVoidFunction *)&getReq)) || !getReq) {
        Com_Printf("VR: missing xrGetOpenGLGraphicsRequirementsKHR\n");
        return NULL;
    }
    getReq(instance, systemId, &req);

    Com_Memset(&binding, 0, sizeof(binding));
    binding.type  = XR_TYPE_GRAPHICS_BINDING_OPENGL_WIN32_KHR;
    binding.hDC   = getDC();
    binding.hGLRC = getContext();
    if (!binding.hDC || !binding.hGLRC) {
        Com_Printf("VR: no current GL context\n");
        return NULL;
    }
    return &binding;
}

qboolean VR_Plat_SwapchainImages(
    XrSwapchain swapchain, PFN_xrEnumerateSwapchainImages enumerate, uint32_t maxImages, uint32_t *count, unsigned int *textures
)
{
    XrSwapchainImageOpenGLKHR images[16];
    uint32_t                  i, n = 0;

    if (maxImages > ARRAY_LEN(images)) {
        maxImages = ARRAY_LEN(images);
    }
    for (i = 0; i < maxImages; i++) {
        images[i].type  = XR_TYPE_SWAPCHAIN_IMAGE_OPENGL_KHR;
        images[i].next  = NULL;
        images[i].image = 0;
    }
    if (XR_FAILED(enumerate(swapchain, 0, &n, NULL)) || n > maxImages) {
        return qfalse;
    }
    if (XR_FAILED(enumerate(swapchain, n, &n, (XrSwapchainImageBaseHeader *)images))) {
        return qfalse;
    }
    for (i = 0; i < n; i++) {
        textures[i] = images[i].image;
    }
    *count = n;
    return qtrue;
}

void *VR_Plat_GLProc(const char *name)
{
    HMODULE               gl = GetModuleHandleA("opengl32.dll");
    vrWglGetProcAddress_t getProc;
    void                 *p = NULL;

    if (!gl) {
        return NULL;
    }
    getProc = (vrWglGetProcAddress_t)GetProcAddress(gl, "wglGetProcAddress");
    if (getProc) {
        p = (void *)getProc(name);
    }
    // wglGetProcAddress returns small sentinel values for unsupported names on some drivers
    if (!p || p == (void *)1 || p == (void *)2 || p == (void *)3 || p == (void *)-1) {
        p = (void *)GetProcAddress(gl, name);
    }
    return p;
}

#endif
