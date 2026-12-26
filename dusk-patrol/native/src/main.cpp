// DUSK PATROL — Phase 0 实机探针：入口与流程编排
//
// 退出码：0 = 完整完成（含测试失败项，详见报告）；1 = SDL 无法初始化；2 = 完成但只能用无头上下文（无显示）；
//        3 = 被用户中止 / 看门狗超时；4 = 参数错误
#include <SDL2/SDL.h>

#include <algorithm>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

extern "C" {
#include <unistd.h>
}

#include "audio_probe.hpp"
#include "graphics_probe.hpp"
#include "input_probe.hpp"
#include "platform_probe.hpp"
#include "probe_common.hpp"
#include "selftest_pad.hpp"

using namespace probe;

namespace {

struct Options {
    bool autoMode = false;
    int es = 3;
    bool noHeadless = false;
    bool skipInput = false, skipAudio = false, skipPerf = false, skipGl = false, skipDisplay = false;
    bool scripted = false;  // --script：本地自检，用脚本化虚拟手柄驱动交互式输入流程
    std::string outDir;
    double watchdog = 900;
};

void usage(const char* argv0) {
    printf("DUSK PATROL Phase 0 device probe v%s\n", kProbeVersion);
    printf("用法: %s [选项]\n", argv0);
    printf("  --auto            不等待用户按键：跳过映射向导，各阶段自动继续\n");
    printf("  --script          (开发自检) 用 SDL 虚拟手柄按脚本驱动交互式输入流程，需要 SDL 2.0.14+\n");
    printf("  --es 2|3          请求的 OpenGL ES 主版本（默认 3；ES3 失败时自动以 ES2 重新执行）\n");
    printf("  --no-headless     窗口创建失败时不回退到无头 EGL 上下文\n");
    printf("  --out DIR         输出目录（默认 <可执行文件>/../../output，其次 ./output、/tmp）\n");
    printf("  --skip LIST       跳过阶段，逗号分隔：input,audio,perf,gl,display\n");
    printf("  --watchdog SEC    最长运行秒数（默认 900，0 = 不限）\n");
    printf("  --help            本帮助\n");
    printf("环境变量: DUSK_PROBE_ES=2|3（同 --es）、DUSK_PROBE_OUT=DIR（同 --out）\n");
}

Options parseArgs(int argc, char** argv) {
    Options o;
    for (int i = 1; i < argc; i++) {
        std::string a = argv[i];
        if (a == "--auto") o.autoMode = true;
        else if (a == "--script") o.scripted = true;
        else if (a == "--no-headless") o.noHeadless = true;
        else if (a == "--es" && i + 1 < argc) o.es = atoi(argv[++i]);
        else if (a == "--out" && i + 1 < argc) o.outDir = argv[++i];
        else if (a == "--watchdog" && i + 1 < argc) o.watchdog = atof(argv[++i]);
        else if (a == "--skip" && i + 1 < argc) {
            for (const auto& s : splitString(argv[++i], ',')) {
                if (s == "input") o.skipInput = true;
                else if (s == "audio") o.skipAudio = true;
                else if (s == "perf") o.skipPerf = true;
                else if (s == "gl") o.skipGl = true;
                else if (s == "display") o.skipDisplay = true;
            }
        } else if (a == "--help" || a == "-h") {
            usage(argv[0]);
            exit(0);
        }
    }
    if (const char* e = getenv("DUSK_PROBE_ES")) o.es = atoi(e);
    if (const char* e = getenv("DUSK_PROBE_OUT")) o.outDir = e;
    if (o.es != 2 && o.es != 3) o.es = 3;
    return o;
}

// ---------------------------------------------------------------- App 实现
double g_holdStart = -1;

bool pumpEvents(App& app) {
    SDL_Event e;
    while (SDL_PollEvent(&e)) {
        if (e.type == SDL_QUIT) {
            app.abort("SDL_QUIT");
            return false;
        }
        if (e.type == SDL_KEYDOWN && e.key.keysym.sym == SDLK_ESCAPE) {
            app.abort("ESC");
            return false;
        }
        inputState().handleEvent(e, nowSeconds());
    }
    return true;
}

void statusScreen(App& app, const char* title, const std::vector<std::string>& lines) {
    if (!app.hasDisplay) return;
    app.ui.clear(Ui::bg());
    app.ui.text(8, 4, title, Ui::accent());
    app.ui.hline(0, 14, 320, Ui::dim());
    int row = 2;
    for (const auto& l : lines) {
        std::string t = l;
        Color c = Ui::fg();
        if (t.rfind("PASS ", 0) == 0) c = Ui::ok();
        else if (t.rfind("FAIL ", 0) == 0) c = Ui::fail();
        else if (t.rfind("WARN ", 0) == 0) c = Ui::warn();
        else if (t.rfind("SKIP ", 0) == 0) c = Ui::skip();
        else if (t.rfind("  ", 0) == 0) c = Ui::dim();
        app.ui.text(8, row * 8, t.substr(0, 39), c);
        row++;
    }
    app.show();
}

}  // namespace

namespace probe {

void App::abort(const std::string& reason) {
    if (!aborted) {
        aborted = true;
        abortReason = reason;
        logWarn("ABORT: %s", reason.c_str());
    }
}

void App::show() {
    if (present) present();
}

bool App::frame() {
    if (aborted) return false;
    if (scriptedPadActive()) scriptedPadTick();
    if (pump && !pump()) return false;
    if (aborted) return false;
    double now = nowSeconds();
    if (watchdogSeconds > 0 && now - tStart > watchdogSeconds) {
        abort("看门狗超时 (" + strprintf("%.0f s", watchdogSeconds) + ")");
        return false;
    }
    InputState& in = inputState();
    if (holdAbortEnabled && holdToAbortSeconds > 0) {
        if (in.anyButtonHeld()) {
            if (g_holdStart < 0) g_holdStart = now;
            if (now - g_holdStart >= holdToAbortSeconds) {
                abort(strprintf("长按按键 %.0f 秒（用户中止）", holdToAbortSeconds));
                return false;
            }
        } else {
            g_holdStart = -1;
        }
    }
    return true;
}

bool App::wait(double seconds, bool allowSkip, const std::function<void()>& onDraw) {
    double t0 = nowSeconds();
    int startCount = inputState().pressCount;
    while (frame()) {
        if (onDraw) onDraw();
        show();
        double now = nowSeconds();
        if (now - t0 >= seconds) return true;
        if (interactive() && allowSkip && inputState().pressCount > startCount) {
            waitRelease(1.5);
            return true;
        }
        SDL_Delay(hasDisplay ? 4 : 10);
    }
    return false;
}

bool App::waitRelease(double timeoutSeconds) {
    double t0 = nowSeconds();
    while (frame()) {
        if (!inputState().anyButtonHeld()) return true;
        if (nowSeconds() - t0 > timeoutSeconds) return true;
        SDL_Delay(5);
    }
    return false;
}

}  // namespace probe

namespace {

// ---------------------------------------------------------------- 报告
std::string mdEscape(std::string s) {
    std::string out;
    for (char ch : s) {
        if (ch == '|') out += "\\|";
        else if (ch == '\n') out += "<br>";
        else if (static_cast<unsigned char>(ch) == '\r') continue;
        else out += ch;
    }
    return out;
}

const char* mdStatus(Status s, bool required) {
    switch (s) {
        case Status::Pass: return "**PASS**";
        case Status::Fail: return required ? "**FAIL ★**" : "FAIL";
        case Status::Skip: return required ? "SKIP ★" : "SKIP";
        case Status::Warn: return required ? "WARN ★" : "WARN";
        default: return "INFO";
    }
}

std::vector<std::string> uniqueGroups(const Report& r) {
    std::vector<std::string> g;
    for (const auto& c : r.checks) {
        if (std::find(g.begin(), g.end(), c.group) == g.end()) g.push_back(c.group);
    }
    return g;
}

std::string groupTitle(const std::string& g) {
    static const std::pair<const char*, const char*> titles[] = {
        {"run", "运行完整性"}, {"platform", "平台检查项"}, {"portmaster", "PortMaster 生命周期"}, {"display", "显示 / 放大"}, {"egl", "EGL / 上下文"},
        {"gles", "GLES 能力与功能测试"}, {"perf", "帧时间基线"}, {"input", "输入"}, {"audio", "音频"}, {"haptic", "震动"}};
    for (const auto& t : titles) {
        if (g == t.first) return t.second;
    }
    return g;
}

std::string renderMarkdown(const App& app, const Options& opt, int exitCode, bool checkpoint = false) {
    const Report& r = app.report;
    std::string md;
    md += "# DUSK PATROL — TrimUI Brick Pro 设备能力报告（Phase 0）\n\n";
    // 运行参数如实写出 --auto / --script：整理大量报告时，一眼分得清开发机脚本化自检与实机交互运行
    std::string modeText = opt.scripted ? "--script" : "";
    if (opt.autoMode) modeText += (modeText.empty() ? "" : " ") + std::string("--auto");
    if (modeText.empty()) modeText = "interactive";
    if (opt.scripted) modeText += "（开发机脚本化自检：SDL 虚拟手柄）";
    md += strprintf("> 由 `dusk-patrol-probe` v%s 于 **%s** 在设备上自动生成。探针参数：`%s`，请求 GLES%d，退出码 %d。\n",
                    kProbeVersion, utcDateTime().c_str(), modeText.c_str(), opt.es, exitCode);
    if (opt.scripted)
        md += "> **开发机脚本化自检**：本次运行用 `--script` 的 SDL 虚拟手柄代替真实输入，不是实机验收运行，不能作为 Phase 0 验收依据。\n\n";
    if (checkpoint)
        md += "> **这是探测中途的检查点，流程尚未完成。** 最终仍看到这一行，说明探针在其后的阶段（压力着色器编译 / 上下文重建）里没有返回，"
              "被看门狗结束；原因见 `probe.log` 末尾的 `[WATCHDOG]` 行。\n\n";
    md += "> 把本文件复制回仓库 `docs/device-capability-report.md` 的「设备实测数据」一节，再填写其中的「移植决策记录」。\n\n";

    // ---- 0. 结论摘要
    // 门槛项（required）只有 PASS 才算通过：SKIP / WARN 同样算未通过，否则缺扩展的设备会被误判为"路线可行"
    int reqFail = 0, reqPass = 0, reqSkip = 0, reqWarn = 0, optFail = 0;
    for (const auto& c : r.checks) {
        if (c.required) {
            if (c.status == Status::Pass) reqPass++;
            else if (c.status == Status::Fail) reqFail++;
            else if (c.status == Status::Skip) reqSkip++;
            else if (c.status == Status::Warn) reqWarn++;
        } else if (c.status == Status::Fail) {
            optFail++;
        }
    }
    const int reqNotPass = reqFail + reqSkip + reqWarn;
    const Check* window = r.find("window_context");
    const Check* headless = r.find("headless_context");
    const Check* up240 = r.find("upscale_320x240");
    const Check* up192 = r.find("upscale_256x192");
    const Check* perf = r.find("perf_recommendation");
    const Check* sticks = r.find("two_analog_sticks");
    const Check* mapGen = r.find("mapping_generated");
    const Check* audioOpen = r.find("audio_device_open");
    const Check* audioPlay = r.find("audio_playback");
    const Check* haptic = r.find("haptic_any");
    const Check* interp = r.find("elf_interp");
    const Check* outDir = r.find("outdir_writable");
    const Check* pm = r.find("pm_dir");
    const Check* stability = r.find("context_stability");
    const Check* completeness = r.find("run_completeness");
    int esMajor = graphicsEsMajor(), esMinor = graphicsEsMinor();
    auto stageText = [&](const char* name) {
        for (const auto& s : r.stages)
            if (s.first == name) return s.second;
        return std::string("未执行");
    };
    // 渲染路线的判定前提：能力查询与功能测试都完整执行过。没测的阶段不会产生门槛项，
    // 不能因为"未通过数为 0"就判定可行（例如 --skip gl 时门槛项只有能力查询的那一部分）
    const bool glComplete = r.stageDone("GLES 能力查询") && r.stageDone("GLES 功能测试");
    std::string glMissing;
    for (const char* n : {"GLES 能力查询", "GLES 功能测试"})
        if (!r.stageDone(n)) glMissing += std::string(glMissing.empty() ? "" : "；") + n + "：" + stageText(n);
    md += "## 0. 结论摘要\n\n";
    md += "| 门槛 | 结果 | 说明 |\n|---|---|---|\n";
    auto row = [&](const char* name, const Check* c, const std::string& fallback = "") {
        std::string detail = c ? mdEscape(c->detail) : mdEscape(fallback);
        md += strprintf("| %s | %s | %s |\n", name, c ? mdStatus(c->status, c->required) : "—", detail.c_str());
    };
    row("运行完整性（所有阶段都已执行）", completeness, checkpoint ? "检查点：流程尚未完成，不能作为验收依据" : "未记录");
    row("动态加载器 / ABI", interp);
    row("输出目录可写", outDir);
    row("SDL 窗口 + GLES 上下文", window);
    row("无头 EGL 上下文（回退）", headless, "未触发");
    row("窗口 / 上下文销毁后重建", stability, "未测（没有窗口）");
    std::string esText = esMajor ? "**" + std::to_string(esMajor) + "." + std::to_string(esMinor) + "**" : "—";
    std::string ctxText = mdEscape(graphicsHasWindow() ? "窗口可用" : (graphicsIsHeadless() ? "无头 pbuffer" : "无上下文"));
    md += strprintf("| 实际 GLES 版本 | %s | %s |\n", esText.c_str(), ctxText.c_str());
    std::string reqText = strprintf("通过 %d / 未通过 %d", reqPass, reqNotPass);
    if (reqSkip || reqWarn) reqText += strprintf("（失败 %d，跳过 %d，警告 %d）", reqFail, reqSkip, reqWarn);
    if (!glComplete && reqNotPass == 0) {
        // 功能测试没跑完时门槛项不全：即使已执行的部分全过，也不能在这一行显示 PASS
        md += strprintf("| 浏览器版管线所需能力（带 ★ 的门槛项） | **未测完** | %s；门槛项不全（%s） |\n", reqText.c_str(), glMissing.c_str());
    } else {
        md += strprintf("| 浏览器版管线所需能力（带 ★ 的门槛项） | %s | %s |\n", reqNotPass == 0 ? "**PASS**" : "**FAIL ★**", reqText.c_str());
    }
    row("320x240 整数倍最近邻放大", up240);
    row("256x192 整数倍最近邻放大", up192);
    row("可维持 30 FPS 的最高档位（地形 + 云层 ≤ 场景预算）", perf);
    row("双模拟摇杆", sticks);
    row("SDL 映射（向导生成）", mapGen);
    row("音频设备打开", audioOpen);
    row("程序化音频播放", audioPlay);
    row("震动", haptic);
    row("PortMaster 目录", pm);
    md += "\n**自动判定**：";
    std::string verdict;
    if (checkpoint) verdict += "**【检查点报告，流程尚未完成；以下判定可能随后续阶段变化】** ";
    // 不完整的报告把提示放在最前面：只看第一句的人不会把后面的「路线可行」当成通过结论
    if (completeness && completeness->status != Status::Pass && !checkpoint)
        verdict += "**【测试不完整，以下判定只覆盖已执行的部分，不能作为验收依据】** ";
    if (opt.scripted) verdict += "**【开发机脚本化自检：虚拟手柄代替真实输入】** ";
    if (!window || window->status != Status::Pass) {
        if (headless && headless->status == Status::Pass)
            verdict += "**显示栈不可用** —— SDL 无法创建窗口（详见 display / egl 组的错误信息），已用无头上下文完成 GLES 能力查询。必须先解决固件 / 显示环境（DRM master、X11、Wayland 或 SDL 后端），不进入完整移植。";
        else
            verdict += "**SDL / EGL 上下文创建失败** —— 见 egl 组错误。按方案 3.3 的决策规则：先解决固件与运行环境。";
    } else if (esMajor >= 3 && !glComplete) {
        verdict += "**测试不完整，无法判定渲染路线** —— GLES 能力查询 / 功能测试没有完整执行（" + mdEscape(glMissing) +
                   "），门槛项只覆盖了已执行的部分。请不带 --skip gl 完整运行后再下结论。";
    } else if (esMajor < 3) {
        verdict += strprintf("**GLES2 路线** —— 设备实际只提供 ES %d.%d。不要硬套现有 WebGL2 管线，按方案评估简化渲染后端；缺失能力见「GLES 能力与功能测试」中的 ★ 项。", esMajor, esMinor);
    } else if (reqNotPass > 0) {
        verdict += strprintf("**GLES3 路线可行但有缺口** —— %d 项门槛测试未通过（失败 %d / 跳过 %d / 警告 %d），需针对性替代实现（见 ★ 项）。", reqNotPass,
                             reqFail, reqSkip, reqWarn);
    } else {
        verdict += "**GLES3 路线可行** —— 浏览器版管线所需的 GLES 能力在功能层面全部可用。这只说明能力具备，不代表性能达标或实机验收通过；是否进入下一阶段由人工按验收门槛决定。";
    }
    if (perf && perf->status == Status::Pass) verdict += " 按完整帧预算可用的最高内部渲染档位：" + perf->detail + "。";
    else if (perf) verdict += " 性能：" + perf->detail + "。";
    if (optFail > 0) verdict += strprintf(" 另有 %d 项非必需测试失败。", optFail);
    if (stability && stability->status == Status::Fail)
        verdict += " **注意：窗口 / 上下文销毁后重建失败**（见 egl 组 `context_stability`）——原生版退出时能否把画面干净地交还前端，需要实机确认。";
    if (completeness && completeness->status != Status::Pass)
        verdict += " **测试不完整**：有阶段没有执行（" + mdEscape(completeness->detail) + "），本报告不能作为 Phase 0 验收依据。";
    if (app.aborted) verdict += " **注意：探针被中止（" + mdEscape(app.abortReason) + "），结果不完整。**";
    md += verdict + "\n\n";
    md += "总计：PASS " + std::to_string(r.count(Status::Pass)) + "，FAIL " + std::to_string(r.count(Status::Fail)) + "，WARN " +
          std::to_string(r.count(Status::Warn)) + "，SKIP " + std::to_string(r.count(Status::Skip)) + "，INFO " + std::to_string(r.count(Status::Info)) +
          "。带 ★ 前缀的检查项（共 " + std::to_string(reqPass + reqNotPass) + " 项）= 浏览器版 WebGL2 管线的硬性依赖，即移植门槛；门槛项只有 PASS 才算通过，**FAIL ★** / **SKIP ★** / **WARN ★** 都算未通过。\n\n";
    if (!r.stages.empty()) {
        md += "**各阶段执行情况**（只有\"已执行\"的阶段才计入上面的结论）\n\n| 阶段 | 状态 |\n|---|---|\n";
        for (const auto& s : r.stages) md += strprintf("| %s | %s |\n", mdEscape(s.first).c_str(), mdEscape(s.second).c_str());
        md += "\n";
    }

    // ---- 信息段落
    int sectionNo = 1;
    for (const auto& s : r.sections) {
        md += strprintf("## %d. %s\n\n", sectionNo++, s.title.c_str());
        md += "| 项目 | 值 |\n|---|---|\n";
        for (const auto& kv : s.rows) md += strprintf("| `%s` | %s |\n", mdEscape(kv.first).c_str(), mdEscape(kv.second).c_str());
        md += "\n";
    }
    // ---- 检查项按组
    for (const auto& g : uniqueGroups(r)) {
        md += strprintf("## %d. %s（`%s`）\n\n", sectionNo++, groupTitle(g).c_str(), g.c_str());
        md += "| 检查项 | 结果 | 说明 |\n|---|---|---|\n";
        for (const auto& c : r.checks) {
            if (c.group != g) continue;
            // 门槛项（浏览器版管线的硬性依赖）一律加 ★ 前缀：通过的也要能一眼认出，评审时才能核对"带 ★ 的项全部 PASS"
            std::string title = (c.required ? "★ " : "") + c.title;
            md += strprintf("| %s (`%s`) | %s | %s |\n", mdEscape(title).c_str(), c.name.c_str(), mdStatus(c.status, c.required),
                            mdEscape(c.detail).c_str());
        }
        md += "\n";
    }
    if (!r.notes.empty()) {
        md += strprintf("## %d. 原始记录\n\n", sectionNo++);
        for (const auto& n : r.notes) {
            std::string t = n;
            // 以 "xxx:\n" 开头的记录：保留标题行，其余放进代码块
            size_t colon = t.find(":\n");
            if (colon != std::string::npos) {
                md += "**" + mdEscape(t.substr(0, colon)) + ":**\n\n```\n" + t.substr(colon + 2) + "```\n\n";
            } else {
                md += "- " + mdEscape(t) + "\n";
            }
        }
        md += "\n";
    }
    md += strprintf("## %d. 移植决策记录（待人工填写）\n\n", sectionNo++);
    md += "| 决策 | 结论 |\n|---|---|\n| GLES 版本与渲染路线 | |\n| 内部渲染分辨率档位 | |\n| 渲染降级策略 | |\n| 交叉编译环境 / 工具链 | |\n| 目标固件 / PortMaster 组合 | |\n| SDL GameController 映射 | （见 `output/gamecontrollerdb.txt`） |\n| 遗留问题 | |\n";
    return md;
}

// ---------------------------------------------------------------- SDL 信息
void reportSdlInfo(App& app, Uint32 flags, bool videoOk) {
    Report& r = app.report;
    SDL_version v;
    SDL_GetVersion(&v);
    r.info("sdl", "SDL", "链接版本 (头文件)", strprintf("%d.%d.%d", SDL_MAJOR_VERSION, SDL_MINOR_VERSION, SDL_PATCHLEVEL));
    r.info("sdl", "SDL", "运行时版本", strprintf("%d.%d.%d (%s)", v.major, v.minor, v.patch, SDL_GetRevision()));
    r.info("sdl", "SDL", "SDL_GetPlatform", SDL_GetPlatform());
    r.info("sdl", "SDL", "初始化标志", strprintf("0x%04X video=%s", flags, videoOk ? "ok" : "FAILED"));
    std::string drivers;
    int n = SDL_GetNumVideoDrivers();
    for (int i = 0; i < n; i++) drivers += std::string(SDL_GetVideoDriver(i)) + " ";
    r.info("sdl", "SDL", "可用视频驱动", trim(drivers));
    r.info("sdl", "SDL", "当前视频驱动", SDL_GetCurrentVideoDriver() ? SDL_GetCurrentVideoDriver() : "(none)");
    std::string adrv;
    n = SDL_GetNumAudioDrivers();
    for (int i = 0; i < n; i++) adrv += std::string(SDL_GetAudioDriver(i)) + " ";
    r.info("sdl", "SDL", "可用音频驱动", trim(adrv));
    r.info("sdl", "SDL", "当前音频驱动", SDL_GetCurrentAudioDriver() ? SDL_GetCurrentAudioDriver() : "(none)");
    r.info("sdl", "SDL", "触摸设备数", strprintf("%d", SDL_GetNumTouchDevices()));
    int secs = 0;
    SDL_PowerState ps = SDL_GetPowerInfo(&secs, nullptr);
    const char* psName = ps == SDL_POWERSTATE_ON_BATTERY ? "battery" : ps == SDL_POWERSTATE_CHARGING ? "charging"
                        : ps == SDL_POWERSTATE_CHARGED ? "charged" : ps == SDL_POWERSTATE_NO_BATTERY ? "no battery" : "unknown";
    r.info("sdl", "SDL", "SDL_GetPowerInfo", psName);
    if (videoOk) {
        int nd = SDL_GetNumVideoDisplays();
        r.info("sdl", "SDL", "显示器数", strprintf("%d", nd));
        for (int d = 0; d < std::min(nd, 2); d++) {
            SDL_DisplayMode dm;
            if (SDL_GetDesktopDisplayMode(d, &dm) == 0)
                r.info("sdl", "SDL", strprintf("显示模式 %d (desktop)", d), strprintf("%dx%d @ %d Hz, format 0x%08X", dm.w, dm.h, dm.refresh_rate, dm.format));
            int nm = SDL_GetNumDisplayModes(d);
            std::string modes;
            for (int i = 0; i < std::min(nm, 12); i++) {
                if (SDL_GetDisplayMode(d, i, &dm) == 0) modes += strprintf("%dx%d@%d ", dm.w, dm.h, dm.refresh_rate);
            }
            r.info("sdl", "SDL", strprintf("显示模式列表 %d (%d 个)", d, nm), trim(modes));
        }
    }
}

// ---------------------------------------------------------------- 主流程
int chooseOutDir(const Options& opt, std::string& chosen) {
    std::string exe = exePath();
    std::vector<std::string> candidates;
    if (!opt.outDir.empty()) candidates.push_back(opt.outDir);
    if (!exe.empty()) {
        std::string exeDir = parentDir(exe);
        candidates.push_back(exeDir + "/../../output");   // dusk-patrol/bin/<arch>/probe -> dusk-patrol/output
        candidates.push_back(exeDir + "/output");
        candidates.push_back(exeDir);
    }
    candidates.push_back("output");
    candidates.push_back(".");
    if (const char* home = getenv("HOME")) candidates.push_back(std::string(home) + "/dusk-patrol-probe");
    candidates.push_back("/tmp/dusk-patrol-probe");
    for (const auto& c : candidates) {
        if (!makeDirs(c)) continue;
        if (dirIsWritable(c)) {
            chosen = realPath(c);
            return 0;
        }
    }
    chosen = ".";
    return -1;
}

int runProbe(const Options& opt) {
    App app;
    app.autoMode = opt.autoMode;
    app.tStart = nowSeconds();
    app.watchdogSeconds = opt.watchdog;
    app.pump = [&app]() { return pumpEvents(app); };
    g_holdStart = -1;

    std::string outDir;
    int outErr = chooseOutDir(opt, outDir);
    app.outDir = outDir;
    // 新的运行从空日志开始，日志才与报告对应；只有 ES3 失败后以 ES2 重新执行的那一次（DUSK_PROBE_REEXEC）接着写
    Log::get().open(joinPath(outDir, "probe.log"), getenv("DUSK_PROBE_REEXEC") != nullptr);
    logInfo("==== DUSK PATROL Phase 0 probe v%s (pid %d, uid %d) ====", kProbeVersion, (int)getpid(), (int)geteuid());
    logInfo("output dir: %s%s", outDir.c_str(), outErr ? " (WARNING: no writable dir found, using cwd)" : "");
    char cwd[1024] = {0};
    if (getcwd(cwd, sizeof(cwd))) logInfo("cwd: %s", cwd);

    // 自检卡死看门狗本身：DUSK_PROBE_SELFTEST_ALARM=<秒> 时睡 30 秒，应当被 SIGALRM 看门狗以退出码 3 结束
    if (const char* a = getenv("DUSK_PROBE_SELFTEST_ALARM"); a && atoi(a) > 0) {
        logInfo("selftest: hang alarm in %d s, sleeping 30 s (expect exit code 3 and a [WATCHDOG] line)", atoi(a));
        setHangAlarm(atoi(a), "selftest sleep");
        SDL_Delay(30000);
        cancelHangAlarm();
        logError("selftest: watchdog did NOT fire");
        return 0;
    }

    // ---- 1. 平台（不依赖 SDL）
    runPlatformProbe(app.report, outDir);
    app.report.stage("平台探测", "已执行");

    // ---- 2. SDL
    Uint32 flags = SDL_INIT_EVENTS | SDL_INIT_TIMER | SDL_INIT_JOYSTICK | SDL_INIT_GAMECONTROLLER | SDL_INIT_AUDIO | SDL_INIT_VIDEO;
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
    SDL_SetHint(SDL_HINT_VIDEO_MINIMIZE_ON_FOCUS_LOSS, "0");
    bool videoOk = true;
    if (SDL_Init(flags) != 0) {
        std::string err = SDL_GetError();
        logWarn("SDL_Init(all) failed: %s; retrying without video", err.c_str());
        videoOk = false;
        if (SDL_Init(flags & ~SDL_INIT_VIDEO) != 0) {
            logError("SDL_Init(without video) failed: %s", SDL_GetError());
            app.report.add("sdl", "sdl_init", "SDL 初始化", Status::Fail, SDL_GetError());
            app.report.stage("SDL 初始化", std::string("失败：") + SDL_GetError());
            std::string md = renderMarkdown(app, opt, 1);
            writeFile(joinPath(outDir, "device-capability-report.md"), md);
            return 1;
        }
        app.report.add("sdl", "sdl_init", "SDL 初始化", Status::Warn, "无视频子系统：" + err);
    } else {
        app.report.add("sdl", "sdl_init", "SDL 初始化", Status::Pass, "全部子系统");
    }
    app.report.stage("SDL 初始化", videoOk ? "已执行（全部子系统）" : "已执行（无视频子系统）");
    reportSdlInfo(app, flags, videoOk);
    // 实际加载的库：PortMaster 常带多套 SDL2，LD_LIBRARY_PATH 决定用的是哪一套
    reportLoadedLibrary(app.report, "SDL2", libraryPathOf(reinterpret_cast<const void*>(&SDL_Init)));

    // 脚本化虚拟手柄（仅 --script）：必须在 openAll() 之前挂上，摇杆设备才会被枚举
    if (opt.scripted) {
        std::string err;
        if (scriptedPadStart(err)) {
            app.onStage = scriptedPadStage;
            logInfo("script mode: virtual pad ready");
        } else {
            logError("script mode unavailable: %s", err.c_str());
        }
    }

    // ---- 3. 图形环境
    GraphicsInitResult gi;
    if (videoOk || !opt.noHeadless) gi = graphicsInit(opt.es, app.report);
    int exitCode = 10;  // 10 = 没有任何 GL 上下文（main 可能据此以 ES2 重新执行）
    app.report.stage("图形上下文", gi.ok ? (gi.window ? "已执行（窗口）" : "已执行（无头 pbuffer，没有窗口）")
                                        : "失败：" + (gi.error.empty() ? "没有任何 GL 上下文" : gi.error));
    // 报告写盘：最终写一次；耗时 / 可能卡死的驱动调用之前先写检查点（见 App::checkpoint）
    std::string reportPath = joinPath(outDir, "device-capability-report.md");
    auto writeReport = [&](bool final) {
        std::string md = renderMarkdown(app, opt, exitCode, !final);
        bool written = writeFile(reportPath, md);
        logInfo("report %s%s: %s (%zu bytes)", written ? "written" : "FAILED", final ? "" : " (checkpoint)", reportPath.c_str(), md.size());
    };
    app.checkpoint = [&]() { writeReport(false); };
    if (gi.ok) {
        app.hasDisplay = gi.window;
        for (const auto& kv : graphicsLoadedLibraries()) reportLoadedLibrary(app.report, kv.first.c_str(), kv.second);
        reportMappedGraphicLibraries(app.report);
        app.present = [&app]() {
            graphicsRenderFrame(app.ui);
            graphicsSwap();
        };
        app.report.info("sdl", "SDL", "窗口尺寸", strprintf("%dx%d (%s)", gi.winW, gi.winH, gi.window ? "window" : "headless"));
        exitCode = gi.window ? 0 : 2;
        if (app.hasDisplay) {
            app.ui.clear(Ui::bg());
            app.ui.text(8, 4, "DUSK PATROL PROBE", Ui::accent());
            app.ui.text(8, 28, strprintf("GLES %d.%d  %dx%d", gi.esMajor, gi.esMinor, gi.winW, gi.winH), Ui::fg());
            app.ui.text(8, 40, "window OK", Ui::ok());
            app.show();
        }
        // 3a. EGL / GLES 能力
        runGlCapabilityQuery(app);
        app.report.stage("GLES 能力查询", "已执行");
        // 3b. GLES 功能测试：被 --skip 跳过或中途被中止都算没做完，自动判定不会给出"路线可行"
        if (opt.skipGl) {
            app.report.stage("GLES 功能测试", "跳过（--skip gl）");
        } else {
            if (app.frame()) runGlFeatureTests(app);
            app.report.stage("GLES 功能测试", app.aborted ? "被中止（" + app.abortReason + "）" : "已执行");
        }
        // 3c. 显示放大读回：需要有窗口
        if (opt.skipDisplay) {
            app.report.stage("显示放大读回", "跳过（--skip display）");
        } else if (app.aborted) {
            app.report.stage("显示放大读回", "未执行（前序阶段被中止）");
        } else {
            runDisplayUpscaleTest(app);
            app.report.stage("显示放大读回", app.aborted ? "被中止（" + app.abortReason + "）"
                                                          : (gi.window ? "已执行" : "未执行（无头上下文，没有窗口可读回）"));
        }
    } else {
        for (const char* n : {"GLES 能力查询", "GLES 功能测试", "显示放大读回"}) app.report.stage(n, "未执行（没有 GL 上下文）");
        if (videoOk || !opt.noHeadless) {
            app.report.add("egl", "no_context", "GLES 上下文", Status::Fail, gi.error.empty() ? "SDL/EGL 均无法创建上下文" : gi.error);
        }
    }

    inputState().openAll();
    inputReportDevices(app.report);

    // ---- 4. 输入 / 音频 / 震动（不依赖 GL）
    auto abortedText = [&]() { return std::string("被中止（") + app.abortReason + "）"; };
    if (opt.skipInput) {
        app.report.stage("输入与震动", "跳过（--skip input）");
    } else if (app.aborted) {
        app.report.stage("输入与震动", "未执行（前序阶段被中止）");
    } else {
        runInputProbe(app);
        const Check* mg = app.report.find("mapping_generated");
        const Check* jc = app.report.find("joystick_count");
        if (app.aborted) app.report.stage("输入与震动", abortedText());
        // 输入阶段只有映射向导真的生成了映射才算执行完。输入映射是 Phase 0 的必测项，向导没做或失败的报告
        // 满足不了验收门槛，运行完整性不能是 PASS。向导没做有三种情况，原因都要如实写出来：
        // --auto（非交互模式）、用户跳过、没有摇杆（此时 input_probe 不记录 mapping_generated）
        else if (mg && mg->status == Status::Pass) app.report.stage("输入与震动", "已执行");
        else if (mg && mg->status == Status::Fail) app.report.stage("输入与震动", "部分执行（映射向导失败：" + mg->detail + "）");
        else {
            std::string why = mg ? mg->detail : ((jc && jc->status == Status::Fail) ? "没有检测到摇杆设备" : "向导没有运行");
            app.report.stage("输入与震动", "部分执行（映射向导未做：" + why + "）");
        }
    }
    if (opt.skipAudio) {
        app.report.stage("音频", "跳过（--skip audio）");
    } else if (app.aborted) {
        app.report.stage("音频", "未执行（前序阶段被中止）");
    } else {
        runAudioProbe(app);
        app.report.stage("音频", app.aborted ? abortedText() : "已执行");
    }
    // ---- 5. 性能
    if (!gi.ok) {
        app.report.stage("性能", "未执行（没有 GL 上下文）");
    } else if (!gi.window) {
        app.report.stage("性能", "未执行（没有窗口，无法交换缓冲）");
    } else if (opt.skipPerf) {
        app.report.stage("性能", "跳过（--skip perf）");
    } else if (app.aborted) {
        app.report.stage("性能", "未执行（前序阶段被中止）");
    } else {
        runFrameTimingTest(app);
        app.report.stage("性能", app.aborted ? abortedText() : "已执行");
    }
    // ---- 5b. 上下文重建稳定性：放在所有测试之后，驱动在重建时出问题也不会影响已采集的数据
    if (!gi.ok || !gi.window) {
        app.report.stage("上下文重建", "未执行（没有窗口）");
    } else if (app.aborted) {
        app.report.stage("上下文重建", "未执行（前序阶段被中止）");
    } else {
        int ok = runContextStabilityTest(app, opt.es, 3);
        gi.esMajor = graphicsEsMajor();
        gi.esMinor = graphicsEsMinor();
        logInfo("context stability: %d/3 recreated", ok);
        app.report.stage("上下文重建", app.aborted ? abortedText() : "已执行");
    }
    if (app.aborted) exitCode = 3;
    else if (exitCode == 10 && getenv("DUSK_PROBE_ES")) exitCode = 2;

    // ---- 运行完整性：所有阶段都以"已执行"开头才算完整。放在检查项最前面，读报告的人先看到它
    {
        std::string missing;
        for (const auto& s : app.report.stages)
            if (!app.report.stageDone(s.first)) missing += (missing.empty() ? "" : "；") + s.first + "：" + s.second;
        app.report.checks.insert(app.report.checks.begin(),
                                 Check{"run", "run_completeness", "运行完整性（所有阶段都已执行）",
                                       missing.empty() ? Status::Pass : Status::Warn,
                                       missing.empty() ? strprintf("%zu 个阶段全部执行", app.report.stages.size()) : missing});
        logInfo("%-6s run_completeness %s", missing.empty() ? "PASS" : "WARN", missing.empty() ? "all stages executed" : missing.c_str());
    }

    // ---- 6. 报告
    thermalSnapshot(app.report, "(探测结束时)");
    writeReport(true);
    logInfo("summary: PASS %d FAIL %d WARN %d SKIP %d", app.report.count(Status::Pass), app.report.count(Status::Fail),
            app.report.count(Status::Warn), app.report.count(Status::Skip));
    app.watchdogSeconds = 0;  // 探测已结束：结束画面（等用户按键）不再受看门狗约束
    if (app.hasDisplay) {
        std::vector<std::string> lines;
        lines.push_back(app.aborted ? strprintf("ABORTED: %s", app.abortReason.c_str()) : "COMPLETE");
        lines.push_back(strprintf("  GLES %d.%d  %s", gi.esMajor, gi.esMinor, graphicsHasWindow() ? "window" : "headless"));
        lines.push_back(strprintf("  PASS %d  FAIL %d  WARN %d  SKIP %d", app.report.count(Status::Pass), app.report.count(Status::Fail),
                                  app.report.count(Status::Warn), app.report.count(Status::Skip)));
        lines.push_back("  report:");
        lines.push_back("  " + reportPath);
        const Check* perf = app.report.find("perf_recommendation");
        if (perf) lines.push_back("  perf: " + perf->detail);
        lines.push_back(app.interactive() ? (opt.scripted ? "scripted: auto exit ..." : "PRESS ANY BUTTON TO EXIT") : "auto exit ...");
        statusScreen(app, "PROBE FINISHED", lines);
        if (opt.scripted) {
            logInfo("scripted pad: %s", scriptedPadSummary().c_str());
            app.wait(0.5, false);
        } else if (app.interactive()) {
            app.holdAbortEnabled = false;
            app.wait(120.0, true, [&]() { statusScreen(app, "PROBE FINISHED", lines); });
        } else {
            app.wait(3.0, false);
        }
    }
    inputState().closeAll();
    scriptedPadStop();
    graphicsShutdown();
    SDL_Quit();
    Log::get().close();
    return exitCode;
}

}  // namespace

int main(int argc, char** argv) {
    Options opt = parseArgs(argc, argv);
    int code = runProbe(opt);
    // 没有任何上下文且尚未尝试过 ES2：以 ES2 重新执行一次，保证 EGL 状态干净
    if (code == 10 && opt.es == 3 && getenv("DUSK_PROBE_ES") == nullptr) {
        logWarn("no GL context with ES3; re-exec with DUSK_PROBE_ES=2");
        Log::get().close();
        setenv("DUSK_PROBE_ES", "2", 1);
        setenv("DUSK_PROBE_REEXEC", "1", 1);  // 同一次运行：日志接着写，不覆盖第一遍的记录
        std::string exe = exePath();
        if (!exe.empty()) {
            execv(exe.c_str(), argv);
            logError("execv failed: %s", strerror(errno));
        }
    }
    return code;
}
