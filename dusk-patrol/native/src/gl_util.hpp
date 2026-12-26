// DUSK PATROL — Phase 0 实机探针：GLES 测试用小工具（程序构建 / 读回 / 纯色 quad / FBO）
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "gl_dyn.hpp"
#include "graphics_probe.hpp"
#include "probe_common.hpp"

namespace probe {
namespace glu {

// 坐标约定：画 FBO 时用"行 0 = 顶部"的像素坐标（quad 顶点着色器负责换算），FBO 纹理与 CPU 图像一致；
// 只有窗口默认帧缓冲是 GL 的"行 0 = 底部"，输出到窗口时由 blit 翻转。

inline bool es3() { return graphicsEsMajor() >= 3; }

const char* errorName(GLenum e);
std::string fboStatusName(GLenum s);
std::string drainErrors();                 // 收集并清除所有待处理 GL 错误；返回文本（空 = 无错误）
bool check(const char* where);             // 有错误则写日志并返回 false

// ---- 程序 -----------------------------------------------------------------
bool buildProgram(const char* vsSrc, const char* fsSrc, unsigned& prog, std::string& log);
inline int uniform(unsigned prog, const char* name) { return gl::glGetUniformLocation(prog, name); }

// ---- 像素坐标纯色 quad（程序内建：uRes / uRect / uColor）-------------------
void useQuadProgram(int targetW, int targetH);
void drawQuadRect(float x, float y, float w, float h, float r, float g, float b, float a);
void bindQuadAttribs();  // 绑定 quad 缓冲到 location 0（兼容 ES2 / ES3）
void resetCachedObjects();  // 上下文被销毁后调用：丢弃 quad 程序 / 缓冲 / VAO 的名字，之后惰性重建

// ---- 纹理 / FBO -------------------------------------------------------------
unsigned makeTexture2D(int w, int h, GLenum internalformat, GLenum format, GLenum type, const void* data, GLenum minFilter,
                       GLenum magFilter, GLenum wrap);
void destroyTexture(unsigned& tex);

struct Fbo {
    unsigned fbo = 0, tex = 0, rb = 0;
    int w = 0, h = 0;
    GLenum status = 0;
};
// 纹理颜色附件 + 深度渲染缓冲（depthFormat 为 0 表示不附加深度）。失败时 status 保存 glCheckFramebufferStatus 的结果
bool makeTexFbo(Fbo& f, int w, int h, GLenum internalformat, GLenum format, GLenum type, GLenum depthFormat);
// 纯渲染缓冲附件（用于深度格式测试）
bool makeRbFbo(Fbo& f, int w, int h, GLenum internalformat, GLenum depthFormat);
void destroyFbo(Fbo& f);
void bindFbo(const Fbo& f);  // bind + viewport + 默认单附件

// ---- 读回 -------------------------------------------------------------------
// 坐标约定：本探针画 FBO 时用"行 0 = 顶部"的像素坐标（见 quad 顶点着色器），FBO 纹理与 CPU 图像一致；
// 只有窗口默认帧缓冲是 GL 的"行 0 = 底部"，readWindowPixels 负责换算。
// 读取当前 FBO 的 RGBA8 像素（左上原点）
std::vector<uint8_t> readPixels(int x, int yTop, int w, int h, int fbHeight);
// 读取窗口默认帧缓冲（左上原点）；winH 为窗口像素高度
std::vector<uint8_t> readWindowPixels(int x, int yTop, int w, int h, int winH);
// 最近一次读回实际使用的 GL_IMPLEMENTATION_COLOR_READ_FORMAT / TYPE（"0x1908/0x1401" = RGBA/UNSIGNED_BYTE）
std::string readFormatText();
bool pixelNear(const std::vector<uint8_t>& rgba, int w, int x, int y, int r, int g, int b, int tol, int a = -1);
std::string hexPixel(const std::vector<uint8_t>& rgba, int w, int x, int y);

}  // namespace glu
}  // namespace probe
