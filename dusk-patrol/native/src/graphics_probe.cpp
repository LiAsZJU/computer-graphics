// DUSK PATROL — Phase 0 实机探针：图形环境实现
//  - 上下文建立：优先 SDL 窗口 + SDL_GL（EGL 后端）；失败则用无头 EGL pbuffer（纯诊断用）
//  - 合成输出：场景（FBO 或 CPU 图像）整数倍最近邻放大 + UI 叠加
//  - 测试：EGL/GLES 能力查询、320x240@3x / 256x192@4x 显示读回验证、帧时间基线
#include "graphics_probe.hpp"
#include "gl_dyn.hpp"
#include "gl_util.hpp"
#include "input_probe.hpp"
#include "platform_probe.hpp"

#include <SDL2/SDL.h>

#include <EGL/egl.h>
#include <EGL/eglext.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <ctime>
#include <vector>

extern "C" {
#include <fcntl.h>
#include <unistd.h>
}

namespace probe {
namespace {

using namespace gl;  // GLES 入口点

// ================================================================ EGL 动态加载
typedef EGLContext (*FnCreateContextAttribsKHR)(EGLDisplay dpy, EGLConfig config, EGLContext share, const EGLint* attribs);
typedef void* (*FnGbmCreateDevice)(int fd);

struct Egl {
    void* lib = nullptr;
    void* glesLib = nullptr;
    void* gbmLib = nullptr;
    decltype(&::eglGetError) GetError = nullptr;
    decltype(&::eglInitialize) Initialize = nullptr;
    decltype(&::eglTerminate) Terminate = nullptr;
    decltype(&::eglQueryString) QueryString = nullptr;
    decltype(&::eglGetProcAddress) GetProcAddress = nullptr;
    decltype(&::eglGetDisplay) GetDisplay = nullptr;
    decltype(&::eglChooseConfig) ChooseConfig = nullptr;
    decltype(&::eglGetConfigAttrib) GetConfigAttrib = nullptr;
    decltype(&::eglCreatePbufferSurface) CreatePbufferSurface = nullptr;
    decltype(&::eglDestroySurface) DestroySurface = nullptr;
    decltype(&::eglBindAPI) BindAPI = nullptr;
    decltype(&::eglCreateContext) CreateContext = nullptr;
    decltype(&::eglDestroyContext) DestroyContext = nullptr;
    decltype(&::eglMakeCurrent) MakeCurrent = nullptr;
    decltype(&::eglGetCurrentDisplay) GetCurrentDisplay = nullptr;
    decltype(&::eglGetCurrentContext) GetCurrentContext = nullptr;
    decltype(&::eglGetCurrentSurface) GetCurrentSurface = nullptr;
    decltype(&::eglQuerySurface) QuerySurface = nullptr;
    decltype(&::eglQueryContext) QueryContext = nullptr;
    decltype(&::eglSurfaceAttrib) SurfaceAttrib = nullptr;
    FnCreateContextAttribsKHR CreateContextAttribsKHR = nullptr;
    PFNEGLGETPLATFORMDISPLAYEXTPROC GetPlatformDisplayEXT = nullptr;
    FnGbmCreateDevice gbmCreateDevice = nullptr;
    bool loaded = false;
};
Egl E;

std::string eglErrorText(EGLint e) {
    switch (e) {
        case EGL_SUCCESS: return "EGL_SUCCESS";
        case EGL_NOT_INITIALIZED: return "EGL_NOT_INITIALIZED";
        case EGL_BAD_ACCESS: return "EGL_BAD_ACCESS";
        case EGL_BAD_ALLOC: return "EGL_BAD_ALLOC";
        case EGL_BAD_ATTRIBUTE: return "EGL_BAD_ATTRIBUTE";
        case EGL_BAD_CONFIG: return "EGL_BAD_CONFIG";
        case EGL_BAD_CONTEXT: return "EGL_BAD_CONTEXT";
        case EGL_BAD_CURRENT_SURFACE: return "EGL_BAD_CURRENT_SURFACE";
        case EGL_BAD_DISPLAY: return "EGL_BAD_DISPLAY";
        case EGL_BAD_MATCH: return "EGL_BAD_MATCH";
        case EGL_BAD_NATIVE_PIXMAP: return "EGL_BAD_NATIVE_PIXMAP";
        case EGL_BAD_NATIVE_WINDOW: return "EGL_BAD_NATIVE_WINDOW";
        case EGL_BAD_PARAMETER: return "EGL_BAD_PARAMETER";
        case EGL_BAD_SURFACE: return "EGL_BAD_SURFACE";
        case EGL_CONTEXT_LOST: return "EGL_CONTEXT_LOST";
        default: return strprintf("0x%04x", e);
    }
}

bool eglLoad() {
    if (E.loaded) return true;
    for (const char* n : {"libEGL.so.1", "libEGL.so"}) {
        E.lib = SDL_LoadObject(n);
        if (E.lib) {
            logInfo("loaded %s", n);
            break;
        }
    }
    if (!E.lib) {
        logWarn("cannot load libEGL: %s", SDL_GetError());
        return false;
    }
#define EGL_SYM(field, name) E.field = reinterpret_cast<decltype(E.field)>(SDL_LoadFunction(E.lib, name));
    EGL_SYM(GetError, "eglGetError")
    EGL_SYM(Initialize, "eglInitialize")
    EGL_SYM(Terminate, "eglTerminate")
    EGL_SYM(QueryString, "eglQueryString")
    EGL_SYM(GetProcAddress, "eglGetProcAddress")
    EGL_SYM(GetDisplay, "eglGetDisplay")
    EGL_SYM(ChooseConfig, "eglChooseConfig")
    EGL_SYM(GetConfigAttrib, "eglGetConfigAttrib")
    EGL_SYM(CreatePbufferSurface, "eglCreatePbufferSurface")
    EGL_SYM(DestroySurface, "eglDestroySurface")
    EGL_SYM(BindAPI, "eglBindAPI")
    EGL_SYM(CreateContext, "eglCreateContext")
    EGL_SYM(DestroyContext, "eglDestroyContext")
    EGL_SYM(MakeCurrent, "eglMakeCurrent")
    EGL_SYM(GetCurrentDisplay, "eglGetCurrentDisplay")
    EGL_SYM(GetCurrentContext, "eglGetCurrentContext")
    EGL_SYM(GetCurrentSurface, "eglGetCurrentSurface")
    EGL_SYM(QuerySurface, "eglQuerySurface")
    EGL_SYM(QueryContext, "eglQueryContext")
    EGL_SYM(SurfaceAttrib, "eglSurfaceAttrib")
#undef EGL_SYM
    if (E.GetProcAddress) {
        E.CreateContextAttribsKHR = reinterpret_cast<FnCreateContextAttribsKHR>(E.GetProcAddress("eglCreateContextAttribsKHR"));
        E.GetPlatformDisplayEXT = reinterpret_cast<PFNEGLGETPLATFORMDISPLAYEXTPROC>(E.GetProcAddress("eglGetPlatformDisplayEXT"));
    }
    for (const char* n : {"libGLESv2.so.2", "libGLESv2.so"}) {
        E.glesLib = SDL_LoadObject(n);
        if (E.glesLib) break;
    }
    for (const char* n : {"libgbm.so.1", "libgbm.so"}) {
        E.gbmLib = SDL_LoadObject(n);
        if (E.gbmLib) break;
    }
    if (E.gbmLib) E.gbmCreateDevice = reinterpret_cast<FnGbmCreateDevice>(SDL_LoadFunction(E.gbmLib, "gbm_create_device"));
    E.loaded = E.GetError && E.Initialize && E.QueryString && E.GetProcAddress && E.GetDisplay && E.ChooseConfig &&
               E.GetConfigAttrib && E.CreatePbufferSurface && E.BindAPI && E.CreateContext && E.MakeCurrent;
    if (!E.loaded) logError("libEGL 缺少核心入口");
    return E.loaded;
}

// ================================================================ 全局状态
struct G {
    SDL_Window* win = nullptr;
    SDL_GLContext ctx = nullptr;
    bool headless = false;
    int esMajor = 0, esMinor = 0;
    int winW = 0, winH = 0;
    // 无头 EGL
    EGLDisplay eglDpy = EGL_NO_DISPLAY;
    EGLSurface eglSurf = EGL_NO_SURFACE;
    EGLContext eglCtx = EGL_NO_CONTEXT;
    EGLConfig eglCfg = nullptr;
    void* gbm = nullptr;
    int drmFd = -1;
    // GL 对象
    unsigned blitProg = 0;
    int uBlitCenter = -1, uBlitHalf = -1, uBlitTex = -1;
    unsigned imageTex = 0;
    int imgW = 0, imgH = 0;
    std::vector<uint8_t> imgCopy;
    unsigned uiTex = 0;
    SceneTarget scene;
    bool showImage = false;
    float clearColor[3] = {0.08f, 0.07f, 0.11f};
    std::string renderer, vendor, version, slVersion;
    std::vector<std::string> extensions;
    bool capsQueried = false;
};
G g;

std::string replaceAll(std::string s, const std::string& from, const std::string& to) {
    size_t pos = 0;
    while ((pos = s.find(from, pos)) != std::string::npos) {
        s.replace(pos, from.size(), to);
        pos += to.size();
    }
    return s;
}

bool parseVersion(const char* s, int& major, int& minor) {
    major = minor = 0;
    if (!s) return false;
    const char* p = s;
    while (*p && (*p < '0' || *p > '9')) p++;
    if (!*p) return false;
    major = atoi(p);
    while (*p && *p >= '0' && *p <= '9') p++;
    if (*p == '.') {
        p++;
        minor = atoi(p);
    }
    return true;
}

// ================================================================ 上下文建立
bool createWindowContext(int esMajor, std::string& err) {
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, esMajor);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
    // 与浏览器版一致：默认帧缓冲不带深度 / 模板 / alpha（深度在 FBO 里）
    SDL_GL_SetAttribute(SDL_GL_RED_SIZE, 8);
    SDL_GL_SetAttribute(SDL_GL_GREEN_SIZE, 8);
    SDL_GL_SetAttribute(SDL_GL_BLUE_SIZE, 8);
    SDL_GL_SetAttribute(SDL_GL_ALPHA_SIZE, 0);
    SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 0);
    SDL_GL_SetAttribute(SDL_GL_STENCIL_SIZE, 0);
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
    const char* title = "DUSK PATROL PROBE";
    g.win = SDL_CreateWindow(title, SDL_WINDOWPOS_UNDEFINED, SDL_WINDOWPOS_UNDEFINED, 1024, 768, SDL_WINDOW_OPENGL | SDL_WINDOW_FULLSCREEN_DESKTOP);
    if (!g.win) {
        err = strprintf("SDL_CreateWindow(fullscreen desktop) failed: %s", SDL_GetError());
        logWarn("%s", err.c_str());
        g.win = SDL_CreateWindow(title, SDL_WINDOWPOS_UNDEFINED, SDL_WINDOWPOS_UNDEFINED, 1024, 768, SDL_WINDOW_OPENGL);
    }
    if (!g.win) {
        err += strprintf("; SDL_CreateWindow(windowed) failed: %s", SDL_GetError());
        return false;
    }
    g.ctx = SDL_GL_CreateContext(g.win);
    if (!g.ctx) {
        err += strprintf("; SDL_GL_CreateContext(ES%d) failed: %s", esMajor, SDL_GetError());
        SDL_DestroyWindow(g.win);
        g.win = nullptr;
        return false;
    }
    SDL_GL_MakeCurrent(g.win, g.ctx);
    SDL_GL_SetSwapInterval(0);
    int dw = 0, dh = 0;
    SDL_GetWindowSize(g.win, &g.winW, &g.winH);
    SDL_GL_GetDrawableSize(g.win, &dw, &dh);
    if (dw > 0 && dh > 0) {
        g.winW = dw;
        g.winH = dh;
    }
    g.headless = false;
    return true;
}

// 尝试用指定 EGLDisplay 建立 pbuffer + 上下文
bool headlessOnDisplay(EGLDisplay dpy, int esMajor, const char* how, std::string& err) {
    EGLint maj = 0, min = 0;
    if (dpy == EGL_NO_DISPLAY) {
        err += strprintf(" [%s] EGL_NO_DISPLAY", how);
        return false;
    }
    if (!E.Initialize(dpy, &maj, &min)) {
        err += strprintf(" [%s] eglInitialize: %s", how, eglErrorText(E.GetError()).c_str());
        return false;
    }
    const EGLint cfgAttribs[] = {EGL_SURFACE_TYPE, EGL_PBUFFER_BIT, EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT | EGL_OPENGL_ES3_BIT_KHR,
                                 EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_DEPTH_SIZE, 0, EGL_STENCIL_SIZE, 0, EGL_NONE};
    EGLConfig cfg = nullptr;
    EGLint nCfg = 0;
    if (!E.ChooseConfig(dpy, cfgAttribs, &cfg, 1, &nCfg) || nCfg < 1) {
        err += strprintf(" [%s] eglChooseConfig: %s (n=%d)", how, eglErrorText(E.GetError()).c_str(), nCfg);
        return false;
    }
    const EGLint surfAttribs[] = {EGL_WIDTH, 64, EGL_HEIGHT, 64, EGL_NONE};
    EGLSurface surf = E.CreatePbufferSurface(dpy, cfg, surfAttribs);
    if (surf == EGL_NO_SURFACE) err += strprintf(" [%s] pbuffer: %s", how, eglErrorText(E.GetError()).c_str());
    E.BindAPI(EGL_OPENGL_ES_API);
    const EGLint ctxAttribs[] = {EGL_CONTEXT_CLIENT_VERSION, esMajor, EGL_NONE};
    EGLContext ctx = E.CreateContext(dpy, cfg, EGL_NO_CONTEXT, ctxAttribs);
    if (!ctx && esMajor == 3 && E.CreateContextAttribsKHR) {
        const EGLint khrAttribs[] = {EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE};
        ctx = E.CreateContextAttribsKHR(dpy, cfg, EGL_NO_CONTEXT, khrAttribs);
    }
    if (!ctx) {
        err += strprintf(" [%s] eglCreateContext(ES%d): %s", how, esMajor, eglErrorText(E.GetError()).c_str());
        if (surf != EGL_NO_SURFACE) E.DestroySurface(dpy, surf);
        return false;
    }
    if (!E.MakeCurrent(dpy, surf, surf, ctx)) {
        err += strprintf(" [%s] eglMakeCurrent: %s", how, eglErrorText(E.GetError()).c_str());
        E.DestroyContext(dpy, ctx);
        if (surf != EGL_NO_SURFACE) E.DestroySurface(dpy, surf);
        return false;
    }
    g.eglDpy = dpy;
    g.eglSurf = surf;
    g.eglCtx = ctx;
    g.eglCfg = cfg;
    g.headless = true;
    g.winW = 64;
    g.winH = 64;
    logInfo("headless EGL context via %s (EGL %d.%d, ES%d requested)", how, maj, min, esMajor);
    return true;
}

bool createHeadlessContext(int esMajor, std::string& err) {
    // 1) 默认显示
    if (headlessOnDisplay(E.GetDisplay(EGL_DEFAULT_DISPLAY), esMajor, "default display", err)) return true;
    // 2) GBM 平台（KMSDRM 设备）
    if (E.GetPlatformDisplayEXT && E.gbmCreateDevice) {
        for (const char* node : {"/dev/dri/card0", "/dev/dri/renderD128", "/dev/dri/card1"}) {
            int fd = open(node, O_RDWR | O_CLOEXEC);
            if (fd < 0) continue;
            void* gbm = E.gbmCreateDevice(fd);
            if (!gbm) {
                close(fd);
                continue;
            }
            EGLDisplay dpy = E.GetPlatformDisplayEXT(EGL_PLATFORM_GBM_KHR, gbm, nullptr);
            if (headlessOnDisplay(dpy, esMajor, strprintf("GBM %s", node).c_str(), err)) {
                g.gbm = gbm;
                g.drmFd = fd;
                return true;
            }
            break;
        }
    }
    // 3) Mesa surfaceless
    if (E.GetPlatformDisplayEXT) {
        EGLDisplay dpy = E.GetPlatformDisplayEXT(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, nullptr);
        if (headlessOnDisplay(dpy, esMajor, "surfaceless", err)) return true;
    }
    return false;
}

bool loadGlEntries() {
    gl::loaders.clear();
    gl::loaders.push_back([](const char* n) -> void* { return reinterpret_cast<void*>(SDL_GL_GetProcAddress(n)); });
    if (E.GetProcAddress) gl::loaders.push_back([](const char* n) -> void* { return reinterpret_cast<void*>(E.GetProcAddress(n)); });
    if (E.glesLib) gl::loaders.push_back([](const char* n) -> void* { return SDL_LoadFunction(E.glesLib, n); });
    bool ok = gl::load();
    if (!gl::missingCore.empty()) {
        std::string m;
        for (const auto& x : gl::missingCore) m += x + " ";
        logError("GLES 核心入口缺失: %s", m.c_str());
    }
    logInfo("GLES entries: core missing %zu, ES3 missing %zu", gl::missingCore.size(), gl::missingEs3.size());
    return ok;
}

// ---------------------------------------------------------------- 合成程序
static const char* kBlitVs300 = R"(#version 300 es
layout(location = 0) in vec2 aPos;
uniform vec2 uCenter;
uniform vec2 uHalf;
out vec2 vUV;
void main() {
    vec2 n = uCenter + vec2(aPos.x * 2.0 - 1.0, 1.0 - aPos.y * 2.0) * uHalf;
    gl_Position = vec4(n, 0.0, 1.0);
    vUV = aPos;
}
)";
static const char* kBlitFs300 = R"(#version 300 es
precision mediump float;
uniform sampler2D uTex;
in vec2 vUV;
out vec4 o;
void main() { o = texture(uTex, vUV); }
)";
static const char* kBlitVs100 = R"(#version 100
attribute vec2 aPos;
uniform vec2 uCenter;
uniform vec2 uHalf;
varying vec2 vUV;
void main() {
    vec2 n = uCenter + vec2(aPos.x * 2.0 - 1.0, 1.0 - aPos.y * 2.0) * uHalf;
    gl_Position = vec4(n, 0.0, 1.0);
    vUV = aPos;
}
)";
static const char* kBlitFs100 = R"(#version 100
precision mediump float;
uniform sampler2D uTex;
varying vec2 vUV;
void main() { gl_FragColor = texture2D(uTex, vUV); }
)";

bool ensureBlitProgram() {
    if (g.blitProg) return true;
    std::string log;
    if (!glu::buildProgram(glu::es3() ? kBlitVs300 : kBlitVs100, glu::es3() ? kBlitFs300 : kBlitFs100, g.blitProg, log)) {
        logError("blit program build failed: %s", log.c_str());
        return false;
    }
    g.uBlitCenter = glGetUniformLocation(g.blitProg, "uCenter");
    g.uBlitHalf = glGetUniformLocation(g.blitProg, "uHalf");
    g.uBlitTex = glGetUniformLocation(g.blitProg, "uTex");
    return true;
}

// 把纹理以整数倍最近邻放大画到窗口（屏幕像素坐标，y 向下）
void blitToWindow(unsigned tex, int x, int y, int w, int h) {
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glUniform1i(g.uBlitTex, 0);
    float cx = (x + w * 0.5f) / g.winW * 2.0f - 1.0f;
    float cy = 1.0f - (y + h * 0.5f) / g.winH * 2.0f;
    glUniform2f(g.uBlitCenter, cx, cy);
    glUniform2f(g.uBlitHalf, static_cast<float>(w) / g.winW, static_cast<float>(h) / g.winH);
    glDrawArrays(GL_TRIANGLES, 0, 6);
}

// ---------------------------------------------------------------- 能力：扩展表
bool hasExt(const char* name) {
    for (const auto& e : g.extensions) {
        if (e == name) return true;
    }
    return false;
}

GLint getInt(GLenum pname) {
    GLint v = 0;
    glGetIntegerv(pname, &v);
    return v;
}

void getInt2(GLenum pname, GLint out[2]) {
    out[0] = out[1] = 0;
    glGetIntegerv(pname, out);
}

void collectExtensions() {
    g.extensions.clear();
    if (glu::es3() && glGetStringi) {
        GLint n = getInt(GL_NUM_EXTENSIONS);
        for (GLint i = 0; i < n; i++) {
            const char* e = reinterpret_cast<const char*>(glGetStringi(GL_EXTENSIONS, static_cast<GLuint>(i)));
            if (e) g.extensions.push_back(e);
        }
    } else {
        const char* s = reinterpret_cast<const char*>(glGetString(GL_EXTENSIONS));
        if (s) g.extensions = splitString(s, ' ');
    }
}

std::string joinExt(const std::vector<std::string>& v) {
    std::string s;
    for (const auto& e : v) s += (s.empty() ? "" : " ") + e;
    return s;
}

}  // namespace

// ================================================================ 公共 API：初始化
GraphicsInitResult graphicsInit(int requestedEsMajor, Report& report, bool recordChecks) {
    GraphicsInitResult res;
    graphicsShutdown();
    eglLoad();
    std::string err;
    bool ok = createWindowContext(requestedEsMajor, err);
    if (!ok) {
        logError("窗口 / SDL_GL 上下文创建失败:%s", err.c_str());
        if (recordChecks) report.add("display", "window_context", "SDL 窗口 + GLES 上下文", Status::Fail, err);
        err.clear();
        ok = createHeadlessContext(requestedEsMajor, err);
        if (!ok) {
            res.error = err;
            if (recordChecks) report.add("egl", "headless_context", "无头 EGL 上下文", Status::Fail, err);
            return res;
        }
        if (recordChecks)
            report.add("egl", "headless_context", "无头 EGL 上下文", Status::Pass, "窗口不可用，已回退为 pbuffer 上下文（仅诊断，无法测显示 / 帧时间）");
    } else if (recordChecks) {
        report.add("display", "window_context", "SDL 窗口 + GLES 上下文", Status::Pass,
                   strprintf("%dx%d, 请求 ES%d", g.winW, g.winH, requestedEsMajor));
    }
    if (!loadGlEntries()) {
        res.error = "GLES 核心入口加载失败";
        return res;
    }
    const char* v = reinterpret_cast<const char*>(glGetString(GL_VERSION));
    g.version = v ? v : "";
    g.vendor = reinterpret_cast<const char*>(glGetString(GL_VENDOR));
    g.renderer = reinterpret_cast<const char*>(glGetString(GL_RENDERER));
    g.slVersion = reinterpret_cast<const char*>(glGetString(GL_SHADING_LANGUAGE_VERSION));
    parseVersion(g.version.c_str(), g.esMajor, g.esMinor);
    logInfo("GL_VERSION = %s | GL_RENDERER = %s | GL_VENDOR = %s | GLSL = %s", g.version.c_str(), g.renderer.c_str(),
            g.vendor.c_str(), g.slVersion.c_str());
    collectExtensions();
    res.ok = true;
    res.window = !g.headless;
    res.esMajor = g.esMajor;
    res.esMinor = g.esMinor;
    res.winW = g.winW;
    res.winH = g.winH;
    if (g.version.find("OpenGL ES") == std::string::npos) {
        res.error = "上下文不是 OpenGL ES";
        if (recordChecks) report.add("egl", "es_context", "上下文类型", Status::Fail, "GL_VERSION = " + g.version + "（不是 OpenGL ES）");
    }
    return res;
}

std::vector<std::pair<std::string, std::string>> graphicsLoadedLibraries() {
    // 入口点地址所在的映射文件 = 真正提供 EGL / GLES 的库（PortMaster 常带多套，LD_LIBRARY_PATH 决定用哪套）
    std::vector<std::pair<std::string, std::string>> out;
    if (E.GetProcAddress) out.push_back({"EGL", libraryPathOf(reinterpret_cast<void*>(E.GetProcAddress))});
    if (glGetString) out.push_back({"OpenGL ES", libraryPathOf(reinterpret_cast<void*>(glGetString))});
    if (E.gbmCreateDevice) out.push_back({"GBM", libraryPathOf(reinterpret_cast<void*>(E.gbmCreateDevice))});
    return out;
}

namespace {
// 定义在文件后部的压力测试一节（同一个匿名命名空间）
void resetStressObjects();
}  // namespace

void graphicsShutdown() {
    // GL 对象必须在上下文销毁前删除
    if (g.uiTex) glDeleteTextures(1, &g.uiTex);
    if (g.imageTex) glDeleteTextures(1, &g.imageTex);
    if (g.blitProg) glDeleteProgram(g.blitProg);
    if (g.scene.fbo) glDeleteFramebuffers(1, &g.scene.fbo);
    if (g.scene.color) glDeleteTextures(1, &g.scene.color);
    if (g.scene.mask) glDeleteTextures(1, &g.scene.mask);
    if (g.scene.depth) glDeleteRenderbuffers(1, &g.scene.depth);
    // 各模块缓存的 GL 对象名字随上下文一起失效
    glu::resetCachedObjects();
    resetStressObjects();
    // 彻底释放窗口 / 上下文（上下文重建稳定性测试依赖这一步；结束时调用则把显示交还给前端）
    if (g.win) {
        SDL_GL_MakeCurrent(g.win, nullptr);
        if (g.ctx) SDL_GL_DeleteContext(g.ctx);
        SDL_DestroyWindow(g.win);
    } else if (g.eglDpy != EGL_NO_DISPLAY) {
        if (E.MakeCurrent) E.MakeCurrent(g.eglDpy, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
        if (g.eglCtx && E.DestroyContext) E.DestroyContext(g.eglDpy, g.eglCtx);
        if (g.eglSurf != EGL_NO_SURFACE && E.DestroySurface) E.DestroySurface(g.eglDpy, g.eglSurf);
        if (E.Terminate) E.Terminate(g.eglDpy);  // 无头显示是本探针自己 eglInitialize 的
        if (g.drmFd >= 0) close(g.drmFd);
    }
    g = G();
    gl::loaders.clear();
}

bool graphicsHasWindow() { return g.win != nullptr; }
bool graphicsIsHeadless() { return g.headless; }
int graphicsEsMajor() { return g.esMajor; }
int graphicsEsMinor() { return g.esMinor; }
int graphicsWindowWidth() { return g.winW; }
int graphicsWindowHeight() { return g.winH; }

// ================================================================ 场景目标
bool graphicsEnsureSceneTarget(int w, int h) {
    if (g.scene.fbo && g.scene.w == w && g.scene.h == h) return true;
    if (g.scene.fbo) {
        glDeleteFramebuffers(1, &g.scene.fbo);
        glDeleteTextures(1, &g.scene.color);
        glDeleteTextures(1, &g.scene.mask);
        glDeleteRenderbuffers(1, &g.scene.depth);
        g.scene = SceneTarget();
    }
    glu::drainErrors();
    bool es3 = glu::es3();
    // 颜色 0：RGBA8
    glGenTextures(1, &g.scene.color);
    glBindTexture(GL_TEXTURE_2D, g.scene.color);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    if (es3) glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, w, h);
    else glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    // 颜色 1：R8（浏览器版的 mask 附件）；ES2 无 EXT_texture_rg 时退化为 RGBA
    bool hasRg = es3 || hasExt("GL_EXT_texture_rg");
    glGenTextures(1, &g.scene.mask);
    glBindTexture(GL_TEXTURE_2D, g.scene.mask);
    if (es3) glTexStorage2D(GL_TEXTURE_2D, 1, GL_R8, w, h);
    else glTexImage2D(GL_TEXTURE_2D, 0, hasRg ? gl::kR8EXT : GL_RGBA, w, h, 0, hasRg ? gl::kRedEXT : GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    // 深度：24 位渲染缓冲（浏览器版 DEPTH_COMPONENT24）
    bool hasDepth24 = es3 || hasExt("GL_OES_depth24");
    glGenRenderbuffers(1, &g.scene.depth);
    glBindRenderbuffer(GL_RENDERBUFFER, g.scene.depth);
    glRenderbufferStorage(GL_RENDERBUFFER, hasDepth24 ? (es3 ? GL_DEPTH_COMPONENT24 : gl::kDepthComponent24OES) : GL_DEPTH_COMPONENT16, w, h);
    glBindRenderbuffer(GL_RENDERBUFFER, 0);
    glGenFramebuffers(1, &g.scene.fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, g.scene.fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, g.scene.color, 0);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT1, GL_TEXTURE_2D, g.scene.mask, 0);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, g.scene.depth);
    bool mrt = true;
    if (es3) {
        const GLenum bufs[] = {GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1};
        glDrawBuffers(2, bufs);
    } else if (hasExt("GL_EXT_draw_buffers") && gl::DrawBuffersEXT) {
        const GLenum bufs[] = {GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1};
        gl::DrawBuffersEXT(2, bufs);
    } else {
        mrt = false;
    }
    g.scene.w = w;
    g.scene.h = h;
    GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    if (status != GL_FRAMEBUFFER_COMPLETE) {
        std::string errs = glu::drainErrors();
        logError("场景目标 %dx%d 不完整: %s %s", w, h, glu::fboStatusName(status).c_str(), errs.c_str());
        return false;
    }
    glu::drainErrors();
    logInfo("场景目标 %dx%d 就绪 (RGBA8 + %s + %s%s)", w, h, hasRg ? "R8" : "RGBA", hasDepth24 ? "DEPTH24" : "DEPTH16", mrt ? ", MRT" : "");
    return true;
}

const SceneTarget& graphicsSceneTarget() { return g.scene; }

// ================================================================ 输出通路
void graphicsSetClearColor(float r, float gg, float b) {
    g.showImage = false;
    g.clearColor[0] = r;
    g.clearColor[1] = gg;
    g.clearColor[2] = b;
}

void graphicsSetImage(const uint8_t* rgba, int w, int h, bool copy) {
    if (!g.imageTex) glGenTextures(1, &g.imageTex);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, g.imageTex);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glBindTexture(GL_TEXTURE_2D, 0);
    g.imgW = w;
    g.imgH = h;
    g.showImage = true;
    if (copy) g.imgCopy.assign(rgba, rgba + static_cast<size_t>(w) * h * 4);
    glu::check("graphicsSetImage");
}

void graphicsRenderFrame(const Ui& ui) {
    if (!ensureBlitProgram()) return;
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glViewport(0, 0, g.winW, g.winH);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_SCISSOR_TEST);
    glDepthMask(GL_TRUE);
    glBlendEquation(GL_FUNC_ADD);
    glDisable(GL_BLEND);
    glClearColor(g.clearColor[0], g.clearColor[1], g.clearColor[2], 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    glUseProgram(g.blitProg);
    glu::bindQuadAttribs();
    int sw = 0, sh = 0;
    unsigned tex = 0;
    if (g.showImage) {
        tex = g.imageTex;
        sw = g.imgW;
        sh = g.imgH;
    } else if (g.scene.color) {
        tex = g.scene.color;
        sw = g.scene.w;
        sh = g.scene.h;
    }
    if (tex && sw > 0 && sh > 0) {
        int s = std::max(1, std::min(g.winW / sw, g.winH / sh));
        int ox = (g.winW - sw * s) / 2, oy = (g.winH - sh * s) / 2;
        blitToWindow(tex, ox, oy, sw * s, sh * s);
    }
    // UI 叠加（320x240 逻辑分辨率，按整数倍放大居中）
    if (!g.uiTex) glGenTextures(1, &g.uiTex);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, g.uiTex);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, ui.width(), ui.height(), 0, GL_RGBA, GL_UNSIGNED_BYTE, ui.pixels());
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    int su = std::max(1, std::min(g.winW / ui.width(), g.winH / ui.height()));
    blitToWindow(g.uiTex, (g.winW - ui.width() * su) / 2, (g.winH - ui.height() * su) / 2, ui.width() * su, ui.height() * su);
    glDisable(GL_BLEND);
}

void graphicsSwap() {
    if (g.win) SDL_GL_SwapWindow(g.win);
}

// ================================================================ 能力查询
void runGlCapabilityQuery(App& app) {
    Report& r = app.report;
    const bool es3 = glu::es3();
    const char* kEglSec = "egl_info";
    const char* kGlSec = "gles_info";
    const char* kExtSec = "extensions";

    // ---- EGL
    if (E.GetCurrentDisplay) {
        EGLDisplay dpy = E.GetCurrentDisplay();
        if (dpy != EGL_NO_DISPLAY && E.QueryString) {
            auto q = [&](EGLint name) {
                const char* s = E.QueryString(dpy, name);
                return std::string(s ? s : "");
            };
            r.info(kEglSec, "EGL", "EGL_VENDOR", q(EGL_VENDOR));
            r.info(kEglSec, "EGL", "EGL_VERSION", q(EGL_VERSION));
            r.info(kEglSec, "EGL", "EGL_CLIENT_APIS", q(EGL_CLIENT_APIS));
            std::string exts = q(EGL_EXTENSIONS);
            r.info(kEglSec, "EGL", "EGL_EXTENSIONS 数量", strprintf("%zu", splitString(trim(exts), ' ').size()));
            r.note("EGL_EXTENSIONS:\n  " + replaceAll(exts, " ", "\n  "));
            auto eglExt = [&](const char* n) { return (" " + exts + " ").find(std::string(" ") + n + " ") != std::string::npos; };
            r.add("egl", "egl_khr_create_context", "EGL_KHR_create_context (ES3 上下文)", eglExt("EGL_KHR_create_context") ? Status::Pass : Status::Warn, "");
            r.add("egl", "egl_surfaceless", "EGL_KHR_surfaceless_context", eglExt("EGL_KHR_surfaceless_context") ? Status::Pass : Status::Info, "");
            r.add("egl", "egl_platform_gbm", "EGL_KHR_platform_gbm", eglExt("EGL_KHR_platform_gbm") ? Status::Pass : Status::Info, "");
            r.add("egl", "egl_platform_x11", "EGL_KHR_platform_x11", eglExt("EGL_KHR_platform_x11") ? Status::Pass : Status::Info, "");
        } else {
            r.info(kEglSec, "EGL", "EGL 查询", "无当前 EGLDisplay（SDL 可能未使用 EGL 后端）");
        }
        // 当前配置：eglQueryContext 只给出 CONFIG_ID，要用 eglChooseConfig(EGL_CONFIG_ID) 换回 EGLConfig 句柄
        EGLContext ctx = E.GetCurrentContext ? E.GetCurrentContext() : EGL_NO_CONTEXT;
        EGLint cfgId = 0;
        EGLConfig cfg = nullptr;
        if (ctx != EGL_NO_CONTEXT && E.QueryContext && E.QueryContext(dpy, ctx, EGL_CONFIG_ID, &cfgId) && E.ChooseConfig) {
            const EGLint idAttribs[] = {EGL_CONFIG_ID, cfgId, EGL_NONE};
            EGLint nCfg = 0;
            if (!E.ChooseConfig(dpy, idAttribs, &cfg, 1, &nCfg) || nCfg < 1) cfg = nullptr;
        }
        if (cfg && E.GetConfigAttrib) {
            auto attr = [&](EGLint a) {
                EGLint v = 0;
                return E.GetConfigAttrib(dpy, cfg, a, &v) ? strprintf("%d", v) : std::string("?");
            };
            r.info(kEglSec, "EGL", "当前配置 CONFIG_ID", strprintf("%d", cfgId));
            r.info(kEglSec, "EGL", "颜色位 R/G/B/A", attr(EGL_RED_SIZE) + "/" + attr(EGL_GREEN_SIZE) + "/" + attr(EGL_BLUE_SIZE) + "/" + attr(EGL_ALPHA_SIZE));
            r.info(kEglSec, "EGL", "深度 / 模板位", attr(EGL_DEPTH_SIZE) + " / " + attr(EGL_STENCIL_SIZE));
            r.info(kEglSec, "EGL", "RENDERABLE_TYPE", attr(EGL_RENDERABLE_TYPE) + " (ES2=4, ES3=0x40, GL=8)");
            r.info(kEglSec, "EGL", "SURFACE_TYPE", attr(EGL_SURFACE_TYPE) + " (PBUFFER=1, WINDOW=4)");
            r.info(kEglSec, "EGL", "NATIVE_VISUAL_ID", attr(EGL_NATIVE_VISUAL_ID));
            r.info(kEglSec, "EGL", "MIN/MAX_SWAP_INTERVAL", attr(EGL_MIN_SWAP_INTERVAL) + "/" + attr(EGL_MAX_SWAP_INTERVAL));
            r.info(kEglSec, "EGL", "CONFORMANT", attr(EGL_CONFORMANT));
        }
        EGLSurface surf = E.GetCurrentSurface ? E.GetCurrentSurface(EGL_DRAW) : EGL_NO_SURFACE;
        if (surf != EGL_NO_SURFACE && E.QuerySurface) {
            EGLint w = 0, h = 0, sb = 0;
            E.QuerySurface(dpy, surf, EGL_WIDTH, &w);
            E.QuerySurface(dpy, surf, EGL_HEIGHT, &h);
            E.QuerySurface(dpy, surf, EGL_SWAP_BEHAVIOR, &sb);
            r.info(kEglSec, "EGL", "当前 Surface", strprintf("%dx%d, EGL_SWAP_BEHAVIOR=%s", w, h, sb == EGL_BUFFER_PRESERVED ? "PRESERVED" : "DESTROYED"));
        }
    } else {
        r.info(kEglSec, "EGL", "EGL", "libEGL 未加载 / 入口不完整，跳过 EGL 查询");
    }

    // ---- SDL 侧的 GL 属性
    int v = 0;
    struct AttrRow {
        SDL_GLattr a;
        const char* label;
    };
    static const AttrRow attrs[] = {{SDL_GL_CONTEXT_MAJOR_VERSION, "上下文主版本"}, {SDL_GL_CONTEXT_MINOR_VERSION, "上下文次版本"},
                                   {SDL_GL_CONTEXT_PROFILE_MASK, "PROFILE_MASK (ES=4)"}, {SDL_GL_RED_SIZE, "RED_SIZE"},
                                   {SDL_GL_GREEN_SIZE, "GREEN_SIZE"}, {SDL_GL_BLUE_SIZE, "BLUE_SIZE"}, {SDL_GL_ALPHA_SIZE, "ALPHA_SIZE"},
                                   {SDL_GL_DEPTH_SIZE, "DEPTH_SIZE"}, {SDL_GL_STENCIL_SIZE, "STENCIL_SIZE"}, {SDL_GL_DOUBLEBUFFER, "DOUBLEBUFFER"},
                                   {SDL_GL_BUFFER_SIZE, "BUFFER_SIZE"}};
    for (const auto& a : attrs) {
        if (SDL_GL_GetAttribute(a.a, &v) == 0) r.info(kGlSec, "GLES", std::string("SDL_GL ") + a.label, strprintf("%d", v));
    }
    r.info(kGlSec, "GLES", "SDL_GL_GetSwapInterval", strprintf("%d", SDL_GL_GetSwapInterval()));

    // ---- GLES 字符串
    r.info(kGlSec, "GLES", "GL_VERSION", g.version);
    r.info(kGlSec, "GLES", "GL_RENDERER", g.renderer);
    r.info(kGlSec, "GLES", "GL_VENDOR", g.vendor);
    r.info(kGlSec, "GLES", "GL_SHADING_LANGUAGE_VERSION", g.slVersion);
    r.add("egl", "es_version", "实际 GLES 版本", es3 ? Status::Pass : Status::Warn, g.version + (es3 ? "" : "（ES3 请求被降级或设备仅支持 ES2）"));

    // ---- 限制
    struct Limit {
        GLenum pname;
        const char* label;
    };
    static const Limit limits[] = {{GL_MAX_TEXTURE_SIZE, "MAX_TEXTURE_SIZE"}, {GL_MAX_RENDERBUFFER_SIZE, "MAX_RENDERBUFFER_SIZE"},
                                  {GL_MAX_VERTEX_ATTRIBS, "MAX_VERTEX_ATTRIBS"}, {GL_MAX_VERTEX_UNIFORM_VECTORS, "MAX_VERTEX_UNIFORM_VECTORS"},
                                  {GL_MAX_FRAGMENT_UNIFORM_VECTORS, "MAX_FRAGMENT_UNIFORM_VECTORS"}, {GL_MAX_VARYING_VECTORS, "MAX_VARYING_VECTORS"},
                                  {GL_MAX_VERTEX_TEXTURE_IMAGE_UNITS, "MAX_VERTEX_TEXTURE_IMAGE_UNITS"}, {GL_MAX_TEXTURE_IMAGE_UNITS, "MAX_TEXTURE_IMAGE_UNITS"},
                                  {GL_MAX_COMBINED_TEXTURE_IMAGE_UNITS, "MAX_COMBINED_TEXTURE_IMAGE_UNITS"}, {GL_SUBPIXEL_BITS, "SUBPIXEL_BITS"},
                                  {GL_NUM_COMPRESSED_TEXTURE_FORMATS, "NUM_COMPRESSED_TEXTURE_FORMATS"}};
    for (const auto& l : limits) r.info(kGlSec, "GLES", l.label, strprintf("%d", getInt(l.pname)));
    GLint vp[2];
    getInt2(GL_MAX_VIEWPORT_DIMS, vp);
    r.info(kGlSec, "GLES", "MAX_VIEWPORT_DIMS", strprintf("%d x %d", vp[0], vp[1]));
    if (es3) {
        static const Limit es3Limits[] = {{GL_MAX_DRAW_BUFFERS, "MAX_DRAW_BUFFERS"}, {GL_MAX_COLOR_ATTACHMENTS, "MAX_COLOR_ATTACHMENTS"},
                                         {GL_MAX_SAMPLES, "MAX_SAMPLES"}, {GL_MAX_VERTEX_UNIFORM_BLOCKS, "MAX_VERTEX_UNIFORM_BLOCKS"},
                                         {GL_MAX_FRAGMENT_UNIFORM_BLOCKS, "MAX_FRAGMENT_UNIFORM_BLOCKS"}, {GL_MAX_UNIFORM_BLOCK_SIZE, "MAX_UNIFORM_BLOCK_SIZE"},
                                         {GL_MAX_ELEMENTS_VERTICES, "MAX_ELEMENTS_VERTICES"}, {GL_MAX_ELEMENTS_INDICES, "MAX_ELEMENTS_INDICES"},
                                         {GL_MAX_3D_TEXTURE_SIZE, "MAX_3D_TEXTURE_SIZE"}, {GL_MAX_ARRAY_TEXTURE_LAYERS, "MAX_ARRAY_TEXTURE_LAYERS"},
                                         {GL_MIN_PROGRAM_TEXEL_OFFSET, "MIN_PROGRAM_TEXEL_OFFSET"}, {GL_MAX_PROGRAM_TEXEL_OFFSET, "MAX_PROGRAM_TEXEL_OFFSET"}};
        for (const auto& l : es3Limits) r.info(kGlSec, "GLES", l.label, strprintf("%d", getInt(l.pname)));
        r.add("gles", "max_draw_buffers", "MAX_DRAW_BUFFERS >= 2", getInt(GL_MAX_DRAW_BUFFERS) >= 2 ? Status::Pass : Status::Fail,
              strprintf("%d", getInt(GL_MAX_DRAW_BUFFERS)), true);
    } else {
        if (hasExt("GL_EXT_draw_buffers"))
            r.info(kGlSec, "GLES", "MAX_DRAW_BUFFERS_EXT", strprintf("%d", getInt(gl::kMaxDrawBuffersEXT)));
        if (hasExt("GL_EXT_multisampled_render_to_texture"))
            r.info(kGlSec, "GLES", "MAX_SAMPLES_EXT", strprintf("%d", getInt(gl::kMaxSamplesEXT)));
    }
    if (hasExt("GL_EXT_texture_filter_anisotropic")) {
        GLfloat aniso = 0;
        glGetFloatv(gl::kMaxTextureMaxAnisotropyEXT, &aniso);
        r.info(kGlSec, "GLES", "MAX_TEXTURE_MAX_ANISOTROPY_EXT", strprintf("%.0f", aniso));
    }
    {
        GLint cf = getInt(GL_IMPLEMENTATION_COLOR_READ_FORMAT), ct = getInt(GL_IMPLEMENTATION_COLOR_READ_TYPE);
        auto hex = [](GLint x) { return strprintf("0x%04X", x); };
        r.info(kGlSec, "GLES", "IMPLEMENTATION_COLOR_READ_FORMAT/TYPE", hex(cf) + " / " + hex(ct));
    }
    if (glu::es3() && getInt(GL_NUM_COMPRESSED_TEXTURE_FORMATS) > 0) {
        std::vector<GLint> fmts(static_cast<size_t>(getInt(GL_NUM_COMPRESSED_TEXTURE_FORMATS)));
        glGetIntegerv(GL_COMPRESSED_TEXTURE_FORMATS, fmts.data());
        std::string s;
        for (GLint f : fmts) s += strprintf("0x%04X ", f);
        r.info(kGlSec, "GLES", "COMPRESSED_TEXTURE_FORMATS", trim(s));
    }
    r.add("gles", "max_texture_size_2048", "MAX_TEXTURE_SIZE >= 2048", getInt(GL_MAX_TEXTURE_SIZE) >= 2048 ? Status::Pass : Status::Fail,
          strprintf("%d", getInt(GL_MAX_TEXTURE_SIZE)), true);

    // ---- 精度
    struct Prec {
        GLenum shader, prec;
        const char* label;
    };
    static const Prec precs[] = {{GL_VERTEX_SHADER, GL_HIGH_FLOAT, "VS highp float"}, {GL_VERTEX_SHADER, GL_MEDIUM_FLOAT, "VS mediump float"},
                                 {GL_VERTEX_SHADER, GL_LOW_FLOAT, "VS lowp float"}, {GL_FRAGMENT_SHADER, GL_HIGH_FLOAT, "FS highp float"},
                                 {GL_FRAGMENT_SHADER, GL_MEDIUM_FLOAT, "FS mediump float"}, {GL_FRAGMENT_SHADER, GL_LOW_FLOAT, "FS lowp float"},
                                 {GL_VERTEX_SHADER, GL_HIGH_INT, "VS highp int"}, {GL_FRAGMENT_SHADER, GL_HIGH_INT, "FS highp int"}};
    int fsHighRange = 0, fsHighBits = 0;
    for (const auto& p : precs) {
        GLint range[2] = {0, 0}, bits = 0;
        glGetShaderPrecisionFormat(p.shader, p.prec, range, &bits);
        r.info(kGlSec, "GLES", std::string("precision ") + p.label, strprintf("range %d..%d, %d bits", range[0], range[1], bits));
        if (p.shader == GL_FRAGMENT_SHADER && p.prec == GL_HIGH_FLOAT) {
            fsHighRange = range[1];
            fsHighBits = bits;
        }
    }
    bool highpOk = fsHighBits >= 16 && fsHighRange >= 62;
    r.add("gles", "fs_highp", "片元 highp float 可用", highpOk ? Status::Pass : Status::Fail,
          strprintf("range 2^-%d..2^%d, %d bits", fsHighRange, fsHighRange, fsHighBits), true);

    // ---- 扩展能力表（required = 浏览器版管线硬性依赖）
    r.info(kExtSec, "GLES 扩展", "GL_EXTENSIONS 数量", strprintf("%zu", g.extensions.size()));
    r.note("GL_EXTENSIONS:\n  " + replaceAll(joinExt(g.extensions), " ", "\n  "));
    struct Cap {
        const char* name;
        const char* title;
        bool required;
        const char* es3core;   // ES3 核心提供时为非空说明
        std::vector<const char*> exts;
    };
    static const Cap caps[] = {
        {"cap_vao", "顶点数组对象 VAO", true, "ES3 核心", {"GL_OES_vertex_array_object"}},
        {"cap_instancing", "实例化绘制 (drawArraysInstanced / vertexAttribDivisor)", true, "ES3 核心", {"GL_ANGLE_instanced_arrays", "GL_EXT_instanced_arrays", "GL_NV_instanced_arrays"}},
        {"cap_mrt", "多渲染目标 glDrawBuffers", true, "ES3 核心", {"GL_EXT_draw_buffers"}},
        {"cap_texstorage", "glTexStorage2D 不可变纹理", true, "ES3 核心", {"GL_EXT_texture_storage"}},
        {"cap_texelfetch", "texelFetch 纹素读取", true, "ES3 核心", {}},
        {"cap_texturelod_fs", "片元 textureLod 显式 LOD", true, "ES3 核心", {"GL_EXT_shader_texture_lod"}},
        {"cap_fragdepth", "gl_FragDepth 深度输出", true, "ES3 核心", {"GL_EXT_frag_depth"}},
        {"cap_int_ops", "整数 / 位运算 (int, uint, <<, >>, &)", true, "ES3 核心", {}},
        {"cap_rg16f", "RG16F 半精度纹理 (地形高度场)", true, "ES3 核心", {}},
        {"cap_r32f", "R32F 单通道浮点纹理 (max-mip)", true, "ES3 核心", {}},
        {"cap_float_linear", "32 位浮点线性过滤 OES_texture_float_linear (可选路径)", false, nullptr, {"GL_OES_texture_float_linear"}},
        {"cap_halffloat_linear", "半精度浮点线性过滤", true, "ES3 核心", {"GL_OES_texture_half_float_linear"}},
        {"cap_blend_max", "glBlendEquation(MAX)", true, "ES3 核心", {"GL_EXT_blend_minmax"}},
        {"cap_npot", "NPOT 纹理完整支持 (REPEAT + mipmap)", true, "ES3 核心", {"GL_OES_texture_npot"}},
        {"cap_depth24", "DEPTH_COMPONENT24", true, "ES3 核心", {"GL_OES_depth24"}},
        {"cap_r8", "R8 单通道 (mask 附件)", true, "ES3 核心", {"GL_EXT_texture_rg"}},
        {"cap_uint_index", "UNSIGNED_INT 索引", false, "ES3 核心", {"GL_OES_element_index_uint"}},
        {"cap_mapbuffer", "缓冲区映射 glMapBufferRange / glMapBufferOES", false, "ES3 核心", {"GL_EXT_map_buffer_range", "GL_OES_mapbuffer"}},
        {"cap_derivatives", "片元导数 dFdx/dFdy", false, "ES3 核心", {"GL_OES_standard_derivatives"}},
        {"cap_discard", "glInvalidateFramebuffer / glDiscardFramebufferEXT (TBDR 优化)", false, "ES3 核心", {"GL_EXT_discard_framebuffer"}},
        {"cap_timer_query", "EXT_disjoint_timer_query (GPU 计时)", false, nullptr, {"GL_EXT_disjoint_timer_query"}},
        {"cap_parallel_compile", "KHR_parallel_shader_compile", false, nullptr, {"GL_KHR_parallel_shader_compile"}},
        {"cap_color_buffer_float", "浮点渲染目标 EXT_color_buffer_float", false, nullptr, {"GL_EXT_color_buffer_float"}},
        {"cap_color_buffer_half_float", "半精度渲染目标 EXT_color_buffer_half_float", false, nullptr, {"GL_EXT_color_buffer_half_float"}},
        {"cap_depth_texture", "深度纹理 OES_depth_texture", false, "ES3 核心", {"GL_OES_depth_texture"}},
        {"cap_msaa", "多重采样直接渲染到纹理 EXT_multisampled_render_to_texture (TBDR 免 resolve)", false, nullptr, {"GL_EXT_multisampled_render_to_texture", "GL_IMG_multisampled_render_to_texture"}},
        {"cap_aniso", "各向异性过滤 EXT_texture_filter_anisotropic", false, nullptr, {"GL_EXT_texture_filter_anisotropic"}},
        {"cap_debug", "KHR_debug 调试输出", false, nullptr, {"GL_KHR_debug"}},
    };
    for (const auto& c : caps) {
        bool have = es3 && c.es3core != nullptr;
        std::string via = have ? c.es3core : "";
        if (!have) {
            for (const char* e : c.exts) {
                if (hasExt(e)) {
                    have = true;
                    via = e;
                    break;
                }
            }
        }
        Status st = have ? Status::Pass : (c.required ? Status::Fail : Status::Skip);
        std::string detail;
        if (!have && !es3) detail = "ES2 设备缺少；GLES2 简化后端需替代方案";
        else if (!have) detail = "缺失（非必需）";
        else if (!c.exts.empty() && !es3) detail = std::string("via ") + via;
        r.add("gles", c.name, c.title, st, detail, c.required);
    }
    g.capsQueried = true;
}

// ================================================================ 显示放大测试
namespace {

// 经典 8 色条 + 1 像素细节 + 渐变 + 运动区域，用于人眼与读回双重验证
void buildTestPattern(std::vector<uint8_t>& px, int w, int h, int frame) {
    px.assign(static_cast<size_t>(w) * h * 4, 0);
    auto put = [&](int x, int y, uint8_t r, uint8_t g, uint8_t b) {
        if (x < 0 || y < 0 || x >= w || y >= h) return;
        size_t i = (static_cast<size_t>(y) * w + x) * 4;
        px[i] = r;
        px[i + 1] = g;
        px[i + 2] = b;
        px[i + 3] = 255;
    };
    static const uint8_t bars[8][3] = {{255, 255, 255}, {255, 255, 0}, {0, 255, 255}, {0, 255, 0}, {255, 0, 255}, {255, 0, 0}, {0, 0, 255}, {0, 0, 0}};
    int barH = h / 6;   // 色条高度
    int barW = w / 8;   // 色条宽度
    for (int y = 0; y < barH; y++)
        for (int x = 0; x < w; x++) {
            int b = std::min(7, x / std::max(1, barW));
            put(x, y, bars[b][0], bars[b][1], bars[b][2]);
        }
    // 细节行：1px 棋盘 / 1px 竖线 / 1px 横线 / 暗棋盘，各占 1/4 宽
    int y0 = barH, y1 = barH * 2;
    for (int y = y0; y < y1; y++)
        for (int x = 0; x < w; x++) {
            int q = x * 4 / w;
            uint8_t v = 0;
            switch (q) {
                case 0: v = ((x + y) & 1) ? 255 : 0; break;            // 棋盘
                case 1: v = (x & 1) ? 255 : 0; break;                   // 竖线
                case 2: v = (y & 1) ? 255 : 0; break;                   // 横线
                default: v = ((x + y) & 1) ? 192 : 64; break;           // 暗棋盘
            }
            put(x, y, v, v, v);
        }
    // 渐变：R / G / B / 灰，各 1/4 高度
    int g0 = y1, g1 = barH * 3;
    for (int y = g0; y < g1; y++)
        for (int x = 0; x < w; x++) {
            int c = std::min(255, x * 256 / w);
            int ch = (y - g0) * 4 / std::max(1, g1 - g0);
            uint8_t r = ch == 0 ? c : 0, gg = ch == 1 ? c : 0, b = ch == 2 ? c : 0;
            if (ch == 3) r = gg = b = c;
            put(x, y, r, gg, b);
        }
    // 运动区域：斜向滚动条纹 + 弹跳方块
    for (int y = g1; y < h; y++)
        for (int x = 0; x < w; x++) {
            int d = (x + y - frame * 2) % 8;
            uint8_t v = d < 4 ? 40 : 90;
            put(x, y, v, v / 2, v / 2);
        }
    int sq = std::max(8, w / 20);
    int sx = 2 + (frame * 3) % std::max(1, w - sq - 4);
    int sy = g1 + 2 + (frame * 2) % std::max(1, h - g1 - sq - 4);
    for (int y = sy; y < sy + sq; y++)
        for (int x = sx; x < sx + sq; x++) put(x, y, 244, 160, 84);
    // 1 像素白边（验证放大后的边界与留白）
    for (int x = 0; x < w; x++) {
        put(x, 0, 255, 255, 255);
        put(x, h - 1, 255, 255, 255);
    }
    for (int y = 0; y < h; y++) {
        put(0, y, 255, 255, 255);
        put(w - 1, y, 255, 255, 255);
    }
}

}  // namespace

void runDisplayUpscaleTest(App& app) {
    Report& r = app.report;
    if (!g.win) {
        r.add("display", "upscale_320x240", "320x240 整数倍最近邻放大", Status::Skip, "无窗口（无头模式）");
        r.add("display", "upscale_256x192", "256x192 整数倍最近邻放大", Status::Skip, "无窗口（无头模式）");
        return;
    }
    struct Tier {
        int w, h;
        const char* name;
    };
    static const Tier tiers[] = {{320, 240, "upscale_320x240"}, {256, 192, "upscale_256x192"}};
    for (const Tier& t : tiers) {
        std::vector<uint8_t> pat;
        buildTestPattern(pat, t.w, t.h, 0);
        graphicsSetImage(pat.data(), t.w, t.h, false);
        app.ui.clearTransparent();
        graphicsRenderFrame(app.ui);  // 干净的一帧（无 UI）用于读回
        std::vector<uint8_t> fb = glu::readWindowPixels(0, 0, g.winW, g.winH, g.winH);
        int s = std::max(1, std::min(g.winW / t.w, g.winH / t.h));
        int ox = (g.winW - t.w * s) / 2, oy = (g.winH - t.h * s) / 2;
        std::vector<std::string> fails;
        auto expect = [&](const std::string& what, int sx, int sy, int r_, int g_, int b_, int tol) {
            int x = ox + sx * s + s / 2, y = oy + sy * s + s / 2;
            if (!glu::pixelNear(fb, g.winW, x, y, r_, g_, b_, tol)) {
                fails.push_back(strprintf("%s: 期望(%d,%d,%d) 实际%s @(%d,%d)", what.c_str(), r_, g_, b_, glu::hexPixel(fb, g.winW, x, y).c_str(), x, y));
            }
        };
        // a) 留白 / 边框。留白应为窗口清屏色 (0.08, 0.07, 0.11) → (20, 18, 28)，即图像没有覆盖到留白区
        if (ox > 1 && !glu::pixelNear(fb, g.winW, ox / 2, oy / 2, 20, 18, 28, 4))
            fails.push_back("留白颜色不符 " + glu::hexPixel(fb, g.winW, ox / 2, oy / 2));
        expect("边框(左上)", 0, 0, 255, 255, 255, 2);
        expect("边框(右下)", t.w - 1, t.h - 1, 255, 255, 255, 2);
        // b) 色条通道顺序
        static const uint8_t bars[8][3] = {{255, 255, 255}, {255, 255, 0}, {0, 255, 255}, {0, 255, 0}, {255, 0, 255}, {255, 0, 0}, {0, 0, 255}, {0, 0, 0}};
        int barW = std::max(1, t.w / 8), barH = t.h / 6;
        for (int i = 0; i < 8; i++) expect(strprintf("色条%d", i), barW * i + barW / 2, 2 + barH / 2, bars[i][0], bars[i][1], bars[i][2], 6);
            // c) 最近邻：1 像素棋盘的每个内部像素在输出中应是 s x s 的纯色块（图案: (x+y) 为奇 => 白）
            if (s >= 2) {
                int cx = 3, cy = barH + 2;  // (cx+cy) 奇 => 白
            bool uniform = true;
            std::string bad;
            for (int dy = 0; dy < s && uniform; dy++)
                for (int dx = 0; dx < s; dx++) {
                    int x = ox + cx * s + dx, y = oy + cy * s + dy;
                    if (!glu::pixelNear(fb, g.winW, x, y, 255, 255, 255, 2)) {
                        uniform = false;
                        bad = glu::hexPixel(fb, g.winW, x, y);
                    }
                }
            if (!uniform) fails.push_back("棋盘白块不纯 (线性过滤?) " + bad);
            // 相邻像素应为黑
            if (!glu::pixelNear(fb, g.winW, ox + (cx + 1) * s + s / 2, oy + cy * s + s / 2, 0, 0, 0, 2))
                fails.push_back("棋盘相邻黑块不符 " + glu::hexPixel(fb, g.winW, ox + (cx + 1) * s + s / 2, oy + cy * s + s / 2));
            // 块边界（两个内部像素之间）不得出现中间值
            if (s >= 3) {
                int xb = ox + (cx + 1) * s;  // 白块与黑块的交界列
                int ym = oy + cy * s + s / 2;
                if (!glu::pixelNear(fb, g.winW, xb - 1, ym, 255, 255, 255, 2) || !glu::pixelNear(fb, g.winW, xb, ym, 0, 0, 0, 2))
                    fails.push_back("块边界有插值 (非严格最近邻)");
            }
        }
        // d) 竖线：连续 4 个内部像素列黑白交替
        {
            int y = barH + barH / 2 + 2;
            for (int k = 0; k < 4; k++) {
                int sx = t.w / 4 + 2 + k;
                uint8_t want = (sx & 1) ? 255 : 0;
                if (!glu::pixelNear(fb, g.winW, ox + sx * s + s / 2, oy + y * s + s / 2, want, want, want, 2))
                    fails.push_back(strprintf("竖线列 %d 不符", sx));
            }
        }
        std::string detail = strprintf("窗口 %dx%d, 内部 %dx%d, 放大 %dx, 偏移 (%d,%d)", g.winW, g.winH, t.w, t.h, s, ox, oy);
        if (!fails.empty()) {
            detail += "; " + fails[0] + (fails.size() > 1 ? strprintf(" (+%zu)", fails.size() - 1) : "");
            for (const auto& f : fails) logWarn("%s: %s", t.name, f.c_str());
        }
        Status st = fails.empty() ? Status::Pass : Status::Fail;
        if (g.winW < t.w || g.winH < t.h) st = Status::Warn;
        r.add("display", t.name, strprintf("%dx%d 整数倍最近邻放大 (%dx)", t.w, t.h, s), st, detail);
        r.info("display", "显示", strprintf("%dx%d 布局", t.w, t.h), strprintf("scale=%d offset=(%d,%d) window=%dx%d", s, ox, oy, g.winW, g.winH));
        // 人眼确认：显示若干秒
        double secs = app.interactive() ? 4.0 : 1.2;
        double t0 = nowSeconds();
        int frame = 0;
        bool holdSkip = false;
        double holdStart = -1;
        while (app.frame() && !app.aborted) {
            double now = nowSeconds();
            if (app.interactive()) {
                if (inputState().anyButtonHeld()) {
                    if (holdStart < 0) holdStart = now;
                    if (now - holdStart >= 1.0) { holdSkip = true; break; }
                } else holdStart = -1;
                if (now - t0 > 60.0) break;
            } else if (now - t0 > secs) break;
            if (frame % 2 == 0) buildTestPattern(pat, t.w, t.h, frame / 2);
            graphicsSetImage(pat.data(), t.w, t.h, false);
            if (app.hasDisplay) {
                app.ui.clearTransparent();
                app.ui.fillRect(0, 200, 320, 40, Ui::panel(), 200);
                app.ui.text(4, 204, strprintf("%dx%d @ %dx  window %dx%d", t.w, t.h, s, g.winW, g.winH), Ui::fg());
                app.ui.text(4, 216, st == Status::Pass ? "READBACK: PASS" : "READBACK: FAIL", st == Status::Pass ? Ui::ok() : Ui::fail());
                app.ui.text(4, 228, app.interactive() ? "HOLD ANY BUTTON 1s: next" : "check: crisp 1px grid, bar order", Ui::dim());
                app.ui.text(8, 4, "DISPLAY TEST " + std::string(t.name), Ui::accent());
            }
            graphicsRenderFrame(app.ui);
            graphicsSwap();
            frame++;
        }
        if (app.aborted) return;
        if (holdSkip) app.waitRelease(1.0);
    }
    graphicsSetClearColor(0.08f, 0.07f, 0.11f);
}

// ================================================================ 帧时间基线
namespace {

struct FrameStats {
    int frames = 0;
    double avg = 0, median = 0, p95 = 0, p99 = 0, minV = 0, maxV = 0, fps = 0;
    int over33 = 0, over50 = 0;
};

FrameStats computeStats(std::vector<double> v) {
    FrameStats s;
    s.frames = static_cast<int>(v.size());
    if (v.empty()) return s;
    std::sort(v.begin(), v.end());
    double sum = 0;
    for (double x : v) sum += x;
    s.avg = sum / v.size();
    s.fps = s.avg > 0 ? 1000.0 / s.avg : 0;
    s.minV = v.front();
    s.maxV = v.back();
    auto pct = [&](double p) { return v[std::min(v.size() - 1, static_cast<size_t>(p * v.size()))]; };
    s.median = pct(0.5);
    s.p95 = pct(0.95);
    s.p99 = pct(0.99);
    for (double x : v) {
        if (x > 33.4) s.over33++;
        if (x > 50.0) s.over50++;
    }
    return s;
}

std::string statsString(const FrameStats& s) {
    return strprintf("avg %.1f ms | med %.1f | p95 %.1f | p99 %.1f | max %.1f | min %.1f | %.1f fps | >33ms %d | >50ms %d", s.avg, s.median,
                     s.p95, s.p99, s.maxV, s.minV, s.fps, s.over33, s.over50);
}

// 开发自检用：给每帧注入耗时。按 2 ms 以内的片段休眠，保证毫秒级精度
void sleepMs(double ms) {
    if (ms <= 0) return;
    double end = nowSeconds() + ms / 1000.0;
    for (;;) {
        double left = end - nowSeconds();
        if (left <= 0) break;
        double s = std::min(left, 0.002);
        struct timespec ts;
        ts.tv_sec = static_cast<time_t>(s);
        ts.tv_nsec = static_cast<long>((s - static_cast<double>(ts.tv_sec)) * 1e9);
        nanosleep(&ts, nullptr);
    }
}

// 与浏览器版 FS_WORLD 结构相同的合成压力着色器：
// 200 步 max-mip 地形遍历（每步一次 R32F texelFetch，叶节点 4 次 RG16F texelFetch）
// + 140 步云层遍历 + gl_FragDepth + 双颜色附件输出 + Bayer 抖动
// （@TSTEPS@ / @CSTEPS@ 是循环上限，驱动编译不了原版上限时逐级降低，见 initStress）
const char* kStressBody = R"(
precision highp float;
precision highp int;
uniform sampler2D uMax;
uniform sampler2D uHS;
uniform sampler2D uCMax;
uniform sampler2D uCl;
uniform vec2 uRes;
uniform float uTime;
uniform int uSteps;
uniform int uCloudSteps;
const float N = 2048.0;
const float NC = 1024.0;
const float CELL = 10.0;
const float CCELL = 12.0;
const float MAXH = 348.0;
const float CB = 900.0;
@OUT_DECL@
float solveFirst(float C, float B, float A, float sa, float sb) {
  if (sb < sa) return -1.0;
  if (C + B * sa + A * sa * sa <= 0.0) return sa;
  float r = -1.0;
  if (abs(A) < 1e-7) {
    if (B < 0.0) r = -C / B;
  } else {
    float disc = B * B - 4.0 * A * C;
    if (disc >= 0.0) {
      float sq = sqrt(disc);
      float q = -0.5 * (B + (B >= 0.0 ? sq : -sq));
      float r1 = q / A;
      float r2 = abs(q) > 1e-12 ? C / q : 1e9;
      float lo = min(r1, r2), hi = max(r1, r2);
      r = lo >= sa ? lo : (hi >= sa ? hi : -1.0);
    }
  }
  return (r >= sa && r <= sb) ? r : -1.0;
}
float traceTerrain(vec3 ro, vec3 rd, float tMax, out float spent) {
  spent = 0.0;
  float t = 0.0;
  if (ro.y > MAXH) { if (rd.y >= 0.0) return -1.0; t = (MAXH - ro.y) / rd.y; }
  vec3 o = vec3(ro.x / CELL, ro.y, ro.z / CELL);
  vec3 d = vec3(rd.x / CELL, rd.y, rd.z / CELL);
  vec2 sg = vec2(d.x >= 0.0 ? 1.0 : 0.0, d.z >= 0.0 ? 1.0 : 0.0);
  vec2 nud = (sg * 2.0 - 1.0) * 2e-3;
  vec2 inv = vec2(abs(d.x) > 1e-12 ? 1.0 / d.x : 1e12, abs(d.z) > 1e-12 ? 1.0 / d.z : 1e12);
  int lev = 7;
  for (int i = 0; i < @TSTEPS@; i++) {
    if (i >= uSteps) break;
    if (t >= tMax) return -1.0;
    vec3 p = o + d * t;
    float cs = exp2(float(lev));
    vec2 cell = floor((p.xz + nud) / cs);
    vec2 tb = ((cell + sg) * cs - o.xz) * inv;
    float te = min(min(tb.x, tb.y), tMax);
    ivec2 ci = ivec2(mod(cell, N / cs));
    float hm = FETCH_MAX(ci, cs, lev);
    float ye = o.y + d.y * te;
    if (min(p.y, ye) > hm) {
      t = te;
      vec2 np = floor((o.xz + d.xz * t + nud) / (cs * 2.0));
      if (any(notEqual(np, floor(cell * 0.5)))) lev = min(lev + 1, 8);
      continue;
    }
    if (lev > 0) { if (d.y < 0.0 && p.y > hm) t = max(t, (hm - o.y) / d.y); lev--; continue; }
    ivec2 c1 = ivec2(mod(cell + 1.0, N));
    float h00 = FETCH_HS(ci);
    float h10 = FETCH_HS(ivec2(c1.x, ci.y));
    float h01 = FETCH_HS(ivec2(ci.x, c1.y));
    float h11 = FETCH_HS(c1);
    vec2 l0 = p.xz - cell, l1 = (o.xz + d.xz * te) - cell, dl = l1 - l0;
    float kb = h10 - h00, kc = h01 - h00, kd = h00 - h10 - h01 + h11;
    float H0 = h00 + kb * l0.x + kc * l0.y + kd * l0.x * l0.y;
    float H1 = kb * dl.x + kc * dl.y + kd * (l0.x * dl.y + l0.y * dl.x);
    float H2 = kd * dl.x * dl.y;
    float s = solveFirst(p.y - H0, (ye - p.y) - H1, -H2, 0.0, 1.0);
    if (s >= 0.0) return mix(t, te, s);
    t = te;
    lev = 1;
  }
  spent = 1.0;
  return t < tMax ? t : -1.0;
}
float traceClouds(vec3 ro, vec3 rd, float tMax) {
  float top = CB + 300.0, bot = CB - 105.0;
  float t0 = 0.0, t1 = tMax;
  if (abs(rd.y) < 1e-6) { if (ro.y > top || ro.y < bot) return -1.0; }
  else { float ta = (bot - ro.y) / rd.y, tb = (top - ro.y) / rd.y; t0 = max(min(ta, tb), 0.0); t1 = min(max(ta, tb), tMax); }
  if (t0 >= t1) return -1.0;
  vec3 o = vec3(ro.x / CCELL, ro.y, ro.z / CCELL);
  vec3 d = vec3(rd.x / CCELL, rd.y, rd.z / CCELL);
  vec2 sg = vec2(d.x >= 0.0 ? 1.0 : 0.0, d.z >= 0.0 ? 1.0 : 0.0);
  vec2 nud = (sg * 2.0 - 1.0) * 2e-3;
  vec2 inv = vec2(abs(d.x) > 1e-12 ? 1.0 / d.x : 1e12, abs(d.z) > 1e-12 ? 1.0 / d.z : 1e12);
  float t = t0;
  int lev = 5;
  for (int i = 0; i < @CSTEPS@; i++) {
    if (i >= uCloudSteps) break;
    if (t >= t1) return -1.0;
    vec3 p = o + d * t;
    float cs = exp2(float(lev));
    vec2 cell = floor((p.xz + nud) / cs);
    vec2 tb = ((cell + sg) * cs - o.xz) * inv;
    float te = min(min(tb.x, tb.y), t1);
    ivec2 ci = ivec2(mod(cell, NC / cs));
    float am = FETCH_CMAX(ci, cs, lev);
    float ye = o.y + d.y * te;
    float ylo = min(p.y, ye), yhi = max(p.y, ye);
    if (am < 0.4 || ylo > CB + am * 300.0 || yhi < CB - 0.35 * am * 300.0) {
      t = te;
      vec2 np = floor((o.xz + d.xz * t + nud) / (cs * 2.0));
      if (any(notEqual(np, floor(cell * 0.5)))) lev = min(lev + 1, 6);
      continue;
    }
    if (lev > 0) { lev--; continue; }
    float a = FETCH_CL(ci);
    if (a >= 0.4) return t;
    t = te;
    lev = 1;
  }
  return -1.0;
}
void main() {
  vec2 uv = gl_FragCoord.xy / uRes;
  float fov = 1.0472;
  float asp = uRes.x / uRes.y;
  vec3 ro = vec3(10240.0, 300.0, mod(uTime * 180.0, 20480.0));
  float pitch = -0.08;
  vec3 fwd = vec3(0.0, sin(pitch), cos(pitch));
  vec3 rgt = vec3(1.0, 0.0, 0.0);
  vec3 up = vec3(0.0, cos(pitch), -sin(pitch));
  vec3 rd = fwd + rgt * (uv.x * 2.0 - 1.0) * tan(fov * 0.5) + up * (1.0 - uv.y * 2.0) * tan(fov * 0.5) / asp;
  rd = normalize(rd);
  float tMax = 16000.0;
  float spent = 0.0;
  float t = traceTerrain(ro, rd, tMax, spent);
  float tc = traceClouds(ro, rd, t > 0.0 ? t : tMax);
  vec3 sky = mix(vec3(0.98, 0.62, 0.36), vec3(0.32, 0.22, 0.42), clamp(uv.y * 1.4, 0.0, 1.0));
  vec3 col = sky;
  float mask = 0.0;
  float depth = 1.0;
  if (t > 0.0) {
    vec3 hp = ro + rd * t;
    float hN = clamp(hp.y / MAXH, 0.0, 1.0);
    vec3 ter = mix(vec3(0.36, 0.26, 0.14), vec3(0.86, 0.78, 0.62), hN);
    float fog = 1.0 - exp(-t * 0.00012);
    col = mix(ter, sky, fog);
    mask = 0.25;
    depth = clamp(t / tMax, 0.0, 0.9999);
  }
  if (tc > 0.0) {
    float a = 0.7;
    col = mix(col, vec3(0.97, 0.80, 0.78), a);
    mask = max(mask, 0.5);
    depth = min(depth, tc / tMax);
  }
  ivec2 pix = ivec2(gl_FragCoord.xy);
  int b = (PARITY(pix.x) * 4 + PARITY(pix.y) * 8 + BIT1(pix.x) * 2 + BIT1(pix.y) - 7);
  float bayer = float(b) / 255.0;
  col = floor((col + bayer) * 32.0) / 32.0;
  @OUT_WRITE(col, mask)@
  @DEPTH@
}
)";
const char* kStressVs300 = R"(#version 300 es
layout(location = 0) in vec2 aPos;
void main() { gl_Position = vec4(aPos * 2.0 - 1.0, 0.0, 1.0); }
)";
const char* kStressVs100 = R"(#version 100
attribute vec2 aPos;
void main() { gl_Position = vec4(aPos * 2.0 - 1.0, 0.0, 1.0); }
)";

struct Stress {
    unsigned prog = 0;
    unsigned maxTex = 0, hsTex = 0, cmaxTex = 0, clTex = 0;
    int uRes = -1, uTime = -1, uSteps = -1, uCloudSteps = -1, uMax = -1, uHS = -1, uCMax = -1, uCl = -1;
    int maxSteps = 200, maxCloud = 140;  // 已编译着色器的循环上限
    bool degraded = false;               // 循环上限被降低过
    bool ok = false;
    std::string fidelity;
};
Stress S;

void resetStressObjects() { S = Stress(); }

// 周期地形：整数频率 => 在 2048 格上严格循环；低洼拍平成湖面
float heightAt(int x, int y) {
    const float T = 6.28318530718f / 2048.0f;
    float h = 180.0f + 70.0f * sinf(T * (3 * x + 2 * y)) + 50.0f * cosf(T * (5 * y - x)) + 30.0f * sinf(T * (13 * x + 7 * y) + 1.7f) +
              18.0f * sinf(T * (31 * x - 17 * y) + 0.3f);
    return h < 60.0f ? 60.0f : h;
}

float cloudAt(int x, int y) {
    const float T = 6.28318530718f / 1024.0f;
    float a = 0.55f + 0.45f * sinf(T * (5 * x + 3 * y) + 2.0f) * cosf(T * (2 * x - 9 * y));
    return a < 0.0f ? 0.0f : (a > 1.0f ? 1.0f : a);
}

void buildMaxMips(std::vector<float>* mips, int n, int levels) {
    for (int l = 1; l < levels; l++) {
        int s = n >> l, sp = s * 2;
        const std::vector<float>& src = mips[l - 1];
        std::vector<float>& dst = mips[l];
        dst.assign(static_cast<size_t>(s) * s, 0.0f);
        for (int y = 0; y < s; y++)
            for (int x = 0; x < s; x++) {
                float m = src[static_cast<size_t>(y * 2) * sp + x * 2];
                m = std::max(m, src[static_cast<size_t>(y * 2) * sp + x * 2 + 1]);
                m = std::max(m, src[static_cast<size_t>(y * 2 + 1) * sp + x * 2]);
                m = std::max(m, src[static_cast<size_t>(y * 2 + 1) * sp + x * 2 + 1]);
                dst[static_cast<size_t>(y) * s + x] = m;
            }
    }
}

bool initStress() {
    if (S.prog) return S.ok;
    const bool es3 = glu::es3();
    double t0 = nowSeconds();
    const int N = 2048, NC = 1024, LEV = 9, LEVC = 7;  // mip 层数（2048->8, 1024->16）
    std::vector<float> hs(static_cast<size_t>(N) * N * 2);
    std::vector<float> mips[LEV], cmips[LEVC];
    mips[0].resize(static_cast<size_t>(N) * N);
    for (int y = 0; y < N; y++)
        for (int x = 0; x < N; x++) {
            size_t i = static_cast<size_t>(y) * N + x;
            float h = heightAt(x, y);
            hs[i * 2] = h;
            hs[i * 2 + 1] = 0.5f;
            mips[0][i] = h;
        }
    buildMaxMips(mips, N, LEV);
    std::vector<float> cl(static_cast<size_t>(NC) * NC * 2);
    cmips[0].resize(static_cast<size_t>(NC) * NC);
    for (int y = 0; y < NC; y++)
        for (int x = 0; x < NC; x++) {
            size_t i = static_cast<size_t>(y) * NC + x;
            float a = cloudAt(x, y);
            cl[i * 2] = a;
            cl[i * 2 + 1] = a;
            cmips[0][i] = a;
        }
    buildMaxMips(cmips, NC, LEVC);
    double genMs = (nowSeconds() - t0) * 1000.0;
    logInfo("压力测试数据生成: %.0f ms (%d^2 地形, %d^2 云层, 单线程)", genMs, N, NC);

    glu::drainErrors();
    // 高度场 RG16F（浏览器版: RG / FLOAT 上传到 RG16F, LINEAR, REPEAT）
    if (es3) {
        S.hsTex = glu::makeTexture2D(N, N, GL_RG16F, GL_RG, GL_FLOAT, hs.data(), GL_LINEAR, GL_LINEAR, GL_REPEAT);
    } else {
        // ES2 没有 RG16F：用 RGBA + HALF_FLOAT_OES（或 FLOAT）近似；缺少浮点纹理时无法做有代表性的压力测试
        bool half = hasExt("GL_OES_texture_half_float"), flt = hasExt("GL_OES_texture_float");
        bool linear = half ? hasExt("GL_OES_texture_half_float_linear") : hasExt("GL_OES_texture_float_linear");
        auto makeEs2Float = [&](int n, const std::vector<float>& rg) -> unsigned {
            if (half) {
                std::vector<uint16_t> rgba(static_cast<size_t>(n) * n * 4, 0);
                auto toHalf = [](float f) {
                    uint32_t x;
                    std::memcpy(&x, &f, 4);
                    return static_cast<uint16_t>(((x & 0x80000000u) >> 16) | (((x & 0x7F800000u) >> 13) + 0x1C000u) | ((x & 0x007FFFFFu) >> 13));
                };
                for (size_t i = 0; i < static_cast<size_t>(n) * n; i++) {
                    rgba[i * 4] = toHalf(rg[i * 2]);
                    rgba[i * 4 + 1] = toHalf(rg[i * 2 + 1]);
                    rgba[i * 4 + 3] = toHalf(1.0f);
                }
                return glu::makeTexture2D(n, n, GL_RGBA, GL_RGBA, gl::kHalfFloatOES, rgba.data(), linear ? GL_LINEAR : GL_NEAREST, linear ? GL_LINEAR : GL_NEAREST, GL_REPEAT);
            }
            if (flt) {
                std::vector<float> rgba(static_cast<size_t>(n) * n * 4, 1.0f);
                for (size_t i = 0; i < static_cast<size_t>(n) * n; i++) {
                    rgba[i * 4] = rg[i * 2];
                    rgba[i * 4 + 1] = rg[i * 2 + 1];
                }
                return glu::makeTexture2D(n, n, GL_RGBA, GL_RGBA, GL_FLOAT, rgba.data(), linear ? GL_LINEAR : GL_NEAREST, linear ? GL_LINEAR : GL_NEAREST, GL_REPEAT);
            }
            return 0;
        };
        S.hsTex = makeEs2Float(N, hs);
        S.clTex = makeEs2Float(NC, cl);
        S.fidelity = linear ? "ES2 RGBA half/float LINEAR (近似)" : "ES2 RGBA float NEAREST (近似, 无浮点线性过滤)";
    }
    // 云层
    if (es3) S.clTex = glu::makeTexture2D(NC, NC, GL_RG16F, GL_RG, GL_FLOAT, cl.data(), GL_LINEAR, GL_LINEAR, GL_REPEAT);
    // max-mip 金字塔 R32F + 逐层 texSubImage2D（浏览器版 makeMaxTex）
    auto makeMax = [&](std::vector<float>* m, int n, int levels, bool& r32fOk) {
        unsigned tex = 0;
        glGenTextures(1, &tex);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, tex);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        r32fOk = true;
        if (es3) {
            glTexStorage2D(GL_TEXTURE_2D, levels, GL_R32F, n, n);
        } else if (hasExt("GL_EXT_texture_storage") && gl::TexStorage2DEXT) {
            gl::TexStorage2DEXT(GL_TEXTURE_2D, levels, GL_RGBA, n, n);  // ES2 无 R32F，退化为 RGBA8
            r32fOk = false;
        } else {
            std::vector<uint8_t> tmp(static_cast<size_t>(n) * n * 4, 0);
            for (int l = 0; l < levels; l++) glTexImage2D(GL_TEXTURE_2D, l, GL_RGBA, n >> l, n >> l, 0, GL_RGBA, GL_UNSIGNED_BYTE, tmp.data());
            r32fOk = false;
        }
        std::vector<uint8_t> rgba8;
        for (int l = 0; l < levels; l++) {
            int s = n >> l;
            if (es3) {
                glTexSubImage2D(GL_TEXTURE_2D, l, 0, 0, s, s, GL_RED, GL_FLOAT, m[l].data());
            } else {
                // ES2: 存 RGBA8（归一化到 0..255，着色器里反归一化）
                rgba8.assign(static_cast<size_t>(s) * s * 4, 0);
                float scale = (n == N) ? 255.0f / 348.0f : 255.0f;
                for (size_t i = 0; i < rgba8.size() / 4; i++) rgba8[i * 4] = static_cast<uint8_t>(m[l][i] * scale);
                glTexSubImage2D(GL_TEXTURE_2D, l, 0, 0, s, s, GL_RGBA, GL_UNSIGNED_BYTE, rgba8.data());
            }
        }
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST_MIPMAP_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
        glBindTexture(GL_TEXTURE_2D, 0);
        return tex;
    };
    bool r32fOk = false, cmaxOk = false;
    S.maxTex = makeMax(mips, N, LEV, r32fOk);
    S.cmaxTex = makeMax(cmips, NC, LEVC, cmaxOk);
    std::string errs = glu::drainErrors();
    if (!errs.empty()) logWarn("压力纹理创建: %s", errs.c_str());
    // ES2 的 RGBA8 max-mip 需要在着色器里反归一化
    std::string fs = std::string(es3 ? "#version 300 es\n" : "#version 100\n");
    bool lodExt = !es3 && hasExt("GL_EXT_shader_texture_lod");
    bool depthExt = es3 || hasExt("GL_EXT_frag_depth");
    if (lodExt) fs += "#extension GL_EXT_shader_texture_lod : enable\n";
    if (!es3 && depthExt) fs += "#extension GL_EXT_frag_depth : enable\n";
    std::string maxScale = es3 ? "1.0" : (r32fOk ? "1.0" : "348.0");
    std::string hsFetch, cmaxFetch, maxFetch, clFetch;
    if (es3) {
        maxFetch = "texelFetch(uMax, ci, lev).r";
        hsFetch = "texelFetch(uHS, ci, 0).r";
        cmaxFetch = "texelFetch(uCMax, ci, lev).r";
        clFetch = "texelFetch(uCl, ci, 0).r";
    } else if (lodExt) {
        maxFetch = "texture2DLodEXT(uMax, (vec2(ci) + 0.5) / (N / cs), float(lev)).r * " + maxScale;
        hsFetch = "texture2D(uHS, (vec2(ci) + 0.5) / N).r";
        cmaxFetch = "texture2DLodEXT(uCMax, (vec2(ci) + 0.5) / (NC / cs), float(lev)).r";
        clFetch = "texture2D(uCl, (vec2(ci) + 0.5) / NC).r";
    } else {
        maxFetch = "texture2D(uMax, (vec2(ci) + 0.5) / (N / cs)).r * " + maxScale;
        hsFetch = "texture2D(uHS, (vec2(ci) + 0.5) / N).r";
        cmaxFetch = "texture2D(uCMax, (vec2(ci) + 0.5) / (NC / cs)).r";
        clFetch = "texture2D(uCl, (vec2(ci) + 0.5) / NC).r";
    }
    std::string outDecl = es3 ? "layout(location = 0) out vec4 oCol;\nlayout(location = 1) out vec4 oMask;" : "";
    std::string outWrite = es3 ? "oCol = vec4(col, 1.0);\n  oMask = vec4(mask);" : "gl_FragColor = vec4(col, 1.0);";
    std::string depthWrite = depthExt ? (es3 ? "gl_FragDepth = depth;" : "gl_FragDepthEXT = depth;") : "";
    fs = fs + "#define FETCH_MAX(ci, cs, lev) " + maxFetch + "\n" + "#define FETCH_HS(ci) " + hsFetch + "\n" +
         "#define FETCH_CMAX(ci, cs, lev) " + cmaxFetch + "\n" + "#define FETCH_CL(ci) " + clFetch + "\n";
    // Bayer 抖动用的位运算：GLSL ES 1.00 禁止位运算，用整数除法等价实现
    if (es3) {
        fs += "#define PARITY(x) ((x) & 1)\n#define BIT1(x) (((x) >> 1) & 1)\n";
    } else {
        fs += "#define PARITY(x) ((x) - ((x) / 2) * 2)\n#define BIT1(x) (((x) / 2) - ((x) / 4) * 2)\n";
    }
    std::string body = kStressBody;
    body = replaceAll(body, "@OUT_DECL@", outDecl);
    body = replaceAll(body, "@OUT_WRITE(col, mask)@", outWrite);
    body = replaceAll(body, "@DEPTH@", depthWrite);
    std::string placeholders;
    for (const char* ph : {"@OUT_DECL@", "@OUT_WRITE", "@DEPTH@", "@FETCH_"}) {
        if (body.find(ph) != std::string::npos) placeholders += std::string(" ") + ph;
    }
    if (!placeholders.empty()) logWarn("压力着色器残留占位符:%s", placeholders.c_str());
    // 部分驱动编译不了 200 / 140 步的大循环（指令数超限或编译器放弃）：逐级降低循环上限重试。
    // 实际步数由 uniform 控制，上限只决定可达的最大步数，所以降级版至少还能测低步数档位
    static const struct {
        int terrain, cloud;
        const char* note;
    } variants[] = {{200, 140, ""}, {96, 64, "; 循环上限降为 96/64（驱动编译不了 200/140）"}, {48, 32, "; 循环上限降为 48/32（驱动编译不了 200/140）"}};
    std::string firstLog, note;
    bool built = false;
    double compileMs = 0;
    for (const auto& v : variants) {
        std::string src = replaceAll(fs + body, "@TSTEPS@", strprintf("%d", v.terrain));
        src = replaceAll(src, "@CSTEPS@", strprintf("%d", v.cloud));
        std::string log;
        double tc = nowSeconds();
        built = glu::buildProgram(es3 ? kStressVs300 : kStressVs100, src.c_str(), S.prog, log);
        compileMs = (nowSeconds() - tc) * 1000.0;
        if (built) {
            if (!log.empty()) logInfo("压力着色器日志: %s", log.c_str());
            S.maxSteps = v.terrain;
            S.maxCloud = v.cloud;
            S.degraded = v.terrain != 200;
            note = v.note;
            break;
        }
        logWarn("压力着色器编译失败（循环上限 %d/%d, %.0f ms）: %s", v.terrain, v.cloud, compileMs, log.c_str());
        if (firstLog.empty()) firstLog = log;
        S.prog = 0;
    }
    if (!built) {
        for (auto& c : firstLog)
            if (c == '\n') c = ' ';
        logError("压力着色器编译失败（已尝试 %zu 种循环上限）: %.400s", sizeof(variants) / sizeof(variants[0]), firstLog.c_str());
        return false;
    }
    S.uRes = glGetUniformLocation(S.prog, "uRes");
    S.uTime = glGetUniformLocation(S.prog, "uTime");
    S.uSteps = glGetUniformLocation(S.prog, "uSteps");
    S.uCloudSteps = glGetUniformLocation(S.prog, "uCloudSteps");
    S.uMax = glGetUniformLocation(S.prog, "uMax");
    S.uHS = glGetUniformLocation(S.prog, "uHS");
    S.uCMax = glGetUniformLocation(S.prog, "uCMax");
    S.uCl = glGetUniformLocation(S.prog, "uCl");
    if (!S.hsTex || !S.clTex) {
        logError("压力测试纹理缺失 (hs=%u cl=%u): ES2 设备缺少浮点纹理扩展", S.hsTex, S.clTex);
        return false;
    }
    if (es3) S.fidelity = "ES3 texelFetch (与原版同构)";
    else S.fidelity = (lodExt ? "ES2 texture2DLodEXT (近似) | " : "ES2 texture2D (低近似) | ") + S.fidelity;
    S.fidelity += strprintf("%s; 编译 %.0f ms", note.c_str(), compileMs);
    S.ok = true;
    logInfo("压力着色器就绪: %s", S.fidelity.c_str());
    return true;
}

void bindStress(int w, int h, int steps, int cloudSteps, double time) {
    glUseProgram(S.prog);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, S.maxTex);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, S.hsTex);
    glActiveTexture(GL_TEXTURE2);
    glBindTexture(GL_TEXTURE_2D, S.cmaxTex);
    glActiveTexture(GL_TEXTURE3);
    glBindTexture(GL_TEXTURE_2D, S.clTex ? S.clTex : S.hsTex);
    glUniform1i(S.uMax, 0);
    glUniform1i(S.uHS, 1);
    glUniform1i(S.uCMax, 2);
    glUniform1i(S.uCl, 3);
    glUniform2f(S.uRes, static_cast<float>(w), static_cast<float>(h));
    glUniform1f(S.uTime, static_cast<float>(time));
    glUniform1i(S.uSteps, steps);
    glUniform1i(S.uCloudSteps, cloudSteps);
    glu::bindQuadAttribs();
}

void drawStressFrame(int w, int h, int steps, int cloudSteps, double time) {
    const SceneTarget& sc = g.scene;
    glBindFramebuffer(GL_FRAMEBUFFER, sc.fbo);
    glViewport(0, 0, w, h);
    if (glu::es3()) {
        const GLenum bufs[] = {GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1};
        glDrawBuffers(2, bufs);
    }
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LESS);
    glDepthMask(GL_TRUE);
    glDisable(GL_BLEND);
    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    glClearDepthf(1.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    bindStress(w, h, steps, cloudSteps, time);
    glDrawArrays(GL_TRIANGLES, 0, 6);
}

}  // namespace

void runFrameTimingTest(App& app) {
    Report& r = app.report;
    // 生成测试数据 + 编译压力着色器在慢设备上可能要好几秒：先说明正在做什么
    if (app.hasDisplay) {
        app.ui.clear(Ui::bg());
        app.ui.text(8, 4, "PERF TEST", Ui::accent());
        app.ui.text(8, 40, "building stress shader", Ui::fg());
        app.ui.text(8, 56, "(may take a few seconds)", Ui::dim());
        app.show();
    }
    if (!app.wait(0.8, false)) return;
    if (app.checkpoint) app.checkpoint();  // 编译可能卡死：先把已有结果落盘
    setHangAlarm(180, "stress shader compile");
    bool ready = initStress();
    cancelHangAlarm();
    if (!ready) {
        std::string why = "编译失败";
        r.add("perf", "stress_shader", "压力着色器", Status::Fail, why + "（见 probe.log 的编译日志）；帧时间无法测量", false);
        r.add("perf", "perf_recommendation", "可维持 30 FPS 的最高档位", Status::Fail, "压力着色器无法编译，未测帧时间");
        return;
    }
    r.add("perf", "stress_shader", "压力着色器", S.degraded ? Status::Warn : Status::Pass, S.fidelity, false);
    if (S.degraded)
        r.info("perf", "帧时间基线", "循环上限降级的影响", strprintf("超过上限的档位按上限 %d/%d 步执行，测得的是降级着色器的帧时间（偏低）", S.maxSteps, S.maxCloud));
    thermalSnapshot(r, "(性能测试前)");
    struct Cfg {
        int w, h, steps, cloud;
        bool vsync;
        const char* label;
        const char* check;
    };
    static const Cfg cfgs[] = {
        {512, 384, 200, 140, false, "LEVEL0 512x384", "perf_512x384"},
        {341, 256, 200, 140, false, "LEVEL1 341x256", "perf_341x256"},
        {320, 240, 200, 140, false, "PLAN High 320x240", "perf_320x240"},
        {256, 192, 200, 140, false, "PLAN Low 256x192", "perf_256x192"},
        {320, 240, 0, 0, false, "baseline 320x240 (no raymarch)", "perf_baseline_320x240"},
        {320, 240, 200, 140, true, "PLAN High 320x240 + vsync", "perf_320x240_vsync"},
        {256, 192, 200, 140, true, "PLAN Low 256x192 + vsync", "perf_256x192_vsync"},
    };
    // ---- 帧预算与采样规则 ------------------------------------------------------------------------
    // 压力着色器只包含地形 + 云层遍历（加深度输出、双颜色附件、抖动）。完整游戏还有材质 / 水面 / 阴影、飞机与特效、
    // HUD 与合成、飞行模拟。所以"地形 + 云层的 p95"必须落在场景预算之内，完整游戏才有可能守住 30 FPS。
    // 预算分配是评审给出的初始建议，需要在实机上校准。
    const double kFrameMs = 33.4;  // 30 FPS 的一帧
    double sceneBudgetMs = 20.0;
    if (const char* b = getenv("DUSK_PROBE_SCENE_BUDGET_MS"); b && atof(b) > 0) sceneBudgetMs = atof(b);
    const int kMaxFrames = 150, kMinFrames = 10;  // 少于 kMinFrames 帧算采样不足：p95 不可信，也不能参与推荐
    const double kMaxSeconds = 4.0, kWarmupSeconds = 2.0;
    r.info("perf", "帧时间基线", "帧预算假设",
           strprintf("30 FPS = %.1f ms；其中地形 + 云层 ≤ %.1f ms，其余约 %.1f ms 留给飞机 / 实体 / 特效、水面与阴影、HUD 与合成、飞行模拟。"
                     "这是评审建议的初始分配，需实机校准（DUSK_PROBE_SCENE_BUDGET_MS 可调）",
                     kFrameMs, sceneBudgetMs, kFrameMs - sceneBudgetMs));
    r.info("perf", "帧时间基线", "压力着色器覆盖范围", "地形与云层遍历、gl_FragDepth、双颜色附件、Bayer 抖动；不含材质 / 水面 / 阴影 / 实体 / 特效 / HUD");
    // 开发自检用：给每帧注入耗时，模拟更慢的 GPU
    double delayMs = 0, delayPerMpx = 0;
    if (const char* d = getenv("DUSK_PROBE_PERF_DELAY_MS")) delayMs = std::max(0.0, atof(d));
    if (const char* d = getenv("DUSK_PROBE_PERF_DELAY_MS_PER_MPIXEL")) delayPerMpx = std::max(0.0, atof(d));
    if (delayMs > 0 || delayPerMpx > 0) logWarn("selftest: injecting %.1f ms + %.1f ms/megapixel into every perf frame", delayMs, delayPerMpx);

    std::string recommendation, stressOnly;
    for (const Cfg& c : cfgs) {
        if (!graphicsEnsureSceneTarget(c.w, c.h)) {
            r.add("perf", c.check, c.label, Status::Fail, "场景目标创建失败");
            continue;
        }
        int si = SDL_GL_SetSwapInterval(c.vsync ? 1 : 0);
        if (si != 0) logWarn("SDL_GL_SetSwapInterval(%d) failed: %s", c.vsync ? 1 : 0, SDL_GetError());
        // 驱动只编译得了低循环上限时：超过上限的档位按上限执行
        const int steps = c.steps > S.maxSteps ? S.maxSteps : c.steps, cloud = c.cloud > S.maxCloud ? S.maxCloud : c.cloud;
        const double injectMs = delayMs + delayPerMpx * (c.w * c.h) / 1e6;
        // 一帧的完整开销：压力绘制 + 合成 + 交换（+ 自检注入的耗时）
        auto frameCost = [&](double t0) {
            drawStressFrame(c.w, c.h, steps, cloud, t0);
            graphicsRenderFrame(app.ui);
            graphicsSwap();
            sleepMs(injectMs);
            return (nowSeconds() - t0) * 1000.0;
        };
        std::vector<double> frames;
        frames.reserve(kMaxFrames);
        double liveMs = 0;
        // 预热：最多 8 帧且最多 2 秒，不计入采样窗口。否则极慢的档位会把窗口耗尽，一帧都采不到，
        // 而 p95 的默认值 0 会被误当成"很快"
        double tWarm = nowSeconds();
        for (int i = 0; i < 8 && app.frame() && (i == 0 || nowSeconds() - tWarm < kWarmupSeconds); i++) frameCost(nowSeconds());
        if (app.aborted) break;
        double tStart = nowSeconds();
        while (app.frame() && static_cast<int>(frames.size()) < kMaxFrames && nowSeconds() - tStart < kMaxSeconds) {
            if (app.hasDisplay) {
                Ui& ui = app.ui;
                ui.clear(Ui::bg());
                ui.text(8, 4, "FRAME TIMING", Ui::accent());
                ui.text(8, 20, c.label, Ui::fg());
                ui.textf(8, 36, Ui::dim(), "vsync %s  swapInterval=%d", c.vsync ? "on" : "off", SDL_GL_GetSwapInterval());
                FrameStats s = computeStats(frames);
                if (s.frames > 0) {
                    ui.textf(8, 56, Ui::ok(), "%.1f fps", s.fps);
                    ui.textf(8, 72, Ui::fg(), "avg %.1f ms  med %.1f  p95 %.1f", s.avg, s.median, s.p95);
                    ui.textf(8, 88, Ui::fg(), "max %.1f ms  >33ms %d", s.maxV, s.over33);
                }
                ui.textf(8, 104, Ui::dim(), "live %.1f ms   frame %d", liveMs, static_cast<int>(frames.size()));
                // 最近 120 帧的帧时间柱状图：30 ms = 60 px
                int base = 232;
                for (size_t i = 0; i < frames.size(); i++) {
                    int hh = std::min(80, static_cast<int>(frames[i] * 2.0));
                    int x = static_cast<int>(i) * 320 / kMaxFrames;
                    ui.vline(x, base - hh, hh, frames[i] > 33.4 ? Ui::fail() : Ui::ok());
                }
                ui.hline(0, base, 320, Ui::dim());
            }
            double t0 = nowSeconds();
            liveMs = frameCost(t0);
            frames.push_back(liveMs);
        }
        if (app.aborted) break;
        FrameStats st = computeStats(frames);
        // 纯 GPU 时间（glFinish 计时，不含交换与注入的耗时）：最多 12 帧，最多 3 秒
        double gpuSum = 0;
        int gpuN = 0;
        double tGpu = nowSeconds();
        for (int i = 0; i < 12 && (gpuN < 2 || nowSeconds() - tGpu < 3.0); i++) {
            double t0 = nowSeconds();
            drawStressFrame(c.w, c.h, steps, cloud, i * 0.016);
            glFinish();
            gpuSum += (nowSeconds() - t0) * 1000.0;
            gpuN++;
        }
        double gpuMs = gpuN ? gpuSum / gpuN : 0;
        const bool enough = st.frames >= kMinFrames;
        std::string sampleNote = st.frames == 0 ? "; 采样窗口内没有完成任何一帧" : (!enough ? strprintf("; 采样不足（少于 %d 帧）", kMinFrames) : "");
        std::string detail = strprintf("%s%s; GPU(glFinish) %.1f ms", statsString(st).c_str(), sampleNote.c_str(), gpuMs);
        Status status;
        if (st.frames == 0) status = Status::Fail;  // 一帧都没采到：无法测量
        else if (!enough) status = Status::Warn;    // 采到了但太少：p95 不可信
        else status = st.p95 <= kFrameMs ? Status::Pass : Status::Warn;
        detail += strprintf("; 场景预算 %.0f ms：%s", sceneBudgetMs, !enough ? "采样不足" : (st.p95 <= sceneBudgetMs ? "内" : "超"));
        if (c.vsync) {
            status = st.frames > 0 ? Status::Info : Status::Fail;
            // 垂直同步是否生效：平均帧时间应接近 16.7 / 33.3 的整数倍
            double ratio = st.avg / 16.667;
            bool paced = st.frames > 0 && std::abs(ratio - std::round(ratio)) < 0.15;
            detail += strprintf("; vsync %s", paced ? "engaged" : "NOT engaged");
        }
        r.info("perf", "帧时间基线", c.label, detail);
        r.add("perf", c.check, c.label, status, detail);
        logInfo("[perf] %-22s frames=%3d avg=%6.1f p95=%6.1f  budget %.0f ms: %s", c.label, st.frames, st.avg, st.p95, sceneBudgetMs,
                !enough ? "insufficient samples" : (st.p95 <= sceneBudgetMs ? "within" : "over"));
        // 推荐规则：只看关闭垂直同步、带光线步进、且着色器按原步数执行的档位，并且采样必须充分。
        // 档位按分辨率从高到低排列：第一个 p95 落在场景预算内的 = 完整游戏有望守住 30 FPS 的最高档；
        // 第一个 p95 不超过一帧的 = 压力着色器自身的上限（仅供降级参考）
        const bool fullShader = c.steps <= S.maxSteps && c.cloud <= S.maxCloud;
        if (!c.vsync && c.steps > 0 && fullShader && enough) {
            if (st.p95 <= kFrameMs && stressOnly.empty()) stressOnly = c.label;
            if (st.p95 <= sceneBudgetMs && recommendation.empty()) recommendation = c.label;
        }
    }
    SDL_GL_SetSwapInterval(0);
    thermalSnapshot(r, "(性能测试后)");
    std::string recDetail;
    Status recStatus = Status::Warn;
    if (!recommendation.empty()) {
        recStatus = S.degraded ? Status::Warn : Status::Pass;
        recDetail = recommendation + strprintf("（地形 + 云层 p95 ≤ 场景预算 %.0f ms）", sceneBudgetMs);
        if (S.degraded) recDetail += strprintf("；注意：压力着色器的循环上限已降为 %d/%d，结果偏乐观", S.maxSteps, S.maxCloud);
    } else if (!stressOnly.empty()) {
        recDetail = strprintf("没有档位落在场景预算 %.0f ms 内。只看压力着色器自身（p95 ≤ %.1f ms）可行的最高档位是 %s，"
                              "但完整游戏会超出 30 FPS 的帧预算，需要简化着色器或进一步降低内部分辨率",
                              sceneBudgetMs, kFrameMs, stressOnly.c_str());
    } else if (app.aborted) {
        recDetail = "被中止，没有测完";
    } else {
        recDetail = strprintf("所有档位的压力着色器都没有稳定达到 30 FPS（p95 > %.1f ms 或采样不足）", kFrameMs);
    }
    r.add("perf", "perf_recommendation", "可维持 30 FPS 的最高档位（地形 + 云层 ≤ 场景预算）", recStatus, recDetail);
    graphicsSetClearColor(0.08f, 0.07f, 0.11f);
}

// ================================================================ 上下文重建稳定性
// 移植方案 3.3 的通过条件之一是 "SDL2/EGL 稳定创建上下文"。把窗口与上下文彻底销毁再重建 cycles 次：
// 暴露驱动在释放 / 重新获取显示资源上的问题（从前端启动、分辨率切换、上下文丢失恢复都走这条路）。
int runContextStabilityTest(App& app, int requestedEsMajor, int cycles) {
    Report& r = app.report;
    std::string detail;
    double totalMs = 0;
    int okCount = 0;
    GraphicsInitResult last;
    for (int i = 1; i <= cycles && !app.aborted; i++) {
        if (app.hasDisplay) {
            app.ui.clear(Ui::bg());
            app.ui.text(8, 4, "CONTEXT STABILITY", Ui::accent());
            app.ui.textf(8, 40, Ui::fg(), "recreate %d/%d ...", i, cycles);
            app.show();
        }
        if (app.checkpoint) app.checkpoint();
        setHangAlarm(30, "context recreate");
        double t0 = nowSeconds();
        last = graphicsInit(requestedEsMajor, r, false);
        cancelHangAlarm();
        double ms = (nowSeconds() - t0) * 1000.0;
        // 重建后必须仍是有窗口的上下文：回退成无头上下文算失败（说明窗口 / 显示资源没有正确释放）
        app.hasDisplay = last.ok && last.window;
        if (app.hasDisplay) {
            okCount++;
            totalMs += ms;
            detail += strprintf("%d) %dx%d ES%d.%d %.0f ms; ", i, last.winW, last.winH, last.esMajor, last.esMinor, ms);
            // 用新上下文画一帧，确认它确实可用
            graphicsSetClearColor(0.08f, 0.07f, 0.11f);
            graphicsRenderFrame(app.ui);
            graphicsSwap();
            app.wait(0.4, false);
        } else {
            detail += strprintf("%d) 失败：%s; ", i, last.error.empty() ? "没有窗口（详见日志）" : last.error.c_str());
            break;
        }
    }
    std::string title = strprintf("上下文销毁后重建 %d 次", cycles);
    if (app.aborted) return okCount;
    r.add("egl", "context_stability", title, okCount == cycles ? Status::Pass : Status::Fail,
          (okCount == cycles ? strprintf("%d/%d 次成功，平均 %.0f ms：", okCount, cycles, totalMs / (okCount ? okCount : 1)) : "") + detail);
    return okCount;
}

}  // namespace probe
