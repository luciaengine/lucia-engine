#pragma once

#include <cstddef>
#include <cstdint>

// Minimal OpenGL 4.1 Core loader and constants for NativeWebGL2Context on Windows and Linux.
// Compiled on all platforms (including macOS) so every signature is verified by the compiler;
// global GL_* constants and gl* forwarding macros are enabled only on non-Apple builds.

#if defined(_WIN32)
#define GE_GL_APIENTRY __stdcall
#else
#define GE_GL_APIENTRY
#endif

#if defined(__APPLE__)
#include <OpenGL/gl3.h>
#else
using GLenum = unsigned int;
using GLboolean = unsigned char;
using GLbitfield = unsigned int;
using GLvoid = void;
using GLbyte = signed char;
using GLshort = short;
using GLint = int;
using GLubyte = unsigned char;
using GLushort = unsigned short;
using GLuint = unsigned int;
using GLsizei = int;
using GLfloat = float;
using GLclampf = float;
using GLdouble = double;
using GLclampd = double;
using GLchar = char;
using GLintptr = std::ptrdiff_t;
using GLsizeiptr = std::ptrdiff_t;
using GLint64 = std::int64_t;
using GLuint64 = std::uint64_t;
using GLsync = struct __GLsync*;

#ifndef GL_ACTIVE_TEXTURE
#define GL_ACTIVE_TEXTURE 0x84E0
#endif
#ifndef GL_ALPHA
#define GL_ALPHA 0x1906
#endif
#ifndef GL_ALREADY_SIGNALED
#define GL_ALREADY_SIGNALED 0x911A
#endif
#ifndef GL_ALWAYS
#define GL_ALWAYS 0x0207
#endif
#ifndef GL_ARRAY_BUFFER_BINDING
#define GL_ARRAY_BUFFER_BINDING 0x8894
#endif
#ifndef GL_BACK
#define GL_BACK 0x0405
#endif
#ifndef GL_BLEND_COLOR
#define GL_BLEND_COLOR 0x8005
#endif
#ifndef GL_BYTE
#define GL_BYTE 0x1400
#endif
#ifndef GL_CCW
#define GL_CCW 0x0901
#endif
#ifndef GL_COLOR
#define GL_COLOR 0x1800
#endif
#ifndef GL_COLOR_ATTACHMENT0
#define GL_COLOR_ATTACHMENT0 0x8CE0
#endif
#ifndef GL_COLOR_BUFFER_BIT
#define GL_COLOR_BUFFER_BIT 0x00004000
#endif
#ifndef GL_COLOR_CLEAR_VALUE
#define GL_COLOR_CLEAR_VALUE 0x0C22
#endif
#ifndef GL_COLOR_WRITEMASK
#define GL_COLOR_WRITEMASK 0x0C23
#endif
#ifndef GL_COMPILE_STATUS
#define GL_COMPILE_STATUS 0x8B81
#endif
#ifndef GL_CURRENT_PROGRAM
#define GL_CURRENT_PROGRAM 0x8B8D
#endif
#ifndef GL_DELETE_STATUS
#define GL_DELETE_STATUS 0x8B80
#endif
#ifndef GL_DEPTH24_STENCIL8
#define GL_DEPTH24_STENCIL8 0x88F0
#endif
#ifndef GL_DEPTH32F_STENCIL8
#define GL_DEPTH32F_STENCIL8 0x8CAD
#endif
#ifndef GL_DEPTH_COMPONENT
#define GL_DEPTH_COMPONENT 0x1902
#endif
#ifndef GL_DEPTH_COMPONENT16
#define GL_DEPTH_COMPONENT16 0x81A5
#endif
#ifndef GL_DEPTH_COMPONENT24
#define GL_DEPTH_COMPONENT24 0x81A6
#endif
#ifndef GL_DEPTH_COMPONENT32F
#define GL_DEPTH_COMPONENT32F 0x8CAC
#endif
#ifndef GL_DEPTH_STENCIL
#define GL_DEPTH_STENCIL 0x84F9
#endif
#ifndef GL_DEPTH_STENCIL_ATTACHMENT
#define GL_DEPTH_STENCIL_ATTACHMENT 0x821A
#endif
#ifndef GL_DRAW_FRAMEBUFFER
#define GL_DRAW_FRAMEBUFFER 0x8CA9
#endif
#ifndef GL_DRAW_FRAMEBUFFER_BINDING
#define GL_DRAW_FRAMEBUFFER_BINDING GL_FRAMEBUFFER_BINDING
#endif
#ifndef GL_ELEMENT_ARRAY_BUFFER_BINDING
#define GL_ELEMENT_ARRAY_BUFFER_BINDING 0x8895
#endif
#ifndef GL_FALSE
#define GL_FALSE 0
#endif
#ifndef GL_FLOAT
#define GL_FLOAT 0x1406
#endif
#ifndef GL_FLOAT_32_UNSIGNED_INT_24_8_REV
#define GL_FLOAT_32_UNSIGNED_INT_24_8_REV 0x8DAD
#endif
#ifndef GL_FRAMEBUFFER
#define GL_FRAMEBUFFER 0x8D40
#endif
#ifndef GL_FRAMEBUFFER_BINDING
#define GL_FRAMEBUFFER_BINDING 0x8CA6
#endif
#ifndef GL_FRAMEBUFFER_COMPLETE
#define GL_FRAMEBUFFER_COMPLETE 0x8CD5
#endif
#ifndef GL_FRONT_AND_BACK
#define GL_FRONT_AND_BACK 0x0408
#endif
#ifndef GL_FUNC_ADD
#define GL_FUNC_ADD 0x8006
#endif
#ifndef GL_HALF_FLOAT
#define GL_HALF_FLOAT 0x140B
#endif
#ifndef GL_INFO_LOG_LENGTH
#define GL_INFO_LOG_LENGTH 0x8B84
#endif
#ifndef GL_INT
#define GL_INT 0x1404
#endif
#ifndef GL_INVALID_INDEX
#define GL_INVALID_INDEX 0xFFFFFFFFu
#endif
#ifndef GL_KEEP
#define GL_KEEP 0x1E00
#endif
#ifndef GL_LESS
#define GL_LESS 0x0201
#endif
#ifndef GL_LINK_STATUS
#define GL_LINK_STATUS 0x8B82
#endif
#ifndef GL_MAX_3D_TEXTURE_SIZE
#define GL_MAX_3D_TEXTURE_SIZE 0x8073
#endif
#ifndef GL_MAX_ARRAY_TEXTURE_LAYERS
#define GL_MAX_ARRAY_TEXTURE_LAYERS 0x88FF
#endif
#ifndef GL_MAX_COLOR_ATTACHMENTS
#define GL_MAX_COLOR_ATTACHMENTS 0x8CDF
#endif
#ifndef GL_MAX_COMBINED_TEXTURE_IMAGE_UNITS
#define GL_MAX_COMBINED_TEXTURE_IMAGE_UNITS 0x8B4D
#endif
#ifndef GL_MAX_COMBINED_UNIFORM_BLOCKS
#define GL_MAX_COMBINED_UNIFORM_BLOCKS 0x8A2E
#endif
#ifndef GL_MAX_CUBE_MAP_TEXTURE_SIZE
#define GL_MAX_CUBE_MAP_TEXTURE_SIZE 0x851C
#endif
#ifndef GL_MAX_DRAW_BUFFERS
#define GL_MAX_DRAW_BUFFERS 0x8824
#endif
#ifndef GL_MAX_FRAGMENT_UNIFORM_BLOCKS
#define GL_MAX_FRAGMENT_UNIFORM_BLOCKS 0x8A2D
#endif
#ifndef GL_MAX_FRAGMENT_UNIFORM_COMPONENTS
#define GL_MAX_FRAGMENT_UNIFORM_COMPONENTS 0x8B49
#endif
#ifndef GL_MAX_SAMPLES
#define GL_MAX_SAMPLES 0x8D57
#endif
#ifndef GL_MAX_TEXTURE_IMAGE_UNITS
#define GL_MAX_TEXTURE_IMAGE_UNITS 0x8872
#endif
#ifndef GL_MAX_TEXTURE_SIZE
#define GL_MAX_TEXTURE_SIZE 0x0D33
#endif
#ifndef GL_MAX_UNIFORM_BLOCK_SIZE
#define GL_MAX_UNIFORM_BLOCK_SIZE 0x8A30
#endif
#ifndef GL_MAX_UNIFORM_BUFFER_BINDINGS
#define GL_MAX_UNIFORM_BUFFER_BINDINGS 0x8A2F
#endif
#ifndef GL_MAX_VARYING_COMPONENTS
#define GL_MAX_VARYING_COMPONENTS 0x8B4B
#endif
#ifndef GL_MAX_VERTEX_ATTRIBS
#define GL_MAX_VERTEX_ATTRIBS 0x8869
#endif
#ifndef GL_MAX_VERTEX_TEXTURE_IMAGE_UNITS
#define GL_MAX_VERTEX_TEXTURE_IMAGE_UNITS 0x8B4C
#endif
#ifndef GL_MAX_VERTEX_UNIFORM_BLOCKS
#define GL_MAX_VERTEX_UNIFORM_BLOCKS 0x8A2B
#endif
#ifndef GL_MAX_VERTEX_UNIFORM_COMPONENTS
#define GL_MAX_VERTEX_UNIFORM_COMPONENTS 0x8B4A
#endif
#ifndef GL_NEAREST
#define GL_NEAREST 0x2600
#endif
#ifndef GL_NONE
#define GL_NONE 0
#endif
#ifndef GL_NO_ERROR
#define GL_NO_ERROR 0
#endif
#ifndef GL_ONE
#define GL_ONE 1
#endif
#ifndef GL_PACK_ALIGNMENT
#define GL_PACK_ALIGNMENT 0x0D05
#endif
#ifndef GL_PACK_ROW_LENGTH
#define GL_PACK_ROW_LENGTH 0x0D02
#endif
#ifndef GL_PROGRAM_POINT_SIZE
#define GL_PROGRAM_POINT_SIZE 0x8642
#endif
#ifndef GL_QUERY_RESULT_AVAILABLE
#define GL_QUERY_RESULT_AVAILABLE 0x8867
#endif
#ifndef GL_R11F_G11F_B10F
#define GL_R11F_G11F_B10F 0x8C3A
#endif
#ifndef GL_R16F
#define GL_R16F 0x822D
#endif
#ifndef GL_R16I
#define GL_R16I 0x8233
#endif
#ifndef GL_R16UI
#define GL_R16UI 0x8234
#endif
#ifndef GL_R32F
#define GL_R32F 0x822E
#endif
#ifndef GL_R32I
#define GL_R32I 0x8235
#endif
#ifndef GL_R32UI
#define GL_R32UI 0x8236
#endif
#ifndef GL_R8
#define GL_R8 0x8229
#endif
#ifndef GL_R8I
#define GL_R8I 0x8231
#endif
#ifndef GL_R8UI
#define GL_R8UI 0x8232
#endif
#ifndef GL_R8_SNORM
#define GL_R8_SNORM 0x8F94
#endif
#ifndef GL_READ_FRAMEBUFFER
#define GL_READ_FRAMEBUFFER 0x8CA8
#endif
#ifndef GL_READ_FRAMEBUFFER_BINDING
#define GL_READ_FRAMEBUFFER_BINDING 0x8CAA
#endif
#ifndef GL_RED
#define GL_RED 0x1903
#endif
#ifndef GL_RED_INTEGER
#define GL_RED_INTEGER 0x8D94
#endif
#ifndef GL_RENDERBUFFER
#define GL_RENDERBUFFER 0x8D41
#endif
#ifndef GL_RENDERBUFFER_BINDING
#define GL_RENDERBUFFER_BINDING 0x8CA7
#endif
#ifndef GL_RENDERER
#define GL_RENDERER 0x1F01
#endif
#ifndef GL_RG
#define GL_RG 0x8227
#endif
#ifndef GL_RG16F
#define GL_RG16F 0x822F
#endif
#ifndef GL_RG16I
#define GL_RG16I 0x8239
#endif
#ifndef GL_RG16UI
#define GL_RG16UI 0x823A
#endif
#ifndef GL_RG32F
#define GL_RG32F 0x8230
#endif
#ifndef GL_RG32I
#define GL_RG32I 0x823B
#endif
#ifndef GL_RG32UI
#define GL_RG32UI 0x823C
#endif
#ifndef GL_RG8
#define GL_RG8 0x822B
#endif
#ifndef GL_RG8I
#define GL_RG8I 0x8237
#endif
#ifndef GL_RG8UI
#define GL_RG8UI 0x8238
#endif
#ifndef GL_RG8_SNORM
#define GL_RG8_SNORM 0x8F95
#endif
#ifndef GL_RGB
#define GL_RGB 0x1907
#endif
#ifndef GL_RGB10_A2
#define GL_RGB10_A2 0x8059
#endif
#ifndef GL_RGB16F
#define GL_RGB16F 0x881B
#endif
#ifndef GL_RGB32F
#define GL_RGB32F 0x8815
#endif
#ifndef GL_RGB565
#define GL_RGB565 0x8D62
#endif
#ifndef GL_RGB5_A1
#define GL_RGB5_A1 0x8057
#endif
#ifndef GL_RGB8
#define GL_RGB8 0x8051
#endif
#ifndef GL_RGB9_E5
#define GL_RGB9_E5 0x8C3D
#endif
#ifndef GL_RGBA
#define GL_RGBA 0x1908
#endif
#ifndef GL_RGBA16F
#define GL_RGBA16F 0x881A
#endif
#ifndef GL_RGBA16I
#define GL_RGBA16I 0x8D88
#endif
#ifndef GL_RGBA16UI
#define GL_RGBA16UI 0x8D76
#endif
#ifndef GL_RGBA32F
#define GL_RGBA32F 0x8814
#endif
#ifndef GL_RGBA32I
#define GL_RGBA32I 0x8D82
#endif
#ifndef GL_RGBA32UI
#define GL_RGBA32UI 0x8D70
#endif
#ifndef GL_RGBA4
#define GL_RGBA4 0x8056
#endif
#ifndef GL_RGBA8
#define GL_RGBA8 0x8058
#endif
#ifndef GL_RGBA8I
#define GL_RGBA8I 0x8D8E
#endif
#ifndef GL_RGBA8UI
#define GL_RGBA8UI 0x8D7C
#endif
#ifndef GL_RGBA8_SNORM
#define GL_RGBA8_SNORM 0x8F97
#endif
#ifndef GL_RGBA_INTEGER
#define GL_RGBA_INTEGER 0x8D99
#endif
#ifndef GL_RGB_INTEGER
#define GL_RGB_INTEGER 0x8D98
#endif
#ifndef GL_RG_INTEGER
#define GL_RG_INTEGER 0x8228
#endif
#ifndef GL_SAMPLES
#define GL_SAMPLES 0x80A9
#endif
#ifndef GL_SAMPLE_BUFFERS
#define GL_SAMPLE_BUFFERS 0x80A8
#endif
#ifndef GL_SCISSOR_BOX
#define GL_SCISSOR_BOX 0x0C10
#endif
#ifndef GL_SHADING_LANGUAGE_VERSION
#define GL_SHADING_LANGUAGE_VERSION 0x8B8C
#endif
#ifndef GL_SHORT
#define GL_SHORT 0x1402
#endif
#ifndef GL_SRGB8
#define GL_SRGB8 0x8C41
#endif
#ifndef GL_SRGB8_ALPHA8
#define GL_SRGB8_ALPHA8 0x8C43
#endif
#ifndef GL_STATIC_DRAW
#define GL_STATIC_DRAW 0x88E4
#endif
#ifndef GL_TEXTURE0
#define GL_TEXTURE0 0x84C0
#endif
#ifndef GL_TEXTURE_2D
#define GL_TEXTURE_2D 0x0DE1
#endif
#ifndef GL_TEXTURE_2D_ARRAY
#define GL_TEXTURE_2D_ARRAY 0x8C1A
#endif
#ifndef GL_TEXTURE_3D
#define GL_TEXTURE_3D 0x806F
#endif
#ifndef GL_TEXTURE_BASE_LEVEL
#define GL_TEXTURE_BASE_LEVEL 0x813C
#endif
#ifndef GL_TEXTURE_BINDING_2D
#define GL_TEXTURE_BINDING_2D 0x8069
#endif
#ifndef GL_TEXTURE_BINDING_2D_ARRAY
#define GL_TEXTURE_BINDING_2D_ARRAY 0x8C1D
#endif
#ifndef GL_TEXTURE_BINDING_3D
#define GL_TEXTURE_BINDING_3D 0x806A
#endif
#ifndef GL_TEXTURE_BINDING_CUBE_MAP
#define GL_TEXTURE_BINDING_CUBE_MAP 0x8514
#endif
#ifndef GL_TEXTURE_CUBE_MAP
#define GL_TEXTURE_CUBE_MAP 0x8513
#endif
#ifndef GL_TEXTURE_CUBE_MAP_POSITIVE_X
#define GL_TEXTURE_CUBE_MAP_POSITIVE_X 0x8515
#endif
#ifndef GL_TEXTURE_CUBE_MAP_SEAMLESS
#define GL_TEXTURE_CUBE_MAP_SEAMLESS 0x884F
#endif
#ifndef GL_TEXTURE_MAX_LEVEL
#define GL_TEXTURE_MAX_LEVEL 0x813D
#endif
#ifndef GL_TRANSFORM_FEEDBACK_BUFFER_BINDING
#define GL_TRANSFORM_FEEDBACK_BUFFER_BINDING 0x8C8F
#endif
#ifndef GL_TRIANGLES
#define GL_TRIANGLES 0x0004
#endif
#ifndef GL_TRUE
#define GL_TRUE 1
#endif
#ifndef GL_UNIFORM_BLOCK_ACTIVE_UNIFORMS
#define GL_UNIFORM_BLOCK_ACTIVE_UNIFORMS 0x8A42
#endif
#ifndef GL_UNIFORM_BLOCK_ACTIVE_UNIFORM_INDICES
#define GL_UNIFORM_BLOCK_ACTIVE_UNIFORM_INDICES 0x8A43
#endif
#ifndef GL_UNIFORM_BUFFER_BINDING
#define GL_UNIFORM_BUFFER_BINDING 0x8A28
#endif
#ifndef GL_UNIFORM_BUFFER_OFFSET_ALIGNMENT
#define GL_UNIFORM_BUFFER_OFFSET_ALIGNMENT 0x8A34
#endif
#ifndef GL_UNPACK_ALIGNMENT
#define GL_UNPACK_ALIGNMENT 0x0CF5
#endif
#ifndef GL_UNSIGNED_BYTE
#define GL_UNSIGNED_BYTE 0x1401
#endif
#ifndef GL_UNSIGNED_INT
#define GL_UNSIGNED_INT 0x1405
#endif
#ifndef GL_UNSIGNED_INT_10F_11F_11F_REV
#define GL_UNSIGNED_INT_10F_11F_11F_REV 0x8C3B
#endif
#ifndef GL_UNSIGNED_INT_24_8
#define GL_UNSIGNED_INT_24_8 0x84FA
#endif
#ifndef GL_UNSIGNED_INT_2_10_10_10_REV
#define GL_UNSIGNED_INT_2_10_10_10_REV 0x8368
#endif
#ifndef GL_UNSIGNED_INT_5_9_9_9_REV
#define GL_UNSIGNED_INT_5_9_9_9_REV 0x8C3E
#endif
#ifndef GL_UNSIGNED_SHORT
#define GL_UNSIGNED_SHORT 0x1403
#endif
#ifndef GL_UNSIGNED_SHORT_4_4_4_4
#define GL_UNSIGNED_SHORT_4_4_4_4 0x8033
#endif
#ifndef GL_UNSIGNED_SHORT_5_5_5_1
#define GL_UNSIGNED_SHORT_5_5_5_1 0x8034
#endif
#ifndef GL_UNSIGNED_SHORT_5_6_5
#define GL_UNSIGNED_SHORT_5_6_5 0x8363
#endif
#ifndef GL_VALIDATE_STATUS
#define GL_VALIDATE_STATUS 0x8B83
#endif
#ifndef GL_VENDOR
#define GL_VENDOR 0x1F00
#endif
#ifndef GL_VERSION
#define GL_VERSION 0x1F02
#endif
#ifndef GL_VERTEX_ARRAY_BINDING
#define GL_VERTEX_ARRAY_BINDING 0x85B5
#endif
#ifndef GL_VERTEX_SHADER
#define GL_VERTEX_SHADER 0x8B31
#endif
#ifndef GL_VIEWPORT
#define GL_VIEWPORT 0x0BA2
#endif
#ifndef GL_ZERO
#define GL_ZERO 0
#endif
#endif // !defined(__APPLE__)

namespace GameEngine::ThreeJsRuntime::GlLoader
{

using GlProcAddressFn = void (*)();
using GlGetProcAddressFn = GlProcAddressFn (*)(const char* name);

struct NativeGlProcs
{
    void (GE_GL_APIENTRY* glActiveTexture)(GLenum texture) = nullptr;
    void (GE_GL_APIENTRY* glAttachShader)(GLuint program, GLuint shader) = nullptr;
    void (GE_GL_APIENTRY* glBeginQuery)(GLenum target, GLuint id) = nullptr;
    void (GE_GL_APIENTRY* glBindAttribLocation)(GLuint program, GLuint index, const GLchar *name) = nullptr;
    void (GE_GL_APIENTRY* glBindBuffer)(GLenum target, GLuint buffer) = nullptr;
    void (GE_GL_APIENTRY* glBindBufferBase)(GLenum target, GLuint index, GLuint buffer) = nullptr;
    void (GE_GL_APIENTRY* glBindBufferRange)(GLenum target, GLuint index, GLuint buffer, GLintptr offset, GLsizeiptr size) = nullptr;
    void (GE_GL_APIENTRY* glBindFramebuffer)(GLenum target, GLuint framebuffer) = nullptr;
    void (GE_GL_APIENTRY* glBindRenderbuffer)(GLenum target, GLuint renderbuffer) = nullptr;
    void (GE_GL_APIENTRY* glBindSampler)(GLuint unit, GLuint sampler) = nullptr;
    void (GE_GL_APIENTRY* glBindTexture)(GLenum target, GLuint texture) = nullptr;
    void (GE_GL_APIENTRY* glBindVertexArray)(GLuint array) = nullptr;
    void (GE_GL_APIENTRY* glBlendColor)(GLfloat red, GLfloat green, GLfloat blue, GLfloat alpha) = nullptr;
    void (GE_GL_APIENTRY* glBlendEquation)(GLenum mode) = nullptr;
    void (GE_GL_APIENTRY* glBlendEquationSeparate)(GLenum modeRGB, GLenum modeAlpha) = nullptr;
    void (GE_GL_APIENTRY* glBlendFunc)(GLenum sfactor, GLenum dfactor) = nullptr;
    void (GE_GL_APIENTRY* glBlendFuncSeparate)(GLenum sfactorRGB, GLenum dfactorRGB, GLenum sfactorAlpha, GLenum dfactorAlpha) = nullptr;
    void (GE_GL_APIENTRY* glBlitFramebuffer)(GLint srcX0, GLint srcY0, GLint srcX1, GLint srcY1, GLint dstX0, GLint dstY0, GLint dstX1, GLint dstY1, GLbitfield mask, GLenum filter) = nullptr;
    void (GE_GL_APIENTRY* glBufferData)(GLenum target, GLsizeiptr size, const GLvoid *data, GLenum usage) = nullptr;
    void (GE_GL_APIENTRY* glBufferSubData)(GLenum target, GLintptr offset, GLsizeiptr size, const GLvoid *data) = nullptr;
    GLenum (GE_GL_APIENTRY* glCheckFramebufferStatus)(GLenum target) = nullptr;
    void (GE_GL_APIENTRY* glClear)(GLbitfield mask) = nullptr;
    void (GE_GL_APIENTRY* glClearBufferfi)(GLenum buffer, GLint drawbuffer, GLfloat depth, GLint stencil) = nullptr;
    void (GE_GL_APIENTRY* glClearBufferfv)(GLenum buffer, GLint drawbuffer, const GLfloat *value) = nullptr;
    void (GE_GL_APIENTRY* glClearBufferiv)(GLenum buffer, GLint drawbuffer, const GLint *value) = nullptr;
    void (GE_GL_APIENTRY* glClearBufferuiv)(GLenum buffer, GLint drawbuffer, const GLuint *value) = nullptr;
    void (GE_GL_APIENTRY* glClearColor)(GLfloat red, GLfloat green, GLfloat blue, GLfloat alpha) = nullptr;
    void (GE_GL_APIENTRY* glClearDepth)(GLclampd depth) = nullptr;
    void (GE_GL_APIENTRY* glClearStencil)(GLint s) = nullptr;
    void (GE_GL_APIENTRY* glColorMask)(GLboolean red, GLboolean green, GLboolean blue, GLboolean alpha) = nullptr;
    void (GE_GL_APIENTRY* glCompileShader)(GLuint shader) = nullptr;
    void (GE_GL_APIENTRY* glCompressedTexImage2D)(GLenum target, GLint level, GLenum internalformat, GLsizei width, GLsizei height, GLint border, GLsizei imageSize, const GLvoid *data) = nullptr;
    void (GE_GL_APIENTRY* glCopyBufferSubData)(GLenum readTarget, GLenum writeTarget, GLintptr readOffset, GLintptr writeOffset, GLsizeiptr size) = nullptr;
    void (GE_GL_APIENTRY* glCopyTexImage2D)(GLenum target, GLint level, GLenum internalformat, GLint x, GLint y, GLsizei width, GLsizei height, GLint border) = nullptr;
    void (GE_GL_APIENTRY* glCopyTexSubImage2D)(GLenum target, GLint level, GLint xoffset, GLint yoffset, GLint x, GLint y, GLsizei width, GLsizei height) = nullptr;
    GLuint (GE_GL_APIENTRY* glCreateProgram)() = nullptr;
    GLuint (GE_GL_APIENTRY* glCreateShader)(GLenum type) = nullptr;
    void (GE_GL_APIENTRY* glCullFace)(GLenum mode) = nullptr;
    void (GE_GL_APIENTRY* glDeleteBuffers)(GLsizei n, const GLuint *buffers) = nullptr;
    void (GE_GL_APIENTRY* glDeleteFramebuffers)(GLsizei n, const GLuint *framebuffers) = nullptr;
    void (GE_GL_APIENTRY* glDeleteProgram)(GLuint program) = nullptr;
    void (GE_GL_APIENTRY* glDeleteQueries)(GLsizei n, const GLuint *ids) = nullptr;
    void (GE_GL_APIENTRY* glDeleteRenderbuffers)(GLsizei n, const GLuint *renderbuffers) = nullptr;
    void (GE_GL_APIENTRY* glDeleteSamplers)(GLsizei count, const GLuint *samplers) = nullptr;
    void (GE_GL_APIENTRY* glDeleteShader)(GLuint shader) = nullptr;
    void (GE_GL_APIENTRY* glDeleteTextures)(GLsizei n, const GLuint *textures) = nullptr;
    void (GE_GL_APIENTRY* glDeleteVertexArrays)(GLsizei n, const GLuint *arrays) = nullptr;
    void (GE_GL_APIENTRY* glDepthFunc)(GLenum func) = nullptr;
    void (GE_GL_APIENTRY* glDepthMask)(GLboolean flag) = nullptr;
    void (GE_GL_APIENTRY* glDepthRange)(GLclampd near, GLclampd far) = nullptr;
    void (GE_GL_APIENTRY* glDetachShader)(GLuint program, GLuint shader) = nullptr;
    void (GE_GL_APIENTRY* glDisable)(GLenum cap) = nullptr;
    void (GE_GL_APIENTRY* glDisableVertexAttribArray)(GLuint index) = nullptr;
    void (GE_GL_APIENTRY* glDrawArrays)(GLenum mode, GLint first, GLsizei count) = nullptr;
    void (GE_GL_APIENTRY* glDrawArraysInstanced)(GLenum mode, GLint first, GLsizei count, GLsizei instancecount) = nullptr;
    void (GE_GL_APIENTRY* glDrawBuffers)(GLsizei n, const GLenum *bufs) = nullptr;
    void (GE_GL_APIENTRY* glDrawElements)(GLenum mode, GLsizei count, GLenum type, const GLvoid *indices) = nullptr;
    void (GE_GL_APIENTRY* glDrawElementsInstanced)(GLenum mode, GLsizei count, GLenum type, const GLvoid *indices, GLsizei instancecount) = nullptr;
    void (GE_GL_APIENTRY* glDrawRangeElements)(GLenum mode, GLuint start, GLuint end, GLsizei count, GLenum type, const GLvoid *indices) = nullptr;
    void (GE_GL_APIENTRY* glEnable)(GLenum cap) = nullptr;
    void (GE_GL_APIENTRY* glEnableVertexAttribArray)(GLuint index) = nullptr;
    void (GE_GL_APIENTRY* glEndQuery)(GLenum target) = nullptr;
    void (GE_GL_APIENTRY* glFinish)() = nullptr;
    void (GE_GL_APIENTRY* glFlush)() = nullptr;
    void (GE_GL_APIENTRY* glFramebufferRenderbuffer)(GLenum target, GLenum attachment, GLenum renderbuffertarget, GLuint renderbuffer) = nullptr;
    void (GE_GL_APIENTRY* glFramebufferTexture2D)(GLenum target, GLenum attachment, GLenum textarget, GLuint texture, GLint level) = nullptr;
    void (GE_GL_APIENTRY* glFramebufferTextureLayer)(GLenum target, GLenum attachment, GLuint texture, GLint level, GLint layer) = nullptr;
    void (GE_GL_APIENTRY* glFrontFace)(GLenum mode) = nullptr;
    void (GE_GL_APIENTRY* glGenBuffers)(GLsizei n, GLuint *buffers) = nullptr;
    void (GE_GL_APIENTRY* glGenFramebuffers)(GLsizei n, GLuint *framebuffers) = nullptr;
    void (GE_GL_APIENTRY* glGenQueries)(GLsizei n, GLuint *ids) = nullptr;
    void (GE_GL_APIENTRY* glGenRenderbuffers)(GLsizei n, GLuint *renderbuffers) = nullptr;
    void (GE_GL_APIENTRY* glGenSamplers)(GLsizei count, GLuint *samplers) = nullptr;
    void (GE_GL_APIENTRY* glGenTextures)(GLsizei n, GLuint *textures) = nullptr;
    void (GE_GL_APIENTRY* glGenVertexArrays)(GLsizei n, GLuint *arrays) = nullptr;
    void (GE_GL_APIENTRY* glGenerateMipmap)(GLenum target) = nullptr;
    void (GE_GL_APIENTRY* glGetActiveAttrib)(GLuint program, GLuint index, GLsizei bufSize, GLsizei *length, GLint *size, GLenum *type, GLchar *name) = nullptr;
    void (GE_GL_APIENTRY* glGetActiveUniform)(GLuint program, GLuint index, GLsizei bufSize, GLsizei *length, GLint *size, GLenum *type, GLchar *name) = nullptr;
    void (GE_GL_APIENTRY* glGetActiveUniformBlockiv)(GLuint program, GLuint uniformBlockIndex, GLenum pname, GLint *params) = nullptr;
    void (GE_GL_APIENTRY* glGetActiveUniformsiv)(GLuint program, GLsizei uniformCount, const GLuint *uniformIndices, GLenum pname, GLint *params) = nullptr;
    GLint (GE_GL_APIENTRY* glGetAttribLocation)(GLuint program, const GLchar *name) = nullptr;
    void (GE_GL_APIENTRY* glGetBooleanv)(GLenum pname, GLboolean *params) = nullptr;
    void (GE_GL_APIENTRY* glGetBufferSubData)(GLenum target, GLintptr offset, GLsizeiptr size, GLvoid *data) = nullptr;
    GLenum (GE_GL_APIENTRY* glGetError)() = nullptr;
    void (GE_GL_APIENTRY* glGetFloatv)(GLenum pname, GLfloat *params) = nullptr;
    void (GE_GL_APIENTRY* glGetIntegeri_v)(GLenum target, GLuint index, GLint *data) = nullptr;
    void (GE_GL_APIENTRY* glGetIntegerv)(GLenum pname, GLint *params) = nullptr;
    void (GE_GL_APIENTRY* glGetProgramInfoLog)(GLuint program, GLsizei bufSize, GLsizei *length, GLchar *infoLog) = nullptr;
    void (GE_GL_APIENTRY* glGetProgramiv)(GLuint program, GLenum pname, GLint *params) = nullptr;
    void (GE_GL_APIENTRY* glGetQueryObjectuiv)(GLuint id, GLenum pname, GLuint *params) = nullptr;
    void (GE_GL_APIENTRY* glGetShaderInfoLog)(GLuint shader, GLsizei bufSize, GLsizei *length, GLchar *infoLog) = nullptr;
    void (GE_GL_APIENTRY* glGetShaderiv)(GLuint shader, GLenum pname, GLint *params) = nullptr;
    const GLubyte * (GE_GL_APIENTRY* glGetString)(GLenum name) = nullptr;
    GLuint (GE_GL_APIENTRY* glGetUniformBlockIndex)(GLuint program, const GLchar *uniformBlockName) = nullptr;
    void (GE_GL_APIENTRY* glGetUniformIndices)(GLuint program, GLsizei uniformCount, const GLchar* const *uniformNames, GLuint *uniformIndices) = nullptr;
    GLint (GE_GL_APIENTRY* glGetUniformLocation)(GLuint program, const GLchar *name) = nullptr;
    void (GE_GL_APIENTRY* glHint)(GLenum target, GLenum mode) = nullptr;
    GLboolean (GE_GL_APIENTRY* glIsBuffer)(GLuint buffer) = nullptr;
    GLboolean (GE_GL_APIENTRY* glIsEnabled)(GLenum cap) = nullptr;
    GLboolean (GE_GL_APIENTRY* glIsFramebuffer)(GLuint framebuffer) = nullptr;
    GLboolean (GE_GL_APIENTRY* glIsRenderbuffer)(GLuint renderbuffer) = nullptr;
    GLboolean (GE_GL_APIENTRY* glIsTexture)(GLuint texture) = nullptr;
    GLboolean (GE_GL_APIENTRY* glIsVertexArray)(GLuint array) = nullptr;
    void (GE_GL_APIENTRY* glLineWidth)(GLfloat width) = nullptr;
    void (GE_GL_APIENTRY* glLinkProgram)(GLuint program) = nullptr;
    void (GE_GL_APIENTRY* glPixelStorei)(GLenum pname, GLint param) = nullptr;
    void (GE_GL_APIENTRY* glPolygonOffset)(GLfloat factor, GLfloat units) = nullptr;
    void (GE_GL_APIENTRY* glReadBuffer)(GLenum mode) = nullptr;
    void (GE_GL_APIENTRY* glReadPixels)(GLint x, GLint y, GLsizei width, GLsizei height, GLenum format, GLenum type, GLvoid *pixels) = nullptr;
    void (GE_GL_APIENTRY* glRenderbufferStorage)(GLenum target, GLenum internalformat, GLsizei width, GLsizei height) = nullptr;
    void (GE_GL_APIENTRY* glRenderbufferStorageMultisample)(GLenum target, GLsizei samples, GLenum internalformat, GLsizei width, GLsizei height) = nullptr;
    void (GE_GL_APIENTRY* glSampleCoverage)(GLclampf value, GLboolean invert) = nullptr;
    void (GE_GL_APIENTRY* glSamplerParameterf)(GLuint sampler, GLenum pname, GLfloat param) = nullptr;
    void (GE_GL_APIENTRY* glSamplerParameteri)(GLuint sampler, GLenum pname, GLint param) = nullptr;
    void (GE_GL_APIENTRY* glScissor)(GLint x, GLint y, GLsizei width, GLsizei height) = nullptr;
    void (GE_GL_APIENTRY* glShaderSource)(GLuint shader, GLsizei count, const GLchar* const *string, const GLint *length) = nullptr;
    void (GE_GL_APIENTRY* glStencilFunc)(GLenum func, GLint ref, GLuint mask) = nullptr;
    void (GE_GL_APIENTRY* glStencilFuncSeparate)(GLenum face, GLenum func, GLint ref, GLuint mask) = nullptr;
    void (GE_GL_APIENTRY* glStencilMask)(GLuint mask) = nullptr;
    void (GE_GL_APIENTRY* glStencilMaskSeparate)(GLenum face, GLuint mask) = nullptr;
    void (GE_GL_APIENTRY* glStencilOp)(GLenum fail, GLenum zfail, GLenum zpass) = nullptr;
    void (GE_GL_APIENTRY* glStencilOpSeparate)(GLenum face, GLenum sfail, GLenum dpfail, GLenum dppass) = nullptr;
    void (GE_GL_APIENTRY* glTexImage2D)(GLenum target, GLint level, GLint internalformat, GLsizei width, GLsizei height, GLint border, GLenum format, GLenum type, const GLvoid *pixels) = nullptr;
    void (GE_GL_APIENTRY* glTexImage3D)(GLenum target, GLint level, GLint internalformat, GLsizei width, GLsizei height, GLsizei depth, GLint border, GLenum format, GLenum type, const GLvoid *pixels) = nullptr;
    void (GE_GL_APIENTRY* glTexParameterf)(GLenum target, GLenum pname, GLfloat param) = nullptr;
    void (GE_GL_APIENTRY* glTexParameteri)(GLenum target, GLenum pname, GLint param) = nullptr;
    void (GE_GL_APIENTRY* glTexSubImage2D)(GLenum target, GLint level, GLint xoffset, GLint yoffset, GLsizei width, GLsizei height, GLenum format, GLenum type, const GLvoid *pixels) = nullptr;
    void (GE_GL_APIENTRY* glTexSubImage3D)(GLenum target, GLint level, GLint xoffset, GLint yoffset, GLint zoffset, GLsizei width, GLsizei height, GLsizei depth, GLenum format, GLenum type, const GLvoid *pixels) = nullptr;
    void (GE_GL_APIENTRY* glUniform1f)(GLint location, GLfloat v0) = nullptr;
    void (GE_GL_APIENTRY* glUniform1fv)(GLint location, GLsizei count, const GLfloat *value) = nullptr;
    void (GE_GL_APIENTRY* glUniform1i)(GLint location, GLint v0) = nullptr;
    void (GE_GL_APIENTRY* glUniform1iv)(GLint location, GLsizei count, const GLint *value) = nullptr;
    void (GE_GL_APIENTRY* glUniform1ui)(GLint location, GLuint v0) = nullptr;
    void (GE_GL_APIENTRY* glUniform1uiv)(GLint location, GLsizei count, const GLuint *value) = nullptr;
    void (GE_GL_APIENTRY* glUniform2f)(GLint location, GLfloat v0, GLfloat v1) = nullptr;
    void (GE_GL_APIENTRY* glUniform2fv)(GLint location, GLsizei count, const GLfloat *value) = nullptr;
    void (GE_GL_APIENTRY* glUniform2i)(GLint location, GLint v0, GLint v1) = nullptr;
    void (GE_GL_APIENTRY* glUniform2iv)(GLint location, GLsizei count, const GLint *value) = nullptr;
    void (GE_GL_APIENTRY* glUniform2ui)(GLint location, GLuint v0, GLuint v1) = nullptr;
    void (GE_GL_APIENTRY* glUniform2uiv)(GLint location, GLsizei count, const GLuint *value) = nullptr;
    void (GE_GL_APIENTRY* glUniform3f)(GLint location, GLfloat v0, GLfloat v1, GLfloat v2) = nullptr;
    void (GE_GL_APIENTRY* glUniform3fv)(GLint location, GLsizei count, const GLfloat *value) = nullptr;
    void (GE_GL_APIENTRY* glUniform3i)(GLint location, GLint v0, GLint v1, GLint v2) = nullptr;
    void (GE_GL_APIENTRY* glUniform3iv)(GLint location, GLsizei count, const GLint *value) = nullptr;
    void (GE_GL_APIENTRY* glUniform3ui)(GLint location, GLuint v0, GLuint v1, GLuint v2) = nullptr;
    void (GE_GL_APIENTRY* glUniform3uiv)(GLint location, GLsizei count, const GLuint *value) = nullptr;
    void (GE_GL_APIENTRY* glUniform4f)(GLint location, GLfloat v0, GLfloat v1, GLfloat v2, GLfloat v3) = nullptr;
    void (GE_GL_APIENTRY* glUniform4fv)(GLint location, GLsizei count, const GLfloat *value) = nullptr;
    void (GE_GL_APIENTRY* glUniform4i)(GLint location, GLint v0, GLint v1, GLint v2, GLint v3) = nullptr;
    void (GE_GL_APIENTRY* glUniform4iv)(GLint location, GLsizei count, const GLint *value) = nullptr;
    void (GE_GL_APIENTRY* glUniform4ui)(GLint location, GLuint v0, GLuint v1, GLuint v2, GLuint v3) = nullptr;
    void (GE_GL_APIENTRY* glUniform4uiv)(GLint location, GLsizei count, const GLuint *value) = nullptr;
    void (GE_GL_APIENTRY* glUniformBlockBinding)(GLuint program, GLuint uniformBlockIndex, GLuint uniformBlockBinding) = nullptr;
    void (GE_GL_APIENTRY* glUniformMatrix2fv)(GLint location, GLsizei count, GLboolean transpose, const GLfloat *value) = nullptr;
    void (GE_GL_APIENTRY* glUniformMatrix3fv)(GLint location, GLsizei count, GLboolean transpose, const GLfloat *value) = nullptr;
    void (GE_GL_APIENTRY* glUniformMatrix4fv)(GLint location, GLsizei count, GLboolean transpose, const GLfloat *value) = nullptr;
    void (GE_GL_APIENTRY* glUseProgram)(GLuint program) = nullptr;
    void (GE_GL_APIENTRY* glValidateProgram)(GLuint program) = nullptr;
    void (GE_GL_APIENTRY* glVertexAttrib1f)(GLuint index, GLfloat x) = nullptr;
    void (GE_GL_APIENTRY* glVertexAttrib2f)(GLuint index, GLfloat x, GLfloat y) = nullptr;
    void (GE_GL_APIENTRY* glVertexAttrib3f)(GLuint index, GLfloat x, GLfloat y, GLfloat z) = nullptr;
    void (GE_GL_APIENTRY* glVertexAttrib4f)(GLuint index, GLfloat x, GLfloat y, GLfloat z, GLfloat w) = nullptr;
    void (GE_GL_APIENTRY* glVertexAttrib4fv)(GLuint index, const GLfloat *v) = nullptr;
    void (GE_GL_APIENTRY* glVertexAttribDivisor)(GLuint index, GLuint divisor) = nullptr;
    void (GE_GL_APIENTRY* glVertexAttribIPointer)(GLuint index, GLint size, GLenum type, GLsizei stride, const GLvoid *pointer) = nullptr;
    void (GE_GL_APIENTRY* glVertexAttribPointer)(GLuint index, GLint size, GLenum type, GLboolean normalized, GLsizei stride, const GLvoid *pointer) = nullptr;
    void (GE_GL_APIENTRY* glViewport)(GLint x, GLint y, GLsizei width, GLsizei height) = nullptr;
};

inline constexpr size_t kRequiredGlProcCount = 167u;

inline NativeGlProcs& ActiveProcs()
{
    static NativeGlProcs s_Procs{};
    return s_Procs;
}

template <typename FnPtr>
inline bool BindGlProc(GlGetProcAddressFn lookup, const char* name, FnPtr& slot, const char** outMissing)
{
    GlProcAddressFn raw = lookup ? lookup(name) : nullptr;
    if (!raw)
    {
        if (outMissing)
            *outMissing = name;
        return false;
    }
    slot = reinterpret_cast<FnPtr>(raw);
    return true;
}

inline bool LoadNativeGlProcs(GlGetProcAddressFn lookup, NativeGlProcs& outProcs, const char** outMissing = nullptr)
{
    if (outMissing)
        *outMissing = nullptr;
    outProcs = {};
    if (!lookup)
        return false;
    if (!BindGlProc(lookup, "glActiveTexture", outProcs.glActiveTexture, outMissing)) return false;
    if (!BindGlProc(lookup, "glAttachShader", outProcs.glAttachShader, outMissing)) return false;
    if (!BindGlProc(lookup, "glBeginQuery", outProcs.glBeginQuery, outMissing)) return false;
    if (!BindGlProc(lookup, "glBindAttribLocation", outProcs.glBindAttribLocation, outMissing)) return false;
    if (!BindGlProc(lookup, "glBindBuffer", outProcs.glBindBuffer, outMissing)) return false;
    if (!BindGlProc(lookup, "glBindBufferBase", outProcs.glBindBufferBase, outMissing)) return false;
    if (!BindGlProc(lookup, "glBindBufferRange", outProcs.glBindBufferRange, outMissing)) return false;
    if (!BindGlProc(lookup, "glBindFramebuffer", outProcs.glBindFramebuffer, outMissing)) return false;
    if (!BindGlProc(lookup, "glBindRenderbuffer", outProcs.glBindRenderbuffer, outMissing)) return false;
    if (!BindGlProc(lookup, "glBindSampler", outProcs.glBindSampler, outMissing)) return false;
    if (!BindGlProc(lookup, "glBindTexture", outProcs.glBindTexture, outMissing)) return false;
    if (!BindGlProc(lookup, "glBindVertexArray", outProcs.glBindVertexArray, outMissing)) return false;
    if (!BindGlProc(lookup, "glBlendColor", outProcs.glBlendColor, outMissing)) return false;
    if (!BindGlProc(lookup, "glBlendEquation", outProcs.glBlendEquation, outMissing)) return false;
    if (!BindGlProc(lookup, "glBlendEquationSeparate", outProcs.glBlendEquationSeparate, outMissing)) return false;
    if (!BindGlProc(lookup, "glBlendFunc", outProcs.glBlendFunc, outMissing)) return false;
    if (!BindGlProc(lookup, "glBlendFuncSeparate", outProcs.glBlendFuncSeparate, outMissing)) return false;
    if (!BindGlProc(lookup, "glBlitFramebuffer", outProcs.glBlitFramebuffer, outMissing)) return false;
    if (!BindGlProc(lookup, "glBufferData", outProcs.glBufferData, outMissing)) return false;
    if (!BindGlProc(lookup, "glBufferSubData", outProcs.glBufferSubData, outMissing)) return false;
    if (!BindGlProc(lookup, "glCheckFramebufferStatus", outProcs.glCheckFramebufferStatus, outMissing)) return false;
    if (!BindGlProc(lookup, "glClear", outProcs.glClear, outMissing)) return false;
    if (!BindGlProc(lookup, "glClearBufferfi", outProcs.glClearBufferfi, outMissing)) return false;
    if (!BindGlProc(lookup, "glClearBufferfv", outProcs.glClearBufferfv, outMissing)) return false;
    if (!BindGlProc(lookup, "glClearBufferiv", outProcs.glClearBufferiv, outMissing)) return false;
    if (!BindGlProc(lookup, "glClearBufferuiv", outProcs.glClearBufferuiv, outMissing)) return false;
    if (!BindGlProc(lookup, "glClearColor", outProcs.glClearColor, outMissing)) return false;
    if (!BindGlProc(lookup, "glClearDepth", outProcs.glClearDepth, outMissing)) return false;
    if (!BindGlProc(lookup, "glClearStencil", outProcs.glClearStencil, outMissing)) return false;
    if (!BindGlProc(lookup, "glColorMask", outProcs.glColorMask, outMissing)) return false;
    if (!BindGlProc(lookup, "glCompileShader", outProcs.glCompileShader, outMissing)) return false;
    if (!BindGlProc(lookup, "glCompressedTexImage2D", outProcs.glCompressedTexImage2D, outMissing)) return false;
    if (!BindGlProc(lookup, "glCopyBufferSubData", outProcs.glCopyBufferSubData, outMissing)) return false;
    if (!BindGlProc(lookup, "glCopyTexImage2D", outProcs.glCopyTexImage2D, outMissing)) return false;
    if (!BindGlProc(lookup, "glCopyTexSubImage2D", outProcs.glCopyTexSubImage2D, outMissing)) return false;
    if (!BindGlProc(lookup, "glCreateProgram", outProcs.glCreateProgram, outMissing)) return false;
    if (!BindGlProc(lookup, "glCreateShader", outProcs.glCreateShader, outMissing)) return false;
    if (!BindGlProc(lookup, "glCullFace", outProcs.glCullFace, outMissing)) return false;
    if (!BindGlProc(lookup, "glDeleteBuffers", outProcs.glDeleteBuffers, outMissing)) return false;
    if (!BindGlProc(lookup, "glDeleteFramebuffers", outProcs.glDeleteFramebuffers, outMissing)) return false;
    if (!BindGlProc(lookup, "glDeleteProgram", outProcs.glDeleteProgram, outMissing)) return false;
    if (!BindGlProc(lookup, "glDeleteQueries", outProcs.glDeleteQueries, outMissing)) return false;
    if (!BindGlProc(lookup, "glDeleteRenderbuffers", outProcs.glDeleteRenderbuffers, outMissing)) return false;
    if (!BindGlProc(lookup, "glDeleteSamplers", outProcs.glDeleteSamplers, outMissing)) return false;
    if (!BindGlProc(lookup, "glDeleteShader", outProcs.glDeleteShader, outMissing)) return false;
    if (!BindGlProc(lookup, "glDeleteTextures", outProcs.glDeleteTextures, outMissing)) return false;
    if (!BindGlProc(lookup, "glDeleteVertexArrays", outProcs.glDeleteVertexArrays, outMissing)) return false;
    if (!BindGlProc(lookup, "glDepthFunc", outProcs.glDepthFunc, outMissing)) return false;
    if (!BindGlProc(lookup, "glDepthMask", outProcs.glDepthMask, outMissing)) return false;
    if (!BindGlProc(lookup, "glDepthRange", outProcs.glDepthRange, outMissing)) return false;
    if (!BindGlProc(lookup, "glDetachShader", outProcs.glDetachShader, outMissing)) return false;
    if (!BindGlProc(lookup, "glDisable", outProcs.glDisable, outMissing)) return false;
    if (!BindGlProc(lookup, "glDisableVertexAttribArray", outProcs.glDisableVertexAttribArray, outMissing)) return false;
    if (!BindGlProc(lookup, "glDrawArrays", outProcs.glDrawArrays, outMissing)) return false;
    if (!BindGlProc(lookup, "glDrawArraysInstanced", outProcs.glDrawArraysInstanced, outMissing)) return false;
    if (!BindGlProc(lookup, "glDrawBuffers", outProcs.glDrawBuffers, outMissing)) return false;
    if (!BindGlProc(lookup, "glDrawElements", outProcs.glDrawElements, outMissing)) return false;
    if (!BindGlProc(lookup, "glDrawElementsInstanced", outProcs.glDrawElementsInstanced, outMissing)) return false;
    if (!BindGlProc(lookup, "glDrawRangeElements", outProcs.glDrawRangeElements, outMissing)) return false;
    if (!BindGlProc(lookup, "glEnable", outProcs.glEnable, outMissing)) return false;
    if (!BindGlProc(lookup, "glEnableVertexAttribArray", outProcs.glEnableVertexAttribArray, outMissing)) return false;
    if (!BindGlProc(lookup, "glEndQuery", outProcs.glEndQuery, outMissing)) return false;
    if (!BindGlProc(lookup, "glFinish", outProcs.glFinish, outMissing)) return false;
    if (!BindGlProc(lookup, "glFlush", outProcs.glFlush, outMissing)) return false;
    if (!BindGlProc(lookup, "glFramebufferRenderbuffer", outProcs.glFramebufferRenderbuffer, outMissing)) return false;
    if (!BindGlProc(lookup, "glFramebufferTexture2D", outProcs.glFramebufferTexture2D, outMissing)) return false;
    if (!BindGlProc(lookup, "glFramebufferTextureLayer", outProcs.glFramebufferTextureLayer, outMissing)) return false;
    if (!BindGlProc(lookup, "glFrontFace", outProcs.glFrontFace, outMissing)) return false;
    if (!BindGlProc(lookup, "glGenBuffers", outProcs.glGenBuffers, outMissing)) return false;
    if (!BindGlProc(lookup, "glGenFramebuffers", outProcs.glGenFramebuffers, outMissing)) return false;
    if (!BindGlProc(lookup, "glGenQueries", outProcs.glGenQueries, outMissing)) return false;
    if (!BindGlProc(lookup, "glGenRenderbuffers", outProcs.glGenRenderbuffers, outMissing)) return false;
    if (!BindGlProc(lookup, "glGenSamplers", outProcs.glGenSamplers, outMissing)) return false;
    if (!BindGlProc(lookup, "glGenTextures", outProcs.glGenTextures, outMissing)) return false;
    if (!BindGlProc(lookup, "glGenVertexArrays", outProcs.glGenVertexArrays, outMissing)) return false;
    if (!BindGlProc(lookup, "glGenerateMipmap", outProcs.glGenerateMipmap, outMissing)) return false;
    if (!BindGlProc(lookup, "glGetActiveAttrib", outProcs.glGetActiveAttrib, outMissing)) return false;
    if (!BindGlProc(lookup, "glGetActiveUniform", outProcs.glGetActiveUniform, outMissing)) return false;
    if (!BindGlProc(lookup, "glGetActiveUniformBlockiv", outProcs.glGetActiveUniformBlockiv, outMissing)) return false;
    if (!BindGlProc(lookup, "glGetActiveUniformsiv", outProcs.glGetActiveUniformsiv, outMissing)) return false;
    if (!BindGlProc(lookup, "glGetAttribLocation", outProcs.glGetAttribLocation, outMissing)) return false;
    if (!BindGlProc(lookup, "glGetBooleanv", outProcs.glGetBooleanv, outMissing)) return false;
    if (!BindGlProc(lookup, "glGetBufferSubData", outProcs.glGetBufferSubData, outMissing)) return false;
    if (!BindGlProc(lookup, "glGetError", outProcs.glGetError, outMissing)) return false;
    if (!BindGlProc(lookup, "glGetFloatv", outProcs.glGetFloatv, outMissing)) return false;
    if (!BindGlProc(lookup, "glGetIntegeri_v", outProcs.glGetIntegeri_v, outMissing)) return false;
    if (!BindGlProc(lookup, "glGetIntegerv", outProcs.glGetIntegerv, outMissing)) return false;
    if (!BindGlProc(lookup, "glGetProgramInfoLog", outProcs.glGetProgramInfoLog, outMissing)) return false;
    if (!BindGlProc(lookup, "glGetProgramiv", outProcs.glGetProgramiv, outMissing)) return false;
    if (!BindGlProc(lookup, "glGetQueryObjectuiv", outProcs.glGetQueryObjectuiv, outMissing)) return false;
    if (!BindGlProc(lookup, "glGetShaderInfoLog", outProcs.glGetShaderInfoLog, outMissing)) return false;
    if (!BindGlProc(lookup, "glGetShaderiv", outProcs.glGetShaderiv, outMissing)) return false;
    if (!BindGlProc(lookup, "glGetString", outProcs.glGetString, outMissing)) return false;
    if (!BindGlProc(lookup, "glGetUniformBlockIndex", outProcs.glGetUniformBlockIndex, outMissing)) return false;
    if (!BindGlProc(lookup, "glGetUniformIndices", outProcs.glGetUniformIndices, outMissing)) return false;
    if (!BindGlProc(lookup, "glGetUniformLocation", outProcs.glGetUniformLocation, outMissing)) return false;
    if (!BindGlProc(lookup, "glHint", outProcs.glHint, outMissing)) return false;
    if (!BindGlProc(lookup, "glIsBuffer", outProcs.glIsBuffer, outMissing)) return false;
    if (!BindGlProc(lookup, "glIsEnabled", outProcs.glIsEnabled, outMissing)) return false;
    if (!BindGlProc(lookup, "glIsFramebuffer", outProcs.glIsFramebuffer, outMissing)) return false;
    if (!BindGlProc(lookup, "glIsRenderbuffer", outProcs.glIsRenderbuffer, outMissing)) return false;
    if (!BindGlProc(lookup, "glIsTexture", outProcs.glIsTexture, outMissing)) return false;
    if (!BindGlProc(lookup, "glIsVertexArray", outProcs.glIsVertexArray, outMissing)) return false;
    if (!BindGlProc(lookup, "glLineWidth", outProcs.glLineWidth, outMissing)) return false;
    if (!BindGlProc(lookup, "glLinkProgram", outProcs.glLinkProgram, outMissing)) return false;
    if (!BindGlProc(lookup, "glPixelStorei", outProcs.glPixelStorei, outMissing)) return false;
    if (!BindGlProc(lookup, "glPolygonOffset", outProcs.glPolygonOffset, outMissing)) return false;
    if (!BindGlProc(lookup, "glReadBuffer", outProcs.glReadBuffer, outMissing)) return false;
    if (!BindGlProc(lookup, "glReadPixels", outProcs.glReadPixels, outMissing)) return false;
    if (!BindGlProc(lookup, "glRenderbufferStorage", outProcs.glRenderbufferStorage, outMissing)) return false;
    if (!BindGlProc(lookup, "glRenderbufferStorageMultisample", outProcs.glRenderbufferStorageMultisample, outMissing)) return false;
    if (!BindGlProc(lookup, "glSampleCoverage", outProcs.glSampleCoverage, outMissing)) return false;
    if (!BindGlProc(lookup, "glSamplerParameterf", outProcs.glSamplerParameterf, outMissing)) return false;
    if (!BindGlProc(lookup, "glSamplerParameteri", outProcs.glSamplerParameteri, outMissing)) return false;
    if (!BindGlProc(lookup, "glScissor", outProcs.glScissor, outMissing)) return false;
    if (!BindGlProc(lookup, "glShaderSource", outProcs.glShaderSource, outMissing)) return false;
    if (!BindGlProc(lookup, "glStencilFunc", outProcs.glStencilFunc, outMissing)) return false;
    if (!BindGlProc(lookup, "glStencilFuncSeparate", outProcs.glStencilFuncSeparate, outMissing)) return false;
    if (!BindGlProc(lookup, "glStencilMask", outProcs.glStencilMask, outMissing)) return false;
    if (!BindGlProc(lookup, "glStencilMaskSeparate", outProcs.glStencilMaskSeparate, outMissing)) return false;
    if (!BindGlProc(lookup, "glStencilOp", outProcs.glStencilOp, outMissing)) return false;
    if (!BindGlProc(lookup, "glStencilOpSeparate", outProcs.glStencilOpSeparate, outMissing)) return false;
    if (!BindGlProc(lookup, "glTexImage2D", outProcs.glTexImage2D, outMissing)) return false;
    if (!BindGlProc(lookup, "glTexImage3D", outProcs.glTexImage3D, outMissing)) return false;
    if (!BindGlProc(lookup, "glTexParameterf", outProcs.glTexParameterf, outMissing)) return false;
    if (!BindGlProc(lookup, "glTexParameteri", outProcs.glTexParameteri, outMissing)) return false;
    if (!BindGlProc(lookup, "glTexSubImage2D", outProcs.glTexSubImage2D, outMissing)) return false;
    if (!BindGlProc(lookup, "glTexSubImage3D", outProcs.glTexSubImage3D, outMissing)) return false;
    if (!BindGlProc(lookup, "glUniform1f", outProcs.glUniform1f, outMissing)) return false;
    if (!BindGlProc(lookup, "glUniform1fv", outProcs.glUniform1fv, outMissing)) return false;
    if (!BindGlProc(lookup, "glUniform1i", outProcs.glUniform1i, outMissing)) return false;
    if (!BindGlProc(lookup, "glUniform1iv", outProcs.glUniform1iv, outMissing)) return false;
    if (!BindGlProc(lookup, "glUniform1ui", outProcs.glUniform1ui, outMissing)) return false;
    if (!BindGlProc(lookup, "glUniform1uiv", outProcs.glUniform1uiv, outMissing)) return false;
    if (!BindGlProc(lookup, "glUniform2f", outProcs.glUniform2f, outMissing)) return false;
    if (!BindGlProc(lookup, "glUniform2fv", outProcs.glUniform2fv, outMissing)) return false;
    if (!BindGlProc(lookup, "glUniform2i", outProcs.glUniform2i, outMissing)) return false;
    if (!BindGlProc(lookup, "glUniform2iv", outProcs.glUniform2iv, outMissing)) return false;
    if (!BindGlProc(lookup, "glUniform2ui", outProcs.glUniform2ui, outMissing)) return false;
    if (!BindGlProc(lookup, "glUniform2uiv", outProcs.glUniform2uiv, outMissing)) return false;
    if (!BindGlProc(lookup, "glUniform3f", outProcs.glUniform3f, outMissing)) return false;
    if (!BindGlProc(lookup, "glUniform3fv", outProcs.glUniform3fv, outMissing)) return false;
    if (!BindGlProc(lookup, "glUniform3i", outProcs.glUniform3i, outMissing)) return false;
    if (!BindGlProc(lookup, "glUniform3iv", outProcs.glUniform3iv, outMissing)) return false;
    if (!BindGlProc(lookup, "glUniform3ui", outProcs.glUniform3ui, outMissing)) return false;
    if (!BindGlProc(lookup, "glUniform3uiv", outProcs.glUniform3uiv, outMissing)) return false;
    if (!BindGlProc(lookup, "glUniform4f", outProcs.glUniform4f, outMissing)) return false;
    if (!BindGlProc(lookup, "glUniform4fv", outProcs.glUniform4fv, outMissing)) return false;
    if (!BindGlProc(lookup, "glUniform4i", outProcs.glUniform4i, outMissing)) return false;
    if (!BindGlProc(lookup, "glUniform4iv", outProcs.glUniform4iv, outMissing)) return false;
    if (!BindGlProc(lookup, "glUniform4ui", outProcs.glUniform4ui, outMissing)) return false;
    if (!BindGlProc(lookup, "glUniform4uiv", outProcs.glUniform4uiv, outMissing)) return false;
    if (!BindGlProc(lookup, "glUniformBlockBinding", outProcs.glUniformBlockBinding, outMissing)) return false;
    if (!BindGlProc(lookup, "glUniformMatrix2fv", outProcs.glUniformMatrix2fv, outMissing)) return false;
    if (!BindGlProc(lookup, "glUniformMatrix3fv", outProcs.glUniformMatrix3fv, outMissing)) return false;
    if (!BindGlProc(lookup, "glUniformMatrix4fv", outProcs.glUniformMatrix4fv, outMissing)) return false;
    if (!BindGlProc(lookup, "glUseProgram", outProcs.glUseProgram, outMissing)) return false;
    if (!BindGlProc(lookup, "glValidateProgram", outProcs.glValidateProgram, outMissing)) return false;
    if (!BindGlProc(lookup, "glVertexAttrib1f", outProcs.glVertexAttrib1f, outMissing)) return false;
    if (!BindGlProc(lookup, "glVertexAttrib2f", outProcs.glVertexAttrib2f, outMissing)) return false;
    if (!BindGlProc(lookup, "glVertexAttrib3f", outProcs.glVertexAttrib3f, outMissing)) return false;
    if (!BindGlProc(lookup, "glVertexAttrib4f", outProcs.glVertexAttrib4f, outMissing)) return false;
    if (!BindGlProc(lookup, "glVertexAttrib4fv", outProcs.glVertexAttrib4fv, outMissing)) return false;
    if (!BindGlProc(lookup, "glVertexAttribDivisor", outProcs.glVertexAttribDivisor, outMissing)) return false;
    if (!BindGlProc(lookup, "glVertexAttribIPointer", outProcs.glVertexAttribIPointer, outMissing)) return false;
    if (!BindGlProc(lookup, "glVertexAttribPointer", outProcs.glVertexAttribPointer, outMissing)) return false;
    if (!BindGlProc(lookup, "glViewport", outProcs.glViewport, outMissing)) return false;
    return true;
}

} // namespace GameEngine::ThreeJsRuntime::GlLoader

#if !defined(__APPLE__) && defined(GE_THREEJS_DEFINE_GL_MACROS)
#define glActiveTexture (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glActiveTexture)
#define glAttachShader (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glAttachShader)
#define glBeginQuery (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glBeginQuery)
#define glBindAttribLocation (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glBindAttribLocation)
#define glBindBuffer (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glBindBuffer)
#define glBindBufferBase (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glBindBufferBase)
#define glBindBufferRange (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glBindBufferRange)
#define glBindFramebuffer (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glBindFramebuffer)
#define glBindRenderbuffer (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glBindRenderbuffer)
#define glBindSampler (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glBindSampler)
#define glBindTexture (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glBindTexture)
#define glBindVertexArray (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glBindVertexArray)
#define glBlendColor (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glBlendColor)
#define glBlendEquation (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glBlendEquation)
#define glBlendEquationSeparate (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glBlendEquationSeparate)
#define glBlendFunc (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glBlendFunc)
#define glBlendFuncSeparate (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glBlendFuncSeparate)
#define glBlitFramebuffer (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glBlitFramebuffer)
#define glBufferData (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glBufferData)
#define glBufferSubData (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glBufferSubData)
#define glCheckFramebufferStatus (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glCheckFramebufferStatus)
#define glClear (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glClear)
#define glClearBufferfi (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glClearBufferfi)
#define glClearBufferfv (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glClearBufferfv)
#define glClearBufferiv (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glClearBufferiv)
#define glClearBufferuiv (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glClearBufferuiv)
#define glClearColor (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glClearColor)
#define glClearDepth (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glClearDepth)
#define glClearStencil (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glClearStencil)
#define glColorMask (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glColorMask)
#define glCompileShader (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glCompileShader)
#define glCompressedTexImage2D (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glCompressedTexImage2D)
#define glCopyBufferSubData (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glCopyBufferSubData)
#define glCopyTexImage2D (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glCopyTexImage2D)
#define glCopyTexSubImage2D (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glCopyTexSubImage2D)
#define glCreateProgram (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glCreateProgram)
#define glCreateShader (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glCreateShader)
#define glCullFace (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glCullFace)
#define glDeleteBuffers (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glDeleteBuffers)
#define glDeleteFramebuffers (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glDeleteFramebuffers)
#define glDeleteProgram (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glDeleteProgram)
#define glDeleteQueries (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glDeleteQueries)
#define glDeleteRenderbuffers (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glDeleteRenderbuffers)
#define glDeleteSamplers (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glDeleteSamplers)
#define glDeleteShader (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glDeleteShader)
#define glDeleteTextures (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glDeleteTextures)
#define glDeleteVertexArrays (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glDeleteVertexArrays)
#define glDepthFunc (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glDepthFunc)
#define glDepthMask (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glDepthMask)
#define glDepthRange (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glDepthRange)
#define glDetachShader (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glDetachShader)
#define glDisable (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glDisable)
#define glDisableVertexAttribArray (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glDisableVertexAttribArray)
#define glDrawArrays (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glDrawArrays)
#define glDrawArraysInstanced (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glDrawArraysInstanced)
#define glDrawBuffers (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glDrawBuffers)
#define glDrawElements (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glDrawElements)
#define glDrawElementsInstanced (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glDrawElementsInstanced)
#define glDrawRangeElements (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glDrawRangeElements)
#define glEnable (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glEnable)
#define glEnableVertexAttribArray (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glEnableVertexAttribArray)
#define glEndQuery (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glEndQuery)
#define glFinish (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glFinish)
#define glFlush (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glFlush)
#define glFramebufferRenderbuffer (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glFramebufferRenderbuffer)
#define glFramebufferTexture2D (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glFramebufferTexture2D)
#define glFramebufferTextureLayer (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glFramebufferTextureLayer)
#define glFrontFace (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glFrontFace)
#define glGenBuffers (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glGenBuffers)
#define glGenFramebuffers (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glGenFramebuffers)
#define glGenQueries (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glGenQueries)
#define glGenRenderbuffers (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glGenRenderbuffers)
#define glGenSamplers (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glGenSamplers)
#define glGenTextures (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glGenTextures)
#define glGenVertexArrays (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glGenVertexArrays)
#define glGenerateMipmap (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glGenerateMipmap)
#define glGetActiveAttrib (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glGetActiveAttrib)
#define glGetActiveUniform (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glGetActiveUniform)
#define glGetActiveUniformBlockiv (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glGetActiveUniformBlockiv)
#define glGetActiveUniformsiv (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glGetActiveUniformsiv)
#define glGetAttribLocation (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glGetAttribLocation)
#define glGetBooleanv (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glGetBooleanv)
#define glGetBufferSubData (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glGetBufferSubData)
#define glGetError (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glGetError)
#define glGetFloatv (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glGetFloatv)
#define glGetIntegeri_v (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glGetIntegeri_v)
#define glGetIntegerv (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glGetIntegerv)
#define glGetProgramInfoLog (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glGetProgramInfoLog)
#define glGetProgramiv (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glGetProgramiv)
#define glGetQueryObjectuiv (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glGetQueryObjectuiv)
#define glGetShaderInfoLog (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glGetShaderInfoLog)
#define glGetShaderiv (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glGetShaderiv)
#define glGetString (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glGetString)
#define glGetUniformBlockIndex (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glGetUniformBlockIndex)
#define glGetUniformIndices (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glGetUniformIndices)
#define glGetUniformLocation (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glGetUniformLocation)
#define glHint (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glHint)
#define glIsBuffer (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glIsBuffer)
#define glIsEnabled (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glIsEnabled)
#define glIsFramebuffer (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glIsFramebuffer)
#define glIsRenderbuffer (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glIsRenderbuffer)
#define glIsTexture (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glIsTexture)
#define glIsVertexArray (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glIsVertexArray)
#define glLineWidth (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glLineWidth)
#define glLinkProgram (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glLinkProgram)
#define glPixelStorei (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glPixelStorei)
#define glPolygonOffset (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glPolygonOffset)
#define glReadBuffer (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glReadBuffer)
#define glReadPixels (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glReadPixels)
#define glRenderbufferStorage (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glRenderbufferStorage)
#define glRenderbufferStorageMultisample (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glRenderbufferStorageMultisample)
#define glSampleCoverage (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glSampleCoverage)
#define glSamplerParameterf (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glSamplerParameterf)
#define glSamplerParameteri (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glSamplerParameteri)
#define glScissor (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glScissor)
#define glShaderSource (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glShaderSource)
#define glStencilFunc (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glStencilFunc)
#define glStencilFuncSeparate (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glStencilFuncSeparate)
#define glStencilMask (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glStencilMask)
#define glStencilMaskSeparate (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glStencilMaskSeparate)
#define glStencilOp (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glStencilOp)
#define glStencilOpSeparate (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glStencilOpSeparate)
#define glTexImage2D (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glTexImage2D)
#define glTexImage3D (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glTexImage3D)
#define glTexParameterf (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glTexParameterf)
#define glTexParameteri (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glTexParameteri)
#define glTexSubImage2D (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glTexSubImage2D)
#define glTexSubImage3D (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glTexSubImage3D)
#define glUniform1f (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glUniform1f)
#define glUniform1fv (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glUniform1fv)
#define glUniform1i (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glUniform1i)
#define glUniform1iv (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glUniform1iv)
#define glUniform1ui (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glUniform1ui)
#define glUniform1uiv (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glUniform1uiv)
#define glUniform2f (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glUniform2f)
#define glUniform2fv (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glUniform2fv)
#define glUniform2i (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glUniform2i)
#define glUniform2iv (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glUniform2iv)
#define glUniform2ui (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glUniform2ui)
#define glUniform2uiv (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glUniform2uiv)
#define glUniform3f (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glUniform3f)
#define glUniform3fv (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glUniform3fv)
#define glUniform3i (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glUniform3i)
#define glUniform3iv (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glUniform3iv)
#define glUniform3ui (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glUniform3ui)
#define glUniform3uiv (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glUniform3uiv)
#define glUniform4f (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glUniform4f)
#define glUniform4fv (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glUniform4fv)
#define glUniform4i (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glUniform4i)
#define glUniform4iv (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glUniform4iv)
#define glUniform4ui (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glUniform4ui)
#define glUniform4uiv (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glUniform4uiv)
#define glUniformBlockBinding (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glUniformBlockBinding)
#define glUniformMatrix2fv (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glUniformMatrix2fv)
#define glUniformMatrix3fv (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glUniformMatrix3fv)
#define glUniformMatrix4fv (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glUniformMatrix4fv)
#define glUseProgram (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glUseProgram)
#define glValidateProgram (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glValidateProgram)
#define glVertexAttrib1f (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glVertexAttrib1f)
#define glVertexAttrib2f (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glVertexAttrib2f)
#define glVertexAttrib3f (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glVertexAttrib3f)
#define glVertexAttrib4f (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glVertexAttrib4f)
#define glVertexAttrib4fv (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glVertexAttrib4fv)
#define glVertexAttribDivisor (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glVertexAttribDivisor)
#define glVertexAttribIPointer (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glVertexAttribIPointer)
#define glVertexAttribPointer (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glVertexAttribPointer)
#define glViewport (::GameEngine::ThreeJsRuntime::GlLoader::ActiveProcs().glViewport)
#endif // !defined(__APPLE__) && defined(GE_THREEJS_DEFINE_GL_MACROS)
