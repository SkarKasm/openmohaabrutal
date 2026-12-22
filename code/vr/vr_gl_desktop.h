/*
===========================================================================
Copyright (C) 2026 the OpenMoHAA team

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

/*
Desktop OpenGL for the VR layer (PCVR on Windows).

vr_openxr.c was written against OpenGL ES 3 on Android, where it links
libGLESv3 and calls gl* directly. On Windows the client links no GL library at
all - the renderer DLL owns the context - and opengl32.dll only exports GL 1.1.
So this header gives vr_openxr.c the same names it uses on Android, each one a
pointer loaded once from the renderer's current context through SDL
(VR_DesktopLoadGL, called when the session is created). Everything the VR layer
calls is in core GL 3.x, which every PCVR capable driver has in its
compatibility profile; the ES only extensions it can use (multisampled render to
texture) are simply absent here, which the code already treats as "not
supported".

The OpenXR side differs as little: XR_KHR_opengl_enable instead of
XR_KHR_opengl_es_enable, a Win32 graphics binding instead of an EGL one, and
XrSwapchainImageOpenGLKHR instead of its ES twin.
*/

#ifndef VR_GL_DESKTOP_H
#define VR_GL_DESKTOP_H

#ifndef WIN32_LEAN_AND_MEAN
#	define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <unknwn.h>     // openxr_platform.h's Win32 section references IUnknown

#ifndef APIENTRY
#	define APIENTRY __stdcall
#endif

typedef unsigned int   GLenum;
typedef unsigned char  GLboolean;
typedef unsigned int   GLbitfield;
typedef int            GLint;
typedef unsigned int   GLuint;
typedef int            GLsizei;
typedef float          GLfloat;
typedef char           GLchar;
typedef unsigned char  GLubyte;
typedef ptrdiff_t      GLsizeiptr;
typedef ptrdiff_t      GLintptr;

#define GL_FALSE                        0
#define GL_TRUE                         1
#define GL_ZERO                         0
#define GL_ONE                          1
#define GL_TRIANGLES                    0x0004
#define GL_SRC_ALPHA                    0x0302
#define GL_ONE_MINUS_SRC_ALPHA          0x0303
#define GL_INVALID_VALUE                0x0501
#define GL_CULL_FACE                    0x0B44
#define GL_DEPTH_TEST                   0x0B71
#define GL_DEPTH_WRITEMASK              0x0B72
#define GL_STENCIL_TEST                 0x0B90
#define GL_BLEND                        0x0BE2
#define GL_SCISSOR_TEST                 0x0C11
#define GL_TEXTURE_2D                   0x0DE1
#define GL_UNSIGNED_BYTE                0x1401
#define GL_FLOAT                        0x1406
#define GL_RGBA                         0x1908
#define GL_EXTENSIONS                   0x1F03
#define GL_NEAREST                      0x2600
#define GL_LINEAR                       0x2601
#define GL_TEXTURE_MAG_FILTER           0x2800
#define GL_TEXTURE_MIN_FILTER           0x2801
#define GL_DEPTH_BUFFER_BIT             0x00000100
#define GL_STENCIL_BUFFER_BIT           0x00000400
#define GL_COLOR_BUFFER_BIT             0x00004000
#define GL_POLYGON_OFFSET_FILL          0x8037
#define GL_TEXTURE_BINDING_2D           0x8069
#define GL_BLEND_DST_ALPHA              0x80CA
#define GL_BLEND_SRC_ALPHA              0x80CB
#define GL_DEPTH_STENCIL_ATTACHMENT     0x821A
#define GL_TEXTURE0                     0x84C0
#define GL_ACTIVE_TEXTURE               0x84E0
#define GL_VERTEX_ARRAY_BINDING         0x85B5
#define GL_PROGRAM_POINT_SIZE           0x8642
#define GL_ARRAY_BUFFER                 0x8892
#define GL_ARRAY_BUFFER_BINDING         0x8894
#define GL_STREAM_DRAW                  0x88E0
#define GL_DEPTH24_STENCIL8             0x88F0
#define GL_FRAGMENT_SHADER              0x8B30
#define GL_VERTEX_SHADER                0x8B31
#define GL_COMPILE_STATUS               0x8B81
#define GL_LINK_STATUS                  0x8B82
#define GL_CURRENT_PROGRAM              0x8B8D
#define GL_SRGB8_ALPHA8                 0x8C43
#define GL_READ_FRAMEBUFFER             0x8CA8
#define GL_DRAW_FRAMEBUFFER             0x8CA9
#define GL_FRAMEBUFFER_COMPLETE         0x8CD5
#define GL_COLOR_ATTACHMENT0            0x8CE0
#define GL_DEPTH_ATTACHMENT             0x8D00
#define GL_STENCIL_ATTACHMENT           0x8D20
#define GL_FRAMEBUFFER                  0x8D40
#define GL_RENDERBUFFER                 0x8D41
#define GL_MAX_SAMPLES_EXT              0x8D57
#define GL_FRAMEBUFFER_SRGB_EXT         0x8DB9

// name, return type, parameters. Required: the session is not created without
// them. Optional (VR_GL_OPTIONAL_FUNCS): NULL when the driver lacks them.
#define VR_GL_FUNCS(X) \
	X(ActiveTexture,            void,      (GLenum texture)) \
	X(AttachShader,             void,      (GLuint program, GLuint shader)) \
	X(BindBuffer,               void,      (GLenum target, GLuint buffer)) \
	X(BindFramebuffer,          void,      (GLenum target, GLuint framebuffer)) \
	X(BindRenderbuffer,         void,      (GLenum target, GLuint renderbuffer)) \
	X(BindTexture,              void,      (GLenum target, GLuint texture)) \
	X(BindVertexArray,          void,      (GLuint array)) \
	X(BlendFunc,                void,      (GLenum sfactor, GLenum dfactor)) \
	X(BlitFramebuffer,          void,      (GLint srcX0, GLint srcY0, GLint srcX1, GLint srcY1, GLint dstX0, GLint dstY0, GLint dstX1, GLint dstY1, GLbitfield mask, GLenum filter)) \
	X(BufferData,               void,      (GLenum target, GLsizeiptr size, const void *data, GLenum usage)) \
	X(CheckFramebufferStatus,   GLenum,    (GLenum target)) \
	X(Clear,                    void,      (GLbitfield mask)) \
	X(ClearColor,               void,      (GLfloat r, GLfloat g, GLfloat b, GLfloat a)) \
	X(ColorMask,                void,      (GLboolean r, GLboolean g, GLboolean b, GLboolean a)) \
	X(CompileShader,            void,      (GLuint shader)) \
	X(CreateProgram,            GLuint,    (void)) \
	X(CreateShader,             GLuint,    (GLenum type)) \
	X(CullFace,                 void,      (GLenum mode)) \
	X(DeleteBuffers,            void,      (GLsizei n, const GLuint *buffers)) \
	X(DeleteFramebuffers,       void,      (GLsizei n, const GLuint *framebuffers)) \
	X(DeleteProgram,            void,      (GLuint program)) \
	X(DeleteRenderbuffers,      void,      (GLsizei n, const GLuint *renderbuffers)) \
	X(DeleteShader,             void,      (GLuint shader)) \
	X(DeleteTextures,           void,      (GLsizei n, const GLuint *textures)) \
	X(DeleteVertexArrays,       void,      (GLsizei n, const GLuint *arrays)) \
	X(DepthFunc,                void,      (GLenum func)) \
	X(DepthMask,                void,      (GLboolean flag)) \
	X(Disable,                  void,      (GLenum cap)) \
	X(DrawArrays,               void,      (GLenum mode, GLint first, GLsizei count)) \
	X(Enable,                   void,      (GLenum cap)) \
	X(EnableVertexAttribArray,  void,      (GLuint index)) \
	X(Finish,                   void,      (void)) \
	X(Flush,                    void,      (void)) \
	X(FramebufferRenderbuffer,  void,      (GLenum target, GLenum attachment, GLenum renderbuffertarget, GLuint renderbuffer)) \
	X(FramebufferTexture2D,     void,      (GLenum target, GLenum attachment, GLenum textarget, GLuint texture, GLint level)) \
	X(GenBuffers,               void,      (GLsizei n, GLuint *buffers)) \
	X(GenFramebuffers,          void,      (GLsizei n, GLuint *framebuffers)) \
	X(GenRenderbuffers,         void,      (GLsizei n, GLuint *renderbuffers)) \
	X(GenTextures,              void,      (GLsizei n, GLuint *textures)) \
	X(GenVertexArrays,          void,      (GLsizei n, GLuint *arrays)) \
	X(GetBooleanv,              void,      (GLenum pname, GLboolean *data)) \
	X(GetIntegerv,              void,      (GLenum pname, GLint *data)) \
	X(GetProgramInfoLog,        void,      (GLuint program, GLsizei bufSize, GLsizei *length, GLchar *infoLog)) \
	X(GetProgramiv,             void,      (GLuint program, GLenum pname, GLint *params)) \
	X(GetShaderInfoLog,         void,      (GLuint shader, GLsizei bufSize, GLsizei *length, GLchar *infoLog)) \
	X(GetShaderiv,              void,      (GLuint shader, GLenum pname, GLint *params)) \
	X(GetString,                const GLubyte *, (GLenum name)) \
	X(GetUniformLocation,       GLint,     (GLuint program, const GLchar *name)) \
	X(IsEnabled,                GLboolean, (GLenum cap)) \
	X(LinkProgram,              void,      (GLuint program)) \
	X(ReadPixels,               void,      (GLint x, GLint y, GLsizei width, GLsizei height, GLenum format, GLenum type, void *pixels)) \
	X(RenderbufferStorage,      void,      (GLenum target, GLenum internalformat, GLsizei width, GLsizei height)) \
	X(Scissor,                  void,      (GLint x, GLint y, GLsizei width, GLsizei height)) \
	X(ShaderSource,             void,      (GLuint shader, GLsizei count, const GLchar *const *string, const GLint *length)) \
	X(StencilMask,              void,      (GLuint mask)) \
	X(TexParameteri,            void,      (GLenum target, GLenum pname, GLint param)) \
	X(Uniform1i,                void,      (GLint location, GLint v0)) \
	X(Uniform4f,                void,      (GLint location, GLfloat v0, GLfloat v1, GLfloat v2, GLfloat v3)) \
	X(UniformMatrix4fv,         void,      (GLint location, GLsizei count, GLboolean transpose, const GLfloat *value)) \
	X(UseProgram,               void,      (GLuint program)) \
	X(VertexAttribPointer,      void,      (GLuint index, GLint size, GLenum type, GLboolean normalized, GLsizei stride, const void *pointer)) \
	X(Viewport,                 void,      (GLint x, GLint y, GLsizei width, GLsizei height))

// GL 4.2 / 4.3: VR_CreateSession and the end of an eye cope without them
#define VR_GL_OPTIONAL_FUNCS(X) \
	X(TexStorage2D,             void,      (GLenum target, GLsizei levels, GLenum internalformat, GLsizei width, GLsizei height)) \
	X(InvalidateFramebuffer,    void,      (GLenum target, GLsizei numAttachments, const GLenum *attachments)) \
	X(TexImage2D,               void,      (GLenum target, GLint level, GLint internalformat, GLsizei width, GLsizei height, GLint border, GLenum format, GLenum type, const void *pixels))

#define VR_GL_TYPEDEF(name, ret, args) typedef ret (APIENTRY *vrgl_##name##_t) args;
VR_GL_FUNCS(VR_GL_TYPEDEF)
VR_GL_OPTIONAL_FUNCS(VR_GL_TYPEDEF)
#undef VR_GL_TYPEDEF

typedef struct {
#define VR_GL_MEMBER(name, ret, args) vrgl_##name##_t name;
	VR_GL_FUNCS(VR_GL_MEMBER)
	VR_GL_OPTIONAL_FUNCS(VR_GL_MEMBER)
#undef VR_GL_MEMBER
} vrDesktopGL_t;

extern vrDesktopGL_t vrgl;

// The ES only multisampled render to texture extension: never present here.
typedef void (APIENTRY *PFNGLRENDERBUFFERSTORAGEMULTISAMPLEEXTPROC)(GLenum target, GLsizei samples, GLenum internalformat, GLsizei width, GLsizei height);
typedef void (APIENTRY *PFNGLFRAMEBUFFERTEXTURE2DMULTISAMPLEEXTPROC)(GLenum target, GLenum attachment, GLenum textarget, GLuint texture, GLint level, GLsizei samples);

#define glActiveTexture            vrgl.ActiveTexture
#define glAttachShader             vrgl.AttachShader
#define glBindBuffer               vrgl.BindBuffer
#define glBindFramebuffer          vrgl.BindFramebuffer
#define glBindRenderbuffer         vrgl.BindRenderbuffer
#define glBindTexture              vrgl.BindTexture
#define glBindVertexArray          vrgl.BindVertexArray
#define glBlendFunc                vrgl.BlendFunc
#define glBlitFramebuffer          vrgl.BlitFramebuffer
#define glBufferData               vrgl.BufferData
#define glCheckFramebufferStatus   vrgl.CheckFramebufferStatus
#define glClear                    vrgl.Clear
#define glClearColor               vrgl.ClearColor
#define glColorMask                vrgl.ColorMask
#define glCompileShader            vrgl.CompileShader
#define glCreateProgram            vrgl.CreateProgram
#define glCreateShader             vrgl.CreateShader
#define glCullFace                 vrgl.CullFace
#define glDeleteBuffers            vrgl.DeleteBuffers
#define glDeleteFramebuffers       vrgl.DeleteFramebuffers
#define glDeleteProgram            vrgl.DeleteProgram
#define glDeleteRenderbuffers      vrgl.DeleteRenderbuffers
#define glDeleteShader             vrgl.DeleteShader
#define glDeleteTextures           vrgl.DeleteTextures
#define glDeleteVertexArrays       vrgl.DeleteVertexArrays
#define glDepthFunc                vrgl.DepthFunc
#define glDepthMask                vrgl.DepthMask
#define glDisable                  vrgl.Disable
#define glDrawArrays               vrgl.DrawArrays
#define glEnable                   vrgl.Enable
#define glEnableVertexAttribArray  vrgl.EnableVertexAttribArray
#define glFinish                   vrgl.Finish
#define glFlush                    vrgl.Flush
#define glFramebufferRenderbuffer  vrgl.FramebufferRenderbuffer
#define glFramebufferTexture2D     vrgl.FramebufferTexture2D
#define glGenBuffers               vrgl.GenBuffers
#define glGenFramebuffers          vrgl.GenFramebuffers
#define glGenRenderbuffers         vrgl.GenRenderbuffers
#define glGenTextures              vrgl.GenTextures
#define glGenVertexArrays          vrgl.GenVertexArrays
#define glGetBooleanv              vrgl.GetBooleanv
#define glGetIntegerv              vrgl.GetIntegerv
#define glGetProgramInfoLog        vrgl.GetProgramInfoLog
#define glGetProgramiv             vrgl.GetProgramiv
#define glGetShaderInfoLog         vrgl.GetShaderInfoLog
#define glGetShaderiv              vrgl.GetShaderiv
#define glGetString                vrgl.GetString
#define glGetUniformLocation       vrgl.GetUniformLocation
#define glIsEnabled                vrgl.IsEnabled
#define glLinkProgram              vrgl.LinkProgram
#define glReadPixels               vrgl.ReadPixels
#define glRenderbufferStorage      vrgl.RenderbufferStorage
#define glScissor                  vrgl.Scissor
#define glShaderSource             vrgl.ShaderSource
#define glStencilMask              vrgl.StencilMask
#define glTexParameteri            vrgl.TexParameteri
#define glUniform1i                vrgl.Uniform1i
#define glUniform4f                vrgl.Uniform4f
#define glUniformMatrix4fv         vrgl.UniformMatrix4fv
#define glUseProgram               vrgl.UseProgram
#define glVertexAttribPointer      vrgl.VertexAttribPointer
#define glViewport                 vrgl.Viewport

// Optional entry points: call through these, which do nothing without them
#define glTexStorage2D( target, levels, format, w, h ) VR_DesktopTexStorage2D( target, levels, format, w, h )
#define glInvalidateFramebuffer( target, n, attachments ) \
	do { if ( vrgl.InvalidateFramebuffer ) vrgl.InvalidateFramebuffer( target, n, attachments ); } while ( 0 )

// Load every entry point from the current context. False if a required one
// is missing.
qboolean VR_DesktopLoadGL(void);
void     VR_DesktopTexStorage2D(GLenum target, GLsizei levels, GLenum format, GLsizei width, GLsizei height);
// The DC and context that are current on this thread, for the OpenXR binding
qboolean VR_DesktopGetWGL(HDC *dc, HGLRC *context);

#define XR_USE_PLATFORM_WIN32
#define XR_USE_GRAPHICS_API_OPENGL

// The one swapchain image type the layer handles
#define VR_XR_SWAPCHAIN_IMAGE_TYPE XR_TYPE_SWAPCHAIN_IMAGE_OPENGL_KHR
typedef struct XrSwapchainImageOpenGLKHR vrSwapchainImage_t;

// GLSL: the ES 3.0 shaders run unchanged as GLSL 3.30 (precision qualifiers
// are accepted and ignored there)
#define VR_GLSL_VERSION "#version 330 core\n"

#endif // VR_GL_DESKTOP_H
