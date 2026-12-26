# DUSK PATROL — TrimUI Brick Pro 游戏开发方案

**项目基线**：`nearbycoder/dusk-patrol`，默认分支 `main`<br>
**目标设备**：TrimUI Brick Pro（Allwinner A133P 普通版，不含 Brick Hammer Pro U）<br>
**开发方向**：自由飞行 + 空战 + 任务挑战<br>
**开发规模**：中等规模<br>
**文档版本**：1.0<br>
**日期**：2026-12-22

---

## 1. 项目目标

本项目分为两个连续但独立的工程目标：

1. **原生平台移植**：将现有浏览器版飞行游戏移植到 TrimUI Brick Pro 的 Linux 运行环境。
2. **玩法扩展**：在移植后的飞行引擎上加入任务管理、动态实体、空战、对地攻击、飞行挑战和成绩记录。

第一版交付应是一款可从掌机游戏菜单启动、离线运行、以实体按键操作的原生游戏，而不是依赖浏览器打开 `index.html`。

### 1.1 交付范围

| 模式 / 系统 | 第一版内容 |
|---|---|
| Free Flight | 保留原版自由飞行、三种视角、地形、云层、桶滚、加力和原有导弹行为 |
| Flight Challenge | 2 条检查点路线、计时、精准度、特技评分、奖牌结算 |
| Air Combat | 1 关拦截任务、最多同时 2 架敌机、目标锁定、敌我导弹、伤害和失败判定 |
| Ground Strike | 1 关对地任务、3 个主要地面目标、实体锁定和摧毁反馈 |
| Mission System | 任务简报、目标进度、成功/失败、结算、重开 |
| Records | 本地保存任务完成情况、最佳时间和评级 |
| Platform | Brick Pro 实体控制、音频、暂停、存档和 PortMaster 启动 |

不纳入第一版：联机多人、复杂战役剧情、多机型、武器商店、装备养成、大规模敌机编队和动态天气系统。

---

## 2. 现有仓库基线

当前仓库的主要游戏实现集中在根目录 `index.html`，README 将其描述为约 170 KB 的单文件浏览器飞行游戏。仓库还包含 `site/` 网站资源、`scripts/build-site.sh` 和 GitHub Pages 工作流；当前没有独立的 C++、SDL、CMake 或 PortMaster 原生项目目录。

### 2.1 可复用的现有系统

| 现有模块 | 当前实现 | 原生移植时的处理 |
|---|---|---|
| 飞行模型 | 转向、爬升、俯冲、速度、过载、地形规避、桶滚 | 移植运动方程和状态变量，固定时间步进 |
| 地形 | Worker 生成 2048² 高度场、biome map、阴影数据和 mip 层级 | 移植地形生成和采样；先保持地形形状，再按内存预算优化 |
| 云层 | 独立 Worker 生成 1024² signed height field | 作为可降级渲染层，先保留基础云形和运动 |
| 渲染 | WebGL2 fragment shader Ray Marching、低多边形 Mesh、像素放大和抖动 | 移植到经实机验证的 GLES 后端；不能直接复用浏览器 WebGL 上下文 |
| 相机 | Top-down、Chase、Cockpit 三种相机及平滑过渡 | 移植相机数学和插值逻辑 |
| 武器 | 4 个挂架、自动补充、追踪固定地面位置的导弹 | 保留自由飞行行为，扩展动态实体目标 |
| 特效 | 粒子池、尾迹、爆炸、Decals、水面喷溅 | 移植并降低粒子上限，统一对象池 |
| HUD | Canvas 2D 像素仪表和 HUD | 用 SDL 绘制或 GLES 纹理批量绘制 |
| 音频 | Web Audio 程序化合成音效 | 用 SDL Audio 回调合成，或使用轻量音频混合层 |
| 输入 | 浏览器鼠标、触屏、Gamepad API | 改为 SDL GameController / Joystick 输入 |
| 测试接口 | `window.DUSK` 提供 state、advance、fire、teleport、checkFinite 等接口 | 在原生版本建立等价的 debug/test API 或命令行测试入口 |

关键代码位置：

- [README.md](https://github.com/nearbycoder/dusk-patrol/blob/main/README.md)
- [飞行模型与地形规避](https://github.com/nearbycoder/dusk-patrol/blob/main/index.html#L1933-L2080)
- [相机系统](https://github.com/nearbycoder/dusk-patrol/blob/main/index.html#L2089-L2179)
- [粒子与尾迹](https://github.com/nearbycoder/dusk-patrol/blob/main/index.html#L2181-L2305)
- [导弹、爆炸与地面特效](https://github.com/nearbycoder/dusk-patrol/blob/main/index.html#L2307-L2437)
- [渲染流程](https://github.com/nearbycoder/dusk-patrol/blob/main/index.html#L2975-L3125)
- [输入与控制器](https://github.com/nearbycoder/dusk-patrol/blob/main/index.html#L3314-L3494)
- [主循环和测试接口](https://github.com/nearbycoder/dusk-patrol/blob/main/index.html#L3496-L3705)

### 2.2 必须保留的设计

- 原有像素美术：手工调色板、低分辨率内部渲染、最近邻放大和 Bayer dithering。
- 原有飞行手感：速度变化、银行转弯、爬升/俯冲、桶滚、加力和低空掠水。
- 原有地图气质：秋色湖区、丘陵、山脉、夕阳和积云。
- 自由飞行模式不增加生命值、失败条件或强制任务目标。
- 浏览器版继续保留，不能因为原生移植而破坏 GitHub Pages 网站和 `?attract` 展示功能。

### 2.3 已知需要调整的机制

当前 `missileTarget()` 主要返回地形射线命中点或前方地面坐标；`updateMissiles()` 围绕固定 `tgt` 更新导弹方向。因此它尚不能完整支持追踪移动敌机。

当前 `renderFrame()` 绘制玩家飞机和导弹，但没有完整的通用任务实体渲染层。敌机、雷达站和检查点需要新增实体渲染与碰撞检测。

当前飞行模型会主动执行预测性地形规避，并在触地时修正位置。这适合原版自由飞行，但任务模式必须另外决定伤害和失败规则，不能把自动拉起逻辑误当成碰撞与伤害系统。

---

## 3. Brick Pro 平台方案

### 3.1 硬件基准

普通版 Brick Pro 的公开规格为：Allwinner A133P、四核 Cortex-A53、PowerVR GE8300、1 GB LPDDR3、1024×768 60 Hz 4:3 屏幕、Linux 4.9。开发目标不包括采用 Snapdragon SoC 的 Brick Hammer Pro U。

参考：

- [TrimUI 官方 Brick Pro 规格](https://trimui.net/products/trimui-brick-pro)
- [TrimUI Brick Pro 规格详情](https://www.trimuistore.com/products/trimui-brick-pro-handheld-game-console)

### 3.2 推荐技术路线

首选方案：

| 层次 | 技术 | 作用 |
|---|---|---|
| 语言 | C++17（以目标工具链实际支持为准） | 游戏逻辑、实体、飞行模拟 |
| 窗口 / 输入 | SDL2 | 屏幕、按键、摇杆、生命周期 |
| 图形接口 | EGL + OpenGL ES 3.x（需实机验证） | 地形、飞机、导弹、粒子和 HUD |
| 音频 | SDL2 Audio | 引擎、导弹、爆炸、UI 音效 |
| 配置 | JSON 或轻量自定义文本格式 | 任务定义和参数 |
| 存档 | 本地文件 | 成绩和解锁状态 |
| 发布 | PortMaster 包 | 从掌机前端启动游戏 |

不建议把 Chromium、桌面浏览器或完整 Web Runtime 打包进 1 GB 内存设备；这会引入额外运行时和内存负担，也不能解决 WebGL2 与目标图形驱动的兼容问题。

### 3.3 图形 API 风险与决策门

GE8300 芯片本身具有 OpenGL ES 3.x 能力，但游戏实际可用的 API 取决于固件内核驱动、用户态 PowerVR 驱动、EGL 实现以及 PortMaster 运行时。PortMaster 通用说明也指出，多数受支持固件并不提供完整桌面 OpenGL / X11 / Weston 环境，常见基线是 OpenGL ES 2；GL4ES 只能部分模拟较旧的桌面 OpenGL 功能。

参考：

- [Imagination GE8300 API 支持](https://www.imaginationtech.com/product/ge8300/)
- [PortMaster 开发与移植说明](https://portmastergames.com/porting)
- [PortMaster GL4ES 说明](https://www.portmastergames.com/porting)

**Phase 0 必须在实机确认以下项目：**

1. `uname -m`、`getconf LONG_BIT`、动态加载器路径和系统 ABI，确定目标二进制是 32 位还是 64 位；不能仅凭 Cortex-A53 支持 AArch64 就推定固件用户态也是 64 位。
2. SDL2 是否能创建 EGL 窗口 / 上下文，查询 `GL_VERSION`、`GL_RENDERER`、`GL_VENDOR` 和扩展列表。
3. 实测 GLES 3.0 核心功能：VAO、FBO、多个颜色附件 / `glDrawBuffers`、实例化绘制、所需纹理格式、shader precision 和最大纹理尺寸。
4. 测试实际屏幕模式、垂直同步、音频设备、实体按键和摇杆映射。
5. 从 PortMaster 启动脚本启动最小程序，确认动态库路径、退出回到前端和日志输出正常。

决策规则：

- **实机可用 GLES 3.0 或更高版本**：继续移植现有 WebGL2 管线。WebGL2 与 GLES3 的 API 概念接近，但 shader、上下文创建、资源管理和状态处理仍需改写与验证。
- **只能稳定使用 GLES 2.0**：不要硬套当前 Ray Marching 管线。应另做简化渲染后端，取消或替换多渲染目标和实例化等功能，并评估地形渲染是否改为分块高度网格 / 低分辨率高度图。此路线需要重新评估画面效果和工作量。
- **SDL2 / EGL 驱动不稳定**：先解决固件和运行环境问题，不开始完整玩法移植。

不能以芯片规格表代替实机驱动验证。

### 3.4 固件与 PortMaster

建议先选一个开发基准环境，不在第一阶段同时兼容所有固件。当前 SpruceOS 支持列表将 TrimUI Brick Pro 标记为 Stable，可作为优先验证对象；仍需在实际设备上确认 PortMaster 是否正常安装、启动及可使用所需 SDL/EGL 库。

参考：

- [SpruceOS Supported Devices](https://github.com/spruceUI/spruceOS/wiki/Supported-Devices)
- [SpruceOS Releases](https://github.com/spruceUI/spruceOS/releases)
- [PortMaster Packaging Guide](https://portmastergames.com/packaging)

第一版先支持一个明确的 Brick Pro 固件 / PortMaster 组合。后续再根据测试结果增加其他固件配置。不要在尚未验证的情况下承诺原厂系统、ChaOS、SpruceOS 全部兼容。

---

## 4. 画面、性能和内存目标

### 4.1 分辨率策略

屏幕为 1024×768，正好 4:3。建议内部渲染分辨率做成可配置项：

| 档位 | 内部分辨率 | 放大倍率 | 用途 |
|---|---:|---:|---|
| High | 320×240 | 3× | 首选画质测试；居中显示并保留边缘留白 |
| Low | 256×192 | 4× | 性能降级；整屏整数倍放大 |

先验证 320×240；当 GPU 帧时间不稳定时切换 256×192。最终参数由实机测量确定，不把配置值当作性能保证。

### 4.2 帧率与模拟

- 第一版目标为稳定 30 FPS；60 FPS 作为优化目标，不作为首发验收前提。
- 飞行模拟采用固定时间步进（建议 60 Hz 或沿用现有 1/90 s 子步进），渲染与模拟分离。
- `dt` 设置上限，防止切出游戏或系统暂停后出现超大步进。
- 暂停时停止任务计时、AI、导弹、粒子和成绩计时；恢复时重新初始化时间戳。
- 任务和战斗逻辑使用模拟时间，不混用墙上时钟。

### 4.3 性能策略

建议初始测试上限：

- 同屏敌机：2 架；
- 地面目标：3–6 个；
- 粒子池：先测试 1,500–2,500 个，再按帧时间调整；
- 飞行挑战检查点：每条路线 6–8 个；
- 战斗导弹：同时存在数量设置硬上限；
- 实体更新使用预分配对象池，避免高频分配。

地形先移植原算法，性能分析后再决定是否把高度场从 2048² 降到 1024²。优先减少 Ray Marching 步数、云层采样和远距离阴影成本，不应在尚未测量前大幅改变地形生成算法。

建议第一版过程内存目标暂定在 300 MB 左右，并保留系统 / 前端余量；实机 RSS、GPU 内存和峰值情况是最终依据。

---

## 5. 游戏玩法设计

### 5.1 Free Flight — 自由飞行

定位：保留原版核心体验，不增加战斗失败机制。

- 保留自动巡航、接管控制、三种视角、加力、桶滚和低空掠水。
- 保留原有四枚导弹挂架及自动补充。
- 不显示任务目标、生命值和倒计时。
- 不因撞击或低空飞行结束游戏。
- 可以增加一个可选的简洁导航 / 任务入口，但不能改变默认 HUD 的克制风格。

验收重点是飞行手感、地形视觉和控制响应接近浏览器基线。

### 5.2 Flight Challenge — 飞行挑战

第一版制作两条路线：

**Route A：Sunset Run**

- 6 个连续环形检查点；
- 路线以中高度飞行和宽转弯为主；
- 目标是熟悉方向控制和检查点判定。

**Route B：Lake Skimmer**

- 8 个检查点；
- 部分路线贴近湖面和山谷；
- 通过低空飞行和高速转弯获得额外风格分。

每个检查点记录 `position`、`normal`、`radius`、`passed`。穿越判定必须使用玩家上一帧和当前帧的位置，检测线段是否穿过环所在平面，再判断交点是否落在有效半径内，避免高速飞行时漏判。

评分维度：

- Time：完赛时间；
- Precision：漏过检查点、偏离航线和检查点中心偏差；
- Style：桶滚、低空、水面掠过等动作。

最终给出 S/A/B/C 评级和铜 / 银 / 金牌。第一版不做复杂全球排行榜，只保存在本地。

### 5.3 Air Combat — 空战拦截

第一关：`FIRST CONTACT`。

流程：

1. 玩家进入任务区域；
2. HUD / 雷达提示发现敌机；
3. 玩家选择目标并保持锁定；
4. 发射导弹，敌机尝试规避；
5. 敌机可向玩家发射少量导弹；
6. 玩家击落两架敌机并存活后任务成功。

敌机使用轻量有限状态机：

- `PATROL`：沿预设方向巡逻；
- `INTERCEPT`：发现玩家后调整航向接近；
- `ATTACK`：满足距离和角度条件时攻击；
- `EVADE`：检测到来袭导弹后进行转向和爬升 / 俯冲；
- `DISENGAGE`：离开作战区域或短暂重置状态。

敌机不复制玩家完整飞行模拟器，使用简化的速度、转向率、高度和加速度约束。

初始调参建议（需实测）：

| 参数 | 初值 |
|---|---:|
| 同屏敌机 | 2 |
| 玩家生命值 | 100 |
| 单枚导弹命中伤害 | 35 |
| 最大锁定距离 | 3,200 m |
| 最小锁定距离 | 300 m |
| 锁定半角 | 10° |
| 锁定持续时间 | 1.0 s |

锁定条件：目标在有效距离内、位于机头前方角度范围、没有地形遮挡。HUD 显示目标编号、距离、敌我状态和锁定进度。

### 5.4 Ground Strike — 对地攻击

第一关包含三个地面目标：雷达站、通信设施、防空阵地。

- 目标由程序化低多边形几何构成；
- 每个目标具有坐标、类型、生命值和 destroyed 状态；
- 玩家通过目标锁定和导弹攻击摧毁目标；
- 命中后调用既有爆炸、粒子和 Decal 系统；
- 被摧毁目标不能重复计分；
- 全部目标摧毁后任务完成。

第一版不做复杂建筑倒塌、零件破坏或地面单位 AI。

### 5.5 任务循环

统一游戏流程：

`模式 / 任务选择 → Briefing → Playing → Success / Failed → Debrief → Retry / Menu`

每个任务具有清晰的主目标和可选评分条件。Free Flight 不进入该生命周期。

---

## 6. 原生程序架构

### 6.1 代码组织

保留根目录 `index.html` 和现有网站构建方式，新增独立的 `native/`：

```text
dusk-patrol/
├── index.html                 # 原浏览器版本，继续维护
├── README.md
├── site/                      # 现有网站
├── scripts/                   # 现有网站构建脚本
├── native/
│   ├── CMakeLists.txt
│   ├── src/
│   │   ├── main.cpp
│   │   ├── platform/           # SDL、EGL、输入、音频、生命周期
│   │   ├── core/               # 时间步进、数学、配置、日志
│   │   ├── simulation/         # 飞行模型、相机、导弹、粒子
│   │   ├── world/              # 高度场、云层、地形采样
│   │   ├── entities/           # 玩家、敌机、目标、检查点
│   │   ├── gameplay/           # 模式、任务、战斗、挑战、评分
│   │   ├── renderer/           # GLES、Mesh、Shader、纹理、后处理
│   │   ├── ui/                 # 菜单、HUD、简报、结算
│   │   └── save/               # 本地记录
│   ├── shaders/
│   └── tests/
├── data/
│   └── missions/
└── port/
    └── dusk-patrol/
        ├── port.json
        ├── README.md
        ├── gameinfo.xml
        ├── screenshot.png
        ├── Dusk Patrol.sh
        └── dusk-patrol/        # 运行时程序及资源
```

该结构用于规划。PortMaster 的最终目录和脚本名称应严格按其当期 Packaging Guide 调整。

### 6.2 模块职责

| 模块 | 职责 |
|---|---|
| Platform | SDL 初始化、窗口 / EGL 上下文、输入、音频、退出恢复 |
| GameController | 模式切换、暂停、重置、游戏状态 |
| FlightSimulation | 玩家飞行物理、相机和地形规避 |
| World | 高度场、云层、地形查询、地图周期坐标 |
| EntityManager | 动态实体生命周期、对象池和空间查询 |
| CombatSystem | 锁定、导弹目标、碰撞、伤害和摧毁 |
| EnemyAI | 敌机状态机和简化飞行 |
| ChallengeSystem | 检查点、计时、特技检测和评分 |
| MissionManager | 任务定义、目标进度、成功 / 失败 |
| Renderer | 地形、飞机、导弹、实体、粒子和后处理 |
| HUD / UI | 掌机菜单、任务提示、雷达、锁定、结算 |
| SaveSystem | 本地成绩和解锁记录 |

不引入完整 ECS 框架。第一版实体数量有限，普通对象数组、稳定 ID 和对象池足够。

### 6.3 渲染迁移

优先复现现有渲染顺序：

1. 飞机阴影 / 任务对象阴影；
2. 地面 Decals；
3. 地形和云层；
4. 玩家飞机、敌机和导弹 Mesh；
5. 粒子、尾迹和爆炸；
6. HUD / Cockpit 合成；
7. 最近邻整数倍放大。

建议先实现 `renderEntities()`，统一绘制玩家以外的实体。新模型全部程序化生成，复用低多边形三色材质、调色板和像素轮廓效果。

实体坐标需要适配现有周期地图。相机附近的位置应先转换为最短周期偏移，再转为相机相对坐标，避免地图边界附近物体跳变或消失。

### 6.4 实体与导弹模型

统一实体基础数据：

```cpp
struct Entity {
    EntityId id;
    EntityType type;
    Vec3 position;
    Vec3 velocity;
    float radius;
    float health;
    EntityState state;
    bool active;
};
```

导弹支持两类目标：

- `WorldPoint`：固定世界坐标，供自由飞行模式原有导弹使用；
- `EntityTarget`：通过稳定 `targetId` 每帧读取目标位置，供任务模式空空 / 空地攻击使用。

导弹目标被摧毁或失效后，停止主动追踪并按设计继续飞行至超时或撞地。命中检测优先使用导弹上一帧到当前帧的线段与实体包围球 / 包围盒相交，避免高速目标穿透。

### 6.5 游戏状态

建议将状态分为两层：

- App State：`MENU`、`BRIEFING`、`PLAYING`、`PAUSED`、`DEBRIEF`；
- Mission State：`IDLE`、`ACTIVE`、`SUCCESS`、`FAILED`。

Free Flight 是独立模式，不使用 Mission Failure。

任务重启必须清理敌机、目标、检查点、导弹目标引用、计时、分数和任务专属特效，不重新生成地形和云层。

---

## 7. 掌机操作设计

推荐初始按键布局：

| 按键 | 功能 |
|---|---|
| 左摇杆 | 转向、爬升 / 俯冲 |
| RT | Afterburner |
| A | 发射导弹 |
| X | 切换锁定目标 |
| 按住 LT | 进入 / 维持目标锁定（可在设置中调整） |
| B | 桶滚 |
| LB / RB | 左 / 右桶滚 |
| Y | 切换视角 |
| Start | 暂停 / 确认 |
| Select | 返回 / 打开辅助信息 |
| 方向键 | 菜单导航、任务选择 |
| L3 / R3 | 可选辅助操作，默认不绑定关键功能 |

使用 SDL GameController API；对实际设备按键映射做实机验证。若 PortMaster 使用 gptokeyb 映射，则以实际运行方式为准，不能同时造成 SDL 和映射脚本重复触发。

单通道震动马达不能假定支持浏览器版双通道 `dual-rumble`，原生版本提供单通道震动强度和时长适配。

---

## 8. 开发阶段与交付门槛

### Phase 0 — 实机技术验证

目标：确认 Brick Pro 能运行原生图形程序，暂不开发完整游戏。

工作项：

1. 确认固件、系统 ABI、CPU 架构和动态加载器；
2. 建立 SDL2 + EGL 最小程序；
3. 输出 GL vendor / renderer / version / extensions；
4. 验证 FBO、多颜色附件、VAO、实例化绘制和纹理格式；
5. 显示 320×240 像素画面并做最近邻放大；
6. 测试 ABXY、方向键、肩键、双摇杆、音频和震动；
7. 验证 PortMaster 启动、退出和日志。

**交付**：设备能力报告、最小可运行包、帧时间基线。<br>
**通过条件**：SDL2/EGL 稳定创建上下文；目标图形功能满足渲染迁移方案；掌机能正常启动和返回前端。

### Phase 1 — 原生飞行核心

工作项：

1. C++ 飞行数学、速度和地形规避；
2. 地形数据生成 / 加载、采样和周期坐标；
3. 地形、云层、玩家飞机、三种相机；
4. 桶滚、加力、导弹、粒子、尾迹和音效；
5. 固定时间步进、暂停和设备输入。

**交付**：原生 Free Flight。<br>
**通过条件**：10 分钟连续飞行无崩溃；飞行速度和转弯手感接近浏览器基线；切换视角正常；无明显地形穿帮和持续帧时间尖峰。

### Phase 2 — 基础游戏框架与挑战

工作项：

1. App State / Mission State；
2. MissionManager 和 JSON 任务配置；
3. 检查点环 Mesh 与高速穿越检测；
4. 计时、评分、奖牌和结算；
5. 两条飞行挑战路线。

**交付**：可完整完成、结算和重开的 Flight Challenge。<br>
**通过条件**：检查点不会高速漏判；任务顺序正确；暂停不计时；重开后状态完全清零。

### Phase 3 — 实体、武器与战斗

工作项：

1. EntityManager、稳定 ID 和对象池；
2. 敌机及地面设施程序化 Mesh；
3. 实体碰撞与伤害；
4. 动态目标锁定和 HUD；
5. 导弹追踪实体；
6. 敌机 Patrol / Intercept / Attack / Evade AI；
7. 玩家生命值、敌机摧毁和失败状态。

**交付**：一关 Air Combat 和一关 Ground Strike。<br>
**通过条件**：目标锁定、命中、伤害、摧毁和任务完成逻辑一致；实体销毁后没有悬空引用；敌我导弹行为正确。

### Phase 4 — 完善、性能和打包

工作项：

1. 任务菜单、简报、HUD 和结算界面；
2. 本地成绩存档；
3. 性能剖析和渲染降级策略；
4. 长时间运行和异常退出测试；
5. PortMaster 目录、脚本、元数据和截图；
6. 真实设备完整回归。

**交付**：可从设备菜单启动的第一版 PortMaster 游戏包。<br>
**通过条件**：离线运行，不依赖开发机环境；可启动、暂停、保存、重开和退出；连续游戏无明显内存增长和崩溃。

---

## 9. 测试与验收标准

### 9.1 平台兼容

- [ ] 在指定 Brick Pro 固件上通过 PortMaster 启动。
- [ ] SDL2、EGL 和 GLES 信息写入诊断日志。
- [ ] 屏幕比例、方向、显示区域和整数倍像素放大正确。
- [ ] 实体按键和两个摇杆全部正确映射。
- [ ] 音频输出、暂停静音和退出清理正常。
- [ ] 无网络请求即可完成游戏。

### 9.2 游戏功能

- [ ] Free Flight 保留原版飞行操作和三种视角。
- [ ] 自由飞行不触发生命值耗尽或任务失败。
- [ ] 两条挑战路线均可完成并保存成绩。
- [ ] 检查点使用线段穿越检测，不因高速移动漏判。
- [ ] 空战任务能锁定、发射、命中并摧毁敌机。
- [ ] 敌机能执行巡逻、拦截、攻击和规避。
- [ ] 对地目标能被锁定和摧毁。
- [ ] 玩家生命值归零后进入失败结算。
- [ ] 任务暂停、重开和返回菜单没有状态残留。

### 9.3 性能和稳定性

- [ ] 普通场景稳定达到 30 FPS 目标。
- [ ] 2 架敌机、导弹和爆炸同时出现时不发生持续性卡死。
- [ ] 长时间运行 30 分钟无崩溃。
- [ ] 峰值内存留有系统余量，不触发 OOM。
- [ ] 粒子、导弹和实体池有明确上限。
- [ ] 暂停、切出、恢复后模拟时间不跳跃。
- [ ] 地图周期边缘实体渲染和碰撞正常。

### 9.4 自动化测试接口

保留浏览器版 `window.DUSK` 作为原版回归参考；原生版本建立类似测试接口，例如：

```cpp
GameDebug::state();
GameDebug::startMission("first-contact");
GameDebug::spawnTestEnemy(...);
GameDebug::setTarget(id);
GameDebug::advance(seconds);
GameDebug::checkFinite();
GameDebug::lastImpact();
```

同时建立独立单元测试：

- 固定时间步进一致性；
- 航向和速度积分；
- 地形高度采样和周期坐标；
- 导弹与目标线段碰撞；
- 检查点平面穿越；
- 任务状态转移和评分；
- 存档读写及损坏恢复。

实机验收不能只依赖桌面模拟器或静态代码检查。

---

## 10. 风险与范围控制

| 风险 | 影响 | 应对 |
|---|---|---|
| Brick Pro 固件 GLES 版本不足 | 当前 WebGL2 管线无法直接映射 | Phase 0 验证；预备 GLES2 简化后端评估 |
| PowerVR 用户态驱动问题 | EGL 初始化、shader 或 FBO 失败 | 固件实测；将 GPU 能力和系统库写入诊断报告 |
| 单文件 JS 结构难以直接移植 | 代码不能直接复用 | 保留 Web 版本，C++ 按模块重新实现和测试 |
| Ray Marching 负载高 | 帧率低、发热和耗电 | 降低内部像素数、步数、云层和阴影质量 |
| 1 GB RAM | 高度场、纹理和对象池挤占内存 | 先测真实峰值；对象池和纹理预算；必要时降低地图数据规模 |
| 任务系统侵入旧飞行模型 | 自由飞行回归 | 模式隔离；不修改自由飞行原有失败规则 |
| PortMaster / 固件差异 | 不同系统启动行为不同 | 第一版只承诺一个经过实机验证的固件组合 |

---

## 11. 推荐实施顺序

必须遵循以下顺序：

1. **先做设备技术探针**，确认 SDL2、EGL、GLES、ABI 和输入。
2. **再完成原生 Free Flight**，先验证移植可行性和飞行手感。
3. **再做任务系统和 Flight Challenge**，建立游戏循环。
4. **再做实体和武器系统**，让导弹支持动态目标。
5. **最后加入敌机 AI、Ground Strike 和完整结算**。

不建议一开始同时让 Agent 改造飞行物理、Ray Marching shader、导弹、敌机和 UI。每个阶段必须产出可运行版本，并通过对应验收标准后再进入下一阶段。

## 12. 最终技术决策摘要

| 项目 | 决策 |
|---|---|
| 目标硬件 | TrimUI Brick Pro（A133P / GE8300 / 1 GB RAM） |
| 发布形态 | Linux 原生游戏，优先 PortMaster |
| 语言 | C++17（以实际交叉工具链为准） |
| 输入 / 音频 | SDL2 |
| 图形 | EGL + GLES 3.x 优先，需实机验证；不满足时重评 GLES2 简化后端 |
| 内部渲染 | 320×240 首测，256×192 降级 |
| 帧率目标 | 稳定 30 FPS，60 FPS 非首发硬指标 |
| 保留内容 | 像素风、飞行手感、程序化地形、三种视角、原有自由飞行 |
| 新增内容 | 两条飞行挑战、一关空战、一关对地攻击、任务结算和本地记录 |
| 代码策略 | 根目录浏览器版本不动，新增 `native/` 和 `port/` |
| 首要风险 | 固件用户态 GLES / EGL 驱动实际能力 |

**项目第一项正式交付物不是完整游戏，而是 Brick Pro 实机平台验证报告和最小 SDL2/EGL 图形程序。只有这一步通过，才进入完整原生移植。**

---

## 参考资料

### 项目代码

- [DUSK PATROL GitHub Repository](https://github.com/nearbycoder/dusk-patrol)
- [README.md](https://github.com/nearbycoder/dusk-patrol/blob/main/README.md)
- [index.html](https://github.com/nearbycoder/dusk-patrol/blob/main/index.html)

### 设备与图形技术

- [TrimUI Brick Pro Official Product Page](https://trimui.net/products/trimui-brick-pro)
- [Imagination PowerVR GE8300](https://www.imaginationtech.com/product/ge8300/)
- [Allwinner A133 Product Page](https://www.allwinnertech.com/index.php?c=product&id=93)

### 固件与发布

- [SpruceOS Supported Devices](https://github.com/spruceUI/spruceOS/wiki/Supported-Devices)
- [SpruceOS Releases](https://github.com/spruceUI/spruceOS/releases)
- [PortMaster Porting Guide](https://portmastergames.com/porting)
- [PortMaster Packaging Guide](https://portmastergames.com/packaging)
