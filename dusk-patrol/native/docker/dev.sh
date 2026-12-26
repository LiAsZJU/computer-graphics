#!/usr/bin/env bash
# 开发用：在工具链容器里编译 x86_64 探针，并在 Xvfb + Mesa 软件渲染下运行。
# 产物与运行输出写回 native/build/local-output/（dusk-patrol-probe、stdout.txt、设备报告等）。
#
# 用法: native/docker/dev.sh [探针参数...]
#   例: native/docker/dev.sh --auto --skip input
#       native/docker/dev.sh --auto --es 2            # 验证 ES2 回退路径
#   RUN=0 native/docker/dev.sh                        # 只编译不运行
#   FORCE_TOOLCHAIN=1 native/docker/dev.sh ...        # 重建工具链镜像（改了 Dockerfile 的依赖时）
#   DEBIAN_MIRROR=http://mirrors.aliyun.com/debian-archive/debian native/docker/dev.sh ...   # 国内加速（须是 archive.debian.org 的镜像）
set -euo pipefail
export MSYS_NO_PATHCONV=1

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
# Git Bash (MSYS) 下把 /c/... 转成 C:/...，与 MSYS_NO_PATHCONV=1 配合时 docker 才能解析路径
if command -v cygpath >/dev/null 2>&1 && [[ "$ROOT" == /[a-zA-Z]/* ]]; then ROOT="$(cygpath -m "$ROOT")"; fi
OUT="$ROOT/native/build/local-output"
mkdir -p "$OUT"

if [ "${FORCE_TOOLCHAIN:-0}" = 1 ] || ! docker image inspect dusk-probe-toolchain >/dev/null 2>&1; then
  MIRROR_ARGS=()
  [ -n "${DEBIAN_MIRROR:-}" ] && MIRROR_ARGS=(--build-arg "DEBIAN_MIRROR=$DEBIAN_MIRROR"
                                               --build-arg "DEBIAN_SECURITY_MIRROR=${DEBIAN_SECURITY_MIRROR:-$DEBIAN_MIRROR-security}")
  docker buildx build --platform linux/amd64 --target toolchain "${MIRROR_ARGS[@]}" \
    -t dusk-probe-toolchain --load -f "$ROOT/native/docker/Dockerfile" "$ROOT"
fi

# 可选：把 SDL / Mesa 相关环境变量透传进容器。SDL_AUDIODRIVER=dummy 让无声卡环境走完音频流程；
# MESA_GLES_VERSION_OVERRIDE=2.0 把 Mesa 限制到 ES2 以验证回退路径（否则 Mesa 对 ES2 请求也返回最高版本）。
# RUN / TIMEOUT 是本脚本自己的开关，容器里的命令读不到宿主机的变量，必须显式传入：
# RUN=0 只编译不运行（native/docker/tests/lifecycle.sh 依赖这一点）
ENV_ARGS=(-e "RUN=${RUN:-1}" -e "TIMEOUT=${TIMEOUT:-600}")
for v in SDL_AUDIODRIVER SDL_VIDEODRIVER SDL_VIDEO_X11_FORCE_EGL LIBGL_ALWAYS_SOFTWARE MESA_GL_VERSION_OVERRIDE MESA_GLES_VERSION_OVERRIDE \
         $(compgen -e | grep '^DUSK_PROBE_' | sort); do
  eval "val=\${$v:-}"
  [ -n "$val" ] && ENV_ARGS+=(-e "$v=$val")
done
# DUSK_PROBE_* 是探针的开发自检变量（见 native/README.md 的参数一节），例如：
#   DUSK_PROBE_PERF_DELAY_MS=400            给性能测试的每一帧注入 400 ms，模拟很慢的 GPU
#   DUSK_PROBE_PERF_DELAY_MS_PER_MPIXEL=250 按分辨率注入耗时，模拟填充率受限的 GPU
#   DUSK_PROBE_SCENE_BUDGET_MS=20           地形 + 云层的帧预算

# shellcheck disable=SC2016
docker run --rm "${ENV_ARGS[@]}" -v "$ROOT:/src" -v "$OUT:/out" -w /src/native dusk-probe-toolchain bash -c '
  set -e
  cmake -S . -B /tmp/b -DCMAKE_BUILD_TYPE=Debug > /dev/null
  cmake --build /tmp/b -j"$(nproc)" 2>&1 | grep -E "error|warning|Built target" || true
  cp /tmp/b/dusk-patrol-probe /out/
  if [ "${RUN:-1}" = 1 ]; then
    Xvfb :99 -screen 0 1024x768x24 -nolisten tcp > /out/xvfb.log 2>&1 &
    XVFB_PID=$!
    sleep 2
    set +e
    DISPLAY=:99 timeout "${TIMEOUT:-600}" /tmp/b/dusk-patrol-probe "$@" --out /out > /out/stdout.txt 2>&1
    echo "exit=$?" | tee /out/exit.txt
    kill "$XVFB_PID" 2>/dev/null || true
  fi
' probe "$@"

echo "==> output: $OUT"
# 只编译（RUN=0）时不打印上一次运行留在 /out 里的 stdout.txt，免得旧结果被当成本次的
[ "${RUN:-1}" = 1 ] && [ -f "$OUT/stdout.txt" ] && grep -E "ERROR|WARN|summary|report " "$OUT/stdout.txt" | head -40 || true
