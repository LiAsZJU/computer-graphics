#!/usr/bin/env bash
# DUSK PATROL Phase 0 回归测试（在工具链容器内运行；入口是 native/docker/tests/lifecycle.sh，它负责准备 /t 下的文件）。
#
# 用真实的 control.txt（PortMaster 通用版 / SpruceOS 版）复现各前端的启动方式，核对启动脚本的生命周期，
# 并核对探针的自动判定逻辑（运行完整性、性能推荐）。/t 下需要：
#   dusk-patrol-probe            x86_64 探针（当前源码编译）
#   dusk-patrol-probe.aarch64    起不来的"另一个架构"的二进制（真的 aarch64 探针，或替身）
#   dusk-patrol.sh               被测启动脚本
#   ref/                         参考文件：generic/control.txt、spruce/{control.txt,device_info.txt,funcs.txt,gamecontrollerdb.txt}
#   report-check.py              报告自洽性核对
#
# 运行完整性（run_completeness）的规则：所有阶段都以"已执行"开头才算 PASS。输入阶段只有映射向导真的生成了映射才算
# 执行完，所以只有 S13（--script 虚拟手柄走完向导）能得到 PASS；其余场景都应有明确的不完整原因
# （--skip、--auto 不做向导、没有摇杆），且自动判定以「测试不完整」开头。
set -u
T="${T:-/t}"
PROBE="$T/dusk-patrol-probe"
PASS=0; FAIL=0
check() {  # check <描述> <条件结果>
  if [ "$2" = 0 ]; then PASS=$((PASS+1)); echo "  ok   $1"; else FAIL=$((FAIL+1)); echo "  FAIL $1"; fi
}
# 固定字符串匹配：断言里的 **PASS** 含星号，当正则用时 * 是量词
has() { grep -qF -- "$2" "$1"; }
# 报告自洽性（UTF-8、门槛项计数、运行完整性、性能推荐）；$2 是可选的 probe.log。核对到的数据直接打印
report_check() {
  python3 "$T/report-check.py" "$1" ${2:+"$2"} > "$1.check.txt" 2>&1
  local rc=$?
  sed 's/^/       /' "$1.check.txt" | head -n 12
  return $rc
}
# rc_check <报告> [<probe.log>|""] <描述>：report_check 不能放进 $() 里，否则它的输出会被当成 check 的参数
rc_check() { report_check "$1" "$2"; check "$3" $?; }
mkpkg() {  # mkpkg <目标目录>
  rm -rf "$1"; mkdir -p "$1/dusk-patrol/bin/x86_64"
  cp "$T/dusk-patrol.sh" "$1/dusk-patrol.sh"; cp "$PROBE" "$1/dusk-patrol/bin/x86_64/dusk-patrol-probe"
  chmod -x "$1/dusk-patrol/bin/x86_64/dusk-patrol-probe"   # 模拟 zip 解压后丢失可执行位
}
rm -rf "$T"/s[0-9]* "$T/home" "$T/pm-generic" "$T/fifo" "$T/fakegpio" "$T/emptygpio" /mnt/SDCARD
mkdir -p "$T/home"

Xvfb :99 -screen 0 1024x768x24 -nolisten tcp > "$T/xvfb.log" 2>&1 &
XVFB=$!
sleep 2
COMMON_ENV="DISPLAY=:99 HOME=$T/home SDL_AUDIODRIVER=dummy"

echo "== S1: 无 PortMaster（SSH 手动运行），stdout 重定向到文件；跳过功能测试时不得给出渲染路线结论"
mkpkg "$T/s1"
cd /tmp
env $COMMON_ENV timeout 200 bash "$T/s1/dusk-patrol.sh" --auto --skip input --skip perf,display,gl --watchdog 120 > "$T/s1.out" 2>&1
rc=$?
R="$T/s1/output/device-capability-report.md"
check "退出码 0 (got $rc)" $([ $rc -eq 0 ]; echo $?)
check "识别为无 PortMaster" $(has "$T/s1/log.txt" "PortMaster control.txt: no"; echo $?)
check "输出目录 output/ 有报告" $([ -f "$R" ]; echo $?)
check "stdout 不是终端时不启动 tail" $(has "$T/s1/log.txt" "stdout tty: no" && ! pgrep -f "tail -f $T/s1" >/dev/null; echo $?)
check "探针看到 --auto 参数" $(has "$R" '探针参数：`--auto`'; echo $?)
check "跳过功能测试 -> 自动判定为「测试不完整，无法判定渲染路线」" $(has "$R" '**测试不完整，无法判定渲染路线**' && ! has "$R" '**GLES3 路线可行**'; echo $?)
check "门槛项一行显示「未测完」，不显示 PASS" $(has "$R" '门槛项） | **未测完** |' && ! has "$R" '门槛项） | **PASS** |'; echo $?)
check "运行完整性为 WARN，并列出没有执行的阶段" $(has "$R" '(`run_completeness`) | WARN | GLES 功能测试：跳过（--skip gl）'; echo $?)
check "各阶段执行情况表列出被跳过的阶段" $(has "$R" '| GLES 功能测试 | 跳过（--skip gl） |' && has "$R" '| 性能 | 跳过（--skip perf） |'; echo $?)
check "自动判定以「测试不完整」开头（不完整的报告不能先说路线可行）" $(grep -F '**自动判定**：**【测试不完整，' "$R" >/dev/null; echo $?)
rc_check "$R" "" "报告自洽（UTF-8 / 门槛项计数 / 运行完整性）"

echo "== S2: 真实 PortMaster 通用 control.txt，stdin 是一直不关闭的管道（验证不卡死）"
mkpkg "$T/s2"
mkdir -p "$T/pm-generic"; cp "$T/ref/generic/control.txt" "$T/pm-generic/control.txt"
cp "$T/ref/spruce/gamecontrollerdb.txt" "$T/pm-generic/gamecontrollerdb.txt"
mkfifo "$T/fifo"; ( sleep 40 > "$T/fifo" & )
sleep 0.3
START=$(date +%s)
cd /tmp
env $COMMON_ENV PORTMASTER_DIR="$T/pm-generic" timeout 100 bash "$T/s2/dusk-patrol.sh" --auto --skip input --skip perf,display,gl --watchdog 120 < "$T/fifo" > "$T/s2.out" 2>&1
rc=$?
ELAPSED=$(( $(date +%s) - START ))
check "退出码 0 (got $rc)" $([ $rc -eq 0 ]; echo $?)
check "导入 controlfolder" $(has "$T/s2/log.txt" "controlfolder: $T/pm-generic"; echo $?)
check "导入 directory / SDL_GAMECONTROLLERCONFIG_FILE" $(has "$T/s2/log.txt" "SDL_GAMECONTROLLERCONFIG_FILE: $T/pm-generic/gamecontrollerdb.txt"; echo $?)
check "SDL_GAMECONTROLLERCONFIG_FILE 已 export 给探针子进程" $(has "$T/s2/output/device-capability-report.md" "SDL_GAMECONTROLLERCONFIG_FILE\` | $T/pm-generic/gamecontrollerdb.txt"; echo $?)
check "get_controls 没有卡在 stdin 上（耗时 ${ELAPSED}s，应远小于 40s）" $([ $ELAPSED -lt 25 ]; echo $?)
check "source control.txt 的输出没有混进日志" $( ! has "$T/s2/log.txt" "Testing for sudo"; echo $?)
rc_check "$T/s2/output/device-capability-report.md" "" "报告自洽"

echo "== S3: SpruceOS @ Brick Pro 环境（真实 SpruceOS control.txt + 前端注入的环境变量 + setsid 执行）"
mkdir -p /mnt/SDCARD/Persistent/portmaster/PortMaster /mnt/SDCARD/Saves/flip/home /mnt/SDCARD/Saves/spruce /mnt/SDCARD/Roms/ports /mnt/SDCARD/spruce/flip/bin
cp "$T/ref/spruce/"* /mnt/SDCARD/Persistent/portmaster/PortMaster/
mkpkg /mnt/SDCARD/Roms/ports/dusk-patrol
chmod +x /mnt/SDCARD/Roms/ports/dusk-patrol/dusk-patrol.sh
S3LOG=/mnt/SDCARD/Roms/ports/dusk-patrol/log.txt
cd /tmp
env -i PATH=/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin:/mnt/SDCARD/spruce/flip/bin \
  HOME=/mnt/SDCARD/Saves/flip/home LC_ALL=C PLATFORM=BrickPro RUMBLE_GPIO=gpio227 PORTS_DIR=/mnt/SDCARD/Roms/ports \
  XDG_DATA_HOME=/mnt/SDCARD/Persistent/portmaster/ \
  LD_LIBRARY_PATH=/mnt/SDCARD/spruce/flip/lib:/usr/lib:/lib:/usr/trimui/lib \
  SDL_AUDIODRIVER=dummy DISPLAY=:99 \
  setsid /mnt/SDCARD/Roms/ports/dusk-patrol/dusk-patrol.sh --auto --skip input --skip perf,display,gl --watchdog 120 \
  > /mnt/SDCARD/Saves/spruce/port.log 2>&1 &
SID=$!
wait "$SID"
rc=$?
check "退出码 0 (got $rc)" $([ $rc -eq 0 ]; echo $?)
check "controlfolder = Persistent/portmaster/PortMaster" $(has "$S3LOG" "controlfolder: /mnt/SDCARD/Persistent/portmaster/PortMaster"; echo $?)
check "前端环境变量保留（PLATFORM / RUMBLE_GPIO）" $(has "$S3LOG" "PLATFORM: 'BrickPro'" && has "$S3LOG" "RUMBLE_GPIO: 'gpio227'"; echo $?)
check "LD_LIBRARY_PATH 以 PortMaster lib 开头" $(has "$S3LOG" "LD_LIBRARY_PATH: /mnt/SDCARD/Persistent/portmaster/lib:"; echo $?)
check "PATH 以 PortMaster bin 开头" $(has "$S3LOG" "PATH: /mnt/SDCARD/Persistent/portmaster/bin:"; echo $?)
check "ESUDO 为空（root 运行）" $(has "$S3LOG" "ESUDO: ''"; echo $?)
check "报告写在端口目录的 output/" $([ -f /mnt/SDCARD/Roms/ports/dusk-patrol/output/device-capability-report.md ]; echo $?)
check "前端的 port.log 里有记录" $([ -s /mnt/SDCARD/Saves/spruce/port.log ] && grep -q "probe exit code" /mnt/SDCARD/Saves/spruce/port.log; echo $?)
check "无残留进程" $([ "$(pgrep -f dusk-patrol-probe | wc -l)" -eq 0 ]; echo $?)
rc_check /mnt/SDCARD/Roms/ports/dusk-patrol/output/device-capability-report.md "" "报告自洽"

echo "== S4: 默认 SDL 拿不到窗口（退出码 2）时用备用 SDL2 重试"
mkpkg "$T/s4"
mkdir -p /mnt/SDCARD/spruce/brick/sdl2
ln -sf /usr/lib/x86_64-linux-gnu/libSDL2-2.0.so.0 /mnt/SDCARD/spruce/brick/sdl2/libSDL2-2.0.so.0
cd /tmp
env HOME="$T/home" SDL_AUDIODRIVER=dummy timeout 200 bash "$T/s4/dusk-patrol.sh" --auto --skip input --skip perf,display,gl --watchdog 120 > "$T/s4.out" 2>&1
rc=$?
check "最终退出码 2（两次都无窗口）(got $rc)" $([ $rc -eq 2 ]; echo $?)
check "触发了备用 SDL2 重试" $(has "$T/s4/log.txt" "retrying with /mnt/SDCARD/spruce/brick/sdl2"; echo $?)
check "重试结果写在 output-alt-sdl/" $([ -f "$T/s4/output-alt-sdl/device-capability-report.md" ]; echo $?)
check "重试时备用目录排在 LD_LIBRARY_PATH 最前" $(has "$T/s4/log.txt" "run: env LD_LIBRARY_PATH=/mnt/SDCARD/spruce/brick/sdl2:"; echo $?)
check "无窗口时自动判定为「显示栈不可用」" $(has "$T/s4/output-alt-sdl/device-capability-report.md" '**显示栈不可用**'; echo $?)
rc_check "$T/s4/output/device-capability-report.md" "" "默认 SDL2 那份报告自洽（没有窗口：判定是「显示栈不可用」，不要求「无法判定」）"
rc_check "$T/s4/output-alt-sdl/device-capability-report.md" "" "备用 SDL2 那份报告自洽"

echo "== S5: GPIO 震动（模拟 sysfs 节点）、上下文重建稳定性、controlfolder 透传、实际加载的库"
mkpkg "$T/s5"
mkdir -p "$T/fakegpio/gpio227" "$T/emptygpio"
echo out > "$T/fakegpio/gpio227/direction"; echo 0 > "$T/fakegpio/gpio227/value"
( sleep 60 > "$T/fifo" & )   # S2 的写端可能已退出：重新打开，免得 control.txt 的 get_controls 卡在 stdin 上
sleep 0.3
cd /tmp
env $COMMON_ENV RUMBLE_GPIO=gpio227 DUSK_PROBE_GPIO_ROOT="$T/fakegpio" PORTMASTER_DIR="$T/pm-generic" \
  timeout 200 bash "$T/s5/dusk-patrol.sh" --auto --skip perf,display,gl --watchdog 120 < "$T/fifo" > "$T/s5.out" 2>&1
rc=$?
R="$T/s5/output/device-capability-report.md"
check "退出码 0 (got $rc)" $([ $rc -eq 0 ]; echo $?)
check "GPIO 震动 PASS" $(has "$R" '| GPIO 震动 (gpio227) (`haptic_gpio_rumble`) | **PASS** |'; echo $?)
check "写 1 后读回 1，写 0 后读回 0" $(has "$R" '写 1 成功，写 0 成功，读回 1 -> 0'; echo $?)
check "结束时马达停止 (value=0)" $([ "$(cat "$T/fakegpio/gpio227/value")" = 0 ]; echo $?)
check "haptic_any PASS（没有 SDL 震动设备，靠 GPIO 通过）" $(has "$R" '(`haptic_any`) | **PASS** |'; echo $?)
check "上下文重建稳定性 3/3" $(has "$R" '(`context_stability`) | **PASS** | 3/3 次成功'; echo $?)
check "没有摇杆时输入阶段只算部分执行（向导没做就不算已执行）" $(has "$R" '| 输入与震动 | 部分执行（映射向导未做：没有检测到摇杆设备） |'; echo $?)
check "报告记录启动脚本导出的 controlfolder" $(has "$R" "| \`controlfolder\` | $T/pm-generic |"; echo $?)
check "PortMaster 目录 = 带 control.txt 的目录" $(has "$R" "(\`pm_dir\`) | **PASS** | $T/pm-generic |"; echo $?)
check "getconf LONG_BIT 与指针宽度一致" $(has "$R" '(`long_bit`) | **PASS** | 64 (与指针宽度一致)'; echo $?)
check "实际加载的 SDL2 / EGL 库路径" $(has "$R" '实际加载的 SDL2` | /usr/lib/x86_64-linux-gnu/libSDL2-2.0' && has "$R" '实际加载的 EGL` | /usr/lib/x86_64-linux-gnu/libEGL'; echo $?)
check "已映射的图形库列出 libGLESv2 / libgbm / libSDL2" $(has "$R" 'libGLESv2.so' && has "$R" 'libgbm.so' && has "$R" 'libSDL2-2.0.so'; echo $?)
check "ALSA 配置线索一节" $(has "$R" 'ALSA / 音频设备' && has "$R" 'AUDIODEV (env)` | (unset)'; echo $?)
check "evdev 力反馈统计行" $(has "$R" '(`input_ff`) | INFO |'; echo $?)
check "最终报告不是检查点" $( ! has "$R" '这是探测中途的检查点'; echo $?)
rc_check "$R" "" "报告自洽（UTF-8 / 门槛项计数 / 运行完整性）"

echo "== S6: GPIO 震动的保守分支（节点未导出 / 引脚名不合法 / 未声明）；同一个输出目录跑两次，日志不累积"
cd /tmp
env $COMMON_ENV RUMBLE_GPIO=gpio227 DUSK_PROBE_GPIO_ROOT="$T/emptygpio" timeout 100 "$PROBE" --auto --skip perf,display,gl --out "$T/s6a" > "$T/s6a.out" 2>&1
rc=$?
check "退出码 0 (got $rc)" $([ $rc -eq 0 ]; echo $?)
check "节点未导出 -> SKIP，不自行导出" $(has "$T/s6a/device-capability-report.md" '(`haptic_gpio_rumble`) | SKIP |' && has "$T/s6a/device-capability-report.md" '未导出（探针不自行导出 GPIO）'; echo $?)
check "此时 haptic_any 为 WARN" $(has "$T/s6a/device-capability-report.md" '(`haptic_any`) | WARN |'; echo $?)
env $COMMON_ENV RUMBLE_GPIO="gpio227/../../x" timeout 100 "$PROBE" --auto --skip perf,display,gl --out "$T/s6a" > "$T/s6b.out" 2>&1
check "引脚名不合法 -> WARN 并忽略" $(has "$T/s6a/device-capability-report.md" '(`haptic_gpio_rumble`) | WARN | RUMBLE_GPIO 不是 gpio<编号>'; echo $?)
check "同一个输出目录再跑一次：probe.log 只含本次运行（日志与报告对应，不累积上一次的）" $([ "$(grep -c '==== DUSK PATROL Phase 0 probe v' "$T/s6a/probe.log")" -eq 1 ]; echo $?)
env $COMMON_ENV timeout 100 "$PROBE" --auto --skip perf,display,gl --out "$T/s6c" > "$T/s6c.out" 2>&1
check "固件未声明 RUMBLE_GPIO -> 未测试" $(has "$T/s6c/device-capability-report.md" '| `GPIO 震动` | RUMBLE_GPIO 未设置'; echo $?)
check "三个分支都没有产生残留进程" $([ "$(pgrep -f dusk-patrol-probe | wc -l)" -eq 0 ]; echo $?)
rc_check "$T/s6c/device-capability-report.md" "" "GPIO 保守分支的报告自洽"
rc_check "$T/s6a/device-capability-report.md" "" "第二次运行（引脚名不合法）的报告自洽"

echo "== S7: 卡死看门狗（SIGALRM）自检：驱动调用不返回时以退出码 3 结束并留下日志"
cd /tmp
START_S7=$(date +%s)
env $COMMON_ENV DUSK_PROBE_SELFTEST_ALARM=2 timeout 60 "$PROBE" --out "$T/s7" > "$T/s7.out" 2>&1
rc=$?
check "退出码 3 (got $rc)" $([ $rc -eq 3 ]; echo $?)
check "耗时约 2 秒（不是 30 秒）" $([ "$(( $(date +%s) - START_S7 ))" -lt 15 ]; echo $?)
check "日志里有 [WATCHDOG] 行" $(grep -qF "[WATCHDOG] selftest sleep did not return within 2 s" "$T/s7/probe.log"; echo $?)
check "没有残留进程" $([ "$(pgrep -f dusk-patrol-probe | wc -l)" -eq 0 ]; echo $?)

echo "== S8: 内核位数与用户态不一致（uname -m 报 aarch64，但该架构的二进制起不来）-> 换另一个架构的二进制"
mkpkg "$T/s8"
mkdir -p "$T/s8/dusk-patrol/bin/aarch64"; cp "$T/dusk-patrol-probe.aarch64" "$T/s8/dusk-patrol/bin/aarch64/dusk-patrol-probe"
chmod +x "$T/s8/dusk-patrol/bin/aarch64/dusk-patrol-probe"
cd /tmp
START_S8=$(date +%s)
env $COMMON_ENV DUSK_PROBE_ARCH=aarch64 timeout 200 bash "$T/s8/dusk-patrol.sh" --auto --skip input --skip perf,display,gl --watchdog 120 > "$T/s8.out" 2>&1
rc=$?
check "最终退出码 0 (got $rc)" $([ $rc -eq 0 ]; echo $?)
check "日志记录了架构回退" $(grep -qF "the aarch64 binary did not start (exit " "$T/s8/log.txt"; echo $?)
check "回退后跑的是 x86_64 二进制" $(grep -qF "bin/x86_64/dusk-patrol-probe --out" "$T/s8/log.txt"; echo $?)
check "每个二进制只试一次（架构回退只出现 1 次）" $([ "$(grep -cF "the aarch64 binary did not start" "$T/s8/log.txt")" = 1 ]; echo $?)
check "有报告" $([ -s "$T/s8/output/device-capability-report.md" ]; echo $?)
check "没有陷入重试循环（耗时 $(($(date +%s) - START_S8))s）" $([ $(( $(date +%s) - START_S8 )) -lt 60 ]; echo $?)
rc_check "$T/s8/output/device-capability-report.md" "" "架构回退后的报告自洽"

echo "== S9: 包里只有一种架构、而 uname -m 报的是另一种 -> 用现成的那个二进制；同一移植目录再启动一次，log.txt 不累积"
mkpkg "$T/s9"
cd /tmp
env $COMMON_ENV DUSK_PROBE_ARCH=aarch64 timeout 200 bash "$T/s9/dusk-patrol.sh" --auto --skip input --skip perf,display,gl --watchdog 120 > "$T/s9.out" 2>&1
rc=$?
check "退出码 0 (got $rc)" $([ $rc -eq 0 ]; echo $?)
check "日志说明用了现成的二进制" $(grep -qF "probe binary for arch aarch64 not found" "$T/s9/log.txt"; echo $?)
env $COMMON_ENV DUSK_PROBE_ARCH=aarch64 timeout 200 bash "$T/s9/dusk-patrol.sh" --auto --skip input --skip perf,display,gl --watchdog 120 > "$T/s9.out" 2>&1
check "再启动一次：log.txt 只有一段运行记录（每次启动从空日志开始）" $([ "$(grep -c '==== probe exit code:' "$T/s9/log.txt")" -eq 1 ]; echo $?)
rc_check "$T/s9/output/device-capability-report.md" "" "单架构包的报告自洽"

echo "== S10: 极慢的设备（每帧注入 400 ms）：预热不占采样窗口，采不到帧的档位不能被推荐"
mkpkg "$T/s10"
cd /tmp
env $COMMON_ENV DUSK_PROBE_PERF_DELAY_MS=400 timeout 300 bash "$T/s10/dusk-patrol.sh" --auto --skip input --skip display,gl --watchdog 240 > "$T/s10.out" 2>&1
rc=$?
R="$T/s10/output/device-capability-report.md"; L="$T/s10/output/probe.log"
check "退出码 0 (got $rc)" $([ $rc -eq 0 ]; echo $?)
check "7 个档位都采到了帧（预热不再吃掉采样窗口）" $([ "$(grep -c '\[perf\] [A-Za-z].*frames= *[1-9]' "$L")" -eq 7 ]; echo $?)
check "所有档位都如实报「超出预算」" $([ "$(grep -c 'budget 20 ms: over' "$L")" -eq 7 ]; echo $?)
check "没有任何档位被推荐（修复前会把 0 帧的 512x384 当成 p95=0 推荐出来）" $(grep -F '(`perf_recommendation`)' "$R" | grep -qF -e LEVEL -e PLAN && echo 1 || echo 0)
check "推荐一行是 WARN 并说明所有档位都不达标" $(has "$R" '(`perf_recommendation`) | WARN | 所有档位的压力着色器都没有稳定达到 30 FPS'; echo $?)
check "自动判定里没有出现推荐档位" $(grep -F '自动判定' "$R" | grep -qF '可用的最高内部渲染档位' && echo 1 || echo 0)
rc_check "$R" "$L" "推荐结果与各档位数据自洽"

echo "== S11: 填充率受限的设备（按分辨率注入 175 ms/兆像素）+ 不带 --skip 的 --auto 流程（--script 只提供虚拟摇杆，模拟在真机上用 SSH 跑 --auto）：按场景预算推荐；--auto 不做映射向导，所以运行完整性不算 PASS"
mkpkg "$T/s11"
cd /tmp
env $COMMON_ENV DUSK_PROBE_PERF_DELAY_MS_PER_MPIXEL=175 timeout 400 bash "$T/s11/dusk-patrol.sh" --auto --script --watchdog 360 > "$T/s11.out" 2>&1
rc=$?
R="$T/s11/output/device-capability-report.md"; L="$T/s11/output/probe.log"
check "退出码 0 (got $rc)" $([ $rc -eq 0 ]; echo $?)
check "运行完整性 WARN，且只差映射向导（--auto 不做向导）" $(has "$R" '(`run_completeness`) | WARN | 输入与震动：部分执行（映射向导未做：非交互模式） |'; echo $?)
check "其余 9 个阶段都已执行" $([ "$(grep -c '| 已执行' "$R")" -eq 9 ]; echo $?)
check "自动判定说明测试不完整（--auto 的报告不能作为验收依据）" $(grep -F '自动判定' "$R" | grep -qF '测试不完整'; echo $?)
check "自动判定以「测试不完整」开头，路线结论排在后面" $(grep -F '**自动判定**：**【测试不完整，' "$R" | grep -qF '**GLES3 路线可行**'; echo $?)
REC="$(grep -F '(`perf_recommendation`)' "$R")"
check "超出预算的 512x384 / 341x256 没有被当作可用档位推荐（PASS）" $(
  if grep -qF '**PASS**' <<<"$REC"; then grep -qF -e 'LEVEL0' -e 'LEVEL1' <<<"$REC" && echo 1 || echo 0
  else echo 0; fi)   # 不是 PASS 时，说明文字里可以提到它们（"只看压力着色器自身的最高档位是…"）
check "按场景预算给出结论" $(has "$R" '(`perf_recommendation`) | **PASS** |' || has "$R" '(`perf_recommendation`) | WARN | 没有档位落在场景预算'; echo $?)
rc_check "$R" "$L" "推荐结果与各档位数据自洽（第一个落在场景预算内的档位）"

echo "== S12: 正常速度下的性能测试：推荐结果与各档位数据自洽"
mkpkg "$T/s12"
cd /tmp
env $COMMON_ENV timeout 300 bash "$T/s12/dusk-patrol.sh" --auto --skip input --skip display,gl --watchdog 240 > "$T/s12.out" 2>&1
rc=$?
R="$T/s12/output/device-capability-report.md"; L="$T/s12/output/probe.log"
check "退出码 0 (got $rc)" $([ $rc -eq 0 ]; echo $?)
check "每个档位都采样充分（≥ 10 帧）" $([ "$(grep -c '\[perf\] [A-Za-z].*frames= *[1-9][0-9]' "$L")" -eq 7 ]; echo $?)
rc_check "$R" "$L" "推荐结果与各档位数据自洽"
check "自动判定的性能结论与推荐一行一致" $(
  REC="$(grep -F '(`perf_recommendation`)' "$R")"; V="$(grep -F '自动判定' "$R")"
  if grep -qF '**PASS**' <<<"$REC"; then grep -qF '可用的最高内部渲染档位' <<<"$V" && echo 0 || echo 1
  else grep -qF '性能：' <<<"$V" && echo 0 || echo 1; fi)
check "没有残留进程" $([ "$(pgrep -f dusk-patrol-probe | wc -l)" -eq 0 ]; echo $?)

echo "== S13: 完整流程（--script：虚拟手柄走完映射向导与验证，不跳过任何阶段）-> 运行完整性 PASS"
mkpkg "$T/s13"
cd /tmp
env $COMMON_ENV timeout 500 bash "$T/s13/dusk-patrol.sh" --script --watchdog 450 > "$T/s13.out" 2>&1
rc=$?
R="$T/s13/output/device-capability-report.md"; L="$T/s13/output/probe.log"
check "退出码 0 (got $rc)" $([ $rc -eq 0 ]; echo $?)
check "映射向导生成映射" $(has "$R" '(`mapping_generated`) | **PASS** |'; echo $?)
check "映射验证 20/20" $(has "$R" '(`mapping_verified`) | **PASS** | 观察到 20/20'; echo $?)
check "显示放大读回 PASS" $(has "$R" '(`upscale_320x240`) | **PASS** |' && has "$R" '(`upscale_256x192`) | **PASS** |'; echo $?)
check "运行完整性 PASS（10 个阶段全部执行）" $(has "$R" '(`run_completeness`) | **PASS** | 10 个阶段全部执行'; echo $?)
check "输入阶段记为已执行（向导做过了）" $(has "$R" '| 输入与震动 | 已执行 |'; echo $?)
check "自动判定不含「测试不完整」「无法判定」" $(grep -F '自动判定' "$R" | grep -qF -e '测试不完整' -e '无法判定' && echo 1 || echo 0)
rc_check "$R" "$L" "完整流程的报告自洽（含性能推荐）"
check "报告标明是开发机脚本化自检（--script），不会与实机验收报告混淆" $(has "$R" '探针参数：`--script' && has "$R" '开发机脚本化自检'; echo $?)
# 核对脚本的盲区自检（第二轮评审做过的人工变异）：阶段表缺一行 / 整张阶段表被删 / 运行完整性检查项被删，核对都必须报错
grep -v '^| GLES 功能测试 | ' "$R" > "$T/s13-mut1.md"
grep -v -E '^\| (平台探测|SDL 初始化|图形上下文|GLES 能力查询|GLES 功能测试|显示放大读回|输入与震动|音频|性能|上下文重建) \| ' "$R" > "$T/s13-mut2.md"
grep -v '(`run_completeness`)' "$R" > "$T/s13-mut3.md"
for m in 1 2 3; do
  python3 "$T/report-check.py" "$T/s13-mut$m.md" > "$T/s13-mut$m.txt" 2>&1
  mut_rc=$?
  case $m in 1) what="阶段表缺一行" ;; 2) what="整张阶段表被删" ;; 3) what="运行完整性检查项被删" ;; esac
  check "核对脚本能发现被改动的报告（$what）" $([ $mut_rc -ne 0 ]; echo $?)
done
check "没有残留进程" $([ "$(pgrep -f dusk-patrol-probe | wc -l)" -eq 0 ]; echo $?)

kill "$XVFB" 2>/dev/null
echo "== summary: PASS $PASS FAIL $FAIL"
[ $FAIL -eq 0 ]
