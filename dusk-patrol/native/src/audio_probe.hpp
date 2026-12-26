// DUSK PATROL — Phase 0 实机探针：音频探测（设备 / 实际获得的格式 / 程序化播放 / 暂停恢复）
#pragma once

#include "probe_common.hpp"

namespace probe {

// 前置条件：SDL_INIT_AUDIO 已初始化。播放测试约 6 秒；无显示时同样播放（听声音确认）。
void runAudioProbe(App& app);

}  // namespace probe
