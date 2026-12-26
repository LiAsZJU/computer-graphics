#!/usr/bin/env bash
# 构建 DUSK PATROL Phase 0 探针（Docker 多架构）并组装可部署目录。
#
# 用法: native/docker/build.sh [all|arm64|armhf|amd64|package]
#   all   构建 aarch64 + armhf 两个设备架构（默认）
#   amd64 构建本机验证用二进制
# 产物: native/build/package/
#   dusk-patrol.sh                 PortMaster 启动脚本
#   dusk-patrol/bin/aarch64/       64 位 ARM
#   dusk-patrol/bin/armhf/         32 位 ARM (hard-float)
#   dusk-patrol/bin/x86_64/        桌面验证
#
# 需要 Docker Desktop（或 Linux 上的 docker + buildx + QEMU binfmt）。
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
# Git Bash (MSYS) 下把 /c/... 转成 C:/...：docker buildx 的上下文与输出路径需要 Windows 路径
if command -v cygpath >/dev/null 2>&1 && [[ "$ROOT" == /[a-zA-Z]/* ]]; then ROOT="$(cygpath -m "$ROOT")"; fi
PKG="$ROOT/native/build/package"
DOCKERFILE="$ROOT/native/docker/Dockerfile"
TARGET="${1:-all}"

build_one() {  # $1 = docker platform  $2 = 目标目录名  $3 = 并行度（QEMU 下不宜过高）
  echo "==> building $1 -> dusk-patrol/bin/$2"
  docker buildx build \
    --platform "$1" --target probe \
    --build-arg JOBS="$3" "${MIRROR_ARGS[@]}" \
    --output "type=local,dest=$PKG/dusk-patrol/bin/$2" \
    -f "$DOCKERFILE" "$ROOT"
}

# Debian 软件源。bullseye 停止维护后，它的包已从在线镜像（deb.debian.org 及其国内镜像，含 debian-security）
# 下架——索引还在、.deb 全部 404——只能用 archive.debian.org 或它的归档镜像，例如国内的
#   DEBIAN_MIRROR=http://mirrors.aliyun.com/debian-archive/debian
# 安全更新源没单独指定时按镜像站的目录命名规则取 <DEBIAN_MIRROR>-security
MIRROR_ARGS=()
if [ -n "${DEBIAN_MIRROR:-}" ]; then
  MIRROR_ARGS+=(--build-arg "DEBIAN_MIRROR=$DEBIAN_MIRROR")
  MIRROR_ARGS+=(--build-arg "DEBIAN_SECURITY_MIRROR=${DEBIAN_SECURITY_MIRROR:-$DEBIAN_MIRROR-security}")
fi

mkdir -p "$PKG/dusk-patrol/bin"
case "$TARGET" in
  all)   build_one linux/arm64 aarch64 2; build_one linux/arm/v7 armhf 2 ;;
  arm64) build_one linux/arm64 aarch64 2 ;;
  armhf) build_one linux/arm/v7 armhf 2 ;;
  amd64) build_one linux/amd64 x86_64 "${JOBS:-8}" ;;
  # package: 不重新编译，只刷新启动脚本与 zip（改了 port/dusk-patrol.sh 时用）
  package) ;;
  *) echo "unknown target: $TARGET" >&2; exit 2 ;;
esac

cp "$ROOT/port/dusk-patrol.sh" "$PKG/dusk-patrol.sh"
chmod +x "$PKG/dusk-patrol.sh" 2>/dev/null || true

# 部署包 zip。直接拷贝到 SD 卡（FAT / exFAT）时不存在可执行位，由启动脚本自己 chmod；
# 但经 zip 分发时要保留 Unix 权限位，所以用 Python 的 zipfile 写 external_attr（unzip 在 Windows / macOS 上会丢）。
make_zip() {
  # 逐个试跑：Git Bash 下 python3 可能解析到 Windows 应用商店的占位程序（存在但一运行就失败）
  local PY=""
  for c in python3 python py; do
    if command -v "$c" >/dev/null 2>&1 && "$c" -I -c "import zipfile" >/dev/null 2>&1; then PY="$c"; break; fi
  done
  if [ -z "$PY" ]; then echo "    (no working python: zip skipped)"; return 0; fi
  "$PY" -I - "$PKG" "$ROOT/native/build/dusk-patrol-phase0-port.zip" <<'PY'
import os, sys, zipfile

src, dst = sys.argv[1], sys.argv[2]
count = 0
with zipfile.ZipFile(dst, "w", zipfile.ZIP_DEFLATED) as z:
    for root, dirs, files in os.walk(src):
        dirs.sort()
        for name in sorted(files):
            full = os.path.join(root, name)
            arc = os.path.relpath(full, src).replace(os.sep, "/")
            if arc.startswith("dusk-patrol/bin/x86_64/"):
                continue  # 桌面验证用的二进制不进部署包
            info = zipfile.ZipInfo.from_file(full, arc)
            executable = name.endswith(".sh") or "/bin/" in "/" + arc
            info.create_system = 3  # Unix：让 unzip 采用 external_attr 里的权限位
            info.external_attr = (0o100000 | (0o755 if executable else 0o644)) << 16
            with open(full, "rb") as f:
                z.writestr(info, f.read())
            count += 1
print("    zip: %d files, %d bytes -> %s" % (count, os.path.getsize(dst), dst))
PY
}
make_zip

echo "==> package ready: $PKG"
echo "    copy dusk-patrol.sh and dusk-patrol/ to the ports folder on the device, then launch from the Ports menu"
echo "    or unzip native/build/dusk-patrol-phase0-port.zip into the ports folder (exec bits preserved)"
