# native/docker/tests — Phase 0 回归测试

这些测试验证的是**探针自身的逻辑和启动脚本的行为**，全部在 x86_64 容器里跑（Xvfb + Mesa llvmpipe 软件渲染、
没有声卡和输入设备）。它们不能替代 Brick Pro 实机验收，只保证交给实机去跑的东西在逻辑上是对的。

| 文件 | 作用 |
|---|---|
| `lifecycle.sh` | **入口**（宿主机执行）：编译 x86_64 探针、准备被测文件、在工具链容器里运行 `lifecycle-run.sh` |
| `lifecycle-run.sh` | 容器内的测试主体：13 个场景、108 条断言 |
| `report-check.py` | 核对探针报告是否自洽（UTF-8、门槛项计数、阶段表与运行完整性、`--script` 标记、性能推荐） |
| `verify-binaries.sh` | 核对设备二进制（架构、解释器、依赖、glibc 符号版本） |
| `fetch-refs.sh` | 下载两份第三方 `control.txt`，按 git blob 哈希校验 |
| `fixtures/spruce/` | 自己写的替身文件（`device_info.txt`、`funcs.txt`、`gamecontrollerdb.txt`） |

## 运行

```bash
native/docker/tests/lifecycle.sh
```

首次运行会构建工具链镜像（需要联网；国内可用 `DEBIAN_MIRROR=http://mirrors.aliyun.com/debian-archive/debian`，
bullseye 已停止维护，必须是 archive.debian.org 的归档镜像）并下载两份参考文件。
之后都走缓存。可选项见脚本开头的注释（`SKIP_BUILD=1` 不重新编译、`NO_FETCH=1` 不联网）。

核对部署包里的设备二进制：

```bash
docker run --rm -v "$PWD/native/build/package:/p:ro" \
  -v "$PWD/native/docker/tests/verify-binaries.sh:/t/verify-binaries.sh:ro" \
  dusk-probe-toolchain sh /t/verify-binaries.sh
```

核对一份报告（任何一份，包括从设备上回收的）：

```bash
python3 native/docker/tests/report-check.py <报告.md> [<probe.log>]
```

## 场景

| # | 验证什么 |
|---|---|
| S1 | 没有 PortMaster 时手动运行；**跳过功能测试时自动判定必须是「测试不完整，无法判定渲染路线」** |
| S2 | 真实的 PortMaster 通用 `control.txt`；stdin 一直不关闭也不会卡死 |
| S3 | SpruceOS @ Brick Pro 的目录、环境变量与 `setsid` 启动方式 |
| S4 | 默认 SDL2 拿不到窗口时换备用 SDL2 重试；自动判定为「显示栈不可用」；两份报告都通过核对 |
| S5 | GPIO 震动（模拟 sysfs 节点）、上下文销毁重建、`controlfolder` 透传、实际加载的库 |
| S6 | GPIO 震动的保守分支：节点未导出、引脚名不合法、固件未声明；同一个输出目录跑两次，`probe.log` 不累积上一次的内容 |
| S7 | 卡死看门狗：驱动调用不返回时以退出码 3 结束并留下日志 |
| S8 / S9 | 内核位数与用户态不一致时换另一个架构的二进制；包里只有一种架构；同一移植目录再启动一次，`log.txt` 不累积 |
| S10 | **极慢的设备**（每帧注入 400 ms）：预热不占采样窗口，采不到帧的档位不会被推荐 |
| S11 | **填充率受限的设备**（按分辨率注入耗时）+ 不带 `--skip` 的 `--auto` 流程（`--script` 只提供虚拟摇杆，模拟在真机上用 SSH 跑 `--auto`）：按场景帧预算推荐；`--auto` 不做映射向导，运行完整性不 PASS，自动判定以「测试不完整」开头 |
| S12 | 正常速度下性能推荐与各档位数据自洽 |
| S13 | **完整流程**（`--script` 虚拟手柄走完映射向导与验证，不跳过任何阶段）：运行完整性 PASS；报告标明「开发机脚本化自检」；核对脚本能发现被改动的报告（阶段表缺一行 / 整张阶段表被删 / 运行完整性检查项被删） |

## 自动判定的几条规则（测试断言的依据）

- **门槛项只有 PASS 才算通过。** 带 ★ 前缀的检查项是浏览器版 WebGL2 管线的硬性依赖；`FAIL ★`、`SKIP ★`、`WARN ★` 都算未通过。
- **没测不等于通过。** 有阶段被 `--skip` 跳过、没有窗口、中途被中止，或者映射向导没有生成映射（`--auto` 模式、用户跳过、
  没有检测到摇杆）时，摘要第一行「运行完整性」是 WARN，自动判定以「测试不完整」开头；GLES 功能测试没跑完时不出渲染路线结论。
  输入阶段只有映射向导真的生成了映射才算执行完，所以只有 10 个阶段全部执行的运行才可能是 PASS，实机验收必须是交互模式、不带 `--skip` 的完整运行。
- **性能推荐按完整游戏的帧预算。** 压力着色器只含地形与云层，推荐的是第一个 p95 落在场景预算（默认 20 ms）内的档位；
  采样不足 10 帧的档位不参与推荐。
- **没有窗口时不要求「无法判定」。** 探针优先给「显示栈不可用」或「上下文创建失败」，这本身就是结论；有窗口而功能测试没跑完才必须是「无法判定」。
- **阶段表必须正好是 10 个阶段各一行。** `run_completeness` 检查项必须存在，并且与阶段表一致：全部"已执行"才是 PASS，没执行的阶段要一个不漏地列在说明里。
- **`--script` 的报告必须标明「开发机脚本化自检」。** 整理大量报告时不至于和实机验收报告混淆。

## 参考文件

测试需要两份第三方脚本，它们不在仓库里，由 `fetch-refs.sh` 下载并校验：

| 文件 | 来源 | git blob |
|---|---|---|
| `ref/spruce/control.txt` | `spruceUI/spruceOS` 的 `App/PortMaster/control.txt`（MIT） | `9bc4ba61408f…` |
| `ref/generic/control.txt` | `PortsMaster/PortMaster-Releases` 的 `PortMaster/control.txt` | `201e2f7f2bc7…` |

上游改动后 `fetch-refs.sh` 会报错。这时先看清差异，再更新脚本里的哈希。
