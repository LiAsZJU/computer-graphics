// DUSK PATROL — Phase 0 实机探针：输入探测实现
#include "input_probe.hpp"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cstring>
#include <sys/stat.h>

namespace probe {

InputState& inputState() {
    static InputState g;
    return g;
}

std::string RawInputEvent::describe() const {
    switch (type) {
        case Button: return strprintf("joy%d button %d %s", joy, index, value ? "down" : "up");
        case Hat: {
            const char* n = value == SDL_HAT_CENTERED ? "CENTER"
                            : value == SDL_HAT_UP        ? "UP"
                            : value == SDL_HAT_RIGHT     ? "RIGHT"
                            : value == SDL_HAT_DOWN      ? "DOWN"
                            : value == SDL_HAT_LEFT      ? "LEFT"
                                                          : "DIAG";
            return strprintf("joy%d hat %d -> %s(%d)", joy, index, n, value);
        }
        case Axis: return strprintf("joy%d axis %d = %d", joy, index, value);
        default: return "none";
    }
}

namespace {

const int kAxisHotThreshold = 20000;  // |axis| 超过该值视为"大幅偏离"（满量程 32767）

std::string guidString(SDL_JoystickGUID g) {
    char buf[64];
    SDL_JoystickGetGUIDString(g, buf, sizeof(buf));
    return buf;
}

bool containsIgnoreCase(const std::string& hay, const std::string& needle) {
    if (needle.empty()) return false;
    std::string h = hay, n = needle;
    std::transform(h.begin(), h.end(), h.begin(), [](unsigned char c) { return static_cast<char>(tolower(c)); });
    std::transform(n.begin(), n.end(), n.begin(), [](unsigned char c) { return static_cast<char>(tolower(c)); });
    return h.find(n) != std::string::npos;
}

// SDL 当前映射的来源：固件 / PortMaster 经环境变量注入的映射行，还是 SDL 自带数据库
// （关系到原生版能否直接复用固件的映射，以及换固件后映射是否还成立）
std::string mappingSourceOf(const std::string& guid) {
    if (const char* gcc = getenv("SDL_GAMECONTROLLERCONFIG"); gcc && containsIgnoreCase(gcc, guid)) return "环境变量 SDL_GAMECONTROLLERCONFIG";
    if (const char* gcf = getenv("SDL_GAMECONTROLLERCONFIG_FILE"); gcf && *gcf) {
        std::string text;
        if (readFile(gcf, text, 8u * 1024 * 1024) && containsIgnoreCase(text, guid)) return std::string("环境变量 SDL_GAMECONTROLLERCONFIG_FILE (") + gcf + ")";
    }
    return "SDL 内置数据库 / SDL 自动加载的用户映射";
}

void openJoystickIndex(int deviceIndex) {
    InputState& in = inputState();
    for (const auto& j : in.joys) {
        if (j.deviceIndex == deviceIndex) return;
    }
    JoystickInfo info;
    info.deviceIndex = deviceIndex;
    info.js = SDL_JoystickOpen(deviceIndex);
    if (!info.js) {
        logWarn("SDL_JoystickOpen(%d) failed: %s", deviceIndex, SDL_GetError());
        return;
    }
    info.id = SDL_JoystickInstanceID(info.js);
    const char* nm = SDL_JoystickNameForIndex(deviceIndex);
    info.name = nm ? nm : "(unnamed)";
    info.rawGuid = SDL_JoystickGetDeviceGUID(deviceIndex);
    info.guid = guidString(info.rawGuid);
    info.nButtons = SDL_JoystickNumButtons(info.js);
    info.nAxes = SDL_JoystickNumAxes(info.js);
    info.nHats = SDL_JoystickNumHats(info.js);
    info.nBalls = SDL_JoystickNumBalls(info.js);
    info.sdlKnowsMapping = SDL_IsGameController(deviceIndex) == SDL_TRUE;
    if (info.sdlKnowsMapping) {
        info.mappingSource = mappingSourceOf(info.guid);
        info.gc = SDL_GameControllerOpen(deviceIndex);
        if (info.gc) {
            char* m = SDL_GameControllerMapping(info.gc);
            if (m) {
                info.sdlMapping = m;
                SDL_free(m);
            }
        }
    }
    info.buttons.assign(std::max(0, info.nButtons), 0);
    info.axes.assign(std::max(0, info.nAxes), 0);
    info.axisHot.assign(std::max(0, info.nAxes), 0);
    info.hats.assign(std::max(0, info.nHats), SDL_HAT_CENTERED);
    logInfo("joystick #%d \"%s\" guid=%s buttons=%d axes=%d hats=%d balls=%d sdlMapping=%s", info.id, info.name.c_str(),
            info.guid.c_str(), info.nButtons, info.nAxes, info.nHats, info.nBalls, info.sdlKnowsMapping ? "yes" : "no");
    in.joys.push_back(info);
}

void logRawEvent(const RawInputEvent& e) {
    InputState& in = inputState();
    if (in.eventLog.size() >= 200) return;
    in.eventLog.push_back(strprintf("[%8.3f] %s", e.t, e.describe().c_str()));
}

int heldButtons(const InputState& in) {
    int n = 0;
    for (const auto& j : in.joys)
        for (Uint8 b : j.buttons) n += b ? 1 : 0;
    return n;
}

std::string hapticFeatures(unsigned bits) {
    struct F {
        unsigned bit;
        const char* name;
    };
    static const F feats[] = {{SDL_HAPTIC_CONSTANT, "constant"}, {SDL_HAPTIC_SINE, "sine"},
                              {SDL_HAPTIC_TRIANGLE, "triangle"}, {SDL_HAPTIC_SAWTOOTHUP, "sawup"}, {SDL_HAPTIC_SAWTOOTHDOWN, "sawdown"},
                              {SDL_HAPTIC_RAMP, "ramp"},         {SDL_HAPTIC_SPRING, "spring"},   {SDL_HAPTIC_DAMPER, "damper"},
                              {SDL_HAPTIC_INERTIA, "inertia"},   {SDL_HAPTIC_FRICTION, "friction"}, {SDL_HAPTIC_CUSTOM, "custom"},
                              {SDL_HAPTIC_GAIN, "gain"},         {SDL_HAPTIC_AUTOCENTER, "autocenter"}, {SDL_HAPTIC_STATUS, "status"},
                              {SDL_HAPTIC_PAUSE, "pause"}};
    std::string out;
    for (const auto& f : feats) {
        if (bits & f.bit) out += out.empty() ? f.name : std::string("|") + f.name;
    }
    return out.empty() ? "(none)" : out;
}

// ---------------------------------------------------------------- 绘制
enum CellState { Idle = 0, Active = 1, Seen = 2 };

void cell(Ui& ui, int cx, int cy, int wChars, const std::string& label, int state) {
    Color bg = state == Active ? Ui::accent() : state == Seen ? Ui::skip() : Ui::panel();
    ui.fillRect(cx * Ui::kGlyphW + 1, cy * Ui::kGlyphH, wChars * Ui::kGlyphW - 1, Ui::kGlyphH, bg);
    ui.text(cx * Ui::kGlyphW + 1, cy * Ui::kGlyphH, label, state == Idle ? Ui::dim() : Ui::bg());
}

void header(Ui& ui, const char* title, const std::string& right) {
    ui.clear(Ui::bg());
    ui.text(8, 4, title, Ui::accent());
    if (!right.empty()) ui.text(320 - 8 - static_cast<int>(right.size()) * Ui::kGlyphW, 4, right, Ui::dim());
    ui.hline(0, 14, 320, Ui::dim());
}

void footer(Ui& ui, const std::vector<std::string>& lines) {
    int row = 30 - static_cast<int>(lines.size());
    ui.hline(0, row * Ui::kGlyphH - 2, 320, Ui::dim());
    int i = 0;
    for (const auto& l : lines) {
        ui.text(8, (row + i) * Ui::kGlyphH, l.substr(0, 39), i == 0 ? Ui::fg() : Ui::dim());
        i++;
    }
}

// 逻辑控制器视图（经 SDL 映射后）；返回占用的行数
int drawLogical(Ui& ui, SDL_GameController* gc, int row, const bool* seenBtn, const bool* seenAxis) {
    static const struct {
        SDL_GameControllerButton b;
        const char* label;
    } btns[] = {{SDL_CONTROLLER_BUTTON_A, "A"},            {SDL_CONTROLLER_BUTTON_B, "B"},
                {SDL_CONTROLLER_BUTTON_X, "X"},            {SDL_CONTROLLER_BUTTON_Y, "Y"},
                {SDL_CONTROLLER_BUTTON_LEFTSHOULDER, "LB"}, {SDL_CONTROLLER_BUTTON_RIGHTSHOULDER, "RB"},
                {SDL_CONTROLLER_BUTTON_LEFTSTICK, "L3"},   {SDL_CONTROLLER_BUTTON_RIGHTSTICK, "R3"},
                {SDL_CONTROLLER_BUTTON_BACK, "BK"},        {SDL_CONTROLLER_BUTTON_START, "ST"},
                {SDL_CONTROLLER_BUTTON_DPAD_UP, "D-U"},    {SDL_CONTROLLER_BUTTON_DPAD_DOWN, "D-D"},
                {SDL_CONTROLLER_BUTTON_DPAD_LEFT, "D-L"},  {SDL_CONTROLLER_BUTTON_DPAD_RIGHT, "D-R"}};
    static const struct {
        SDL_GameControllerAxis a;
        const char* label;
    } axes[] = {{SDL_CONTROLLER_AXIS_LEFTX, "LX"}, {SDL_CONTROLLER_AXIS_LEFTY, "LY"}, {SDL_CONTROLLER_AXIS_RIGHTX, "RX"},
                {SDL_CONTROLLER_AXIS_RIGHTY, "RY"}, {SDL_CONTROLLER_AXIS_TRIGGERLEFT, "LT"}, {SDL_CONTROLLER_AXIS_TRIGGERRIGHT, "RT"}};
    ui.text(8, row * 8, "MAP", Ui::dim());
    for (size_t i = 0; i < sizeof(btns) / sizeof(btns[0]); i++) {
        bool active = gc && SDL_GameControllerGetButton(gc, btns[i].b);
        bool seen = seenBtn && seenBtn[btns[i].b];
        cell(ui, 4 + (i % 7) * 5, row + (i / 7), 4, btns[i].label, active ? Active : seen ? Seen : Idle);
    }
    for (size_t i = 0; i < sizeof(axes) / sizeof(axes[0]); i++) {
        int v = gc ? SDL_GameControllerGetAxis(gc, axes[i].a) : 0;
        bool active = std::abs(v) > kAxisHotThreshold;
        bool seen = seenAxis && seenAxis[axes[i].a];
        int cx = 4 + (i % 3) * 12, cy = row + 2 + static_cast<int>(i / 3);
        cell(ui, cx, cy, 2, axes[i].label, active ? Active : seen ? Seen : Idle);
        int bx = (cx + 3) * 8;
        ui.fillRect(bx, cy * 8 + 1, 56, 6, Ui::panel());
        int center = bx + 28;
        if (v < 0) ui.fillRect(center + v * 28 / 32768, cy * 8 + 1, -v * 28 / 32768, 6, Ui::ok());
        else if (v > 0) ui.fillRect(center, cy * 8 + 1, v * 28 / 32768, 6, Ui::ok());
    }
    return 4;
}

int drawLiveBody(Ui& ui, InputState& in) {
    int row = 2;
    for (const auto& j : in.joys) {
        std::string nm = strprintf("#%d %s%s", j.id, j.name.c_str(), j.sdlKnowsMapping ? "" : "  [SDL MAP: NONE]");
        ui.text(8, row * 8, nm.substr(0, 39), Ui::fg());
        row++;
        ui.text(8, row * 8, ("GUID " + j.guid).substr(0, 39), Ui::dim());
        row++;
        int shown = std::min<int>(j.nButtons, 36);
        for (int b = 0; b < shown; b++) {
            int cx = 4 + (b % 12) * 3, cy = row + b / 12;
            cell(ui, cx, cy, 2, strprintf("%02d", b), j.buttons[b] ? Active : Idle);
        }
        if (shown > 0) ui.text(8, row * 8, "BTN", Ui::dim());
        row += (shown + 11) / 12;
        int shownAxes = std::min<int>(j.nAxes, 10);
        for (int a = 0; a < shownAxes; a++) {
            int cx = 4 + (a % 5) * 7, cy = row + a / 5;
            float v = j.axes[a] / 32768.0f;
            ui.text(cx * 8, cy * 8, strprintf("%d%+.2f", a, v), std::abs(v) > 0.2f ? Ui::accent() : Ui::dim());
        }
        if (shownAxes > 0) ui.text(8, row * 8, "AX", Ui::dim());
        row += (shownAxes + 4) / 5;
        std::string hats;
        for (size_t h = 0; h < j.hats.size() && h < 4; h++) hats += strprintf("H%d:%d ", h, j.hats[h]);
        if (!hats.empty()) {
            ui.text(8, row * 8, "HAT " + hats, Ui::dim());
            row++;
        }
        row++;
    }
    for (const auto& j : in.joys) {
        if (j.gc && row < 22) row += drawLogical(ui, j.gc, row, nullptr, nullptr) + 1;
    }
    return row;
}

// ---------------------------------------------------------------- 映射向导
enum Kind { Button, Trigger, DPad, StickX, StickY };

struct Step {
    const char* key;
    const char* prompt;
    Kind kind;
};

const Step kSteps[] = {
    {"a", "A  (bottom face button)", Button},               {"b", "B  (right face button)", Button},
    {"x", "X  (left face button)", Button},                 {"y", "Y  (top face button)", Button},
    {"leftshoulder", "L1 / LEFT SHOULDER", Button},         {"rightshoulder", "R1 / RIGHT SHOULDER", Button},
    {"lefttrigger", "L2 / LEFT TRIGGER (pull fully)", Trigger}, {"righttrigger", "R2 / RIGHT TRIGGER (pull fully)", Trigger},
    {"back", "SELECT / BACK", Button},                      {"start", "START / MENU", Button},
    {"leftstick", "L3  (press left stick)", Button},        {"rightstick", "R3  (press right stick)", Button},
    {"dpup", "D-PAD UP", DPad},                             {"dpdown", "D-PAD DOWN", DPad},
    {"dpleft", "D-PAD LEFT", DPad},                         {"dpright", "D-PAD RIGHT", DPad},
    {"leftx", "LEFT STICK  -> push RIGHT", StickX},         {"lefty", "LEFT STICK  -> push UP", StickY},
    {"rightx", "RIGHT STICK -> push RIGHT", StickX},        {"righty", "RIGHT STICK -> push UP", StickY},
};
constexpr int kStepCount = static_cast<int>(sizeof(kSteps) / sizeof(kSteps[0]));

struct Capture {
    RawInputEvent::Type type = RawInputEvent::None;
    int index = -1;
    int dir = 0;   // 轴: 方向符号; 帽: SDL_HAT_* 位值
    int rest = 0;  // 轴: 捕获前的静止值
    bool ok = false;
};

std::string codeFor(const Step& s, const Capture& c) {
    if (c.type == RawInputEvent::Button) return strprintf("b%d", c.index);
    if (c.type == RawInputEvent::Hat) return strprintf("h%d.%d", c.index, c.dir);
    switch (s.kind) {
        case DPad: return strprintf("a%d%s", c.index, c.dir > 0 ? "+" : "-");
        case StickX: return strprintf("a%d%s", c.index, c.dir > 0 ? "" : "~");
        case StickY: return strprintf("a%d%s", c.index, c.dir < 0 ? "" : "~");
        default:  // Trigger
            // 静止在 -1 的行程轴用整轴；静止在 0 的轴用半轴，这样"未按"不会被误判为"按下"
            if (c.rest < -8000) return strprintf("a%d%s", c.index, c.dir > 0 ? "" : "~");
            return strprintf("a%d%s", c.index, c.dir > 0 ? "+" : "-");
    }
}

std::string describeCapture(const Capture& c) {
    if (c.type == RawInputEvent::Button) return strprintf("button %d", c.index);
    if (c.type == RawInputEvent::Hat) return strprintf("hat %d", c.index);
    return strprintf("axis %d (rest %+d, dir %s)", c.index, c.rest, c.dir > 0 ? "+" : "-");
}

void drawWizard(Ui& ui, const JoystickInfo& j, int step, const Capture* caps, const std::string& status) {
    header(ui, "MAPPING WIZARD", strprintf("%d/%d", std::min(step + 1, kStepCount), kStepCount));
    int row = 2;
    std::string nm = strprintf("#%d %s", j.id, j.name.c_str());
    ui.text(8, row * 8, nm.substr(0, 39), Ui::fg());
    row += 2;
    std::string line;
    for (int i = 0; i < step && i < kStepCount; i++) {
        if (!caps[i].ok) continue;
        std::string tok = strprintf("%s=%s ", kSteps[i].key, codeFor(kSteps[i], caps[i]).c_str());
        if (line.size() + tok.size() > 39) {
            ui.text(8, row * 8, line, Ui::ok());
            row++;
            line.clear();
        }
        line += tok;
    }
    if (!line.empty()) ui.text(8, row * 8, line, Ui::ok());
    row += 2;
    ui.fillRect(0, row * 8, 320, 32, Ui::panel());
    if (step < kStepCount) ui.text(8, row * 8 + 4, std::string("PRESS: ") + kSteps[step].prompt, Ui::accent());
    ui.text(8, row * 8 + 18, status, Ui::warn());
    footer(ui, {"HOLD the A-BUTTON 3s: abort wizard", "(the button captured as A in step 1)"});
}

    // 捕获一个控件；返回 false 表示用户中止向导或单步超时
bool captureStep(App& app, InputState& in, JoystickInfo& j, int stepIndex, int aButtonIndex, const Capture* caps, Capture& out) {
    const Step& step = kSteps[stepIndex];
    if (app.onStage) app.onStage("wizard-step", stepIndex);
    std::vector<Sint16> rest = j.axes;
    int startCount = in.pressCount;
    double holdStart = -1;
    double deadline = nowSeconds() + 90.0;
    Capture c;
    bool got = false;
    std::string status = step.kind == Button ? "waiting for a button..." : "waiting for button / axis / hat...";
    app.holdAbortEnabled = false;  // 长按 A 键由本函数处理
    bool result = false;
    while (app.frame()) {
        double now = nowSeconds();
        if (now > deadline) {
            logWarn("wizard step %s timed out", step.key);
            break;
        }
        if (aButtonIndex >= 0 && aButtonIndex < static_cast<int>(j.buttons.size()) && j.buttons[aButtonIndex]) {
            if (holdStart < 0) holdStart = now;
            if (now - holdStart >= 3.0) {
                logInfo("wizard aborted by user at step %s", step.key);
                break;
            }
            status = strprintf("aborting in %.1fs ...", 3.0 - (now - holdStart));
        } else {
            holdStart = -1;
        }
        bool wantsButton = step.kind == Button || step.kind == Trigger || step.kind == DPad;
        if (wantsButton && in.pressCount > startCount) {
            const RawInputEvent& e = in.last;
            if (e.joy == j.id && e.type == RawInputEvent::Button && e.value == 1) {
                c.type = RawInputEvent::Button;
                c.index = e.index;
                got = true;
            } else if (e.joy == j.id && e.type == RawInputEvent::Hat && step.kind == DPad && e.value != SDL_HAT_CENTERED) {
                c.type = RawInputEvent::Hat;
                c.index = e.index;
                c.dir = e.value;
                got = true;
            }
        }
        if (!got && step.kind != Button) {
            for (size_t i = 0; i < j.axes.size(); i++) {
                int d = int(j.axes[i]) - int(rest[i]);
                if (std::abs(d) < kAxisHotThreshold) continue;
                c.type = RawInputEvent::Axis;
                c.index = static_cast<int>(i);
                c.dir = d > 0 ? 1 : -1;
                c.rest = rest[i];
                got = true;
                break;
            }
        }
        if (got) {
            out = c;
            out.ok = true;
            result = true;
            break;
        }
        if (app.hasDisplay) {
            drawWizard(app.ui, j, stepIndex, caps, status);
            app.show();
        }
    }
    app.holdAbortEnabled = true;
    return result;
}

int pollLogical(SDL_GameController* gc, bool* seenBtn, bool* seenAxis, uint64_t target) {
    int seen = 0;
    for (int b = 0; b < SDL_CONTROLLER_BUTTON_MAX && b < 32; b++) {
        if (SDL_GameControllerGetButton(gc, static_cast<SDL_GameControllerButton>(b))) seenBtn[b] = true;
        if (seenBtn[b] && (target & (1ull << b))) seen++;
    }
    for (int a = 0; a < SDL_CONTROLLER_AXIS_MAX && a < 32; a++) {
        if (std::abs(SDL_GameControllerGetAxis(gc, static_cast<SDL_GameControllerAxis>(a))) > kAxisHotThreshold) seenAxis[a] = true;
        if (seenAxis[a] && (target & (1ull << (32 + a)))) seen++;
    }
    return seen;
}

// 映射行里实际出现的逻辑控件（位掩码：低 32 位按钮，高 32 位轴）。验证阶段只要求这些控件有输入
uint64_t mappedControls(const std::string& mapping) {
    uint64_t mask = 0;
    std::vector<std::string> toks = splitString(mapping, ',');
    for (size_t i = 3; i < toks.size(); i++) {  // 跳过 guid,name,platform
        size_t c = toks[i].find(':');
        if (c == std::string::npos) continue;
        std::string key = toks[i].substr(0, c);
        SDL_GameControllerButton b = SDL_GameControllerGetButtonFromString(key.c_str());
        if (b != SDL_CONTROLLER_BUTTON_INVALID) mask |= 1ull << b;
        SDL_GameControllerAxis a = SDL_GameControllerGetAxisFromString(key.c_str());
        if (a != SDL_CONTROLLER_AXIS_INVALID) mask |= 1ull << (32 + a);
    }
    return mask;
}

int popcount64(uint64_t v) {
    int n = 0;
    while (v) {
        v &= v - 1;
        n++;
    }
    return n;
}

// 固件经 RUMBLE_GPIO 声明的 GPIO 震动：TrimUI / SpruceOS 的做法是往 /sys/class/gpio/<gpioN>/value 写 1 / 0（不经 evdev，
// 所以 SDL_NumHaptics 为 0 不代表没有马达）。只在固件声明了引脚且节点已导出时才写：探针不自行导出 GPIO，避免误驱动未知引脚。
void runGpioRumble(App& app, Report& r) {
    const char* name = getenv("RUMBLE_GPIO");
    if (!name || !*name) {
        r.info("haptic", "震动", "GPIO 震动", "RUMBLE_GPIO 未设置：固件没有声明震动 GPIO，未测试");
        return;
    }
    std::string title = strprintf("GPIO 震动 (%s)", name);
    bool wellFormed = strncmp(name, "gpio", 4) == 0 && name[4] != '\0' && strlen(name) <= 12;
    for (const char* p = name + 4; wellFormed && *p; p++)
        if (!isdigit(static_cast<unsigned char>(*p))) wellFormed = false;
    if (!wellFormed) {
        r.add("haptic", "haptic_gpio_rumble", title, Status::Warn, "RUMBLE_GPIO 不是 gpio<编号> 的形式，已忽略");
        return;
    }
    std::string base = gpioSysfsRoot() + "/" + name;
    std::string valuePath = base + "/value";
    if (!pathExists(valuePath)) {
        r.add("haptic", "haptic_gpio_rumble", title, Status::Skip, base + " 未导出（探针不自行导出 GPIO）");
        return;
    }
    auto writeValue = [&](const char* v) -> bool {
        for (int attempt = 0; attempt < 3; attempt++) {
            FILE* f = fopen(valuePath.c_str(), "w");
            if (f) {
                bool ok = fwrite(v, 1, 1, f) == 1;
                if (fclose(f) != 0) ok = false;
                if (ok) return true;
            }
            SDL_Delay(20);
        }
        return false;
    };
    std::string dir = readFileTrimmed(base + "/direction");
    if (!writeValue("0")) {  // 先确认可写，并让马达处于停止状态；写不进去就不冒然开马达
        struct stat st;
        std::string mode = ::stat(valuePath.c_str(), &st) == 0 ? octal(st.st_mode) + strprintf(" uid=%u gid=%u", (unsigned)st.st_uid, (unsigned)st.st_gid)
                                                                : std::string("?");
        r.add("haptic", "haptic_gpio_rumble", title, Status::Fail,
              strprintf("%s 无法写入：%s（%s）", valuePath.c_str(), strerror(errno), mode.c_str()));
        return;
    }
    bool on = writeValue("1");
    std::string readOn = readFileTrimmed(valuePath);
    if (on) {
        if (app.hasDisplay) {
            header(app.ui, "HAPTIC TEST", "GPIO");
            app.ui.text(8, 48, strprintf("VIBRATING for 0.5s (%s)", name).c_str(), Ui::accent());
            app.ui.text(8, 64, "(check the device now)", Ui::dim());
            app.show();
        }
        app.wait(0.5, false);
    }
    bool off = writeValue("0");
    std::string readOff = readFileTrimmed(valuePath);
    std::string detail = strprintf("%s direction=%s：写 1 %s，写 0 %s，读回 %s -> %s（请确认手感）", base.c_str(), dir.c_str(),
                                   on ? "成功" : "失败", off ? "成功" : "失败", readOn.c_str(), readOff.c_str());
    if (!off) {
        logError("GPIO rumble: cannot write 0 to %s: %s（马达可能持续转动，请重启设备）", valuePath.c_str(), strerror(errno));
        r.add("haptic", "haptic_gpio_rumble", title, Status::Fail, detail + "；无法停止：请重启设备");
    } else if (!on) {
        r.add("haptic", "haptic_gpio_rumble", title, Status::Fail, detail + "；" + strerror(errno));
    } else {
        // 部分引脚不支持回读（读回恒为 0），以写入结果为准，手感由人确认
        r.add("haptic", "haptic_gpio_rumble", title, Status::Pass, detail);
    }
}

void addHapticSummary(Report& r, size_t joysticks, int sdlSupported) {
    const Check* gpio = r.find("haptic_gpio_rumble");
    bool gpioOk = gpio && gpio->status == Status::Pass;
    std::string gpioText = "未测试";
    if (gpio) gpioText = gpio->status == Status::Pass ? gpio->title + " 写入成功" : gpio->title + " " + statusLabel(gpio->status);
    // 注意：strprintf 是 printf 风格，%s 必须传 c_str()（std::string 临时对象经变参传递会变成垃圾）
    r.add("haptic", "haptic_any", "震动可用", (sdlSupported > 0 || gpioOk) ? Status::Pass : Status::Warn,
          strprintf("SDL Haptic：%zu 个摇杆中 %d 个可震动；GPIO：%s", joysticks, sdlSupported, gpioText.c_str()));
}

int runHaptic(App& app, InputState& in) {
    Report& r = app.report;
    if (app.onStage) app.onStage("haptic", 0);
    int n = SDL_NumHaptics();
    std::string names;
    for (int i = 0; i < n; i++) {
        const char* nm = SDL_HapticName(i);
        names += std::string(nm ? nm : "?") + " ";
    }
    r.info("haptic", "震动", "SDL_NumHaptics", strprintf("%d %s", n, trim(names).c_str()));
    r.add("haptic", "haptic_device", "SDL 震动设备", n > 0 ? Status::Pass : Status::Warn,
          n > 0 ? trim(names) : "SDL_NumHaptics() == 0（SDL 的 linux 震动后端需要 /dev/input/event* 可写）");
    int supported = 0;
    for (const auto& j : in.joys) {
        std::string title = strprintf("震动马达 (joy#%d)", j.id);
        SDL_Haptic* h = SDL_HapticOpenFromJoystick(j.js);
        if (!h) {
            r.add("haptic", "haptic_rumble", title, Status::Fail, std::string("SDL_HapticOpenFromJoystick: ") + SDL_GetError());
            continue;
        }
        unsigned bits = SDL_HapticQuery(h);
        std::string feats = hapticFeatures(bits);
        r.info("haptic", "震动", strprintf("joy#%d SDL_HapticQuery", j.id), feats);
        bool played = false, constant = false;
        int effectId = -1;
        std::string how;
        if (SDL_HapticRumbleSupported(h) == SDL_TRUE && SDL_HapticRumbleInit(h) == 0) {
            SDL_HapticRumblePlay(h, 0.8f, 700);
            played = true;
            how = "SDL_HapticRumblePlay(0.8, 700ms)";
        } else if (bits & SDL_HAPTIC_CONSTANT) {
            SDL_HapticEffect e;
            std::memset(&e, 0, sizeof(e));
            e.type = SDL_HAPTIC_CONSTANT;
            e.constant.direction.type = SDL_HAPTIC_CARTESIAN;
            e.constant.length = 700;
            e.constant.level = 0x6FFF;
            effectId = SDL_HapticNewEffect(h, &e);
            if (effectId >= 0 && SDL_HapticRunEffect(h, effectId, 1) == 0) {
                played = true;
                constant = true;
                how = "constant effect (level 0x6FFF, 700ms)";
            }
        }
        if (played) {
            supported++;
            if (app.hasDisplay) {
                header(app.ui, "HAPTIC TEST", "");
                app.ui.text(8, 48, "VIBRATING for 0.7s ...", Ui::accent());
                app.ui.text(8, 64, "(check the device now)", Ui::dim());
                app.show();
            }
            app.wait(1.2, false);
            if (constant) SDL_HapticStopEffect(h, effectId);
            r.add("haptic", "haptic_rumble", title, Status::Pass, how + "; supported: " + feats);
        } else {
            r.add("haptic", "haptic_rumble", title, Status::Warn, "设备不支持 rumble / constant 效果; supported: " + feats);
        }
        SDL_HapticClose(h);
    }
    runGpioRumble(app, r);
    return supported;
}

}  // namespace

// ================================================================ InputState
void InputState::openAll() {
    SDL_JoystickEventState(SDL_ENABLE);
    SDL_GameControllerEventState(SDL_DISABLE);
    int n = SDL_NumJoysticks();
    for (int i = 0; i < n; i++) openJoystickIndex(i);
    logInfo("SDL_NumJoysticks() = %d", n);
}

void InputState::closeAll() {
    for (auto& j : joys) {
        if (j.gc) SDL_GameControllerClose(j.gc);
        else if (j.js) SDL_JoystickClose(j.js);
        j.gc = nullptr;
        j.js = nullptr;
    }
    joys.clear();
}

JoystickInfo* InputState::find(SDL_JoystickID id) {
    for (auto& j : joys) {
        if (j.id == id) return &j;
    }
    return nullptr;
}

bool InputState::handleEvent(const SDL_Event& e, double now) {
    switch (e.type) {
        case SDL_JOYDEVICEADDED:
            openJoystickIndex(e.jdevice.which);
            return false;
        case SDL_JOYDEVICEREMOVED: {
            JoystickInfo* j = find(e.jdevice.which);
            if (j) {
                logInfo("joystick #%d removed", j->id);
                if (j->gc) SDL_GameControllerClose(j->gc);
                else if (j->js) SDL_JoystickClose(j->js);
                joys.erase(joys.begin() + (j - joys.data()));
            }
            return false;
        }
        case SDL_JOYBUTTONDOWN: {
            JoystickInfo* j = find(e.jbutton.which);
            if (j && e.jbutton.button < j->buttons.size()) j->buttons[e.jbutton.button] = 1;
            pressCount++;
            last = RawInputEvent{RawInputEvent::Button, e.jbutton.which, e.jbutton.button, 1, now};
            logRawEvent(last);
            return true;
        }
        case SDL_JOYBUTTONUP: {
            JoystickInfo* j = find(e.jbutton.which);
            if (j && e.jbutton.button < j->buttons.size()) j->buttons[e.jbutton.button] = 0;
            last = RawInputEvent{RawInputEvent::Button, e.jbutton.which, e.jbutton.button, 0, now};
            logRawEvent(last);
            return true;
        }
        case SDL_JOYHATMOTION: {
            JoystickInfo* j = find(e.jhat.which);
            if (j && e.jhat.hat < j->hats.size()) j->hats[e.jhat.hat] = e.jhat.value;
            if (e.jhat.value != SDL_HAT_CENTERED) pressCount++;
            last = RawInputEvent{RawInputEvent::Hat, e.jhat.which, e.jhat.hat, e.jhat.value, now};
            logRawEvent(last);
            return true;
        }
        case SDL_JOYAXISMOTION: {
            JoystickInfo* j = find(e.jaxis.which);
            if (!j || e.jaxis.axis >= j->axes.size()) return false;
            j->axes[e.jaxis.axis] = e.jaxis.value;
            last = RawInputEvent{RawInputEvent::Axis, e.jaxis.which, e.jaxis.axis, e.jaxis.value, now};
            bool hot = std::abs(int(e.jaxis.value)) > kAxisHotThreshold;
            if (hot != (j->axisHot[e.jaxis.axis] != 0)) {
                j->axisHot[e.jaxis.axis] = hot ? 1 : 0;
                logRawEvent(last);
            }
            return true;
        }
        case SDL_KEYDOWN: {
            if (e.key.repeat) return false;
            pressCount++;  // 桌面调试：任意键 = 任意按键
            last = RawInputEvent{RawInputEvent::Button, -1, 255, 1, now};
            return true;
        }
        case SDL_KEYUP:
            last = RawInputEvent{RawInputEvent::Button, -1, 255, 0, now};
            return true;
        default:
            return false;
        }
}

bool InputState::anyButtonHeld() const { return heldButtons(*this) > 0; }

// ================================================================ 报告
void inputReportDevices(Report& r) {
    InputState& in = inputState();
    r.info("input", "输入设备 (SDL)", "SDL_NumJoysticks", strprintf("%zu opened", in.joys.size()));
    const char* gcc = getenv("SDL_GAMECONTROLLERCONFIG");
    const char* gcf = getenv("SDL_GAMECONTROLLERCONFIG_FILE");
    std::string gccText = gcc ? (strlen(gcc) > 300 ? strprintf("%.300s... (%zu chars)", gcc, strlen(gcc)) : std::string(gcc))
                              : std::string("(unset)");
    r.info("input", "输入设备 (SDL)", "SDL_GAMECONTROLLERCONFIG", gccText);
    r.info("input", "输入设备 (SDL)", "SDL_GAMECONTROLLERCONFIG_FILE", gcf ? gcf : "(unset)");
    int maxButtons = 0, maxAxes = 0, known = 0;
    for (const auto& j : in.joys) {
        maxButtons = std::max(maxButtons, j.nButtons);
        maxAxes = std::max(maxAxes, j.nAxes);
        known += j.sdlKnowsMapping ? 1 : 0;
        r.info("input", "输入设备 (SDL)", strprintf("joy#%d %s", j.id, j.name.c_str()),
               strprintf("guid=%s buttons=%d axes=%d hats=%d balls=%d", j.guid.c_str(), j.nButtons, j.nAxes, j.nHats, j.nBalls));
        if (j.sdlKnowsMapping) r.info("input", "输入设备 (SDL)", strprintf("joy#%d SDL mapping (%s)", j.id, j.mappingSource.c_str()), j.sdlMapping);
    }
    r.add("input", "joystick_count", "检测到摇杆设备", in.joys.empty() ? Status::Fail : Status::Pass,
          strprintf("%zu 个设备，最多 %d 按钮 / %d 轴", in.joys.size(), maxButtons, maxAxes));
    r.add("input", "two_analog_sticks", "双模拟摇杆 (>=4 轴)", maxAxes >= 4 ? Status::Pass : maxAxes == 2 ? Status::Warn : Status::Fail,
          strprintf("axes=%d%s", maxAxes, maxAxes >= 4 ? "" : "（若方向键占用 2 个轴，实际摇杆数需看实时视图）"));
    r.add("input", "shoulder_buttons", "肩键 (>=10 按钮)", maxButtons >= 10 ? Status::Pass : Status::Warn,
          strprintf("buttons=%d", maxButtons));
    std::string sources;
    for (const auto& j : in.joys)
        if (j.sdlKnowsMapping && sources.find(j.mappingSource) == std::string::npos) sources += (sources.empty() ? "" : "；") + j.mappingSource;
    r.add("input", "sdl_builtin_mapping", "SDL 已有映射（非向导生成）", known > 0 ? Status::Pass : Status::Warn,
          known > 0 ? strprintf("%d 个设备已有映射，来源：%s", known, sources.c_str()) : "SDL 数据库不认识该设备 -> 需要用向导生成映射");
}

// ================================================================ 交互流程
int runInputProbe(App& app) {
    InputState& in = inputState();
    Report& r = app.report;
    if (in.joys.empty()) {
        if (!r.find("joystick_count")) r.add("input", "joystick_count", "检测到摇杆设备", Status::Fail, "SDL 未检测到任何摇杆设备");
        int supported = runHaptic(app, in);
        addHapticSummary(r, in.joys.size(), supported);
        return 0;
    }
    auto drawLive = [&]() {
        if (!app.hasDisplay) return;
        header(app.ui, "INPUT TEST", strprintf("JOYS %zu", in.joys.size()));
        int row = drawLiveBody(app.ui, in);
        if (row < 25) app.ui.text(8, row * 8, ("LAST " + in.last.describe()).substr(0, 39), Ui::fg());
        footer(app.ui, {"PRESS ANY BUTTON: mapping wizard", "HOLD ANY BUTTON 3s: skip wizard"});
    };

    // ---- A. 实时视图：短按 -> 向导；长按 3s -> 跳过。自动模式只被动监听 6 秒
    bool wizardRequested = false;
    if (app.onStage) app.onStage("live", 0);
    if (app.interactive()) {
        double holdStart = -1;
        double tStart = nowSeconds();
        while (app.frame()) {
            drawLive();
            app.show();
            double now = nowSeconds();
            if (heldButtons(in) > 0) {
                if (holdStart < 0) holdStart = now;
                if (now - holdStart >= 3.0) break;  // 长按：跳过
            } else if (holdStart >= 0) {
                wizardRequested = true;  // 短按：进入向导
                break;
            } else if (now - tStart > 600.0) {
                break;  // 10 分钟无操作自动继续
            }
        }
        if (app.aborted) return 0;
        logInfo("input: wizard %s", wizardRequested ? "requested" : "skipped by user");
    } else {
        app.wait(6.0, false, [&]() {
            drawLive();
        });
        if (app.aborted) return 0;
    }

    // ---- B. 映射向导
    JoystickInfo* j = &in.joys[0];
    std::vector<Capture> caps(kStepCount);
    bool wizardOk = false;
    if (app.interactive() && wizardRequested) {
        int aButton = -1;
        int step = 0;
        for (; step < kStepCount; step++) {
            if (!captureStep(app, in, *j, step, aButton, caps.data(), caps[step])) break;
            if (step == 0) aButton = caps[0].index;
            logInfo("wizard %-14s <- %-28s (%s)", kSteps[step].key, codeFor(kSteps[step], caps[step]).c_str(),
                    describeCapture(caps[step]).c_str());
            // 等待松手，再短暂显示捕获结果
            app.holdAbortEnabled = false;
            app.waitRelease(3.0);
            app.wait(0.4, false, [&]() {
                if (!app.hasDisplay) return;
                drawWizard(app.ui, *j, step + 1, caps.data(), strprintf("OK: %s = %s", kSteps[step].key, codeFor(kSteps[step], caps[step]).c_str()));
            });
            app.holdAbortEnabled = true;
            if (app.aborted) return 0;
        }
        wizardOk = (step == kStepCount);
        if (wizardOk) {
            std::string friendly = j->name;
            for (auto& ch : friendly)
                if (ch == ',') ch = ';';
            std::string mapping = j->guid + "," + friendly + ",platform:Linux";
            std::string summary;
            for (int i = 0; i < kStepCount; i++) {
                if (!caps[i].ok) continue;
                // 不留末尾逗号：个别 SDL 版本的映射解析器对空项报错
                mapping += "," + std::string(kSteps[i].key) + ":" + codeFor(kSteps[i], caps[i]);
                summary += std::string(kSteps[i].key) + "=" + codeFor(kSteps[i], caps[i]) + " ";
            }
            in.generatedMapping = mapping;
            in.mappingSummary = trim(summary);
            in.mappedJoy = j->id;
            int res = SDL_GameControllerAddMapping(mapping.c_str());
            logInfo("SDL_GameControllerAddMapping -> %d (%s)", res, res >= 0 ? "ok" : SDL_GetError());
            r.add("input", "mapping_generated", "映射向导生成 SDL 映射", res >= 0 ? Status::Pass : Status::Fail,
                  res >= 0 ? in.mappingSummary : std::string("SDL_GameControllerAddMapping failed: ") + SDL_GetError());
            // 用新映射重新打开为 GameController
            if (j->gc) SDL_GameControllerClose(j->gc);
            j->gc = SDL_GameControllerOpen(j->deviceIndex);
            for (int i = 0; i < SDL_NumJoysticks() && !j->gc; i++) {
                if (SDL_JoystickGetDeviceInstanceID(i) == j->id) j->gc = SDL_GameControllerOpen(i);
            }
            r.info("input", "输入设备 (SDL)", "向导生成的映射行", mapping);
            std::string path = joinPath(app.outDir, "gamecontrollerdb.txt");
            if (writeFile(path, mapping + "\n")) r.info("input", "输入设备 (SDL)", "gamecontrollerdb.txt", path);
            else logWarn("cannot write %s", path.c_str());
        } else {
            r.add("input", "mapping_generated", "映射向导生成 SDL 映射", Status::Skip, "向导被中止或超时");
        }
    } else {
        // 没走进向导的两种情况要分开写：--auto 根本不等按键，不是用户跳过的；交互模式下才是用户长按跳过
        r.add("input", "mapping_generated", "映射向导生成 SDL 映射", Status::Skip,
              app.interactive() ? "用户跳过（或 SDL 内置映射已可用）" : "非交互模式");
    }

    // ---- C. 映射验证：按下每个控件一次，观察逻辑状态是否出现
    SDL_GameController* gc = nullptr;
    std::string verifySource;
    for (auto& jj : in.joys) {
        if (jj.gc) {
            gc = jj.gc;
            // 分母 = 当前映射行里实际映射的控件数（向导映射 20 个；已有映射可能不含 MISC1 / 背板按键）
            verifySource = wizardOk ? "向导映射" : ("已有映射：" + jj.mappingSource);
            break;
        }
    }
    if (gc) {
        char* mapStr = SDL_GameControllerMapping(gc);
        std::string mapLine = mapStr ? mapStr : "";
        if (mapStr) SDL_free(mapStr);
        uint64_t target = mappedControls(mapLine);
        int total = target ? popcount64(target) : SDL_CONTROLLER_BUTTON_MAX + SDL_CONTROLLER_AXIS_MAX;
        r.info("input", "输入设备 (SDL)", strprintf("joy#%d 验证用映射", in.joys[0].id), mapLine.empty() ? "(无法读取)" : mapLine);
        bool seenBtn[SDL_CONTROLLER_BUTTON_MAX] = {};
        bool seenAxis[SDL_CONTROLLER_AXIS_MAX] = {};
        int seen = 0;
        double holdStart = -1;
        double deadline = nowSeconds() + (app.interactive() ? 90.0 : 8.0);
        app.holdAbortEnabled = false;
        if (app.onStage) app.onStage("verify", total);
        while (app.frame()) {
            seen = pollLogical(gc, seenBtn, seenAxis, target);
            if (app.hasDisplay) {
                header(app.ui, app.interactive() ? ("VERIFY " + verifySource).c_str() : "MAPPED INPUT (SDL)",
                       strprintf("SEEN %d/%d", seen, total));
                drawLogical(app.ui, gc, 2, seenBtn, seenAxis);
                if (app.interactive())
                    footer(app.ui, {"Press EVERY control once.", "HOLD ANY BUTTON 3s: finish"});
                app.show();
            }
            double now = nowSeconds();
            if (!app.interactive() && now >= deadline) break;
            if (app.interactive()) {
                if (heldButtons(in) > 0) {
                    if (holdStart < 0) holdStart = now;
                    if (now - holdStart >= 3.0) break;
                } else {
                    holdStart = -1;
                }
            }
        }
        app.holdAbortEnabled = true;
        if (app.aborted) return 0;
        Status st = seen >= total ? Status::Pass : seen > 0 ? Status::Warn : Status::Fail;
        if (!app.interactive() && seen == 0) st = Status::Skip;
        r.add("input", "mapping_verified", "映射验证 (" + verifySource + ")", st,
              strprintf("观察到 %d/%d 个逻辑控件有输入", seen, total));
    } else {
        r.add("input", "mapping_verified", "映射验证", Status::Skip, "没有可用的 SDL 映射");
    }

    // ---- D. 震动
    int supported = runHaptic(app, in);
    if (app.aborted) return 0;
    addHapticSummary(r, in.joys.size(), supported);

    if (!in.eventLog.empty()) {
        std::string all;
        for (const auto& l : in.eventLog) all += "  " + l + "\n";
        r.note("原始输入事件（按键 / 帽 / 轴越限，最多 200 条）:\n" + all);
    }
    return 0;
}

}  // namespace probe
