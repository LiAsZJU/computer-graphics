#!/usr/bin/env bash
# 下载回归测试需要的两份第三方 control.txt，并按 git blob 哈希校验。
# 上游改动后这里会报错，而不是悄悄测到别的东西：确认新内容后，再更新下面的哈希。
#
# 用法: native/docker/tests/fetch-refs.sh [目标目录]     默认 native/build/lifecycle-test
# 需要 curl 和 git（用 git hash-object 计算哈希）。
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
DEST="${1:-$(cd "$HERE/../../.." && pwd)/native/build/lifecycle-test}"

# SpruceOS 随固件安装的 PortMaster control.txt（MIT）。它再按需 source 设备专用的 spruce/portmaster/control.txt
SPRUCE_URL="https://raw.githubusercontent.com/spruceUI/spruceOS/main/App/PortMaster/control.txt"
SPRUCE_BLOB=9bc4ba61408fbf5afb7e9665cfeafe6a02b3a2b3
# 经典 PortMaster 的 control.txt（ArkOS / muOS / RetroOZ …）
GENERIC_URL="https://raw.githubusercontent.com/PortsMaster/PortMaster-Releases/main/PortMaster/control.txt"
GENERIC_BLOB=201e2f7f2bc79b9bdc088c62a4cb0c74874499ec

fetch() {  # fetch <url> <目标文件> <期望的 git blob 哈希>
  local url="$1" dest="$2" want="$3" try got
  for try in 1 2 3 4 5; do
    if curl -fsSL -m 60 -o "$dest.part" "$url" && [ -s "$dest.part" ]; then break; fi
    sleep 3
  done
  [ -s "$dest.part" ] || { echo "ERROR: 下载失败：$url" >&2; rm -f "$dest.part"; return 1; }
  got="$(git hash-object "$dest.part")"
  if [ "$got" != "$want" ]; then
    rm -f "$dest.part"
    echo "ERROR: $url" >&2
    echo "       期望 git blob $want" >&2
    echo "       实际 git blob $got" >&2
    echo "       上游文件变了。核对差异后更新本脚本里的哈希。" >&2
    return 1
  fi
  mv "$dest.part" "$dest"
  echo "ok   $dest"
}

mkdir -p "$DEST/ref/generic" "$DEST/ref/spruce"
fetch "$SPRUCE_URL" "$DEST/ref/spruce/control.txt" "$SPRUCE_BLOB"
fetch "$GENERIC_URL" "$DEST/ref/generic/control.txt" "$GENERIC_BLOB"
