# DUSK PATROL — native（Phase 0：Brick Pro 实机探针）

浏览器版 `index.html` 保持独立可用、不做修改。本目录是 TrimUI Brick Pro 原生移植的起点：
**Phase 0 只有一个目标——在真机上把设备能力测清楚**，输出设备能力报告与移植决策依据。
Phase 0 不通过，不进入飞行模型移植。

## 1. 探针做什么

`dusk-patrol-probe` 是一个只依赖 SDL2 + glibc 的单文件可执行程序，在设备上依次执行：

| 阶段 | 内容 | 对应交付 |
|---|---|---|
| 平台 | uname / 固件标识（os-release、设备树机型、固件版本文件）/ ABI（`getconf LONG_BIT`、ELF 解释器、运行时 glibc）/ CPU / 内存 / 显示节点 / PortMaster 目录 / 运行库 / 输入设备（含 evdev 力反馈、GPIO 震动节点）/ ALSA 配置 / 电源 | 设备能力报告 |
| SDL2 | 全子系统初始化、窗口 + GLES 上下文、视频 / 音频驱动、显示模式 | SDL2 程序能启动并退出 |
| EGL / GLES | 厂商 / 渲染器 / 版本 / 扩展、EGL 配置、精度、各能力的可用性表；**实际加载的** SDL2 / EGL / GLES 库文件与已映射的图形库 | GPU 能力报告 |
| GLES 功能测试 | 浏览器版 WebGL2 管线用到的每一项：`#version 300 es` 着色器（highp、uint 位运算、`texelFetch`、`textureLod`、`gl_FragDepth`）、VAO、实例化、MRT、深度测试、`blendEquation(MAX)`、裁剪、各类 FBO 格式（RGBA8 / R8 / RG16F / R32F / DEPTH24…）、`texStorage2D` 多级上传、浮点纹理线性过滤、NPOT REPEAT、缓冲区映射、导数、discard、GPU 计时 | GLES 渲染验证 |
| 显示 | 320×240 @3× 与 256×192 @4× 整数倍最近邻放大的读回校验（色条通道顺序、1px 细节、严格最近邻、留白），并在屏幕上展示供人眼确认 | 像素画面正确 |
| 输入 | 原始 SDL 摇杆实时视图 → **映射向导**（20 步：A/B/X/Y、L1/R1/L2/R2、Back/Start、L3/R3、方向键、双摇杆）→ 生成 SDL 映射行 → **验证** → 震动（SDL Haptic 与 GPIO 两条路） | 按键映射 |
| 音频 | 回调合成音调 / 扫频 / 噪声（约 6 秒），暂停 / 恢复，22.05k 单声道与 44.1k 立体声 | 音频验证 |
| 性能 | 与浏览器版 `FS_WORLD` 同构的压力着色器（200 步地形 + 140 步云层遍历、`gl_FragDepth`、MRT、Bayer 抖动），7 个档位的帧时间统计 + GPU 时间 + 温度；按**完整游戏的帧预算**给出推荐档位 | 降级策略依据 |
| 稳定性 | 所有测试结束后把窗口与上下文彻底销毁再重建 3 次（`context_stability`） | "SDL2/EGL 稳定创建上下文" |

每项检查都有状态：`PASS` / `FAIL` / `WARN` / `SKIP` / `INFO`，全部读回验证都不依赖人眼；报告末尾给出**自动判定**
（GLES3 路线可行 / 有缺口 / GLES2 路线 / 显示栈不可用 / 测试不完整）。读报告的三条规则：

1. **带 ★ 前缀的检查项是浏览器版 WebGL2 管线的硬性依赖，即移植门槛。** 门槛项只有 PASS 才算通过，
   `FAIL ★` / `SKIP ★` / `WARN ★` 都算未通过；摘要里给出"通过 X / 未通过 Y"的合计。
2. **没测不等于通过。** 摘要第一行是「运行完整性」：有阶段被 `--skip` 跳过、没有窗口、中途被中止，或者映射向导没有
   生成映射（`--auto` 模式、用户跳过、没有检测到摇杆）时，它是 WARN，自动判定以「测试不完整」开头，报告末尾有各阶段的
   执行情况表。GLES 功能测试没跑完时不出渲染路线结论，而是显示「测试不完整，无法判定渲染路线」。
   **实机验收必须是交互模式、不带 `--skip`、不带 `--script` 的完整运行**（即运行完整性 PASS）。
   `--script` 的报告在开头和自动判定里都标着「开发机脚本化自检」，它用虚拟手柄代替真实输入，不能当实机报告用。
3. **性能推荐按完整游戏的帧预算。** 压力着色器只包含地形与云层，完整游戏还有材质 / 水面 / 阴影、飞机与特效、
   HUD 与合成、飞行模拟。所以推荐的是第一个 p95 落在**场景预算**（默认 20 ms，即 33.4 ms 里留给地形 + 云层的部分）内的档位；
   一个都没有时说明"只看压力着色器自身可行的最高档位"，并明确这不足以让完整游戏守住 30 FPS。
   采样不足 10 帧的档位不参与推荐；预热不计入采样窗口。预算分配是初始建议，需实机校准。

### 针对未知设备的几条保护

- **卡死看门狗**：同步的驱动调用（压力着色器编译、上下文重建）可能不返回。调用前先把报告写一份检查点，
  再设 `SIGALRM`（编译 180 秒 / 重建 30 秒）；超时则在 `probe.log` 写一行 `[WATCHDOG] …` 并以退出码 3 结束，
  前端能收回控制权，已采集的结果不丢。
- **着色器编译回退**：压力着色器编译失败时按 200/140 → 96/64 → 48/32 逐级降低循环上限重试；
  实际步数由 uniform 控制，降级版至少还能测低步数档位（此时 `stress_shader` 记 WARN）。
- **GPIO 震动只在有依据时才写**：TrimUI / SpruceOS 的马达是固件往 `/sys/class/gpio/$RUMBLE_GPIO/value` 写 1 / 0，
  不经 evdev（所以 `SDL_NumHaptics()` 为 0 不代表没有马达）。探针只在固件声明了 `RUMBLE_GPIO` **且该节点已导出**时
  先写 0、再写 1（0.5 秒）、最后写 0 并回读；从不自行导出引脚。不满足条件记 SKIP。
- **映射来源**：报告区分"SDL 已有映射"来自固件 / PortMaster 注入的环境变量（`SDL_GAMECONTROLLERCONFIG(_FILE)`）
  还是 SDL 自带数据库，换固件后映射是否还成立以此为依据。

## 2. 目录结构

```
native/
├── CMakeLists.txt          构建定义（C++17，只链接 SDL2；EGL/GLES 入口点全部运行时加载）
├── src/
│   ├── main.cpp            入口、参数、流程编排、Markdown 报告生成（含检查点）
│   ├── probe_common.*      时间 / 文件 / 日志 / 报告模型 / 像素 UI / 滚动终端 / App / 卡死看门狗
│   ├── platform_probe.*    平台、ABI、PortMaster、运行库（含实际加载路径）、输入设备、GPIO、ALSA、电源、温度
│   ├── graphics_probe.*    上下文建立（SDL 窗口 → 无头 EGL 回退）与彻底销毁、合成输出、能力查询、显示测试、帧时间基线、上下文重建稳定性
│   ├── gl_dyn.hpp          GLES 入口点运行时加载（同一份二进制兼容 ES2 / ES3 设备）
│   ├── gl_util.*           程序构建 / 纯色 quad / FBO / 像素读回与格式转换
│   ├── gl_tests.cpp        GLES 功能测试（逐项读回验证）
│   ├── input_probe.*       原始输入、映射向导、验证、震动（SDL Haptic + GPIO）
│   ├── audio_probe.*       音频回调合成与播放检查
│   ├── selftest_pad.*      开发自检：脚本化 SDL 虚拟手柄（--script）
│   └── ui_font.cpp         8x8 像素字体接入
├── third_party/            Khronos EGL/GLES3 头文件、font8x8（见其 README）
└── docker/
    ├── Dockerfile          Debian bullseye（glibc 2.31）工具链 + 构建 + 本地验证镜像
    ├── build.sh            构建设备二进制、组装 PortMaster 目录、打部署包 zip
    ├── dev.sh              在容器里编译并在 Xvfb + Mesa 软件渲染下运行
    └── tests/              回归测试（见其 README）：lifecycle.sh 入口、报告自洽性核对、设备二进制核对
```

## 3. 构建

需要 Docker Desktop（自带 QEMU，无需本机交叉工具链）。打 zip 需要 `python3` 或 `python`（没有则跳过 zip）。

```bash
# aarch64 + armhf 两个设备架构（默认）；产物在 native/build/package/
native/docker/build.sh all            # 可选参数: arm64 | armhf | amd64

# 国内网络：换 Debian 归档镜像（bullseye 已停止维护，它的包只在 archive.debian.org 及其镜像里；默认源较慢）
DEBIAN_MIRROR=http://mirrors.aliyun.com/debian-archive/debian native/docker/build.sh all
```

产物布局（与 `port/dusk-patrol.sh` 期望的一致）：

```
native/build/
├── dusk-patrol-phase0-port.zip       部署包（.sh 与二进制带可执行位）
└── package/
    ├── dusk-patrol.sh                PortMaster 启动脚本（来自 port/dusk-patrol.sh）
    └── dusk-patrol/
        ├── bin/aarch64/dusk-patrol-probe   64 位 ARM
        └── bin/armhf/dusk-patrol-probe     32 位 ARM (hard-float)
```

构建基线是 **Debian bullseye / glibc 2.31**：设备固件的 glibc 通常 ≥ 2.31，而新版发行版的
glibc 2.34+ 会引入设备上不存在的符号版本，二进制直接起不来。`libstdc++` / `libgcc` 静态链接，
二进制的动态依赖只有 `libSDL2-2.0.so.0` 与 glibc（`libc` / `libm` / `ld`），由设备上的
PortMaster `libs/<arch>/` 或系统目录提供。（查"实际加载的库"用的是 `/proc/self/maps`，不引入 `libdl`。）

不用 Docker、在本机 Linux 上构建：

```bash
sudo apt install build-essential cmake libsdl2-dev
cmake -S native -B native/build -DCMAKE_BUILD_TYPE=Release && cmake --build native/build -j
```

（在 glibc 更新的发行版上构建的二进制只适用于 glibc 不低于构建机的设备，正式发布请用 Docker。）

## 4. 部署到 Brick Pro 并运行

**方式 A：PortMaster（验证启动 / 退出 / 返回游戏列表）**

1. 把 `native/build/package/dusk-patrol.sh` 和 `dusk-patrol/` 整个复制到设备的移植目录，两者同级：
   - SpruceOS（方案里的优先验证固件）：`/mnt/SDCARD/Roms/ports/dusk-patrol/dusk-patrol.sh` 与 `dusk-patrol/`；
   - 经典 PortMaster（ArkOS / muOS / RetroOZ …）：`ports/dusk-patrol/`。
   也可以直接把 `native/build/dusk-patrol-phase0-port.zip` 解压到移植目录（zip 内保留了可执行位）。
2. 确认 `dusk-patrol.sh` 和 `dusk-patrol/bin/<arch>/dusk-patrol-probe` 有可执行位（脚本是 `#!/bin/bash`，
   SpruceOS 用 `setsid` 直接执行它，不经过 `bash xxx.sh`；二进制丢了可执行位时脚本会自己 `chmod +x`）。
   脚本按 `uname -m` 选架构，但那反映的是**内核**位数：选中的二进制没启动时（日志里没有探针首行），
   会自动换包里另一个架构的二进制再试，所以 64 位内核配 32 位用户态也能跑。
3. 在前端的游戏列表里刷新 Ports，启动 **dusk-patrol**。
4. 启动脚本会定位 PortMaster 的 `control.txt` 并导入它给的环境（`ESUDO` / `SDL_GAMECONTROLLERCONFIG` /
   `LD_LIBRARY_PATH` / `PATH` …），把工作目录、`ldd`、输入与 DRI 设备记到 `log.txt`；探针结束后把退出码、
   报告路径和 `gamecontrollerdb.txt` 追加到日志末尾，清屏并 `exit` 探针的退出码 → 前端应回到游戏列表。

默认 SDL2 拿不到窗口时（退出码 1 / 2），脚本会换一套 SDL2 再跑一次，结果写到 `output-alt-sdl/`：
SpruceOS 上自动尝试 `/mnt/SDCARD/spruce/brick/sdl2`（Brick 系的专用构建），其它环境用 `DUSK_SDL_DIR=<目录>` 指定。

**方式 B：SSH 手动运行**

```bash
cd /path/to/ports/dusk-patrol && bash dusk-patrol.sh            # 交互模式（推荐，能做按键映射）
bash dusk-patrol.sh --auto                                       # 不等按键：跳过映射向导
bash dusk-patrol.sh --auto --skip input --es 2                   # 指定请求 GLES2
```

### 交互流程与按键

| 阶段 | 操作 |
|---|---|
| 开场 | 显示 GLES 版本与窗口状态，自动继续 |
| GLES 功能测试 | 自动进行，屏幕滚动显示每项结果 |
| 显示测试 | 肉眼检查色条顺序、1px 网格是否锐利；**长按任意键 1 秒**进入下一档（或等 60 秒） |
| 输入 | **短按任意键**进入映射向导；按提示依次按下 20 个控件（摇杆轴按提示方向推到底）；向导中**长按 A 键 3 秒**可中止 |
| 映射验证 | 把每个控件按一遍，看 `SEEN n/20` 是否涨满；**长按任意键 3 秒**结束 |
| 震动 | SDL Haptic 0.7 秒；固件声明了 `RUMBLE_GPIO` 时再走一次 GPIO 震动 0.5 秒，确认手感 |
| 音频 | 听音调 / 扫频 / 噪声（约 6 秒） |
| 性能 | 先生成数据并编译压力着色器（慢设备上要几秒，屏幕有提示），再测 7 个档位，约 30 秒 |
| 上下文重建 | 窗口与上下文销毁后重建 3 次，约 1 秒 |
| 结束画面 | 显示 PASS/FAIL 统计、报告路径与推荐档位；短按任意键退出 |

随时**长按任意键 5 秒**可中止（退出码 3）；看门狗默认 900 秒。

启动脚本刻意**不启动 gptokeyb / oga_controls**：探针需要读取原始 SDL 摇杆输入来生成映射，
合成的键盘设备会污染结果。因此探针运行期间前端的组合热键不可用，退出靠上面的几种方式。

### 参数与退出码

```
--auto            不等待用户按键（跳过映射向导）
--es 2|3          请求的 OpenGL ES 主版本（默认 3；ES3 完全拿不到上下文时自动以 ES2 重新执行一次）
--no-headless     窗口创建失败时不回退到无头 EGL 上下文
--out DIR         输出目录（默认 <可执行文件>/../../output，其次 ./output、$HOME/dusk-patrol-probe、/tmp/dusk-patrol-probe）
--skip LIST       跳过阶段，逗号分隔：input,audio,perf,gl,display
--watchdog SEC    最长运行秒数（默认 900，0 = 不限）
--script          开发自检：用 SDL 虚拟手柄按脚本驱动交互式输入流程（需要 SDL 2.0.14+）

环境变量（固件 / PortMaster 提供，探针只读取）：PLATFORM、RUMBLE_GPIO、SDL_GAMECONTROLLERCONFIG(_FILE)、
  controlfolder、PORTMASTER_DIR、XDG_DATA_HOME、PORTS_DIR、AUDIODEV …
环境变量（仅开发自检）：DUSK_PROBE_ES、DUSK_PROBE_OUT、DUSK_PROBE_GPIO_ROOT（把 GPIO 节点根目录指到普通目录）、
  DUSK_PROBE_SELFTEST_ALARM=<秒>（验证卡死看门狗：睡 30 秒，应在给定秒数后以退出码 3 结束）、
  DUSK_PROBE_ARCH=<uname -m 的替代值>（让启动脚本以为设备是别的架构，验证架构回退）、
  DUSK_PROBE_PERF_DELAY_MS=<毫秒> 与 DUSK_PROBE_PERF_DELAY_MS_PER_MPIXEL=<毫秒>（给性能测试的每一帧注入耗时，模拟更慢的 GPU）、
  DUSK_PROBE_SCENE_BUDGET_MS=<毫秒>（地形 + 云层的帧预算，默认 20）
```

| 退出码 | 含义 |
|---|---|
| 0 | 完整完成（含有失败项，以报告为准） |
| 1 | SDL 无法初始化 |
| 2 | 完成但只有无头上下文（窗口 / 显示不可用） |
| 3 | 被用户中止、看门狗超时，或驱动调用卡死被 `[WATCHDOG]` 结束（此时报告是检查点，`probe.log` 末尾有说明） |
| 10 | 内部使用（没有任何 GL 上下文，尚未尝试 ES2），正常情况下看不到 |

## 5. 输出

探针在输出目录（启动脚本固定为移植目录下的 `output/`）写三个文件：

| 文件 | 内容 |
|---|---|
| `device-capability-report.md` | 设备能力报告（中文 Markdown）：结论摘要 + 自动判定、系统 / ABI / 运行库 / 输入设备 / ALSA / EGL / GLES / 输入 / 音频 / 帧时间各节、逐项检查表、原始扩展列表与输入事件 |
| `probe.log` | 完整运行日志 |
| `gamecontrollerdb.txt` | 向导生成的 SDL 映射行（形如 `<guid>,<name>,platform:Linux,a:b0,...`），后续原生版直接放进 `gamecontrollerdb.txt` |

启动脚本另写 `log.txt`（脚本日志 + 探针输出）。`log.txt` 与 `output/probe.log` 每次启动都从空文件开始，只保留最近一次运行的日志
（同一次运行内 ES3 失败后以 ES2 重跑的那一遍接着写），这样日志与报告总是对应的；想保留上一次的日志，请在再次运行前先拷走。

**回收报告**：把 `device-capability-report.md` 的内容复制到仓库 `docs/device-capability-report.md`
的「设备实测数据」一节，再填写其中的「移植决策记录」。Phase 0 的验收以真机运行结果为准。

## 6. 本地验证（开发机，无设备）

`native/docker/dev.sh` 在容器里编译并运行（Xvfb + Mesa llvmpipe 软件渲染）：

```bash
DEBIAN_MIRROR=http://mirrors.aliyun.com/debian-archive/debian native/docker/dev.sh --auto --skip input
SDL_AUDIODRIVER=dummy native/docker/dev.sh --script --skip display,perf,gl     # 脚本化虚拟手柄走完交互式输入流程
MESA_GLES_VERSION_OVERRIDE=2.0 native/docker/dev.sh --auto --skip input         # 把 Mesa 限制到 ES2，验证回退路径
```

GPIO 震动在容器里用 `DUSK_PROBE_GPIO_ROOT` 指向一个普通目录来模拟 sysfs 节点（配合 `RUMBLE_GPIO=gpio227`），
卡死看门狗用 `DUSK_PROBE_SELFTEST_ALARM=2` 自检，性能判定用 `DUSK_PROBE_PERF_DELAY_MS` / `DUSK_PROBE_PERF_DELAY_MS_PER_MPIXEL`
给每帧注入耗时来模拟慢设备。

回归测试（启动脚本生命周期 + 探针判定逻辑）在 `native/docker/tests/`，一条命令：

```bash
DEBIAN_MIRROR=http://mirrors.aliyun.com/debian-archive/debian native/docker/tests/lifecycle.sh
```

共 13 个场景：无 PortMaster 的 SSH 手动运行、真实 PortMaster 通用 `control.txt`（stdin 一直不关闭也不卡死）、
SpruceOS @ Brick Pro 的环境与 `setsid` 启动方式、备用 SDL2 重试、GPIO 震动模拟与保守分支、上下文重建、
`controlfolder` 透传、实际加载库路径、卡死看门狗、架构回退与单架构包，以及针对判定逻辑的五个场景
（跳过功能测试时不得给出渲染路线结论；极慢设备上采不到帧的档位不被推荐；填充率受限时按场景预算推荐；
正常速度下推荐与各档位数据自洽；`--script` 完整流程得到运行完整性 PASS）。
除了不产生完整报告的看门狗自检（S7），每个场景生成的报告都由 `report-check.py` 核对（UTF-8、门槛项计数、阶段表与运行完整性、
`--script` 标记、性能推荐）。
测试需要的两份第三方 `control.txt` 由 `fetch-refs.sh` 下载并按 git blob 哈希校验，不放进仓库。详见 `native/docker/tests/README.md`。

本地只能验证探针自身的逻辑（控制流、着色器、读回、报告生成）；GPU 厂商行为、帧时间、震动、
音频输出、PortMaster 生命周期都必须以 Brick Pro 实机为准。已知与设备无关的本地差异：
Mesa llvmpipe 的 `glGetBufferSubData` 回读不到映射写入的数据（记为 WARN）、Xvfb 没有垂直同步。

## 7. 排错

| 现象 | 看哪里 |
|---|---|
| `ldd` 报 `not found` / 二进制起不来 | `log.txt` 的 `ldd`、`retry with loader`、`the <arch> binary did not start` 行；设备 glibc 低于 2.31 时需改用更老的构建基线 |
| 用了意料之外的架构 / 想确认实际跑的是哪个二进制 | `log.txt` 的 `---- run:` 行（每次启动一条）与末尾的 `probe started: yes/no`；报告「ABI 与运行库」有进程指针宽度与 `getconf LONG_BIT` |
| `SDL_GL_CreateContext failed` / `EGL_BAD_MATCH` | 设备 SDL 的 EGL 后端不支持请求的 ES 版本；探针会自动改用 ES2 重试，报告「EGL / 上下文」组有全部尝试记录 |
| 没有窗口但 GLES 查询成功（退出码 2） | 显示栈问题：DRM master / 前端占用显示；`log.txt` 里的备用 SDL2 重试结果在 `output-alt-sdl/`；或用 SSH 在前端之外运行排查 |
| 用了意料之外的 SDL2 | 报告「图形 / 音频运行库」的 `实际加载的 SDL2` 与 `已映射的图形库`；对照 `log.txt` 的 `LD_LIBRARY_PATH` |
| `context_stability` FAIL | 窗口 / 上下文销毁后重建失败：原生版退出时能否把画面交还前端需要实机确认（见该行的错误信息） |
| 探针中途退出、退出码 3、`probe.log` 末尾有 `[WATCHDOG]` | 驱动在编译压力着色器或重建上下文时不返回；报告是检查点，其余结果仍可用；`stress_shader` 编译日志见 `probe.log` |
| `stress_shader` WARN | 驱动编译不了 200/140 步的循环，已降低循环上限；超过上限的档位测得的帧时间偏低 |
| `run_completeness` WARN / 自动判定说「测试不完整」 | 有阶段没有执行：报告末尾的「各阶段执行情况」表列出原因（`--skip`、没有窗口、被中止）。实机验收需要不带 `--skip` 的完整运行 |
| 自动判定是「测试不完整，无法判定渲染路线」 | GLES 功能测试被跳过或没跑完，门槛项不全（该行显示「未测完」）；完整运行后再看 |
| `perf_*` 一行写「采样不足」 | 4 秒采样窗口内不足 10 帧（每帧超过 400 ms），p95 不可信，该档位不参与推荐 |
| `perf_recommendation` WARN「没有档位落在场景预算内」 | 地形 + 云层本身能跑，但留给飞机 / 特效 / HUD / 模拟的时间不够；见报告「帧时间基线」里各档位的 p95 与「帧预算假设」 |
| `joystick_count` FAIL | SDL 没枚举到手柄：`log.txt` 的 `input devices` 与报告「输入设备」节； PortMaster 启动时不要让 gptokeyb 抢占 |
| `haptic_rumble` FAIL / `haptic_gpio_rumble` SKIP | SDL 震动需要 `/dev/input/event*` 可写且声明 `EV_FF`（见 `input_ff`）；Brick Pro 的马达走 GPIO，需要固件导出 `RUMBLE_GPIO` 且节点已导出（`haptic_gpio_rumble` 的说明里有路径与原因） |
| `outdir_writable` FAIL | 移植目录只读：报告会回退到 `$HOME/dusk-patrol-probe` 或 `/tmp/dusk-patrol-probe`，`log.txt` 末尾有实际路径 |
| `audio_device_open` FAIL（ALSA 打不开 default） | 设备的默认 PCM 不存在：`AUDIODEV=hw:0,0 bash dusk-patrol.sh` 重试（SDL 的 ALSA 后端读取 `AUDIODEV`），报告「ALSA / 音频设备」「音频」两节记录实际参数与 `~/.asoundrc` |
