// DUSK PATROL — Phase 0 实机探针：输入探测（原始摇杆 / 双摇杆 / 肩键 / SDL 映射向导 / 震动）
#pragma once

#include <SDL2/SDL.h>

#include <string>
#include <vector>

#include "probe_common.hpp"

namespace probe {

// 一次原始输入（未经 SDL GameController 映射）
struct RawInputEvent {
    enum Type { None = 0, Button, Hat, Axis };
    Type type = None;
    SDL_JoystickID joy = -1;  // 实例 id；键盘合成事件为 -1
    int index = -1;           // 按钮 / 轴 / 帽索引
    int value = 0;            // Button: 1=按下 0=抬起; Hat: SDL_HAT_*; Axis: 原始值
    double t = 0;
    std::string describe() const;
};

struct JoystickInfo {
    SDL_JoystickID id = -1;
    int deviceIndex = -1;
    std::string name;
    std::string guid;
    int nButtons = 0, nAxes = 0, nHats = 0, nBalls = 0;
    bool sdlKnowsMapping = false;     // SDL 当前能识别（映射可能来自固件环境变量，也可能来自 SDL 自带库）
    std::string mappingSource;        // sdlKnowsMapping 时映射的来源
    std::string sdlMapping;           // SDL 当前生效的映射（若有）
    SDL_Joystick* js = nullptr;
    SDL_GameController* gc = nullptr; // 仅在映射验证阶段打开
    std::vector<Uint8> buttons;
    std::vector<Sint16> axes;
    std::vector<Uint8> axisHot;  // 轴是否处于"大幅偏离"状态（事件日志去重用）
    std::vector<Uint8> hats;
    SDL_JoystickGUID rawGuid{};
};

class InputState {
public:
    std::vector<JoystickInfo> joys;
    RawInputEvent last;            // 最近一次原始输入
    int pressCount = 0;            // 任意按键按下次数（"按任意键"用）
    std::string generatedMapping;  // 向导生成的 SDL 映射行
    int mappedJoy = -1;
    std::string mappingSummary;    // 人类可读的捕获结果
    std::vector<std::string> eventLog;  // 原始事件日志（按键 / 帽 / 轴越限），写入报告

    void openAll();
    void closeAll();
    JoystickInfo* find(SDL_JoystickID id);
    // 处理一条 SDL 事件并更新状态；返回 true 表示这是原始输入事件
    bool handleEvent(const SDL_Event& e, double now);
    bool anyButtonHeld() const;
    // 最近 N 秒内没有按键/轴活动
    bool quietFor(double now, double seconds) const { return now - last.t >= seconds; }
};

InputState& inputState();

// 把设备枚举结果写入 report（不需要用户参与）
void inputReportDevices(Report& r);

// 实时视图 + 映射向导（交互模式）+ 震动测试
int runInputProbe(App& app);

}  // namespace probe
