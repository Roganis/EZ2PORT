/* The slice of OpenGL 3.3 core, or of 2.1, this backend uses, loaded through SDL.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../../LICENSE.
 *
 * No GLEW, no glad, no generated 40,000-line header: the renderer calls about
 * forty entry points and they are listed once below. GL_FUNCS is expanded
 * three times - to declare the pointers, to define them, and to load them - so
 * adding a function is a one-line change in one place.
 *
 * Types are spelled out rather than pulled from <GL/gl.h> so the file does not
 * depend on which GL headers a distribution ships.
 */
#ifndef EZ2_GLFUNCS_H
#define EZ2_GLFUNCS_H

#include <stddef.h>

typedef unsigned int  GLenum;
typedef unsigned char GLboolean;
typedef unsigned int  GLbitfield;
typedef int           GLint;
typedef unsigned int  GLuint;
typedef int           GLsizei;
typedef float         GLfloat;
typedef char          GLchar;
typedef ptrdiff_t     GLintptr;
typedef ptrdiff_t     GLsizeiptr;
typedef unsigned long long GLuint64;

/* how a driver's functions are called: 32-bit Windows has its own way */
#if defined(_WIN32) && defined(__i386__)
#define EZ2_GLAPI __stdcall
#else
#define EZ2_GLAPI
#endif

#define GL_FALSE            0
#define GL_TRUE             1
#define GL_TRIANGLE_STRIP   0x0005
#define GL_TRIANGLES        0x0004
#define GL_SRC_ALPHA        0x0302
#define GL_ONE_MINUS_SRC_ALPHA 0x0303
#define GL_DST_ALPHA        0x0304
#define GL_ONE_MINUS_DST_ALPHA 0x0305
#define GL_DST_COLOR        0x0306
#define GL_ONE_MINUS_DST_COLOR 0x0307
#define GL_SRC_ALPHA_SATURATE 0x0308
#define GL_SRC_COLOR        0x0300
#define GL_ONE_MINUS_SRC_COLOR 0x0301
#define GL_ZERO             0
#define GL_ONE              1
#define GL_BLEND            0x0BE2
#define GL_SCISSOR_TEST     0x0C11
#define GL_TEXTURE_2D       0x0DE1
#define GL_UNSIGNED_BYTE    0x1401
#define GL_FLOAT            0x1406
#define GL_RGBA             0x1908
#define GL_RGBA8            0x8058
#define GL_NEAREST          0x2600
#define GL_LINEAR           0x2601
#define GL_LINEAR_MIPMAP_LINEAR 0x2703
#define GL_TEXTURE_MAG_FILTER 0x2800
#define GL_TEXTURE_MIN_FILTER 0x2801
#define GL_TEXTURE_WRAP_S   0x2802
#define GL_TEXTURE_WRAP_T   0x2803
#define GL_CLAMP_TO_EDGE    0x812F
#define GL_REPEAT            0x2901
#define GL_COLOR_BUFFER_BIT 0x00004000
#define GL_ARRAY_BUFFER     0x8892
#define GL_STREAM_DRAW      0x88E0
#define GL_MAP_WRITE_BIT            0x0002
#define GL_MAP_INVALIDATE_RANGE_BIT 0x0004
#define GL_MAP_UNSYNCHRONIZED_BIT   0x0020
#define GL_FRAGMENT_SHADER  0x8B30
#define GL_VERTEX_SHADER    0x8B31
#define GL_COMPILE_STATUS   0x8B81
#define GL_LINK_STATUS      0x8B82
#define GL_INFO_LOG_LENGTH  0x8B84
#define GL_TEXTURE0         0x84C0
#define GL_UNPACK_ALIGNMENT 0x0CF5
#define GL_NO_ERROR         0
#define GL_VERSION          0x1F02
#define GL_RENDERER         0x1F01
#define GL_VENDOR           0x1F00
#define GL_EXTENSIONS       0x1F03
#define GL_PACK_ALIGNMENT   0x0D05
#define GL_TEXTURE_WIDTH    0x1000
#define GL_TEXTURE_HEIGHT   0x1001
#define GL_TEXTURE_BINDING_2D 0x8069
#define GL_FRAMEBUFFER      0x8D40
#define GL_FRAMEBUFFER_BINDING 0x8CA6
#define GL_READ_FRAMEBUFFER 0x8CA8
#define GL_DRAW_FRAMEBUFFER 0x8CA9
#define GL_COLOR_ATTACHMENT0 0x8CE0
#define GL_FRAMEBUFFER_COMPLETE 0x8CD5
/* what a foreign renderer on this context may leave set (ezPlatformGLStateReset) */
#define GL_DEPTH_TEST       0x0B71
#define GL_CULL_FACE        0x0B44
#define GL_STENCIL_TEST     0x0B90
#define GL_FRAMEBUFFER_SRGB 0x8DB9
#define GL_RASTERIZER_DISCARD 0x8C89
#define GL_SAMPLE_ALPHA_TO_COVERAGE 0x809E
#define GL_POLYGON_OFFSET_FILL 0x8037
#define GL_PRIMITIVE_RESTART_FIXED_INDEX 0x8D69
#define GL_DEPTH_CLAMP      0x864F
#define GL_PIXEL_PACK_BUFFER   0x88EB
#define GL_PIXEL_UNPACK_BUFFER 0x88EC
#define GL_UNPACK_ROW_LENGTH  0x0CF2
#define GL_UNPACK_SKIP_ROWS   0x0CF3
#define GL_UNPACK_SKIP_PIXELS 0x0CF4
#define GL_UNPACK_IMAGE_HEIGHT 0x806E
#define GL_PACK_ROW_LENGTH    0x0D02
#define GL_FUNC_ADD         0x8006
/* GPU timing (ezGpuTimer*) */
#define GL_TIME_ELAPSED            0x88BF
#define GL_QUERY_RESULT            0x8866
#define GL_QUERY_RESULT_AVAILABLE  0x8867

/* name, return type, parameter list */
#define GL_FUNCS \
  X(glGetString,             const unsigned char *, (GLenum)) \
  X(glGetError,              GLenum,      (void)) \
  X(glViewport,              void,        (GLint, GLint, GLsizei, GLsizei)) \
  X(glClearColor,            void,        (GLfloat, GLfloat, GLfloat, GLfloat)) \
  X(glClear,                 void,        (GLbitfield)) \
  X(glEnable,                void,        (GLenum)) \
  X(glDisable,               void,        (GLenum)) \
  X(glBlendFuncSeparate,     void,        (GLenum, GLenum, GLenum, GLenum)) \
  X(glScissor,               void,        (GLint, GLint, GLsizei, GLsizei)) \
  X(glDrawArrays,            void,        (GLenum, GLint, GLsizei)) \
  X(glPixelStorei,           void,        (GLenum, GLint)) \
  X(glReadPixels,            void,        (GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, void *)) \
  X(glFinish,                void,        (void)) \
  X(glBufferSubData,         void,        (GLenum, GLintptr, GLsizeiptr, const void *)) \
  X(glMapBufferRange,        void *,      (GLenum, GLintptr, GLsizeiptr, GLbitfield)) \
  X(glUnmapBuffer,           GLboolean,   (GLenum)) \
  X(glGetTexImage,           void,        (GLenum, GLint, GLenum, GLenum, void *)) \
  X(glGetTexLevelParameteriv, void,       (GLenum, GLint, GLenum, GLint *)) \
  X(glGenTextures,           void,        (GLsizei, GLuint *)) \
  X(glDeleteTextures,        void,        (GLsizei, const GLuint *)) \
  X(glBindTexture,           void,        (GLenum, GLuint)) \
  X(glTexImage2D,            void,        (GLenum, GLint, GLint, GLsizei, GLsizei, GLint, GLenum, GLenum, const void *)) \
  X(glTexSubImage2D,         void,        (GLenum, GLint, GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, const void *)) \
  X(glTexParameteri,         void,        (GLenum, GLenum, GLint)) \
  X(glGenerateMipmap,        void,        (GLenum)) \
  X(glCompressedTexImage2D,  void,        (GLenum, GLint, GLenum, GLsizei, GLsizei, GLint, GLsizei, const void *)) \
  X(glActiveTexture,         void,        (GLenum)) \
  X(glCreateShader,          GLuint,      (GLenum)) \
  X(glShaderSource,          void,        (GLuint, GLsizei, const GLchar * const *, const GLint *)) \
  X(glCompileShader,         void,        (GLuint)) \
  X(glGetShaderiv,           void,        (GLuint, GLenum, GLint *)) \
  X(glGetShaderInfoLog,      void,        (GLuint, GLsizei, GLsizei *, GLchar *)) \
  X(glDeleteShader,          void,        (GLuint)) \
  X(glCreateProgram,         GLuint,      (void)) \
  X(glAttachShader,          void,        (GLuint, GLuint)) \
  X(glBindAttribLocation,    void,        (GLuint, GLuint, const GLchar *)) \
  X(glDeleteProgram,         void,        (GLuint)) \
  X(glLinkProgram,           void,        (GLuint)) \
  X(glGetProgramiv,          void,        (GLuint, GLenum, GLint *)) \
  X(glGetProgramInfoLog,     void,        (GLuint, GLsizei, GLsizei *, GLchar *)) \
  X(glUseProgram,            void,        (GLuint)) \
  X(glGetUniformLocation,    GLint,       (GLuint, const GLchar *)) \
  X(glUniform1i,             void,        (GLint, GLint)) \
  X(glUniform1iv,            void,        (GLint, GLsizei, const GLint *)) \
  X(glUniform1f,             void,        (GLint, GLfloat)) \
  X(glUniform2f,             void,        (GLint, GLfloat, GLfloat)) \
  X(glUniform4fv,            void,        (GLint, GLsizei, const GLfloat *)) \
  X(glGenVertexArrays,       void,        (GLsizei, GLuint *)) \
  X(glBindVertexArray,       void,        (GLuint)) \
  X(glGenBuffers,            void,        (GLsizei, GLuint *)) \
  X(glBindBuffer,            void,        (GLenum, GLuint)) \
  X(glBufferData,            void,        (GLenum, GLsizeiptr, const void *, GLenum)) \
  X(glVertexAttribPointer,   void,        (GLuint, GLint, GLenum, GLboolean, GLsizei, const void *)) \
  X(glEnableVertexAttribArray, void,      (GLuint)) \
  X(glColorMask,             void,        (GLboolean, GLboolean, GLboolean, GLboolean)) \
  X(glGetIntegerv,           void,        (GLenum, GLint *)) \
  X(glGenFramebuffers,       void,        (GLsizei, GLuint *)) \
  X(glDeleteFramebuffers,    void,        (GLsizei, const GLuint *)) \
  X(glBindFramebuffer,       void,        (GLenum, GLuint)) \
  X(glFramebufferTexture2D,  void,        (GLenum, GLenum, GLenum, GLuint, GLint)) \
  X(glCheckFramebufferStatus, GLenum,     (GLenum)) \
  X(glBlitFramebuffer,       void,        (GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLbitfield, GLenum)) \
  X(glBindSampler,           void,        (GLuint, GLuint)) \
  X(glBlendEquation,         void,        (GLenum)) \
  X(glGenQueries,            void,        (GLsizei, GLuint *)) \
  X(glDeleteQueries,         void,        (GLsizei, const GLuint *)) \
  X(glBeginQuery,            void,        (GLenum, GLuint)) \
  X(glEndQuery,              void,        (GLenum)) \
  X(glGetQueryObjectiv,      void,        (GLuint, GLenum, GLint *)) \
  X(glGetQueryObjectui64v,   void,        (GLuint, GLenum, GLuint64 *))

#define X(name, ret, args) typedef ret (EZ2_GLAPI *PFN_##name) args; extern PFN_##name name;
GL_FUNCS
#undef X

/* Returns 1 if every entry point resolved. With `gl21`, those 2.1 does not
 * have are 0 and that is no failure: glGenVertexArrays, glBindVertexArray,
 * glMapBufferRange, glBindSampler, the queries, and glBlitFramebuffer on a
 * card without it. Its framebuffers may be the EXT ones, which take the same
 * arguments. */
int ez2_gl_load(int gl21);

#endif /* EZ2_GLFUNCS_H */
