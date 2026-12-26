// GLES 运行时加载。只使用 Khronos 头文件里的类型与原型（不链接 libGLESv2），入口点在运行时取得，
// 这样同一份二进制在 ES2-only 与 ES3 设备上都能启动，并如实报告缺失的能力。
#pragma once

#ifndef GL_GLES_PROTOTYPES
#define GL_GLES_PROTOTYPES 1
#endif
#include <GLES3/gl3.h>

#include <string>
#include <vector>

namespace probe {
namespace gl {

// ---- ES 2.0 / 3.0 共有核心入口
#define DUSK_GL_CORE(X)                                                                                             \
    X(glGetString) X(glGetIntegerv) X(glGetFloatv) X(glGetError) X(glEnable) X(glDisable) X(glIsEnabled)            \
    X(glViewport) X(glClearColor) X(glClear) X(glClearDepthf) X(glDepthFunc) X(glDepthMask) X(glBlendFunc)         \
    X(glBlendEquation) X(glCullFace) X(glScissor) X(glGetShaderPrecisionFormat)                                    \
    X(glCreateShader) X(glShaderSource) X(glCompileShader) X(glGetShaderiv) X(glGetShaderInfoLog) X(glDeleteShader) \
    X(glCreateProgram) X(glAttachShader) X(glBindAttribLocation) X(glLinkProgram) X(glGetProgramiv)                \
    X(glGetProgramInfoLog) X(glDeleteProgram) X(glUseProgram) X(glGetUniformLocation) X(glGetActiveUniform)         \
    X(glGetAttribLocation) X(glGetActiveAttrib) X(glUniform1i) X(glUniform1f) X(glUniform2f) X(glUniform2i) X(glUniform1iv)    \
    X(glUniform3f) X(glUniform4f) X(glUniform2fv) X(glUniform3fv) X(glUniform4fv) X(glUniform2iv) X(glUniformMatrix4fv)         \
    X(glGenBuffers) X(glDeleteBuffers) X(glBindBuffer) X(glBufferData) X(glBufferSubData) X(glGetBufferParameteriv) \
    X(glGenTextures) X(glDeleteTextures) X(glBindTexture) X(glActiveTexture) X(glTexImage2D) X(glTexSubImage2D)     \
    X(glTexParameteri) X(glGenerateMipmap) X(glPixelStorei)                                                         \
    X(glGenFramebuffers) X(glDeleteFramebuffers) X(glBindFramebuffer) X(glCheckFramebufferStatus)                   \
    X(glFramebufferTexture2D) X(glGenRenderbuffers) X(glDeleteRenderbuffers) X(glBindRenderbuffer)                  \
    X(glRenderbufferStorage) X(glFramebufferRenderbuffer) X(glReadPixels) X(glFinish) X(glFlush) X(glDrawArrays)   \
    X(glDrawElements) X(glEnableVertexAttribArray) X(glDisableVertexAttribArray) X(glVertexAttribPointer)          \
    X(glVertexAttrib4f)

// ---- ES 3.0 新增核心入口（ES2 环境下保持为空指针）
#define DUSK_GL_ES3(X)                                                                                               \
    X(glGetStringi) X(glReadBuffer) X(glDrawBuffers) X(glGenVertexArrays) X(glDeleteVertexArrays) X(glBindVertexArray) \
    X(glTexStorage2D) X(glDrawArraysInstanced) X(glDrawElementsInstanced) X(glVertexAttribDivisor)                   \
    X(glMapBufferRange) X(glUnmapBuffer) X(glInvalidateFramebuffer) X(glUniform1ui)

#define DUSK_GL_DECL(name) inline decltype(&::name) name = nullptr;
DUSK_GL_CORE(DUSK_GL_DECL)
DUSK_GL_ES3(DUSK_GL_DECL)
#undef DUSK_GL_DECL
// 当前的 Khronos gl3.h 不再声明 glGetBufferSubData（ES 3.0 仍有此入口，WebGL2 没有），手动给出类型
inline void (*glGetBufferSubData)(GLenum target, GLintptr offset, GLsizeiptr size, void* data) = nullptr;

// ---- ES2 扩展入口（按后缀分别加载，能力检测后选用）
inline void (*BindVertexArrayOES)(GLuint array) = nullptr;
inline void (*DeleteVertexArraysOES)(GLsizei n, const GLuint* arrays) = nullptr;
inline void (*GenVertexArraysOES)(GLsizei n, GLuint* arrays) = nullptr;
inline GLboolean (*IsVertexArrayOES)(GLuint array) = nullptr;
inline void (*DrawBuffersEXT)(GLsizei n, const GLenum* bufs) = nullptr;
inline void (*VertexAttribDivisorANGLE)(GLuint index, GLuint divisor) = nullptr;
inline void (*DrawArraysInstancedANGLE)(GLenum mode, GLint first, GLsizei count, GLsizei primcount) = nullptr;
inline void (*DrawElementsInstancedANGLE)(GLenum mode, GLsizei count, GLenum type, const void* indices, GLsizei primcount) = nullptr;
inline void (*VertexAttribDivisorEXT)(GLuint index, GLuint divisor) = nullptr;
inline void (*DrawArraysInstancedEXT)(GLenum mode, GLint first, GLsizei count, GLsizei primcount) = nullptr;
inline void (*DrawElementsInstancedEXT)(GLenum mode, GLsizei count, GLenum type, const void* indices, GLsizei primcount) = nullptr;
inline void (*VertexAttribDivisorNV)(GLuint index, GLuint divisor) = nullptr;
inline void (*DrawArraysInstancedNV)(GLenum mode, GLint first, GLsizei count, GLsizei primcount) = nullptr;
inline void (*DrawElementsInstancedNV)(GLenum mode, GLsizei count, GLenum type, const void* indices, GLsizei primcount) = nullptr;
inline void* (*MapBufferOES)(GLenum target, GLenum access) = nullptr;
inline GLboolean (*UnmapBufferOES)(GLenum target) = nullptr;
inline void (*DiscardFramebufferEXT)(GLenum target, GLsizei numAttachments, const GLenum* attachments) = nullptr;
inline void (*TexStorage2DEXT)(GLenum target, GLsizei levels, GLenum internalformat, GLsizei width, GLsizei height) = nullptr;
inline void (*GenQueriesEXT)(GLsizei n, GLuint* ids) = nullptr;
inline void (*DeleteQueriesEXT)(GLsizei n, const GLuint* ids) = nullptr;
inline void (*BeginQueryEXT)(GLenum target, GLuint id) = nullptr;
inline void (*EndQueryEXT)(GLenum target) = nullptr;
inline void (*QueryCounterEXT)(GLuint id, GLenum target) = nullptr;
inline void (*GetQueryObjectivEXT)(GLuint id, GLenum pname, GLint* params) = nullptr;
inline void (*GetQueryObjectui64vEXT)(GLuint id, GLenum pname, GLuint64* params) = nullptr;
inline void (*GetQueryObjecti64vEXT)(GLuint id, GLenum pname, GLint64* params) = nullptr;

// ---- 扩展枚举（取自 Khronos gl2ext.h）
constexpr GLenum kVertexArrayObjectBinding = 0x85B5;  // ES3 中名为 GL_VERTEX_ARRAY_BINDING
constexpr GLenum kMaxDrawBuffersEXT = 0x8824;
constexpr GLenum kMaxColorAttachmentsEXT = 0x8CDF;
constexpr GLenum kDrawBuffer0EXT = 0x8825;
constexpr GLenum kHalfFloatOES = 0x8D61;
constexpr GLenum kRGBA16FEXT = 0x881A;
constexpr GLenum kRGB16FEXT = 0x881B;
constexpr GLenum kDepthComponent24OES = 0x81A6;
constexpr GLenum kDepth24Stencil8OES = 0x88F0;
constexpr GLenum kRedEXT = 0x1903;
constexpr GLenum kRGEXT = 0x8227;
constexpr GLenum kR8EXT = 0x8229;
constexpr GLenum kRG8EXT = 0x822B;
constexpr GLenum kMinEXT = 0x8007;
constexpr GLenum kMaxEXT = 0x8008;
constexpr GLenum kTextureMaxAnisotropyEXT = 0x84FE;
constexpr GLenum kMaxTextureMaxAnisotropyEXT = 0x84FF;
constexpr GLenum kTimeElapsedEXT = 0x88BF;
constexpr GLenum kTimestampEXT = 0x8E28;
constexpr GLenum kGpuDisjointEXT = 0x8FBB;
constexpr GLenum kQueryCounterBitsEXT = 0x8864;
constexpr GLenum kColorEXT = 0x1800;
constexpr GLenum kDepthEXT = 0x1801;
constexpr GLenum kStencilEXT = 0x1802;
constexpr GLenum kCompletionStatusKHR = 0x91B1;
constexpr GLenum kFragmentShaderDerivativeHintOES = 0x8B8B;
constexpr GLenum kMaxSamplesEXT = 0x8D57;
constexpr GLenum kWriteOnlyOES = 0x88B9;

// 取函数地址的途径，按顺序尝试：SDL_GL_GetProcAddress -> eglGetProcAddress -> dlsym(libGLESv2)
using GetProcFn = void* (*)(const char*);
inline std::vector<GetProcFn> loaders;
inline std::vector<std::string> missingCore;  // 加载失败的核心入口（应始终为空）
inline std::vector<std::string> missingEs3;   // 加载失败的 ES3 入口（ES2 设备上非空）

inline void* getProc(const char* name) {
    for (GetProcFn l : loaders) {
        if (!l) continue;
        void* p = l(name);
        if (p) return p;
    }
    return nullptr;
}

inline bool load() {
    missingCore.clear();
    missingEs3.clear();
#define DUSK_GL_LOAD_CORE(name) \
    if ((name = reinterpret_cast<decltype(name)>(getProc(#name))) == nullptr) missingCore.push_back(#name);
    DUSK_GL_CORE(DUSK_GL_LOAD_CORE)
#undef DUSK_GL_LOAD_CORE
#define DUSK_GL_LOAD_ES3(name) \
    if ((name = reinterpret_cast<decltype(name)>(getProc(#name))) == nullptr) missingEs3.push_back(#name);
    DUSK_GL_ES3(DUSK_GL_LOAD_ES3)
#undef DUSK_GL_LOAD_ES3
#define DUSK_GL_LOAD_EXT(ptr, sym) ptr = reinterpret_cast<decltype(ptr)>(getProc(sym));
    DUSK_GL_LOAD_EXT(glGetBufferSubData, "glGetBufferSubData")
    DUSK_GL_LOAD_EXT(BindVertexArrayOES, "glBindVertexArrayOES")
    DUSK_GL_LOAD_EXT(DeleteVertexArraysOES, "glDeleteVertexArraysOES")
    DUSK_GL_LOAD_EXT(GenVertexArraysOES, "glGenVertexArraysOES")
    DUSK_GL_LOAD_EXT(IsVertexArrayOES, "glIsVertexArrayOES")
    DUSK_GL_LOAD_EXT(DrawBuffersEXT, "glDrawBuffersEXT")
    DUSK_GL_LOAD_EXT(VertexAttribDivisorANGLE, "glVertexAttribDivisorANGLE")
    DUSK_GL_LOAD_EXT(DrawArraysInstancedANGLE, "glDrawArraysInstancedANGLE")
    DUSK_GL_LOAD_EXT(DrawElementsInstancedANGLE, "glDrawElementsInstancedANGLE")
    DUSK_GL_LOAD_EXT(VertexAttribDivisorEXT, "glVertexAttribDivisorEXT")
    DUSK_GL_LOAD_EXT(DrawArraysInstancedEXT, "glDrawArraysInstancedEXT")
    DUSK_GL_LOAD_EXT(DrawElementsInstancedEXT, "glDrawElementsInstancedEXT")
    DUSK_GL_LOAD_EXT(VertexAttribDivisorNV, "glVertexAttribDivisorNV")
    DUSK_GL_LOAD_EXT(DrawArraysInstancedNV, "glDrawArraysInstancedNV")
    DUSK_GL_LOAD_EXT(DrawElementsInstancedNV, "glDrawElementsInstancedNV")
    DUSK_GL_LOAD_EXT(MapBufferOES, "glMapBufferOES")
    DUSK_GL_LOAD_EXT(UnmapBufferOES, "glUnmapBufferOES")
    DUSK_GL_LOAD_EXT(DiscardFramebufferEXT, "glDiscardFramebufferEXT")
    DUSK_GL_LOAD_EXT(TexStorage2DEXT, "glTexStorage2DEXT")
    DUSK_GL_LOAD_EXT(GenQueriesEXT, "glGenQueriesEXT")
    DUSK_GL_LOAD_EXT(DeleteQueriesEXT, "glDeleteQueriesEXT")
    DUSK_GL_LOAD_EXT(BeginQueryEXT, "glBeginQueryEXT")
    DUSK_GL_LOAD_EXT(EndQueryEXT, "glEndQueryEXT")
    DUSK_GL_LOAD_EXT(QueryCounterEXT, "glQueryCounterEXT")
    DUSK_GL_LOAD_EXT(GetQueryObjectivEXT, "glGetQueryObjectivEXT")
    DUSK_GL_LOAD_EXT(GetQueryObjectui64vEXT, "glGetQueryObjectui64vEXT")
    DUSK_GL_LOAD_EXT(GetQueryObjecti64vEXT, "glGetQueryObjecti64vEXT")
#undef DUSK_GL_LOAD_EXT
    return missingCore.empty();
}

}  // namespace gl
}  // namespace probe
