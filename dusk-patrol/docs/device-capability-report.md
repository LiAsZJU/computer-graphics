# DUSK PATROL — TrimUI Brick Pro 设备能力报告（Phase 0）

> 本文件分三部分：**验收门槛**（Phase 0 怎样算通过）、**设备实测数据**（粘贴探针在真机上生成的报告）、
> **移植决策记录**（根据实测数据填写的决策）。Phase 0 的验收以 **Brick Pro 实机运行结果** 为准；
> 开发机上的本地验证只证明探针自身逻辑正确，不能替代本节。

## A. 运行方法

```bash
# 1) 在开发机上构建（Docker）；产物 native/build/package/ 与部署包 native/build/dusk-patrol-phase0-port.zip
DEBIAN_MIRROR=http://mirrors.aliyun.com/debian-archive/debian native/docker/build.sh all   # 国内网络用归档镜像
# 2) 复制到设备的移植目录（dusk-patrol.sh 与 dusk-patrol/ 同级，.sh 与二进制需要可执行位）
#    SpruceOS:  /mnt/SDCARD/Roms/ports/dusk-patrol/      经典 PortMaster:  ports/dusk-patrol/
# 3) 方式 A：在前端 Ports 列表启动 dusk-patrol（同时验证 PortMaster 生命周期）
#    方式 B：SSH 手动运行
cd /path/to/ports/dusk-patrol && bash dusk-patrol.sh
```

输出：移植目录下 `output/device-capability-report.md`（本报告）、`probe.log`、`gamecontrollerdb.txt`；
启动脚本日志 `log.txt` 记录工作目录、PortMaster `control.txt` 是否找到及导入的环境、`ldd`，末尾有退出码与报告路径。
默认 SDL2 拿不到窗口时脚本会换一套 SDL2 重跑，结果在 `output-alt-sdl/`。

交互流程约 3–5 分钟：显示测试（长按 1 秒跳到下一档）→ 短按任意键进入映射向导 → 按提示按下 20 个控件 →
验证（长按 3 秒结束）→ 震动 → 音频 → 性能（约 30 秒）→ 上下文销毁重建 3 次 → 结束画面（短按退出）。
长按任意键 5 秒可随时中止（退出码 3）。

**实机验收必须是完整运行**：交互模式、不带任何 `--skip`、不带 `--script`。被跳过的阶段不会产生检查项，报告会在摘要第一行
「运行完整性」标 WARN，自动判定也会说明「测试不完整」——这样的报告不能作为验收依据。`--script` 是开发机上的脚本化自检
（虚拟手柄代替真实输入），报告里会标明「开发机脚本化自检」，同样不能作为验收依据。

## B. Phase 0 验收门槛

| # | 门槛 | 报告中对应项 | 通过条件 | 结果 |
|---|---|---|---|---|
| 1 | SDL2 程序能启动并正常退出 | `sdl_init`、`window_context`、`context_stability`、退出码 | `sdl_init` PASS；`window_context` PASS；探针正常结束（退出码 0）；`context_stability` PASS（销毁后重建 3/3；失败则记录原因并实机确认返回前端后画面正常） | ☐ |
| 2 | 设备能力报告生成且完整 | `outdir_writable`、`run_completeness`、本文件 | `outdir_writable` PASS；`run_completeness` PASS（10 个阶段全部执行）；报告开头没有「这是探测中途的检查点」，也没有「开发机脚本化自检」；自动判定里没有「测试不完整」 | ☐ |
| 3 | GLES 渲染验证 | 报告里**带 ★ 前缀**的检查项（摘要行「浏览器版管线所需能力（带 ★ 的门槛项）」给出合计） | 该行是 **PASS**（不是「未测完」）且显示「通过 N / 未通过 0」；`FAIL ★` / `SKIP ★` / `WARN ★` 都算未通过。有未通过项则必须有替代方案并记入 D 节 | ☐ |
| 4 | 像素画面正确 | `upscale_320x240`、`upscale_256x192` | 两项 PASS，且肉眼确认色条顺序正确、1px 网格锐利 | ☐ |
| 5 | 输入映射完成 | `joystick_count`、`two_analog_sticks`、`shoulder_buttons`、`mapping_generated`、`mapping_verified` | 双摇杆 / 肩键可用；向导生成映射；`mapping_verified` 观察到 20/20 | ☐ |
| 6 | 音频验证 | `audio_driver`、`audio_device_open`、`audio_pause_resume`、`audio_resumed`、`audio_playback` | 全部 PASS，且**人耳确认**听到了音调 / 扫频 / 噪声 | ☐ |
| 7 | PortMaster 生命周期 | `log.txt` 末尾 + 前端行为 | `PortMaster control.txt: yes`；`cwd` 为移植目录；报告在 `output/`；`probe exit code: 0`；**退出后回到游戏列表**且无残留画面 | ☐ |
| 8 | 移植决策记录 | 本文件 D 节 | D 节每行都已填写（不允许留「待定」） | ☐ |

**Phase 0 结论**：☐ 通过　　☐ 有条件通过（缺口：＿＿＿＿）　　☐ 不通过（原因：＿＿＿＿）

## C. 设备实测数据

> 把 `ports/dusk-patrol/output/device-capability-report.md` 的全文粘贴到下面的代码块里
> （或只贴「0. 结论摘要」+「GLES 能力与功能测试」两节），再把关键数字填进 C.1。

### C.0 探针生成的报告全文

```
（粘贴 device-capability-report.md）
```

### C.1 关键数字

| 项目 | 实测值 |
|---|---|
| 运行日期 / 固件（`uname -a`、os-release、设备树 `model`） | |
| 用户态架构（`log.txt` 的 `arch:`）与 ELF 解释器 | |
| `getconf LONG_BIT`（`long_bit`） | |
| 设备 glibc（报告「ABI 与运行库」） | |
| SDL 运行时版本 / 视频驱动 / 音频驱动 | |
| **实际加载的** SDL2 / EGL / GLES 库文件、已映射的图形库 | |
| 窗口尺寸、实际 GLES 版本 | |
| GL_VENDOR / GL_RENDERER / GL_VERSION | |
| EGL 版本、`EGL_KHR_create_context`、当前配置 RGBA 位数 | |
| ★ 门槛项：摘要合计（通过 / 未通过）与未通过项名称 | |
| 非必需能力（discard / timer query / parallel compile / MSAA / 各向异性 …） | |
| `upscale_320x240` / `upscale_256x192` 的放大倍数与偏移 | |
| 性能：各档位 avg / p95（`[perf]` 行）、`perf_recommendation`；`stress_shader` 是否降级编译 | |
| 性能：没有档位落在 20 ms 场景预算内时，只看压力着色器（≤ 33.4 ms）可行的最高档位 | |
| 运行完整性（`run_completeness`）与「各阶段执行情况」表 | |
| vsync 是否生效（`perf_*_vsync` 的 `vsync engaged`） | |
| 测试前后温度 | |
| 上下文销毁后重建（`context_stability`） | |
| 摇杆：名称 / GUID / 按键数 / 轴数 / 帽数 | |
| SDL 已有映射及其来源（`sdl_builtin_mapping`：固件环境变量 / SDL 内置库） | |
| 向导生成的映射行（`gamecontrollerdb.txt`） | |
| 震动：`input_ff`（声明 `EV_FF` 的 evdev 设备数）、`SDL_NumHaptics`、`RUMBLE_GPIO` 与 `haptic_gpio_rumble` 结果 | |
| 音频：实际获得的频率 / 格式 / 声道、回调间隔；`~/.asoundrc` / `AUDIODEV` | |
| PortMaster：`controlfolder`、`ESUDO`、`directory`、`libs` 目录；是否触发了备用 SDL2 重试 | |

## D. 移植决策记录

> 决策规则（移植方案 3.3）：探针「自动判定」给出路线，这里记录最终决定与依据。

| 决策项 | 选项 / 规则 | 决定 | 依据（引用 C 节的具体数字） |
|---|---|---|---|
| **GLES 版本路线** | ES ≥ 3.0 且 ★ 全过 → GLES3，直接移植现有 WebGL2 管线；ES ≥ 3.0 有缺口 → GLES3 + 针对性替代；只有 ES 2.0 → GLES2 简化后端（无 MRT / texelFetch / 位运算，需重新设计 mask 与 max-mip 方案） | 待定 | |
| 缺口替代方案（若有 ★ 失败） | 逐项列出：失败项 → 替代做法 → 风险 | 待定 | |
| **渲染降级策略** | 内部渲染档位取 `perf_recommendation`：第一个地形 + 云层 p95 ≤ 场景预算（默认 20 ms）的档位（512×384 → 341×256 → 320×240 → 256×192）。压力测试只覆盖地形与云层，所以 p95 落在 33.4 ms 内但超出 20 ms 的档位**不够**完整游戏守住 30 FPS（飞机 / 特效 / HUD / 模拟还要约 13 ms）；都不达标则降着色器复杂度（云层步数 / 地形步数）或预烘焙；vsync 以实测是否 engaged 决定开或关。20 ms 的预算分配需用实机数据校准 | 待定 | |
| 输出放大方式 | 整数倍最近邻：320×240 @3× 或 256×192 @4×（以读回 + 肉眼结果为准） | 待定 | |
| 深度 / mask 附件 | 浏览器版：RGBA8 + R8 + DEPTH_COMPONENT24；若 `fbo_r8_tex` / `fbo_depth24_rb` 失败则改 RGBA / DEPTH16 | 待定 | |
| 浮点纹理路径 | RG16F 地形（必需）；`OES_texture_float_linear` 可用才考虑 RG32F | 待定 | |
| **交叉编译环境** | Docker `debian:bullseye-slim`（glibc 2.31）、`buildx` `linux/arm64` → `bin/aarch64`、`linux/arm/v7` → `bin/armhf`；只发布实际用到的架构；设备 glibc < 2.31 时改基线 | 待定 | |
| 输入方案 | 原生 SDL 原始摇杆 + `gamecontrollerdb.txt` 映射行；不用 gptokeyb。已有映射若来自固件环境变量，换固件即失效，原生版必须自带向导生成的映射 | 待定 | |
| 震动 | 优先 SDL Haptic（需要 evdev `EV_FF`）；Brick Pro 类设备若 `haptic_gpio_rumble` PASS 则走 GPIO（`RUMBLE_GPIO`）；都不可用则关闭 | 待定 | |
| 音频参数 | 以实际获得的频率 / 格式为准；目标 44.1 kHz 立体声，22.05 kHz 单声道用于芯片音效 | 待定 | |
| PortMaster 打包 | `dusk-patrol.sh` + `dusk-patrol/` 目录布局（zip 内保留可执行位）；libs 由 `$controlfolder/libs/<arch>` 提供；是否需要备用 SDL2 以实测为准 | 待定 | |

## E. 风险与后续动作

- 待真机结果填写。

---

## F. 开发机本地验证记录（**不是设备数据**）

以下只在 x86_64 Linux 容器（Xvfb + Mesa 20.3.5 llvmpipe 软件渲染）上验证了**探针自身**的正确性：

| 场景 | 命令 | 结果 |
|---|---|---|
| ES3 路径 | `SDL_AUDIODRIVER=dummy dev.sh --auto --skip input` | 退出码 0；PASS 88 / FAIL 2（仅容器无摇杆）/ WARN 8 / SKIP 2；★ 项 34 项全部 PASS；320×240 @3× 与 256×192 @4× 读回 PASS；压力着色器编译 24 ms（未降级）并完成 7 档帧时间统计；性能推荐 LEVEL1 341×256（p95 18.5 ms，在 20 ms 场景预算内；512×384 的 p95 为 30.5 ms，超出预算）；上下文销毁后重建 3/3。输入被 `--skip`，所以运行完整性是 WARN，自动判定以「测试不完整」开头 |
| ES2 回退路径 | `MESA_GLES_VERSION_OVERRIDE=2.0 SDL_AUDIODRIVER=dummy dev.sh --auto --skip input` | 第一遍 ES3 上下文创建失败 → 自动以 `DUSK_PROBE_ES=2` 重新执行 → 退出码 0；门槛项 32 项中 10 项未通过（8 项 `FAIL ★`：实例化、texStorage、texelFetch、textureLod、整数位运算、RG16F、R32F、实例化绘制；2 项 `SKIP ★`：texStorage 多级上传、RG16F 线性过滤）；合计 PASS 65 / FAIL 10 / WARN 13 / SKIP 11；自动判定以「测试不完整」开头，其后为「GLES2 路线」；性能推荐 WARN：各档位 p95 都超过 33.4 ms（最低的 256×192 也有 36 ms）；上下文销毁后重建 3/3 |
| 交互式输入流程 | `SDL_AUDIODRIVER=dummy dev.sh --script --skip display,perf,gl`（SDL 虚拟手柄） | 向导 20/20 步按序捕获 → 映射行被 SDL 接受 → 验证 20/20；PASS 55 / FAIL 1（虚拟设备无马达）/ WARN 6 / SKIP 2；映射来源正确标为「SDL 内置数据库」；自动判定「测试不完整，无法判定渲染路线」 |
| 完整流程 | 回归套件 S13（`--script`，不跳过任何阶段） | **运行完整性 PASS**（10 个阶段全部执行）：向导生成映射、验证 20/20、320×240 @3× 与 256×192 @4× 读回 PASS、性能推荐 LEVEL0 512×384、上下文销毁后重建 3/3；自动判定为「GLES3 路线可行」，不带「测试不完整」标记。报告标明「开发机脚本化自检」（虚拟手柄代替真实输入） |
| 判定逻辑 | 回归套件 S1 / S5 / S11 | 跳过 GLES 功能测试（S1）→ 门槛项一行「未测完」，自动判定「测试不完整，无法判定渲染路线」；没有检测到摇杆（S5）或 `--auto` 不做映射向导（S11）→ 输入阶段只算部分执行，运行完整性 WARN；不完整报告的自动判定都以「【测试不完整，…不能作为验收依据】」开头 |
| 性能判定 | 回归套件 S10 / S11 / S12 | 每帧注入 400 ms（S10）：7 个档位都采到帧、全部超出预算、没有任何档位被推荐；按分辨率注入 175 ms/兆像素（S11）：超出 20 ms 场景预算的高分辨率档位不被推荐，推荐落到 PLAN Low 256×192；正常速度（S12）：每档至少 10 帧，推荐结果与各档位数据一致 |
| 报告自洽性 | `native/docker/tests/report-check.py` | 回归套件里除了不产生完整报告的看门狗自检（S7），每个场景的报告都经过核对并通过（含 S4 的两份「显示栈不可用」报告）；三份本地开发机报告也通过。核对内容：合法 UTF-8；摘要「通过 / 未通过」合计 = 带 ★ 前缀的行数 = 总计里声明的门槛项数量（ES3 34、ES2 32、脚本化 18）；阶段表正好 10 个阶段；运行完整性与自动判定一致；`--script` 标记；性能推荐与 `[perf]` 日志数据一致。S13 还用三种被改动的报告反向验证核对脚本会报错 |
| GPIO 震动 | `RUMBLE_GPIO=gpio227 DUSK_PROBE_GPIO_ROOT=<模拟目录>` | 写 0 → 写 1（读回 1）→ 写 0（读回 0），`haptic_gpio_rumble` 与 `haptic_any` PASS，结束后马达停止；节点未导出 → SKIP（不自行导出）；引脚名不合法 → WARN 并忽略；未声明 → 未测试 |
| 卡死看门狗 | `DUSK_PROBE_SELFTEST_ALARM=2` | 2 秒后以退出码 3 结束，`probe.log` 留下 `[WATCHDOG]` 行 |
| PortMaster 启动脚本 | `native/docker/tests/lifecycle.sh`（工具链容器内 13 个场景，用 PortMaster 通用版与 SpruceOS 版的真实 `control.txt`） | **PASS 108 / FAIL 0**：无 PortMaster 手动运行、stdin 不关闭也不卡死、SpruceOS @ Brick Pro 的环境与 `setsid` 启动、备用 SDL2 重试、`controlfolder` 透传、实际加载库路径；同一目录再次运行时 `log.txt` / `probe.log` 从空文件开始（ES2 重跑的那一遍除外）。启动脚本不修改系统设备节点的权限 |
| 架构回退 | `DUSK_PROBE_ARCH=aarch64`，包里放一个起不来的 aarch64 二进制和一个能跑的 x86_64 二进制 | aarch64 版没启动（任何退出码都算）→ 自动换 x86_64 版 → 退出码 0，每个二进制只试一次；包里只有一种架构时直接用现成的那个 |
| 设备二进制 | `native/docker/tests/verify-binaries.sh` | aarch64 与 armhf 的 ELF 类别、机器、解释器、动态依赖、glibc 最高符号版本（`GLIBC_2.17`）、无 `libstdc++` 符号、无 RPATH 全部符合预期；部署包 zip 内 3 个文件带 755 权限位，与 `package/` 目录逐字节一致 |

已知与设备无关的本地差异：Mesa llvmpipe 的 `glGetBufferSubData` 回读不到映射写入的数据（记为 WARN）；Xvfb 无垂直同步；
容器无声卡（用 `SDL_AUDIODRIVER=dummy` 走完音频流程）、无输入设备（S11 / S13 用 SDL 虚拟手柄代替，`SDL_NumHaptics` 为 0）；Mesa 的 GLES 入口点落在分发层 `libGLdispatch`，
所以「实际加载的 OpenGL ES」在本地显示为 `libGLdispatch`，设备上应是 `libGLESv2`。

**以上都不是设备数据**：GPU 厂商行为、真实帧时间、马达手感、音频输出、前端返回画面，只能由 Brick Pro 实机运行确认。
