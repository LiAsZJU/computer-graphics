// DUSK PATROL — Phase 0 实机探针：脚本化虚拟手柄（仅本地自检）
// 开发机没有手柄时，用 SDL 的虚拟摇杆接口（SDL 2.0.14+，运行时加载，不影响设备上的旧版 SDL）
// 按固定脚本"按键"，完整走一遍交互式输入流程：实时视图 -> 映射向导 -> 验证 -> 震动。
// 通过 App::onStage 的阶段通知驱动，不依赖时序猜测。
#pragma once

#include <string>

namespace probe {

// 创建虚拟手柄（6 轴 / 15 键 / 1 帽）。SDL 不支持虚拟摇杆时返回 false 并说明原因
bool scriptedPadStart(std::string& err);
// 释放虚拟手柄
void scriptedPadStop();
bool scriptedPadActive();
// 每帧调用：按脚本时间表按下 / 抬起控件
void scriptedPadTick();
// 阶段通知回调，挂到 App::onStage
void scriptedPadStage(const char* stage, int detail);
// 自检结果摘要（用于日志）
std::string scriptedPadSummary();

}  // namespace probe
