#!/bin/bash
# DUSK PATROL — Phase 0 实机探针的 PortMaster 启动脚本
#
# 验证内容：启动参数、工作目录、存档（输出）路径、退出码、退出后返回前端。
# 探针直接读取原始 SDL 摇杆输入来生成按键映射，所以本脚本刻意不启动 gptokeyb / oga_controls；
# 退出方式：探针完成后自动退出；长按任意按键 5 秒中止；看门狗超时（默认 900 秒）。
#
# 适配两类前端：
#   - 经典 PortMaster（ArkOS / muOS / RetroOZ …）：脚本由前端在 tty 上运行，stdout 上屏，log.txt 会 tail 到屏幕。
#   - SpruceOS（Brick Pro 的优先验证固件）：脚本被 `setsid` 直接执行，stdout 重定向到 Saves/spruce/port.log；
#     PortMaster 在 /mnt/SDCARD/Persistent/portmaster/PortMaster，端口目录是 /mnt/SDCARD/Roms/ports/<name>/。
# 不依赖 PortMaster 也能通过 SSH 手动运行（找不到 control.txt 时按无 ESUDO 处理）。
#
# 目录布局（由 native/docker/build.sh 组装）：
#   ports/dusk-patrol/dusk-patrol.sh            本脚本（需要可执行位）
#   ports/dusk-patrol/dusk-patrol/bin/aarch64/   64 位 ARM 探针
#   ports/dusk-patrol/dusk-patrol/bin/armhf/     32 位 ARM (hard-float) 探针
#   ports/dusk-patrol/output/                    探针输出（设备能力报告 / 日志 / gamecontrollerdb.txt）
#   ports/dusk-patrol/log.txt                    本脚本 + 探针的完整日志

# 本脚本所在目录 = 移植目录（不依赖 PortMaster 的 $directory 变量，SSH 手动运行也成立）
GAMEDIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
export GAMEDIR
PORTDIR="$GAMEDIR/dusk-patrol"
OUTDIR="$GAMEDIR/output"
LOG="$GAMEDIR/log.txt"
# 每次启动从空日志开始：报告只保留最后一次运行，日志里混着上一次的内容就会与报告对不上。
# 目录只读时写不进去，忽略即可（后面的追加写同样会失败，探针另有输出目录回退）
: > "$LOG" 2>/dev/null || true
PROBE_ARGS=("$@")   # 函数内的 $@ 是函数自己的参数，所以先存起来

# ---------- 1. 定位 PortMaster -------------------------------------------------
# 以 control.txt 是否存在为准。顺序：显式指定 → 固件约定位置 → 各前端常见位置
find_portmaster() {
  local c
  for c in "${PORTMASTER_DIR:-}" \
           "${XDG_DATA_HOME:-/nonexistent}/PortMaster" \
           "${HOME:-/nonexistent}/.local/share/PortMaster" \
           "/PortMaster" \
           "/opt/system/Tools/PortMaster" \
           "/opt/tools/PortMaster" \
           "/mnt/SDCARD/Persistent/portmaster/PortMaster" \
           "${PORTS_DIR:-/nonexistent}/PortMaster" \
           "/roms/ports/PortMaster" \
           "/roms2/ports/PortMaster" \
           "/storage/roms/ports/PortMaster" \
           "/mnt/mmc/PORTS/PortMaster" \
           "/mnt/mmc/ports/PortMaster" \
           "/sdcard/Ports/PortMaster" \
           "/mnt/SDCARD/Ports/PortMaster" \
           "/mnt/SDCARD/PORTS/PortMaster" \
           "/mnt/SDCARD/Roms/ports/PortMaster"; do
    [ -n "$c" ] && [ -f "$c/control.txt" ] && { printf '%s' "$c"; return 0; }
  done
  return 1
}
controlfolder="$(find_portmaster)" || controlfolder=""

# control.txt（以及 SpruceOS 经它引入的固件函数库）在子 shell 里 source：只把需要的变量带回来，
# 避免它改写本脚本的状态。stdin 接 /dev/null：经典 control.txt 的 `sudo` 提示与 get_controls 里
# 对未知设备执行的 grep（没有文件参数，会读 stdin）都不会卡住。
# 需要从 control.txt 带回的变量；PM_EXPORTED 里的还要 export 给探针子进程
PM_VARS="ESUDO ESUDOKILL directory controlfolder TASKSET ANALOGSTICKS LOWRES DEVICE param_device GPTOKEYB GPTOKEYB2 sdl_controllerconfig"
PM_EXPORTED="SDL_GAMECONTROLLERCONFIG SDL_GAMECONTROLLERCONFIG_FILE LD_LIBRARY_PATH PATH PM_PYTHON DEVICE_ARCH PLATFORM PLATFORM_ARCHITECTURE RUMBLE_GPIO PORTS_DIR CUR_TTY"
import_pm_vars() {
  local v
  for v in $PM_VARS $PM_EXPORTED; do
    eval "if [ -n \"\${$v+x}\" ]; then printf '%s=%q\n' '$v' \"\${$v}\"; fi"
  done
}
PM_FOUND="no"
PM_CONTROLFOLDER_FROM_TXT=""
if [ -n "$controlfolder" ]; then
  MYPM="$controlfolder"   # 已验证含 control.txt 的目录
  # shellcheck disable=SC1090
  eval "$(
    set +e +u
    cd "$GAMEDIR" || exit 0
    # shellcheck disable=SC1090
    . "$controlfolder/control.txt" </dev/null >/dev/null 2>&1
    if declare -F get_controls >/dev/null 2>&1; then get_controls </dev/null >/dev/null 2>&1; fi
    import_pm_vars
  )" && PM_FOUND="yes"
  # 经典 control.txt 会按它自己的候选表重算 controlfolder，找不到时指向不存在的目录：
  # 以本脚本验证过的为准，由它派生的 gamecontrollerdb.txt 路径也一并修正
  PM_CONTROLFOLDER_FROM_TXT="${controlfolder:-}"
  if [ "$controlfolder" != "$MYPM" ] && [ ! -f "$controlfolder/control.txt" ]; then
    case "${SDL_GAMECONTROLLERCONFIG_FILE:-}" in
      "$controlfolder"/*)
        [ -f "$SDL_GAMECONTROLLERCONFIG_FILE" ] || SDL_GAMECONTROLLERCONFIG_FILE="$MYPM/${SDL_GAMECONTROLLERCONFIG_FILE#"$controlfolder"/}"
        ;;
    esac
    controlfolder="$MYPM"
  fi
fi
for v in $PM_EXPORTED; do eval "[ -n \"\${$v+x}\" ] && export \"$v\""; done
# 把启动脚本验证过的 PortMaster 目录交给探针：报告里记录的 controlfolder 与实际 source 的一致
[ -n "$controlfolder" ] && export controlfolder
[ -n "${directory:-}" ] && export directory
[ -z "${ESUDO:-}" ] && ESUDO=""
[ -z "${directory:-}" ] && directory="roms"

# ---------- 2. 工作目录与日志 ---------------------------------------------------
mkdir -p "$OUTDIR"
cd "$GAMEDIR" || exit 1
trunc() { local s="$1"; [ "${#s}" -gt 300 ] && s="${s:0:300}... (${#1} chars)"; printf '%s' "$s"; }
{
  echo "==== DUSK PATROL Phase 0 probe launcher ===="
  echo "date: $(date 2>/dev/null)"
  echo "GAMEDIR: $GAMEDIR"
  echo "cwd: $(pwd)"
  echo "controlfolder: ${controlfolder:-(none)}"
  [ "$PM_FOUND" = yes ] && echo "control.txt 自认的 controlfolder: ${PM_CONTROLFOLDER_FROM_TXT:-(unset)}"
  echo "PortMaster control.txt: $PM_FOUND"
  echo "ESUDO: '${ESUDO}'  directory: '$directory'  TASKSET: '${TASKSET:-}'  ANALOGSTICKS: '${ANALOGSTICKS:-}'"
  echo "PLATFORM: '${PLATFORM:-}'  DEVICE_ARCH: '${DEVICE_ARCH:-}'  PORTS_DIR: '${PORTS_DIR:-}'  RUMBLE_GPIO: '${RUMBLE_GPIO:-}'"
  echo "HOME: '${HOME:-}'  XDG_DATA_HOME: '${XDG_DATA_HOME:-}'"
  echo "uname -a: $(uname -a 2>/dev/null)"
  echo "euid: $(id -u 2>/dev/null)  stdin tty: $( [ -t 0 ] && echo yes || echo no )  stdout tty: $( [ -t 1 ] && echo yes || echo no )"
  echo "sdl_controllerconfig: $(trunc "${sdl_controllerconfig:-(unset)}")"
  echo "SDL_GAMECONTROLLERCONFIG: $(trunc "${SDL_GAMECONTROLLERCONFIG:-(unset)}")"
  echo "SDL_GAMECONTROLLERCONFIG_FILE: ${SDL_GAMECONTROLLERCONFIG_FILE:-(unset)}"
  echo "LD_LIBRARY_PATH: ${LD_LIBRARY_PATH:-(unset)}"
  echo "PATH: ${PATH:-(unset)}"
  echo "args: ${PROBE_ARGS[*]}"
} > "$LOG"
TPID=""
# 经典前端把端口 stdout 显示在屏幕上：后台 tail 日志即可在屏幕上看到进度。stdout 是文件（SpruceOS）时没有意义
if [ -t 1 ]; then
  tail -f "$LOG" &
  TPID=$!
fi
trap '[ -n "$TPID" ] && kill "$TPID" 2>/dev/null' EXIT

# ---------- 3. 选择本架构的二进制 -----------------------------------------------
# uname -m 反映的是内核位数：64 位内核配 32 位用户态时它报 aarch64，但系统里没有 64 位加载器。
# 所以选错架构起不来（退出码 126/127）时，下面会换另一个架构的二进制再试。
ARCH="${DUSK_PROBE_ARCH:-$(uname -m)}"   # DUSK_PROBE_ARCH 仅供本地自检
case "$ARCH" in
  aarch64|arm64) BIN="$PORTDIR/bin/aarch64/dusk-patrol-probe";;
  armv7l|armv7hl|armv6l|arml|arm) BIN="$PORTDIR/bin/armhf/dusk-patrol-probe";;
  x86_64|amd64) BIN="$PORTDIR/bin/x86_64/dusk-patrol-probe";;
  *)
    echo "unsupported arch: $ARCH" | tee -a "$LOG"
    exit 2;;
esac
if [ ! -x "$BIN" ]; then
  # zip 解压后可能丢失可执行位
  echo "probe not executable, chmod +x: $BIN" >> "$LOG"
  chmod +x "$BIN" 2>/dev/null
fi
if [ ! -x "$BIN" ]; then
  # 包里没有本架构的二进制（只拷了一个架构的目录）：用现成的那个
  for CAND in "$PORTDIR"/bin/*/dusk-patrol-probe; do
    [ -f "$CAND" ] || continue
    echo "probe binary for arch $ARCH not found ($BIN); using $CAND" | tee -a "$LOG"
    chmod +x "$CAND" 2>/dev/null
    BIN="$CAND"
    break
  done
fi
if [ ! -x "$BIN" ]; then
  echo "probe binary missing for arch $ARCH (and no other arch in the package): $BIN" | tee -a "$LOG"
  exit 2
fi

# PortMaster 的公共库目录放在最前；探针本身仅动态依赖 SDL2 与 glibc，其余路径沿用前端给的 LD_LIBRARY_PATH
PMLIBS=""
if [ -n "$controlfolder" ]; then
  for d in "$controlfolder/libs/$ARCH" "$controlfolder/libs/aarch64" "$controlfolder/libs/armhf" "$controlfolder/libs/arch64" \
           "$controlfolder/libs/archhf" "$controlfolder/libs/common" "$controlfolder/lib" "$PORTDIR/libs"; do
    [ -d "$d" ] && PMLIBS="${PMLIBS:+$PMLIBS:}$d"
  done
fi
BASE_LD="${PMLIBS:+$PMLIBS:}${LD_LIBRARY_PATH:-}"
# 可选：用 DUSK_SDL_DIR 指定另一套 SDL2（目录内有 libSDL2-2.0.so.0），排在最前
[ -n "${DUSK_SDL_DIR:-}" ] && [ -d "$DUSK_SDL_DIR" ] && BASE_LD="$DUSK_SDL_DIR:$BASE_LD"

{
  echo "arch: $ARCH -> $BIN"
  echo "run LD_LIBRARY_PATH: $BASE_LD"
  echo "ldd:"; LD_LIBRARY_PATH="$BASE_LD" ldd "$BIN" 2>&1 | sed 's/^/  /'
  echo "SDL2 candidates:"; ls -l "$controlfolder"/libs/*/libSDL2-2.0.so.0* "$controlfolder"/lib/libSDL2-2.0.so.0* 2>/dev/null | sed 's/^/  /'
  echo "PortMaster libs dirs:"
  ls -d "$controlfolder"/libs/* "$controlfolder"/lib 2>/dev/null | sed 's/^/  /'
  echo "input devices:"; cat /proc/bus/input/devices 2>/dev/null | sed 's/^/  /'; ls -l /dev/input/ 2>&1 | sed 's/^/  /'
  echo "dri:"; ls -l /dev/dri/ 2>&1 | sed 's/^/  /'
} >> "$LOG"

# 不放宽系统设备节点的权限（不 chmod /dev/uinput、/dev/tty1）：探针只读取摇杆与 evdev 信息，不需要写权限；
# 改了权限既不恢复，也会让报告里记录的设备权限受探针自身影响。真遇到权限问题再按实际需求处理。

# ---------- 4. 运行探针 ---------------------------------------------------------
# 固件 / PortMaster 注入的 SDL_GAMECONTROLLERCONFIG(_FILE) 原样保留：这就是 SDL 程序在该固件上的真实运行环境，
# 报告会区分映射来自固件环境还是 SDL 内置数据库；向导另外生成一份独立的映射行。
probe_exit=1
probe_started=no   # 探针自己的首行日志是否出现：比退出码可靠地说明"二进制启动了"
REPORT="$OUTDIR/device-capability-report.md"
run_probe() {  # $1 = 额外的加载器（可空）  $2 = LD_LIBRARY_PATH  $3 = 输出目录
  local LOADER="${1:-}" LD="$2" OUT="$3" BEFORE
  BEFORE="$(wc -l < "$LOG")"
  echo "---- run: ${ESUDO:+$ESUDO }env LD_LIBRARY_PATH=$LD ${LOADER:+$LOADER }$BIN --out $OUT ${PROBE_ARGS[*]}" >> "$LOG"
  if [ -n "$LOADER" ]; then
    $ESUDO env "LD_LIBRARY_PATH=$LD" "$LOADER" "$BIN" --out "$OUT" "${PROBE_ARGS[@]}" 2>&1 | tee -a "$LOG"
  else
    $ESUDO env "LD_LIBRARY_PATH=$LD" "$BIN" --out "$OUT" "${PROBE_ARGS[@]}" 2>&1 | tee -a "$LOG"
  fi
  probe_exit="${PIPESTATUS[0]}"
  # 加载器 / 模拟器层面的启动失败，退出码不一定是 126 / 127；以探针首行日志为准
  if tail -n +"$((BEFORE + 1))" "$LOG" | grep -qF "DUSK PATROL Phase 0 probe"; then probe_started=yes; else probe_started=no; fi
  # 探针实际写入的报告路径（输出目录不可写时它会回退到 $HOME 或 /tmp）
  local r
  r="$(grep -o 'report written: [^ ]*' "$LOG" | tail -n 1 | cut -d' ' -f3)"
  [ -n "$r" ] && REPORT="$r"
}

run_probe "" "$BASE_LD" "$OUTDIR"

# 加载器回退：二进制因解释器路径不同而无法启动（退出码 126/127）时，用系统或 PortMaster 自带的加载器再试
if [ "$probe_started" = no ] && { [ "$probe_exit" -eq 126 ] || [ "$probe_exit" -eq 127 ]; }; then
  for LOADER in /lib/ld-linux-armhf.so.3 /lib/ld-linux.so.3 /lib64/ld-linux-x86-64.so.2 /lib/ld-linux-aarch64.so.1 \
                /lib64/ld-linux-aarch64.so.1 "$controlfolder"/libs/*/ld-linux* "$controlfolder"/libs/*/ld-*.so*; do
    [ -e "$LOADER" ] || continue
    echo "retry with loader: $LOADER" | tee -a "$LOG"
    run_probe "$LOADER" "$BASE_LD" "$OUTDIR"
    [ "$probe_exit" -ne 126 ] && [ "$probe_exit" -ne 127 ] && break
  done
fi

# 架构回退：本架构的二进制根本没启动（任何退出码）时，依次试包里其它架构的二进制
# （典型场景：aarch64 内核 + armhf 用户态；armhf 二进制靠内核的 compat 支持 + 32 位加载器运行）
TRIED=" $BIN "
while [ "$probe_started" = no ]; do
  ALT_BIN=""
  for CAND in "$PORTDIR"/bin/*/dusk-patrol-probe; do
    [ -f "$CAND" ] || continue
    case "$TRIED" in *" $CAND "*) continue;; esac   # 每个二进制只试一次
    ALT_BIN="$CAND"
    break
  done
  [ -n "$ALT_BIN" ] || break
  TRIED="$TRIED$ALT_BIN "
  echo "==== the $ARCH binary did not start (exit $probe_exit); trying $ALT_BIN ====" | tee -a "$LOG"
  chmod +x "$ALT_BIN" 2>/dev/null
  BIN="$ALT_BIN"
  run_probe "" "$BASE_LD" "$OUTDIR"
done

# 备用 SDL2：默认 SDL 初始化失败（1）或拿不到窗口（2）时，换前端自带的另一套 SDL2 再跑一次。
# SpruceOS 为 Brick 系在 spruce/brick/sdl2 准备了专用 SDL2；其它环境可用 DUSK_SDL_DIR 指定。
ALT_SDL="${DUSK_SDL_DIR:-}"
[ -z "$ALT_SDL" ] && [ -d /mnt/SDCARD/spruce/brick/sdl2 ] && ALT_SDL="/mnt/SDCARD/spruce/brick/sdl2"
if [ "$probe_exit" -eq 1 ] || [ "$probe_exit" -eq 2 ]; then
  if [ -n "$ALT_SDL" ] && [ -f "$ALT_SDL/libSDL2-2.0.so.0" ] && [[ "$BASE_LD" != "$ALT_SDL"* ]]; then
    echo "==== no window with the default SDL2 (exit $probe_exit); retrying with $ALT_SDL ====" | tee -a "$LOG"
    run_probe "" "$ALT_SDL:$BASE_LD" "$OUTDIR-alt-sdl"
    BASE_LD="$ALT_SDL:$BASE_LD"
  fi
fi

# ---------- 5. 退出与清理 -------------------------------------------------------
if [ -n "$TPID" ]; then kill "$TPID" 2>/dev/null; wait "$TPID" 2>/dev/null; TPID=""; fi
{
  echo "==== probe exit code: $probe_exit (probe started: $probe_started) ===="
  echo "report: $REPORT $( [ -f "$REPORT" ] && echo "( $(wc -c < "$REPORT") bytes )" || echo "(MISSING)")"
  echo "gamecontrollerdb:"
  if [ -f "$(dirname "$REPORT")/gamecontrollerdb.txt" ]; then sed 's/^/  /' "$(dirname "$REPORT")/gamecontrollerdb.txt"; else echo "  (none)"; fi
  echo "outputs:"; ls -l "$(dirname "$REPORT")" 2>&1 | sed 's/^/  /'
  echo "cwd after exit: $(pwd)"
} | tee -a "$LOG" | tail -n 14

# 经典前端：清屏，确保返回游戏列表时不残留探针画面
printf "\033c" > /dev/tty1 2>/dev/null
printf "\033c" > /dev/tty0 2>/dev/null

exit "$probe_exit"
