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

// tr_vr.c -- headset rendering for the GL1 renderer.
//
// Ported from RealRTCW-VR's renderer/tr_vr.c. The engine (client/cl_vr.cpp) owns the
// OpenXR session and its swapchains, and gives every swapchain image a framebuffer with
// a depth / stencil buffer. With a headset the renderer runs at the eye resolution
// (glConfig.vidWidth / vidHeight, see GLimp_Init), so for every pass it simply binds
// that framebuffer instead of the window and draws as it would on a monitor. Scenes
// flagged RDF_VRVIEW also get the eye's asymmetric frustum and eye offset.
//
// Nothing here knows about OpenXR, so the Quest build (GL ES through gl4es) can use it.

#include "tr_local.h"
#include "../qcommon/vr_shared.h"

#ifdef USE_LOCAL_HEADERS
#    include "SDL.h"
#else
#    include <SDL.h>
#endif

#ifndef GL_FRAMEBUFFER
#    define GL_FRAMEBUFFER          0x8D40
#    define GL_READ_FRAMEBUFFER     0x8CA8
#    define GL_DRAW_FRAMEBUFFER     0x8CA9
#    define GL_RENDERBUFFER         0x8D41
#    define GL_COLOR_ATTACHMENT0    0x8CE0
#    define GL_FRAMEBUFFER_COMPLETE 0x8CD5
#endif
#ifndef GL_RGBA8
#    define GL_RGBA8 0x8058
#endif

vrRenderState_t vrRender = {-1};

// framebuffer entry points: GL 3.0 / ARB_framebuffer_object, which the GL1 renderer
// doesn't load itself
typedef void(APIENTRY *vrGenFramebuffers_t)(GLsizei n, GLuint *ids);
typedef void(APIENTRY *vrDeleteFramebuffers_t)(GLsizei n, const GLuint *ids);
typedef void(APIENTRY *vrBindFramebuffer_t)(GLenum target, GLuint fb);
typedef void(APIENTRY *vrGenRenderbuffers_t)(GLsizei n, GLuint *ids);
typedef void(APIENTRY *vrDeleteRenderbuffers_t)(GLsizei n, const GLuint *ids);
typedef void(APIENTRY *vrBindRenderbuffer_t)(GLenum target, GLuint rb);
typedef void(APIENTRY *vrRenderbufferStorage_t)(GLenum target, GLenum format, GLsizei w, GLsizei h);
typedef void(APIENTRY *vrFramebufferRenderbuffer_t)(GLenum target, GLenum attachment, GLenum rbtarget, GLuint rb);
typedef GLenum(APIENTRY *vrCheckFramebufferStatus_t)(GLenum target);
typedef void(APIENTRY *vrBlitFramebuffer_t)(
    GLint sx0, GLint sy0, GLint sx1, GLint sy1, GLint dx0, GLint dy0, GLint dx1, GLint dy1, GLbitfield mask, GLenum filter
);

static struct {
    qboolean                    loaded, ok;
    vrGenFramebuffers_t         GenFramebuffers;
    vrDeleteFramebuffers_t      DeleteFramebuffers;
    vrBindFramebuffer_t         BindFramebuffer;
    vrGenRenderbuffers_t        GenRenderbuffers;
    vrDeleteRenderbuffers_t     DeleteRenderbuffers;
    vrBindRenderbuffer_t        BindRenderbuffer;
    vrRenderbufferStorage_t     RenderbufferStorage;
    vrFramebufferRenderbuffer_t FramebufferRenderbuffer;
    vrCheckFramebufferStatus_t  CheckFramebufferStatus;
    vrBlitFramebuffer_t         BlitFramebuffer;
} vrgl;

static qboolean R_VR_LoadGL(void)
{
    if (vrgl.loaded) {
        return vrgl.ok;
    }
    vrgl.loaded = qtrue;

#define VRGL(name) vrgl.name = (vr##name##_t)SDL_GL_GetProcAddress("gl" #name);
    VRGL(GenFramebuffers)
    VRGL(DeleteFramebuffers)
    VRGL(BindFramebuffer)
    VRGL(GenRenderbuffers)
    VRGL(DeleteRenderbuffers)
    VRGL(BindRenderbuffer)
    VRGL(RenderbufferStorage)
    VRGL(FramebufferRenderbuffer)
    VRGL(CheckFramebufferStatus)
    VRGL(BlitFramebuffer)
#undef VRGL

    vrgl.ok = vrgl.GenFramebuffers && vrgl.DeleteFramebuffers && vrgl.BindFramebuffer && vrgl.GenRenderbuffers
           && vrgl.DeleteRenderbuffers && vrgl.BindRenderbuffer && vrgl.RenderbufferStorage
           && vrgl.FramebufferRenderbuffer && vrgl.CheckFramebufferStatus && vrgl.BlitFramebuffer;
    if (!vrgl.ok) {
        ri.Printf(PRINT_WARNING, "VR: the OpenGL driver has no framebuffer objects\n");
    }
    return vrgl.ok;
}

/*
==============
RE_VR_SetEye
==============
*/
void RE_VR_SetEye(int eye, const float *fovTangents, const vec3_t eyeOffset)
{
    vrRender.eye = eye;

    if (eye < 0 || !fovTangents || !eyeOffset) {
        vrRender.eye = -1;
        return;
    }

    vrRender.fovTan[0] = fovTangents[0];
    vrRender.fovTan[1] = fovTangents[1];
    vrRender.fovTan[2] = fovTangents[2];
    vrRender.fovTan[3] = fovTangents[3];
    VectorCopy(eyeOffset, vrRender.eyeOffset);
}

/*
==============
RE_VR_BeginPass
==============
*/
void RE_VR_BeginPass(unsigned int targetFramebuffer, const float *clearColor)
{
    // anything still queued was meant for the previous target
    R_IssuePendingRenderCommands();

    if (!R_VR_LoadGL()) {
        return;
    }

    vrRender.targetFbo  = targetFramebuffer;
    vrRender.passActive = qtrue;

    vrgl.BindFramebuffer(GL_FRAMEBUFFER, targetFramebuffer);
    qglDrawBuffer(targetFramebuffer ? GL_COLOR_ATTACHMENT0 : GL_BACK);
    qglViewport(0, 0, glConfig.vidWidth, glConfig.vidHeight);
    qglScissor(0, 0, glConfig.vidWidth, glConfig.vidHeight);

    if (!clearColor) {
        return;
    }

    // the 2D pass has no world view to overwrite the previous image and needs
    // transparent pixels around the HUD, so start it from a known colour
    qglColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    qglDepthMask(GL_TRUE);
    qglClearColor(clearColor[0], clearColor[1], clearColor[2], clearColor[3]);
    qglClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
    qglDepthMask((glState.glStateBits & GLS_DEPTHMASK_TRUE) ? GL_TRUE : GL_FALSE);
}

/*
==============
RE_VR_EndPasses
==============
*/
void RE_VR_EndPasses(void)
{
    R_IssuePendingRenderCommands();

    vrRender.targetFbo  = 0;
    vrRender.passActive = qfalse;
    vrRender.eye        = -1;

    if (vrgl.ok) {
        vrgl.BindFramebuffer(GL_FRAMEBUFFER, 0);
        qglDrawBuffer(GL_BACK);
    }
}

/*
==============
RE_VR_PresentMirror

The desktop window shows one of the headset images. Called with a headset image while
it is still ours (before the swapchain releases it), that image is copied into the
mirror buffer, cropped to the window's shape around the eye's line of sight. Called
with 0 at the end of the frame, the mirror buffer is shown: presenting the window in
the middle of the headset passes could leave it black with some runtimes and drivers.
==============
*/
static GLuint   vrMirrorFbo, vrMirrorRb;
static int      vrMirrorW, vrMirrorH;
static qboolean vrMirrorFilled;

void R_VR_Shutdown(void)
{
    if (vrgl.ok) {
        if (vrMirrorFbo) {
            vrgl.DeleteFramebuffers(1, &vrMirrorFbo);
        }
        if (vrMirrorRb) {
            vrgl.DeleteRenderbuffers(1, &vrMirrorRb);
        }
    }
    vrMirrorFbo = vrMirrorRb = 0;
    vrMirrorW = vrMirrorH = 0;
    vrMirrorFilled        = qfalse;
    vrRender.passActive   = qfalse;
    vrRender.targetFbo    = 0;
    vrRender.eye          = -1;
    // the GL context may be new next time
    Com_Memset(&vrgl, 0, sizeof(vrgl));
}

static qboolean R_VR_MirrorBuffer(int w, int h)
{
    if (vrMirrorFbo && w == vrMirrorW && h == vrMirrorH) {
        return qtrue;
    }
    if (vrMirrorFbo) {
        vrgl.DeleteFramebuffers(1, &vrMirrorFbo);
        vrgl.DeleteRenderbuffers(1, &vrMirrorRb);
        vrMirrorFbo = vrMirrorRb = 0;
    }
    vrgl.GenRenderbuffers(1, &vrMirrorRb);
    vrgl.BindRenderbuffer(GL_RENDERBUFFER, vrMirrorRb);
    vrgl.RenderbufferStorage(GL_RENDERBUFFER, GL_RGBA8, w, h);
    vrgl.GenFramebuffers(1, &vrMirrorFbo);
    vrgl.BindFramebuffer(GL_FRAMEBUFFER, vrMirrorFbo);
    vrgl.FramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, vrMirrorRb);
    if (vrgl.CheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
        ri.Printf(PRINT_WARNING, "VR: mirror buffer incomplete\n");
        vrgl.DeleteFramebuffers(1, &vrMirrorFbo);
        vrgl.DeleteRenderbuffers(1, &vrMirrorRb);
        vrMirrorFbo = vrMirrorRb = 0;
        vrgl.BindFramebuffer(GL_FRAMEBUFFER, 0);
        return qfalse;
    }
    vrMirrorW = w;
    vrMirrorH = h;
    return qtrue;
}

void RE_VR_PresentMirror(unsigned int sourceFramebuffer, int sourceWidth, int sourceHeight)
{
    int winW = 0, winH = 0;

    R_IssuePendingRenderCommands();

    if (!R_VR_LoadGL()) {
        return;
    }

    GLimp_GetWindowPixelSize(&winW, &winH);
    if (winW <= 0 || winH <= 0) {
        return;
    }
    qglScissor(0, 0, winW, winH);
    qglColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);

    if (sourceFramebuffer) {
        // take the headset image
        int   sx0, sy0, sx1, sy1;
        float winAspect = (float)winW / winH;
        float cx = 0.5f, cy = 0.5f;

        if (sourceWidth <= 0 || sourceHeight <= 0 || !R_VR_MirrorBuffer(winW, winH)) {
            return;
        }
        if (vrRender.eye >= 0) {
            // where the eye looks straight ahead in its (asymmetric) image
            const float *t = vrRender.fovTan;
            if (t[1] - t[0] > 0.01f && t[2] - t[3] > 0.01f) {
                cx = -t[0] / (t[1] - t[0]);
                cy = -t[3] / (t[2] - t[3]);
            }
        }

        // a band of the image with the window's shape, around the line of sight
        sx0 = 0;
        sy0 = 0;
        sx1 = sourceWidth;
        sy1 = sourceHeight;
        if ((float)sourceWidth / sourceHeight < winAspect) {
            int h = (int)(sourceWidth / winAspect);
            sy0   = (int)(cy * sourceHeight) - h / 2;
            sy0   = sy0 < 0 ? 0 : (sy0 > sourceHeight - h ? sourceHeight - h : sy0);
            sy1   = sy0 + h;
        } else {
            int w = (int)(sourceHeight * winAspect);
            sx0   = (int)(cx * sourceWidth) - w / 2;
            sx0   = sx0 < 0 ? 0 : (sx0 > sourceWidth - w ? sourceWidth - w : sx0);
            sx1   = sx0 + w;
        }

        vrgl.BindFramebuffer(GL_DRAW_FRAMEBUFFER, vrMirrorFbo);
        qglClearColor(0.0f, 0.0f, 0.0f, 1.0f);
        qglClear(GL_COLOR_BUFFER_BIT);
        vrgl.BindFramebuffer(GL_READ_FRAMEBUFFER, sourceFramebuffer);
        vrgl.BlitFramebuffer(sx0, sy0, sx1, sy1, 0, 0, winW, winH, GL_COLOR_BUFFER_BIT, GL_LINEAR);
        vrMirrorFilled = qtrue;
    } else {
        // show it
        if (vrMirrorFilled && winW == vrMirrorW && winH == vrMirrorH) {
            vrgl.BindFramebuffer(GL_READ_FRAMEBUFFER, vrMirrorFbo);
            vrgl.BindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
            vrgl.BlitFramebuffer(0, 0, winW, winH, 0, 0, winW, winH, GL_COLOR_BUFFER_BIT, GL_NEAREST);
            vrgl.BindFramebuffer(GL_FRAMEBUFFER, 0);
            GLimp_EndFrame();
        }
    }

    // back to the current pass's target (or the window)
    vrgl.BindFramebuffer(GL_FRAMEBUFFER, vrRender.passActive ? vrRender.targetFbo : 0);
}

/*
==============
R_VR_SetupViewParms

Called by RE_RenderScene for every scene. Headset world views get the current eye's
offset and frustum; everything else (UI models, etc.) renders untouched.
==============
*/
void R_VR_SetupViewParms(viewParms_t *parms, int rdflags)
{
    const float *t = vrRender.fovTan;
    const float *o = vrRender.eyeOffset;

    parms->vrEye = qfalse;

    if (vrRender.eye < 0 || !(rdflags & RDF_VRVIEW)) {
        return;
    }

    parms->vrEye       = qtrue;
    parms->vrFovTan[0] = t[0];
    parms->vrFovTan[1] = t[1];
    parms->vrFovTan[2] = t[2];
    parms->vrFovTan[3] = t[3];

    // the eye sits off the head centre the refdef describes. The sky portal (a small
    // set seen from a camera inside it) takes the view's origin from the refdef's
    // sky_origin, so it stays one view for both eyes, at infinity like a skybox should
    VectorMA(parms->ori.origin, o[0], parms->ori.axis[0], parms->ori.origin);
    VectorMA(parms->ori.origin, o[1], parms->ori.axis[1], parms->ori.origin);
    VectorMA(parms->ori.origin, o[2], parms->ori.axis[2], parms->ori.origin);
    VectorCopy(parms->ori.origin, parms->pvsOrigin);

    // keep the symmetric fov values meaningful for LOD and other fov based code
    parms->fovX = RAD2DEG(atan(-t[0]) + atan(t[1]));
    parms->fovY = RAD2DEG(atan(t[2]) + atan(-t[3]));
}

/*
==============
R_VR_SetupProjection

Asymmetric off-axis projection straight from the headset's per-eye field of view
tangents. The eye offset is already in the view origin. zNear, zFar as usual.
==============
*/
void R_VR_SetupProjection(viewParms_t *dest, float zNear, float zFar)
{
    const float tanL = dest->vrFovTan[0], tanR = dest->vrFovTan[1];
    const float tanU = dest->vrFovTan[2], tanD = dest->vrFovTan[3];
    float       xmin = zNear * tanL, xmax = zNear * tanR;
    float       ymin = zNear * tanD, ymax = zNear * tanU;
    float       width = xmax - xmin, height = ymax - ymin, depth = zFar - zNear;

    dest->projectionMatrix[0]  = 2 * zNear / width;
    dest->projectionMatrix[4]  = 0;
    dest->projectionMatrix[8]  = (xmax + xmin) / width;
    dest->projectionMatrix[12] = 0;

    dest->projectionMatrix[1]  = 0;
    dest->projectionMatrix[5]  = 2 * zNear / height;
    dest->projectionMatrix[9]  = (ymax + ymin) / height;
    dest->projectionMatrix[13] = 0;

    dest->projectionMatrix[2]  = 0;
    dest->projectionMatrix[6]  = 0;
    dest->projectionMatrix[10] = -(zFar + zNear) / depth;
    dest->projectionMatrix[14] = -2 * zFar * zNear / depth;

    dest->projectionMatrix[3]  = 0;
    dest->projectionMatrix[7]  = 0;
    dest->projectionMatrix[11] = -1;
    dest->projectionMatrix[15] = 0;
}

/*
==============
R_VR_SetupFrustum

The four side planes for an asymmetric eye frustum, inward facing, through the eye.
axis[1] is left, axis[2] is up, and an edge direction is forward + tan * (left or up).
==============
*/
void R_VR_SetupFrustum(viewParms_t *dest)
{
    const float tanL = dest->vrFovTan[0], tanR = dest->vrFovTan[1];
    const float tanU = dest->vrFovTan[2], tanD = dest->vrFovTan[3];
    vec3_t      n;
    int         i;

    // right edge
    VectorScale(dest->ori.axis[0], tanR, n);
    VectorMA(n, 1.0f, dest->ori.axis[1], n);
    VectorNormalize2(n, dest->frustum[0].normal);
    // left edge
    VectorScale(dest->ori.axis[0], -tanL, n);
    VectorMA(n, -1.0f, dest->ori.axis[1], n);
    VectorNormalize2(n, dest->frustum[1].normal);
    // bottom edge
    VectorScale(dest->ori.axis[0], -tanD, n);
    VectorMA(n, 1.0f, dest->ori.axis[2], n);
    VectorNormalize2(n, dest->frustum[2].normal);
    // top edge
    VectorScale(dest->ori.axis[0], tanU, n);
    VectorMA(n, -1.0f, dest->ori.axis[2], n);
    VectorNormalize2(n, dest->frustum[3].normal);

    for (i = 0; i < 4; i++) {
        dest->frustum[i].type = PLANE_NON_AXIAL;
        dest->frustum[i].dist = DotProduct(dest->ori.origin, dest->frustum[i].normal);
        SetPlaneSignbits(&dest->frustum[i]);
    }
}
