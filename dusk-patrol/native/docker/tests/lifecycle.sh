#!/usr/bin/env bash
# DUSK PATROL Phase 0 回归测试入口（在宿主机执行）：准备被测文件，然后在工具链容器里跑 lifecycle-run.sh。
#
# 用法: native/docker/tests/lifecycle.sh
#   SKIP_BUILD=1        不重新编译 x86_64 探针，直接用 native/build/local-output/ 里现成的
#   NO_FETCH=1          不联网下载参考文件（缺少时报错退出）
#   FORCE_TOOLCHAIN=1   重建工具链镜像
#   DEBIAN_MIRROR=http://mirrors.aliyun.com/debian-archive/debian   首次构建镜像时加速（须是 archive.debian.org 的镜像）
set -euo pipefail
export MSYS_NO_PATHCONV=1

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd "$HERE/../../.." && pwd)"
# Git Bash (MSYS) 下把 /c/... 转成 C:/...：docker 的挂载路径需要 Windows 路径
if command -v cygpath >/dev/null 2>&1 && [[ "$ROOT" == /[a-zA-Z]/* ]]; then ROOT="$(cygpath -m "$ROOT")"; fi
BUILD="$ROOT/native/build"
WORK="$BUILD/lifecycle-test"   # 容器里挂载为 /t；该目录被 .gitignore 忽略
OUT="$BUILD/local-output"
mkdir -p "$WORK" "$OUT"

# 工具链镜像（与 dev.sh 相同）
if [ "${FORCE_TOOLCHAIN:-0}" = 1 ] || ! docker image inspect dusk-probe-toolchain >/dev/null 2>&1; then
  MIRROR_ARGS=()
  [ -n "${DEBIAN_MIRROR:-}" ] && MIRROR_ARGS=(--build-arg "DEBIAN_MIRROR=$DEBIAN_MIRROR"
                                               --build-arg "DEBIAN_SECURITY_MIRROR=${DEBIAN_SECURITY_MIRROR:-$DEBIAN_MIRROR-security}")
  docker buildx build --platform linux/amd64 --target toolchain "${MIRROR_ARGS[@]}" \
    -t dusk-probe-toolchain --load -f "$ROOT/native/docker/Dockerfile" "$ROOT"
fi

# 被测的 x86_64 探针必须来自当前源码：默认重新编译
if [ "${SKIP_BUILD:-0}" != 1 ]; then
  rm -f "$OUT/exit.txt"
  RUN=0 bash "$ROOT/native/docker/dev.sh" > "$WORK/build.log" 2>&1 || { cat "$WORK/build.log"; exit 1; }
  # dev.sh 写出 exit.txt 说明它跑了探针：RUN=0 没有传进容器，等于被测二进制不对
  if [ -e "$OUT/exit.txt" ]; then echo "dev.sh 在 RUN=0 下仍然运行了探针（RUN 没有传进容器）" >&2; exit 1; fi
fi
[ -f "$OUT/dusk-patrol-probe" ] || { echo "缺少 x86_64 探针：$OUT/dusk-patrol-probe" >&2; exit 1; }

cp "$ROOT/port/dusk-patrol.sh" "$WORK/dusk-patrol.sh"
cp "$OUT/dusk-patrol-probe" "$WORK/dusk-patrol-probe"
cp "$HERE/lifecycle-run.sh" "$HERE/report-check.py" "$HERE/verify-binaries.sh" "$WORK/"
# "另一个架构"的二进制：有真的 aarch64 探针就用它，没有就用一个必然起不来的替身
if [ -f "$BUILD/package/dusk-patrol/bin/aarch64/dusk-patrol-probe" ]; then
  cp "$BUILD/package/dusk-patrol/bin/aarch64/dusk-patrol-probe" "$WORK/dusk-patrol-probe.aarch64"
else
  printf '#!/bin/sh\n# 替身：冒充在本机起不来的 aarch64 二进制\necho "stand-in aarch64 binary: cannot start on this host" >&2\nexit 126\n' \
    > "$WORK/dusk-patrol-probe.aarch64"
fi

# 参考文件：fixtures/ 里是自己写的替身；两份 control.txt 是第三方文件，由 fetch-refs.sh 按固定的 git blob 哈希下载
mkdir -p "$WORK/ref/generic" "$WORK/ref/spruce"
cp "$HERE"/fixtures/spruce/* "$WORK/ref/spruce/"
if [ ! -f "$WORK/ref/spruce/control.txt" ] || [ ! -f "$WORK/ref/generic/control.txt" ]; then
  if [ "${NO_FETCH:-0}" = 1 ]; then
    echo "缺少参考文件：请先运行 native/docker/tests/fetch-refs.sh" >&2
    exit 2
  fi
  bash "$HERE/fetch-refs.sh" "$WORK"
fi

docker run --rm -v "$WORK:/t" dusk-probe-toolchain bash /t/lifecycle-run.sh
