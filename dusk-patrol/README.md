# DUSK PATROL · Brick Pro 实机测试

**Phase 0 · v0.2.1 · 首次上机待验证**

目标设备为 TrimUI Brick Pro（A133P）。本次运行的是设备检测程序，约需 3–5 分钟。看到色条、按键和性能测试画面就说明已经进入探针。无需编译或安装 Docker。

**[直接下载掌机测试包（ZIP，1.56 MB）](https://github.com/LiAsZJU/computer-graphics/raw/refs/tags/phase0-probe-v0.2.1/dusk-patrol/packages/dusk-patrol-phase0-port.zip)** · [SHA-256 校验文件](packages/dusk-patrol-phase0-port.zip.sha256)

## 1. 安装和启动

1. 下载上面的 `dusk-patrol-phase0-port.zip`。如果下载了整个仓库，请先从 `dusk-patrol/packages/` 取出这个小包。
2. 在 SD 卡的 Ports 目录新建 `dusk-patrol/`。SpruceOS 使用卡上的 `Roms/ports/dusk-patrol/`，其他固件按实际的 Ports 路径放置。如果目录已存在，请先备份。
3. 解压到刚建的目录。启动脚本与同名子目录应并排放置，保留两个架构。确认脚本和程序可执行。

```text
Roms/ports/dusk-patrol/
├── dusk-patrol.sh
└── dusk-patrol/
    └── bin/
        ├── aarch64/dusk-patrol-probe
        └── armhf/dusk-patrol-probe
```

4. 在掌机前端刷新 Ports，选择 **dusk-patrol**。直接运行，使用实体按键完成向导。实机验收请勿加 `--auto`、`--skip` 或 `--script`。

## 2. 跟着屏幕完成测试

| 画面 | 操作与观察 |
|---|---|
| DISPLAY TEST | 色条从左到右为白、黄、青、绿、品红、红、蓝、黑。检查细网格是否清晰。320×240 居中有留边，256×192 应满屏。每档看完长按任意键 1 秒后松开。 |
| 原始输入与 MAPPING WIZARD | **短按**任意键进入向导。按提示逐个操作 20 个控件，每次松开再继续。面键按括号里的位置提示操作，例如 A 对应下方。摇杆按箭头推到底再回中。 |
| VERIFY | 再操作一遍所有控件。记下 `SEEN n/20` 和无反应的按键，长按任意键 3 秒结束验证。 |
| 震动、声音、性能 | 记录能否感到震动，能否听到音调、扫频和噪声。等待性能测试和 3 次窗口重建完成。 |
| PROBE FINISHED | 拍下结果，短按任意键退出。确认回到了游戏列表，画面没有残留。 |

如果无法完成向导，记下卡住的步骤，长按第一步录入的 A 键 3 秒中止向导。不要用其他按键凑齐计数。启动黑屏、闪退或没有震动也请反馈。

## 3. 回传结果

**再次启动会覆盖日志，请先拷走本次结果。** 在启动脚本所在目录，把以下文件打包，通过组内私聊回传。报告可能包含主机名、设备序列号、用户名和路径，请勿直接上传原始日志到公开仓库或 Issue。

- `log.txt`
- 整个 `output/`，含 `device-capability-report.md`、`probe.log`、`gamecontrollerdb.txt`（如有）
- 整个 `output-alt-sdl/`（如有，备用 SDL2 重试的结果）

启动失败时保留能找到的文件，附上屏幕照片及最后看到的提示。请同时发回这段简短记录。

```text
设备与固件版本 / 测试时间：
能否从 Ports 启动并正常返回列表：
两档画面、色条、网格和留边是否正常：
按键验证 __/20，异常控件：
能否听到三种声音 / 能否感到震动：
其他异常或卡住的步骤：
```

## 开发与核对

下列文档中的命令都从仓库的 `dusk-patrol/` 目录执行。源代码及部署包对应标签 `phase0-probe-v0.2.1`。探针独立运行，不依赖仓库的 `demo/`。

- [原生构建、设备部署与排错](native/README.md) · [开发机回归测试](native/docker/tests/README.md)
- [项目方案](DUSK_PATROL_TrimUI_Brick_Pro_Development_Plan.md) · [评审交接单](docs/phase0-review-handoff.md) · [验收表与移植决策](docs/device-capability-report.md)
