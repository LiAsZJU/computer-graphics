// DUSK PATROL — Phase 0 实机探针：脚本化虚拟手柄实现（仅本地自检）
#include "selftest_pad.hpp"

#include <SDL2/SDL.h>

#include <cstring>
#include <vector>

#include "probe_common.hpp"

namespace probe {
namespace {

// 虚拟手柄布局：15 键（0..14）、1 帽（0）、6 轴（0=leftx 1=lefty 2=rightx 3=righty 4/5=扳机）
constexpr int kPadButtons = 15, kPadAxes = 6, kPadHats = 1;
constexpr Sint16 kStick = 30000;

// 一次"按下"：kind 0 = 按钮，1 = 轴，2 = 帽
struct Action {
    int kind;
    int index;
    int value;  // 按下时的值；抬起时按钮 / 轴回 0，帽回 SDL_HAT_CENTERED
};

// 与 input_probe.cpp 的向导步骤顺序一一对应：a b x y L1 R1 L2 R2 back start L3 R3 dpup dpdown dpleft dpright leftx lefty rightx righty
const Action kActions[] = {
    {0, 0, 1},  {0, 1, 1},  {0, 2, 1},  {0, 3, 1},  {0, 4, 1},
    {0, 5, 1},  {0, 6, 1},  {0, 7, 1},  {0, 8, 1},  {0, 9, 1},
    {0, 10, 1}, {0, 11, 1}, {2, 0, SDL_HAT_UP}, {2, 0, SDL_HAT_DOWN}, {2, 0, SDL_HAT_LEFT},
    {2, 0, SDL_HAT_RIGHT}, {1, 0, kStick}, {1, 1, static_cast<int>(-kStick)}, {1, 2, kStick}, {1, 3, static_cast<int>(-kStick)},
};
constexpr int kActionCount = static_cast<int>(sizeof(kActions) / sizeof(kActions[0]));

struct Scheduled {
    double at;
    int action;
    bool press;
};

typedef int (*FnAttach)(int type, int naxes, int nbuttons, int nhats);
typedef int (*FnDetach)(int device_index);
typedef int (*FnSetAxis)(SDL_Joystick* joystick, int axis, Sint16 value);
typedef int (*FnSetButton)(SDL_Joystick* joystick, int button, Uint8 value);
typedef int (*FnSetHat)(SDL_Joystick* joystick, int hat, Uint8 value);

struct Pad {
    void* sdl = nullptr;
    FnAttach attach = nullptr;
    FnDetach detach = nullptr;
    FnSetAxis setAxis = nullptr;
    FnSetButton setButton = nullptr;
    FnSetHat setHat = nullptr;
    int deviceIndex = -1;
    SDL_Joystick* js = nullptr;
    std::vector<Scheduled> queue;
    int stage = -1;          // 0 live, 1 wizard, 2 verify, 3 haptic
    int presses = 0;         // 已执行的按下次数（自检摘要用）
    bool finalHold = false;  // 验证阶段末尾的长按已排入
};
Pad P;

void apply(const Action& a, bool press) {
    if (!P.js) return;
    switch (a.kind) {
        case 0: P.setButton(P.js, a.index, press ? static_cast<Uint8>(a.value) : 0); break;
        case 1: P.setAxis(P.js, a.index, press ? static_cast<Sint16>(a.value) : 0); break;
        default: P.setHat(P.js, a.index, press ? static_cast<Uint8>(a.value) : SDL_HAT_CENTERED); break;
    }
}

// 排入一次"按下 hold 秒后抬起"
void schedulePress(double at, int action, double hold) {
    P.queue.push_back({at, action, true});
    P.queue.push_back({at + hold, action, false});
}

}  // namespace

bool scriptedPadStart(std::string& err) {
    for (const char* name : {"libSDL2-2.0.so.0", "libSDL2.so"}) {
        P.sdl = SDL_LoadObject(name);
        if (P.sdl) break;
    }
    if (!P.sdl) {
        err = "SDL_LoadObject(libSDL2) failed";
        return false;
    }
    P.attach = reinterpret_cast<FnAttach>(SDL_LoadFunction(P.sdl, "SDL_JoystickAttachVirtual"));
    P.detach = reinterpret_cast<FnDetach>(SDL_LoadFunction(P.sdl, "SDL_JoystickDetachVirtual"));
    P.setAxis = reinterpret_cast<FnSetAxis>(SDL_LoadFunction(P.sdl, "SDL_JoystickSetVirtualAxis"));
    P.setButton = reinterpret_cast<FnSetButton>(SDL_LoadFunction(P.sdl, "SDL_JoystickSetVirtualButton"));
    P.setHat = reinterpret_cast<FnSetHat>(SDL_LoadFunction(P.sdl, "SDL_JoystickSetVirtualHat"));
    if (!P.attach || !P.detach || !P.setAxis || !P.setButton || !P.setHat) {
        err = "运行中的 SDL 不提供虚拟摇杆接口（需要 SDL 2.0.14+）";
        return false;
    }
    // 1 = SDL_JOYSTICK_TYPE_GAMECONTROLLER
    P.deviceIndex = P.attach(1, kPadAxes, kPadButtons, kPadHats);
    if (P.deviceIndex < 0) {
        err = std::string("SDL_JoystickAttachVirtual failed: ") + SDL_GetError();
        return false;
    }
    P.js = SDL_JoystickOpen(P.deviceIndex);
    if (!P.js) {
        err = std::string("SDL_JoystickOpen(virtual) failed: ") + SDL_GetError();
        P.detach(P.deviceIndex);
        P.deviceIndex = -1;
        return false;
    }
    P.stage = -1;
    P.presses = 0;
    P.finalHold = false;
    P.queue.clear();
    logInfo("scripted pad: virtual joystick attached (device %d, %d buttons / %d axes / %d hats)", P.deviceIndex, kPadButtons, kPadAxes, kPadHats);
    return true;
}

void scriptedPadStop() {
    if (P.js) {
        SDL_JoystickClose(P.js);
        P.js = nullptr;
    }
    if (P.deviceIndex >= 0 && P.detach) {
        P.detach(P.deviceIndex);
        P.deviceIndex = -1;
    }
    if (P.sdl) {
        SDL_UnloadObject(P.sdl);
        P.sdl = nullptr;
    }
    P.queue.clear();
}

bool scriptedPadActive() { return P.deviceIndex >= 0; }

void scriptedPadStage(const char* stage, int detail) {
    double now = nowSeconds();
    if (std::strcmp(stage, "live") == 0) {
        P.stage = 0;
        schedulePress(now + 0.3, 0, 0.15);  // 短按 A：进入向导
    } else if (std::strcmp(stage, "wizard-step") == 0) {
        P.stage = 1;
        if (detail >= 0 && detail < kActionCount) schedulePress(now + 0.25, detail, 0.15);
    } else if (std::strcmp(stage, "verify") == 0) {
        P.stage = 2;
        // 依次按下全部 20 个控件，然后长按 A 3.5 秒结束验证
        double t = now + 0.5;
        for (int i = 0; i < kActionCount; i++, t += 0.35) schedulePress(t, i, 0.15);
        P.queue.push_back({t + 0.3, 0, true});
        P.queue.push_back({t + 3.8, 0, false});
        P.finalHold = true;
    } else if (std::strcmp(stage, "haptic") == 0) {
        P.stage = 3;
    }
}

void scriptedPadTick() {
    if (P.deviceIndex < 0 || P.queue.empty()) return;
    double now = nowSeconds();
    for (size_t i = 0; i < P.queue.size();) {
        if (P.queue[i].at > now) {
            i++;
            continue;
        }
        apply(kActions[P.queue[i].action], P.queue[i].press);
        if (P.queue[i].press) P.presses++;
        P.queue.erase(P.queue.begin() + static_cast<std::ptrdiff_t>(i));
    }
}

std::string scriptedPadSummary() {
    return strprintf("stage=%d presses=%d pending=%zu", P.stage, P.presses, P.queue.size());
}

}  // namespace probe
