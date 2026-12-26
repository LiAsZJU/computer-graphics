# DUSK PATROL Phase 0 — 评审验收交接单

> 写给评审者：这份文档自成一体，不需要之前的对话记录。
> 日期 2026-12-26（第三版）。组内测试版本为 `phase0-probe-v0.2.1`。浏览器版参考基线为 [nearbycoder/dusk-patrol @ a6f3e8f](https://github.com/nearbycoder/dusk-patrol/tree/a6f3e8ff650a38f1668c26c2a9f216acde647636)。
> [掌机测试包与操作步骤](../README.md) · 本文路径和命令均以小组仓库中的 `dusk-patrol/` 为起点。
> 第二版：按第一轮外部评审意见修订了探针的自动判定与性能推荐（第 9 节）；回归测试框架移入仓库目录 `native/docker/tests/`。
> 第三版：按第二轮评审意见做了小范围修正（第 10 节），探针版本 0.2.1；**没有新增探针功能**，设备二进制与部署包重新构建。

## 0. 一页摘要

| 问题 | 回答 |
|---|---|
| 要验收什么 | Phase 0：TrimUI Brick Pro 原生移植前的**实机探针**。它不是游戏，只负责把设备能力测清楚并产出报告 |
| 现在到哪一步 | 探针 v0.2.1、启动脚本、部署包、文档、回归测试都已写完，并在开发机上验证过自身逻辑；**Brick Pro 实机从未运行过** |
| 谁说了算 | 开发机上的结果**不能**作为验收依据。验收依据只有 Brick Pro 实机跑出的**完整运行**报告：交互模式、不带 `--skip`、不带 `--script`、运行完整性 PASS |
| 评审者要做的三件事 | ① 代码评审（第 3 节）② 在开发机上复现验证（第 4 节）③ 组织或检查实机验收并给出结论（第 5 节） |
| 要交回什么 | 见第 8 节：评审意见清单、复现结果、填好的验收表、结论 |
| 最大的风险 | 所有"通过"都来自软件渲染和无外设的容器；GPU 厂商行为、帧时间、马达、音频、返回前端，一项都没在真机上见过 |
| 版本管理 | 分支 `phase0-probe`，测试标签 `phase0-probe-v0.2.1`，预构建部署包放在 [packages](../packages/) |

## 1. 背景与范围

DUSK PATROL 是一个浏览器游戏（`index.html`）。要把它的渲染管线移植到 TrimUI Brick Pro（Allwinner A133P / PowerVR GE8300 / 1024×768 / Linux 4.9），
第一步是 Phase 0：用一台真机把 GLES 能力、输入、音频、PortMaster 生命周期测清楚，再决定移植路线。
参见[开发方案](../DUSK_PATROL_TrimUI_Brick_Pro_Development_Plan.md)的 Phase 0 一节。

Phase 0 的原始要求里有两条硬约束，评审时请一并核对有没有被违反：

1. **不修改现有 `index.html`，保持浏览器版本独立可用。**
2. **不提前开发完整游戏模块。Phase 0 不通过，不进入飞行模型移植。**

外部评审还指出探针本身投入过多、下一步最有价值的是第一份真机报告。这个意见已被采纳：两轮修订都只修问题，没有新增探针功能，
也不进入 Phase 1。第二轮评审的结论是「探针工程评审有条件通过，Phase 0 实机验收继续待定」，剩下的条件就是实机报告。

## 2. 交付物与版本标识

### 2.1 源码

| 文件 | 行数 | 职责 |
|---|---|---|
| `native/src/main.cpp` | 726 | 入口、参数、流程编排、各阶段执行情况记录、Markdown 报告生成（摘要 / 自动判定 / ★ 标记 / 运行完整性 / `--script` 标记 / 检查点）、ES3 失败后以 ES2 重新执行、看门狗自检 |
| `native/src/probe_common.{hpp,cpp}` | 210 + 561 | 时间 / 文件 / 日志 / 报告模型（含阶段执行记录）/ 像素 UI / `App`；卡死看门狗（`SIGALRM`）；GPIO sysfs 根目录 |
| `native/src/platform_probe.{hpp,cpp}` | 27 + 890 | 系统、固件标识、ABI（`getconf LONG_BIT`、ELF 解释器、glibc）、CPU、内存、显示栈、环境变量、PortMaster、运行库（含实际加载路径）、输入设备（evdev 力反馈、GPIO）、ALSA、电源、温度 |
| `native/src/graphics_probe.{hpp,cpp}` | 63 + 1842 | 上下文建立与彻底销毁、合成输出、EGL/GLES 能力查询、显示放大读回、帧时间基线、压力着色器（含编译回退）、**按完整帧预算的性能推荐**、上下文重建稳定性 |
| `native/src/gl_dyn.hpp`、`gl_util.{hpp,cpp}`、`gl_tests.cpp` | 165 + 65 + 513 + 1350 | GLES 入口点运行时加载；程序 / quad / FBO / 读回工具；逐项 GLES 功能测试 |
| `native/src/input_probe.{hpp,cpp}` | 70 + 867 | 原始摇杆、映射向导、映射验证、震动（SDL Haptic 与 GPIO 两条路）、映射来源 |
| `native/src/audio_probe.{hpp,cpp}` | 11 + 260 | 音频回调合成与播放检查 |
| `native/src/selftest_pad.{hpp,cpp}` | 23 + 175 | 开发自检：脚本化 SDL 虚拟手柄（`--script`） |
| `native/src/ui_font.cpp` | 11 | 像素 UI 用的 8×8 字体数据 |
| `port/dusk-patrol.sh` | 276 | PortMaster 启动脚本：定位并导入 `control.txt`、选二进制（含加载器回退、架构回退）、备用 SDL2 重试、日志（每次启动从空文件开始）、退出码透传；不修改系统设备节点的权限 |
| `native/docker/Dockerfile` | 51 | 构建基线 Debian bullseye（glibc 2.31）；软件源指向 archive.debian.org 或其归档镜像；安装步骤失败自动重试 |
| `native/docker/build.sh` | 92 | 多架构构建（aarch64 / armhf / x86_64）与部署包 zip；`DEBIAN_MIRROR` / `DEBIAN_SECURITY_MIRROR` 透传 |
| `native/docker/dev.sh` | 62 | 本地验证：容器内编译 + Xvfb + Mesa 软件渲染 |
| `native/docker/tests/` | 673 | **回归测试（随源码入库）**：`lifecycle.sh` 入口（61）、`lifecycle-run.sh` 13 个场景（283）、`report-check.py` 报告自洽性核对（168）、`verify-binaries.sh` 设备二进制核对（39）、`fetch-refs.sh` 参考文件按 git blob 哈希下载（40）、`fixtures/` 自写替身（5）、`README.md`（77） |
| `native/CMakeLists.txt` | 60 | 构建定义；只链接 SDL2，`libstdc++` 静态 |
| `native/README.md` | 258 | 使用说明、部署步骤、参数、读报告的规则、排错 |
| `docs/device-capability-report.md` | 133 | 验收门槛（B 节）、设备数据待填区（C 节）、移植决策记录（D 节）、本地验证记录（F 节） |

另有 `.gitignore`（追加 `native/build/`）、`.gitattributes`（`*.sh text eol=lf`）、`.dockerignore`、`native/third_party/`（Khronos 头文件与 font8x8，见其 README）。

### 2.2 构建产物（在 `native/build/` 下，该目录被 git 忽略）

| 文件 | 大小 | SHA-256 |
|---|---|---|
| `native/build/dusk-patrol-phase0-port.zip` | 1 559 458 B | `1f91884e8864423aa10c0f6163ec555ca8430d6a94876244b8fc216d02989b51` |
| `native/build/package/dusk-patrol.sh` | 14 764 B | `7a28d875392f847e46f20d00ba488a5820558688b00b2855f20d1ca24ccfcfb3` |
| `…/dusk-patrol/bin/aarch64/dusk-patrol-probe` | 902 216 B | `22ae2325f5f3124b413c712dad9b93c6e5ef0d82715b9bfed90a7d658de5024d` |
| `…/dusk-patrol/bin/armhf/dusk-patrol-probe` | 642 040 B | `08b984f5891b40a1369d648d8108a98d30d9df08629559b3453d86e66aeead67` |

两个设备二进制都通过了 `native/docker/tests/verify-binaries.sh`（构建于 2026-12-26 20:31，本机时间，探针 v0.2.1 的最终源码）：
aarch64 是 ELF64 / AArch64，解释器 `/lib/ld-linux-aarch64.so.1`；armhf 是 ELF32 ARMv7 hard-float（`VFP registers`），解释器 `/lib/ld-linux-armhf.so.3`。
动态依赖只有 `libSDL2-2.0.so.0`、`libm.so.6`、`libc.so.6`（armhf 另有 `ld-linux-armhf.so.3`），符号版本最高 `GLIBC_2.17`，
没有 `libstdc++` 引用，没有 RPATH。两个二进制里都能找到 v0.2.1 才有的字符串（版本号 `0.2.1`、「开发机脚本化自检」），确认不是旧版本残留。

zip 内三个文件都带 755 权限位，内容与 `native/build/package/` 里的逐字节一致；`dusk-patrol.sh` 与 `port/dusk-patrol.sh` 内容一致。

### 2.3 探针版本

版本号固定在 `native/src/probe_common.hpp` 的 `kProbeVersion`（当前 `0.2.1`），写在报告第一行（"由 `dusk-patrol-probe` v0.2.1 于 … 自动生成"）
和探针的第一条日志里。回收设备报告时先核对版本号，再核对 `log.txt` 里实际运行的是哪个架构的二进制。
报告第一行还写明了运行参数：`interactive`、`--auto`，或 `--script（开发机脚本化自检：SDL 虚拟手柄）`。

## 3. 代码评审

### 3.1 建议重点看的地方

按"出错的后果"排序，这几处最值得花时间：

| # | 位置 | 为什么要看 |
|---|---|---|
| 1 | `native/src/main.cpp` 的 `renderMarkdown`（摘要计数、运行完整性、自动判定） | 这是验收时读的那几行。门槛项的计数规则是"只有 PASS 才算通过"，建议核对它和 `Check::required` 的设置是否一致；重点看哪些情况会让判定变成「测试不完整」或「无法判定」，还有没有"没测却判可行"的路径——外部评审在这里找到过一个漏洞，修复过程中自查又找到一个（第 9 节） |
| 2 | `native/src/main.cpp` 的 `runProbe` 里各处 `report.stage(...)` | 阶段状态决定运行完整性：只有以「已执行」开头才算执行过。核对每个阶段在被跳过、被中止、失败、前置条件不满足时各记了什么 |
| 3 | `native/src/graphics_probe.cpp` 的 `runFrameTimingTest` | 性能推荐的全部逻辑：预热与采样窗口、采样不足的处理、按场景预算选档位。重点看"没有数据时会不会给出推荐" |
| 4 | `native/src/gl_tests.cpp` 的各项读回验证 | 判断测试是不是"不可能失败"：容差是否过宽、期望值是否合理、有没有在失败路径上漏报 |
| 5 | `port/dusk-patrol.sh` | 它会 `source` 第三方的 `control.txt`（在子 shell 里、stdin 接 `/dev/null`）；退出码是否原样透传；加载器回退、架构回退、备用 SDL2 重试各分支有没有死循环；有没有改动系统状态（目前只 `chmod +x` 包内自己的文件，不再放宽系统设备节点的权限） |
| 6 | `native/src/input_probe.cpp` 的 `runGpioRumble` | 会写硬件 GPIO。安全边界是：只在固件声明了 `RUMBLE_GPIO`、引脚名形如 `gpio<数字>`、且节点已导出时才写；顺序是先写 0、再写 1、最后写 0 |
| 7 | `native/src/probe_common.cpp` 的 `setHangAlarm` 与信号处理函数 | 处理函数里只能用异步信号安全的调用（目前是 `write` + `_exit`） |
| 8 | 全部 `strprintf` / `logInfo` / `logError` 调用的 `%s` 实参 | 它们是 printf 风格，传 `std::string` 会变成乱码。开发中这个错误出现过两次，都靠 UTF-8 校验发现；建议全量复查一遍 |
| 9 | `native/docker/tests/lifecycle-run.sh` 与 `report-check.py` | 测试本身会不会"不可能失败"：断言是不是固定字符串匹配（`grep -F`）、期望值是不是原样抄自被测输出、性能断言在负载高的机器上会不会误报 |
| 10 | `native/docker/Dockerfile` 的构建基线 | 设备 glibc 若低于 2.31，二进制起不来 |

### 3.2 已知的设计取舍

- **GPIO 震动不自行导出引脚。** SpruceOS 源码里 Brick Pro 的马达是开机时由 `init_gpio_a133p` 把 gpio227 导出为输出，震动就是写 1/0。探针只在节点已存在时才写；节点不存在就记 SKIP。这是有意的保守选择，不是遗漏。
- **启动脚本不启动 gptokeyb / oga_controls。** 探针要读原始摇杆输入来生成映射，合成设备会污染结果。代价是探针运行期间前端的组合热键不可用。
- **启动脚本不修改系统设备节点的权限。** 第二轮评审前有两行 `chmod 666 /dev/uinput`、`/dev/tty1`（沿用其它端口的习惯），已删除：探针只读取摇杆与 evdev 信息，不需要写权限；改了权限既不恢复，也会让报告里记录的设备权限受探针自身影响。
- **`--script` 的报告带明显标记。** 开头有一行加粗的「开发机脚本化自检」，自动判定里有【开发机脚本化自检：虚拟手柄代替真实输入】。整理大量报告时不会和实机验收报告混淆；`report-check.py` 也核对这一点。
- **EGL / GLES 入口点全部运行时加载**，同一份二进制在 ES2 和 ES3 设备上都能启动。
- **查"实际加载的库"用的是 `/proc/self/maps`**，没有引入 `libdl`，为的是保住"只依赖 SDL2 + glibc"。
- **运行完整性按"阶段是否真的做了"记，不按"有没有报错"记。** 输入阶段只有映射向导真的生成了映射才算执行完；`--auto`、用户跳过、没有检测到摇杆都只算部分执行。所以 `--auto` 报告拿不到运行完整性 PASS。
- **性能推荐依赖一个假设的帧预算拆分。** 默认给地形 + 云层 20 ms（30 FPS 一帧 33.4 ms，其余 13.4 ms 留给别的系统）。这是按方案里的估算定的，不是实测，可用 `DUSK_PROBE_SCENE_BUDGET_MS` 改；压力着色器也只覆盖地形与云层。
- **日志每次运行从空文件开始。** 报告只保留最后一次运行，日志如果累积就会与报告对不上（开发机上出现过拿上一轮的性能数据核对这一轮报告的情况）。同一次运行内 ES3 失败后以 ES2 重跑的那一遍是接着写的，两遍的记录都在。

## 4. 开发机上的复现验证

请先启动 Docker Desktop。打 zip 需要 `python3` 或 `python`。以下命令在仓库的 `dusk-patrol/` 目录执行。
在 Windows 的 Git Bash 上，直接调用 `docker` 的命令之前先 `export MSYS_NO_PATHCONV=1`，并把 `$PWD` 换成 `$(cygpath -m "$PWD")`，
否则挂载路径会被改写（`build.sh`、`dev.sh`、`tests/lifecycle.sh` 内部已经处理，不需要）。

### 4.1 构建与产物核对

```bash
# bullseye 已停止维护，它的包只在 archive.debian.org 及其归档镜像里；国内用阿里云的
DEBIAN_MIRROR=http://mirrors.aliyun.com/debian-archive/debian native/docker/build.sh all
sha256sum native/build/dusk-patrol-phase0-port.zip native/build/package/dusk-patrol.sh \
          native/build/package/dusk-patrol/bin/*/dusk-patrol-probe
```

自己重新构建出的二进制哈希通常与 2.2 节不同（构建时间戳等），核对依赖和 ABI 用仓库里的脚本，任何一项不符合预期即退出码 1：

```bash
docker run --rm -v "$PWD/native/build/package:/p:ro" \
  -v "$PWD/native/docker/tests/verify-binaries.sh:/t/verify-binaries.sh:ro" \
  dusk-probe-toolchain sh /t/verify-binaries.sh
```

`dusk-probe-toolchain` 镜像会在 4.2 / 4.3 的脚本首次运行时自动构建。要单独构建它：

```bash
docker buildx build --platform linux/amd64 --target toolchain \
  --build-arg DEBIAN_MIRROR=http://mirrors.aliyun.com/debian-archive/debian \
  -t dusk-probe-toolchain --load -f native/docker/Dockerfile .
```

### 4.2 探针回归

```bash
SDL_AUDIODRIVER=dummy native/docker/dev.sh --auto --skip input                                  # ES3 全流程（不含输入）
MESA_GLES_VERSION_OVERRIDE=2.0 SDL_AUDIODRIVER=dummy native/docker/dev.sh --auto --skip input   # ES2 回退路径
SDL_AUDIODRIVER=dummy native/docker/dev.sh --script --skip display,perf,gl                      # 脚本化虚拟手柄走交互式输入
```

开发机上最近一次的结果（x86_64 容器 + Xvfb + Mesa llvmpipe 软件渲染）。这三条命令都带 `--skip` 或 `--auto`，
所以运行完整性都是 WARN、自动判定都以「测试不完整」开头——这是预期行为，正好可以对照 5.3 节的读法：

| 场景 | 退出码 | 合计 | 门槛项（★） | 运行完整性 / 自动判定 | 其它 |
|---|---|---|---|---|---|
| ES3 全流程（不含输入） | 0 | PASS 88 / FAIL 2 / WARN 8 / SKIP 2 | 34 项，通过 34 / 未通过 0 | WARN（输入与震动：跳过）；以【测试不完整】开头，其后为「GLES3 路线可行」 | 2 个 FAIL 是容器没有摇杆（`joystick_count`、`two_analog_sticks`）；320×240 @3× 与 256×192 @4× 读回 PASS；压力着色器编译 24 ms（未降级）；性能推荐 LEVEL1 341×256（p95 18.5 ms，在 20 ms 场景预算内；512×384 的 p95 为 30.5 ms，超出预算）；上下文销毁重建 3/3 |
| ES2 回退 | 0 | PASS 65 / FAIL 10 / WARN 13 / SKIP 11 | 32 项，通过 22 / 未通过 10（失败 8，跳过 2） | WARN（输入与震动：跳过）；以【测试不完整】开头，其后为「GLES2 路线」 | ES3 上下文创建失败后自动以 ES2 重新执行（`probe.log` 里两遍的记录都在）；性能推荐 WARN：各档位 p95 都超过 33.4 ms（最低的 256×192 也有 36 ms）；上下文销毁重建 3/3 |
| 脚本化输入 | 0 | PASS 55 / FAIL 1 / WARN 6 / SKIP 2 | 18 项，通过 18 / 未通过 0 | WARN（gl / display / perf 被跳过）；【测试不完整】+「测试不完整，无法判定渲染路线」 | 向导 20/20、验证 20/20；1 个 FAIL 是虚拟设备没有马达 |

三份报告都用 `report-check.py` 核对通过（脚本化那次不带 `probe.log`，因为性能阶段被跳过了）。llvmpipe 的帧时间每次运行波动很大
（同一台机器上 512×384 的 p95 见过 14.7、19.6、30.5 ms），机器负载高时推荐档位会下降，所以这一列只能说明判定逻辑在工作，不能当性能数据看。

### 4.3 回归套件（启动脚本生命周期 + 探针判定逻辑）

```bash
native/docker/tests/lifecycle.sh
```

这条命令编译当前源码的 x86_64 探针，准备被测文件，然后在工具链容器里跑 `lifecycle-run.sh`。

开发机上最近一次的结果（2026-12-26，探针 v0.2.1 的最终源码）：**13 个场景，PASS 108 / FAIL 0**，约 10 分钟。
各场景的断言数：S1 11、S2 7、S3 10、S4 7、S5 16、S6 9、S7 4、S8 7、S9 4、S10 7、S11 8、S12 5、S13 13。
与判定逻辑有关的几个结果：S1 的门槛项一行是「未测完」，自动判定是「测试不完整，无法判定渲染路线」；S4 的两份报告自动判定是「显示栈不可用」，核对通过；
S11（`--auto` 且有虚拟摇杆）的 `mapping_generated` 是 SKIP「非交互模式」，运行完整性 WARN，自动判定以【测试不完整】开头；
S13 的运行完整性 PASS，自动判定没有「测试不完整」字样，报告标着「开发机脚本化自检」。

| # | 验证什么 |
|---|---|
| S1 | 没有 PortMaster 时手动运行；**跳过功能测试时自动判定必须是「测试不完整，无法判定渲染路线」，并以「测试不完整」开头** |
| S2 | 真实的 PortMaster 通用 `control.txt`；stdin 一直不关闭也不会卡死 |
| S3 | SpruceOS @ Brick Pro 的目录、环境变量与 `setsid` 启动方式 |
| S4 | 默认 SDL2 拿不到窗口时换备用 SDL2 重试；自动判定为「显示栈不可用」；两份报告都通过核对 |
| S5 | GPIO 震动（模拟 sysfs 节点）、上下文销毁重建、`controlfolder` 透传、实际加载的库；**没有摇杆时输入阶段只算部分执行** |
| S6 | GPIO 震动的保守分支：节点未导出、引脚名不合法、固件未声明；同一个输出目录跑两次，日志不累积上一次的内容 |
| S7 | 卡死看门狗：驱动调用不返回时以退出码 3 结束并留下日志 |
| S8 / S9 | 内核位数与用户态不一致时换另一个架构的二进制；包里只有一种架构；同一移植目录再启动一次，`log.txt` 从空日志开始 |
| S10 | **极慢的设备**（每帧注入 400 ms）：预热不占采样窗口，采不到帧的档位不会被推荐 |
| S11 | **填充率受限的设备**（按分辨率注入耗时）+ 不带 `--skip` 的 `--auto` 流程（`--script` 只提供虚拟摇杆，模拟在真机上用 SSH 跑 `--auto`）：按场景帧预算推荐；运行完整性不 PASS，自动判定以「测试不完整」开头 |
| S12 | 正常速度下性能推荐与各档位数据自洽 |
| S13 | **完整流程**（`--script` 虚拟手柄走完映射向导与验证，不跳过任何阶段）：运行完整性 PASS；报告标明「开发机脚本化自检」；核对脚本能发现被改动的报告 |

除了不产生完整报告的看门狗自检（S7），每个场景生成的报告都由 `report-check.py` 核对；S13 还用三种被改动的报告（阶段表缺一行、整张阶段表被删、
运行完整性检查项被删）反向验证核对脚本会报错。测试需要的两份第三方 `control.txt` 不在仓库里，由 `fetch-refs.sh` 按固定的 git blob 哈希下载并校验
（上游改动后脚本会报错，需要人工看差异再更新哈希）；`fixtures/spruce/` 里是自己写的替身文件。详见 `native/docker/tests/README.md`。

### 4.4 核对任意一份报告（包括从设备回收的）

```bash
python3 native/docker/tests/report-check.py <报告.md> [<probe.log>]
```

任何一条不满足即退出码 1：报告是合法 UTF-8；门槛项计数自洽（带 ★ 的行数 = 摘要的"通过 + 未通过" = 总计里声明的数量）；
运行完整性与自动判定一致（有阶段没执行就必须说明「测试不完整」；有窗口而 GLES 功能测试没跑完就不能出路线结论——没有窗口时探针优先给
「显示栈不可用」或「上下文创建失败」，这本身就是结论）；阶段表正好是 10 个阶段各一行，`run_completeness` 检查项存在且与阶段表一致；
`--script` 的报告标明「开发机脚本化自检」；性能推荐与 `probe.log` 里各档位的数据一致（提供 `probe.log` 时）。
性能阶段被跳过的运行不要传 `probe.log`。

## 5. 实机验收

### 5.1 运行步骤

1. 把 `native/build/package/dusk-patrol.sh` 与 `dusk-patrol/` 复制到设备的移植目录，两者同级：
   SpruceOS 是 `/mnt/SDCARD/Roms/ports/dusk-patrol/`，其它固件是 `ports/dusk-patrol/`。也可以直接解压部署包 zip。
2. 确认 `dusk-patrol.sh` 与 `dusk-patrol/bin/<arch>/dusk-patrol-probe` 有可执行位。
3. 在前端的 Ports 列表里启动 **dusk-patrol**，走**交互流程，不要加 `--auto`、`--skip` 或 `--script`**。约 3–5 分钟：显示测试 → 映射向导（20 步）→ 验证 → 震动 → 音频 → 性能 → 上下文重建 → 结束画面。
4. 退出后确认**回到了游戏列表、没有残留画面**。
5. 回收文件：`output/device-capability-report.md`、`output/probe.log`、`output/gamecontrollerdb.txt`、`log.txt`；
   如果触发了备用 SDL2 重试，还有 `output-alt-sdl/`。`log.txt` 与 `output/probe.log` 每次启动都从空文件开始，只保留最近一次运行
   （同一次运行内 ES3 失败后以 ES2 重跑的那一遍接着写），所以日志与报告总是对应的；想保留上一次的日志，请在再次运行前先拷走。
6. 回收后先跑 4.4 的核对命令，并确认报告第一行的探针版本是 v0.2.1、运行参数是 `interactive`（不是 `--auto` 或 `--script`）。

退出码含义：0 完整完成；1 SDL 无法初始化；2 只有无头上下文；3 被中止、看门狗超时，或驱动卡死被 `[WATCHDOG]` 结束。

### 5.2 验收门槛

逐条核对后填进 `docs/device-capability-report.md` 的 B 节。

| # | 门槛 | 怎么核对 |
|---|---|---|
| 1 | SDL2 程序能启动并正常退出 | 报告里 `sdl_init`、`window_context`、`context_stability` 都是 PASS；`log.txt` 末尾 `probe exit code: 0` |
| 2 | 设备能力报告生成且完整 | `outdir_writable` PASS；`run_completeness` **PASS**（10 个阶段全部执行）；报告开头没有"这是探测中途的检查点"，也没有「开发机脚本化自检」；自动判定不以「测试不完整」开头 |
| 3 | GLES 渲染验证 | 摘要行「浏览器版管线所需能力（带 ★ 的门槛项）」是 **PASS**（既不是「未测完」也不是 FAIL），即「通过 N / 未通过 0」。有未通过项时，必须有替代方案并写进 D 节 |
| 4 | 像素画面正确 | `upscale_320x240`、`upscale_256x192` PASS；**并需人工确认**显示测试时色条顺序正确、1px 网格锐利 |
| 5 | 输入映射完成 | `two_analog_sticks`、`shoulder_buttons`、`mapping_generated`、`mapping_verified` PASS，`mapping_verified` 为 20/20 |
| 6 | 音频验证 | `audio_device_open`、`audio_pause_resume`、`audio_resumed`、`audio_playback` PASS；**并需人工确认**听到了音调 / 扫频 / 噪声 |
| 7 | PortMaster 生命周期 | `log.txt` 里 `PortMaster control.txt: yes`、`cwd` 是移植目录、报告在 `output/`、`probe exit code: 0`；**并需人工确认**退出后回到游戏列表 |
| 8 | 移植决策记录 | `docs/device-capability-report.md` 的 D 节每行都已填写，没有"待定" |

### 5.3 怎么读报告

- **先看报告开头的运行参数，再看第 0 节结论摘要的第一行「运行完整性」。** 运行参数是 `--auto` 或 `--script`（后者在开头和自动判定里都标着「开发机脚本化自检」）的都不是实机验收运行。
  「运行完整性」是 WARN 就说明有阶段没有执行完：被 `--skip` 跳过、`--auto` 没做映射向导、没有检测到摇杆、没有窗口、被中止。
  此时自动判定以「【测试不完整，以下判定只覆盖已执行的部分，不能作为验收依据】」开头，后面即使写着"路线可行"也不能当结论用；原因列在报告末尾的「各阶段执行情况」表里。
- **设备是 ES3 及以上、而 GLES 能力查询或功能测试没跑完时，不出渲染路线结论**，自动判定是「测试不完整，无法判定渲染路线」，门槛项一行显示「未测完」。
  设备只提供 ES2 时，路线结论（GLES2）只取决于上下文的实际版本，所以照常给出，但报告照样带「测试不完整」标记。
- **带 ★ 前缀的检查项是移植门槛**（浏览器版 WebGL2 管线的硬性依赖）。门槛项只有 PASS 才算通过；`FAIL ★`、`SKIP ★`、`WARN ★` 都算未通过。
- **性能一行「可维持 30 FPS 的最高档位」只针对地形 + 云层。** PASS 表示有档位的地形 + 云层 p95 落在场景预算（默认 20 ms）内；
  WARN 表示没有档位落在预算内（说明里会写"只看压力着色器"能跑的最高档位），或者连 256×192 都超过一帧的时间。它不代表完整游戏的帧率。
- **自洽性检查**：摘要里"通过 X / 未通过 Y"的 X+Y 应等于检查表里带 ★ 前缀的行数，也应等于末尾"总计"里声明的门槛项数量。可以直接跑 4.4 的脚本。
- 需要人确认的四件事（画面、声音、手感、返回列表）报告里**不会**替你判断，要单独记录。

### 5.4 实机可能出现的异常与含义

| 现象 | 含义 | 看哪里 |
|---|---|---|
| 「运行完整性」是 WARN，自动判定以【测试不完整】开头 | 有阶段没有执行完（`--skip`、`--auto`、没有摇杆、被中止） | 报告末尾「各阶段执行情况」表。这样的报告不能用于验收，按 5.1 的方式重跑 |
| 自动判定是「测试不完整，无法判定渲染路线」 | GLES 能力查询或功能测试没跑完（通常是被跳过或被中止） | 同上 |
| `log.txt` 有 `the <arch> binary did not start` | 按内核位数选的二进制起不来，已自动换另一个架构 | 同一行后面跑的是哪个二进制、最终退出码 |
| 退出码 2，且有 `output-alt-sdl/` | 默认 SDL2 拿不到窗口，已用备用 SDL2 重跑 | 两份报告对比；这是显示栈问题，门槛 1 不通过 |
| 退出码 3，`probe.log` 末尾有 `[WATCHDOG]` | 驱动在编译压力着色器或重建上下文时没有返回 | 报告是检查点，之前的结果仍可用；性能与稳定性数据缺失 |
| `haptic_gpio_rumble` 是 SKIP | 固件没有导出震动 GPIO，或没有声明 `RUMBLE_GPIO` | 该行说明里有路径与原因。不要为了通过而手动导出引脚 |
| `stress_shader` 是 WARN | 驱动编译不了 200/140 步的循环，已降低循环上限 | 超过上限的档位测得的帧时间偏低 |
| 某个 `perf_*` 一行写「采样不足」 | 该档位 4 秒内不足 10 帧（每帧超过 400 ms） | p95 不可信，不参与推荐；这本身就是"远达不到 30 FPS"的信号 |
| `perf_recommendation` 是 WARN「所有档位…没有稳定达到 30 FPS」 | 连 256×192 的地形 + 云层都超过 33.4 ms | 即使 GLES3 能力齐全，性能也不支持现有管线；D 节的渲染降级策略要据此填写 |

## 6. 已知局限与未验证项

请把这一节当作评审的起点，而不是可以跳过的部分。

1. **没有任何设备数据。** 本文档和仓库里所有数字都来自开发机。
2. **SpruceOS 的适配是照源码写的，没有在设备上验证。** 涉及：移植目录 `/mnt/SDCARD/Roms/ports/<name>/`、脚本由 `setsid` 直接执行且输出进
   `Saves/spruce/port.log`、PortMaster 位于 `/mnt/SDCARD/Persistent/portmaster/PortMaster`、`RUMBLE_GPIO=gpio227`、
   Brick 系专用 SDL2 在 `/mnt/SDCARD/spruce/brick/sdl2`。固件更新后这些可能变化。
3. **设备 glibc 版本未知。** 构建基线是 glibc 2.31；设备更低的话二进制起不来，需要换更老的基线。
4. **压力测试不代表完整游戏的性能。** 压力着色器只含地形与云层；20 ms 的场景预算是估算值，没有用真实场景校准。
   评审意见里的帧预算拆分（地形与云层 20、飞机 / 实体 / 特效 4、HUD / 合成 3、模拟 2、余量 4.3 ms）与当前默认一致，但各部分的实测耗时只有进入 Phase 1A 后才有。
5. **回归测试全部跑在 x86_64 容器 + 软件渲染上。** 与性能有关的三个场景（S10–S12）靠给每帧注入固定耗时来模拟慢设备，不涉及真实 GPU；
   容器没有声卡和输入设备（S11 / S13 用 SDL 虚拟手柄）。
6. **本地的已知差异**：Mesa llvmpipe 的 `glGetBufferSubData` 回读不到映射写入的数据（记 WARN）；Xvfb 没有垂直同步；
   Mesa 的 GLES 入口点落在 `libGLdispatch`，所以本地报告里"实际加载的 OpenGL ES"显示的是 `libGLdispatch`，设备上应是 `libGLESv2`。
7. **开发中修过的缺陷**（供评审判断同类问题是否还有）：
   - 两处 `strprintf` 传 `std::string` 导致报告乱码；
   - 门槛项为 SKIP / WARN 时未计入"未通过"；门槛项通过时没有 ★ 标记；架构选错时没有回退；
   - 外部评审查出：跳过功能测试时自动判定仍给出「GLES3 路线可行」；性能测试把预热帧算进采样窗口，一帧都没采到的档位因 p95 取 0 被当成达标推荐；
   - 修复过程中自查发现：`--auto` 且没有摇杆时输入阶段被记为已执行，运行完整性误判 PASS；`--auto` 模式下"没做向导"的原因被写成「用户跳过」；
     `dev.sh` 改环境变量透传时漏掉 `RUN`，导致"只编译"模式下跑了探针（套件 10 分钟没有输出，才发现的）；探针与启动脚本的日志都是追加写的，
     同一目录第二次运行时日志与报告对不上；
   - 构建：bullseye 的包已从在线镜像下架，默认源慢且经代理时偶发连接失败，安装步骤改为整步重试并校验关键包；
   - 测试脚本自身：`verify-binaries.sh` 的期望值曾把动态依赖的顺序写错（`sort` 在 C locale 下区分大小写），第一次对最终产物运行时才暴露，已改为忽略大小写排序；
   - 第二轮评审查出（详见第 10 节）：启动脚本放宽了 `/dev/uinput`、`/dev/tty1` 的权限且不恢复；S4 的两份报告其实过不了核对脚本，而文档当时写着"每份报告都已核对"
     （S4 场景没有调用核对）；核对脚本不检查阶段表是否齐全，删掉阶段记录也能通过；`--script` 的报告在开头被记成 `interactive`。

## 7. 评审时请遵守

- 不修改 `index.html`；不开始任何游戏模块或飞行模型的工作，不进入 Phase 1。
- 不要为了让门槛通过而放宽探针的判定逻辑或容差。如果认为某项判定本身不合理，请在评审意见里单列，说明理由。
- 不要手动导出 GPIO，也不要在 `RUMBLE_GPIO` 未声明时给它赋值来"让震动测试通过"。
- 未经要求不提交、不推送。

## 8. 评审产出

请交回以下五项：

1. **代码评审意见清单**：每条注明严重度（阻塞 / 重要 / 建议）、文件与行号、问题说明、建议。
2. **开发机复现结果**：按 4.2 与 4.3 的表格填写实际得到的数字；与本文档不一致的地方逐条说明。
3. **实机验收记录**：`docs/device-capability-report.md` 的 B 节逐条勾选，C.0 粘贴报告全文，C.1 填关键数字；
   画面、声音、手感、返回列表四项的人工确认单独注明是谁在什么时间确认的。
4. **移植决策记录**：同文件 D 节，每一行都要有结论和依据（引用 C 节的具体数字）。
5. **结论**：通过 / 有条件通过（列出条件）/ 不通过（列出原因）。

## 9. 第一轮外部评审意见的处理（2026-12-26，对应探针 0.2.0）

| # | 评审意见 | 处理 | 验证 |
|---|---|---|---|
| 1 | 自动判定可能产生错误的通过结论：阶段被 `--skip` 跳过后门槛项缺失，仍判「GLES3 路线可行」（实测 18 项对 34 项） | 新增独立的**运行完整性**检查 `run_completeness`：10 个阶段逐一记录执行情况，报告末尾出表。GLES 能力查询或功能测试不完整时判定为「测试不完整，无法判定渲染路线」，门槛项一行显示「未测完」；输入阶段只有映射向导真的生成了映射才算执行完；不完整报告的自动判定以「【测试不完整，…不能作为验收依据】」开头 | S1（跳过 display / perf / gl）、S5（没有摇杆）、S11（`--auto` 且有摇杆）、S13（完整流程得到 PASS）；`report-check.py` 的运行完整性规则 |
| 2 | 性能测试存在误推荐高画质：预热帧算进采样窗口，采样 0 帧时 p95 取 0 被当成达标 | 预热（2 秒）不占采样窗口；采样不足 10 帧的档位标「采样不足」，不算 PASS、不参与推荐；推荐只从采样充分且达标的档位里选 | S10（每帧 400 ms：7 个档位都采到帧、全部超出预算、没有任何推荐）、S12（正常速度：每档至少 10 帧，推荐与数据一致）；`report-check.py` 的性能推荐规则 |
| 3 | 压力测试无法代表完整游戏性能：只测地形 + 云层，帧时间不等于游戏帧时间 | 推荐改为按**完整帧预算**：地形 + 云层的 p95 须落在场景预算内（默认 20 ms），超出的档位不作为可用档位推荐；报告写明「帧预算假设」和「压力着色器覆盖范围」。**没有做**更接近游戏的压力场景——同意评审"探针投入过多"的判断，真实场景的帧预算留到 Phase 1A 用实际代码校准 | S11（每兆像素注入 175 ms：超出预算的高分辨率档位不被推荐）；`docs/device-capability-report.md` D 节的渲染降级策略 |
| 4 | 生命周期测试工具在被忽略的目录里 | v0.2.0 起测试框架移到 `native/docker/tests/`（入口 `lifecycle.sh`，13 个场景）。两份第三方 `control.txt` 由 `fetch-refs.sh` 下载并校验 git blob 哈希。 | 全新环境一条命令可复现，参考文件上游变动时下载脚本报错 |
| — | 探针投入过多；下一步最有价值的是第一份真机报告；暂不进入完整 Phase 1 | 采纳：本轮只修判定问题，不加探针功能；不进入 Phase 1 | — |

## 10. 第二轮外部评审意见的处理（2026-12-26，对应探针 0.2.1）

第二轮评审的结论是"探针工程评审有条件通过，Phase 0 实机验收继续待定"，并建议停止继续扩充探针。下面是它新发现的四处的处理；除此之外没有改动探针功能。

| # | 评审意见 | 处理 | 验证 |
|---|---|---|---|
| 1 | 启动脚本放宽系统设备权限（`chmod 666 /dev/uinput`、`/dev/tty1`），退出后不恢复；探针在这之后才采集设备信息，报告里记录的权限可能已受探针自身影响 | 删除这两行，保留设备原有权限。真遇到权限问题再按实际需求处理 | 部署包里的启动脚本与 `port/dusk-patrol.sh` 逐字节一致；回归套件里经启动脚本运行的场景（S1–S5、S8–S10、S12、S13）照常通过 |
| 2 | 97 条断言通过，但 S4 的两份报告过不了核对脚本（没有窗口时探针优先给「显示栈不可用」，脚本没考虑这个优先级；S4 场景又没有调用核对），所以"每份报告都已核对"的说法不准确 | 核对脚本：没有窗口时不要求「无法判定」——「显示栈不可用」或「上下文创建失败」本身就是结论。回归套件里除了不产生完整报告的看门狗自检（S7），每个场景的报告都调用核对（新增 S2、S3、S4 两份、S6、S8、S9 共 8 处）。文档改为如实表述 | S4 的两份报告核对通过；对回归目录里现存的全部报告运行核对脚本，全部通过 |
| 3 | 报告完整性核对有盲区：删掉某阶段的记录、删掉整张阶段表、删掉运行完整性检查项，核对仍然通过 | 核对脚本增加：阶段表必须正好是 10 个阶段各一行（不缺、不重复）；`run_completeness` 检查项必须存在并与阶段表一致（全部"已执行"才是 PASS，未执行的阶段要逐个列在说明里）；摘要里「运行完整性」的状态与检查项一致 | S13 用三种被改动的报告（阶段表缺一行、整张阶段表被删、运行完整性检查项被删）反向验证，核对脚本对每一种都报错 |
| 4 | `--script` 的报告可以把运行完整性、GLES 门槛、映射验证都跑成 PASS，但开头把运行参数记为 `interactive`，整理大量报告时容易与实机报告混淆 | 报告第一行如实写出运行参数；开头加一行加粗的「开发机脚本化自检」；自动判定里加【开发机脚本化自检：虚拟手柄代替真实输入】。核对脚本检查这一标记；验收门槛第 2 条要求报告里没有它 | S11、S13 的报告；核对脚本的 `--script` 规则 |
| — | 保存源码版本，然后上实机 | 本轮只做以上四处修正。测试版本见 `phase0-probe-v0.2.1`。 | 待实机验证 |
