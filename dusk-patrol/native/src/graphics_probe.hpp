// DUSK PATROL — Phase 0 实机探针：图形环境与显示 / 性能测试
#pragma once

#include <cstdint>

#include <string>
#include <utility>
#include <vector>

#include "probe_common.hpp"

namespace probe {

struct GraphicsInitResult {
    bool ok = false;
    bool window = false;  // 有真实窗口（可交换缓冲）；否则为无头 pbuffer 上下文
    int esMajor = 0;
    int esMinor = 0;
    int winW = 0;
    int winH = 0;
    std::string error;
};

// 建立图形环境。requestedEsMajor 为 3 或 2。失败时 error 说明原因。
// 前置条件：SDL_INIT_VIDEO 已初始化。recordChecks=false 时不往报告里写 window_context / headless_context
// （上下文重建稳定性测试反复调用它，避免产生重复的检查项）
GraphicsInitResult graphicsInit(int requestedEsMajor, Report& report, bool recordChecks = true);
void graphicsShutdown();

// 实际提供 EGL / GLES / GBM 的库文件（按入口点地址查 /proc/self/maps）
std::vector<std::pair<std::string, std::string>> graphicsLoadedLibraries();

bool graphicsHasWindow();
bool graphicsIsHeadless();
int graphicsEsMajor();
int graphicsEsMinor();
int graphicsWindowWidth();
int graphicsWindowHeight();

// ---- 输出通路 -------------------------------------------------------------
// 场景来源二选一：纯色，或一张 CPU 图像（RGBA8，行 0 为顶部）。copy=true 时内部保存一份。
void graphicsSetClearColor(float r, float g, float b);
void graphicsSetImage(const uint8_t* rgba, int w, int h, bool copy);
void graphicsRenderFrame(const Ui& ui);  // 场景整数倍最近邻放大 + UI 叠加，绘制到窗口（不交换）
void graphicsSwap();                     // 交换缓冲

// 当前"场景目标"：内部渲染分辨率的 FBO（RGBA8 + R8 双颜色附件 + 深度），功能测试与压力渲染都画进这里。
// 重建失败（例如尺寸超出限制）返回 false。
struct SceneTarget {
    int w = 0, h = 0;
    unsigned fbo = 0, color = 0, mask = 0, depth = 0;
};
bool graphicsEnsureSceneTarget(int w, int h);
const SceneTarget& graphicsSceneTarget();

// ---- 测试 -----------------------------------------------------------------
void runGlCapabilityQuery(App& app);   // EGL / GLES 字符串、限制、精度、扩展能力表
void runGlFeatureTests(App& app);      // GLES 功能测试（gl_tests.cpp）
void runDisplayUpscaleTest(App& app);  // 320x240@3x / 256x192@4x 读回验证
void runFrameTimingTest(App& app);     // 帧时间基线（合成光线步进压力着色器）
int runContextStabilityTest(App& app, int requestedEsMajor, int cycles);  // 销毁窗口与上下文后重建 N 次；返回成功次数

}  // namespace probe
