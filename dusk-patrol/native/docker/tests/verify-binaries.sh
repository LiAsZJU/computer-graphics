#!/bin/sh
# 核对设备二进制（在工具链容器内运行，包目录挂载为 /p）：
#   docker run --rm -v <包目录>:/p:ro -v <本文件>:/t/verify-binaries.sh:ro dusk-probe-toolchain sh /t/verify-binaries.sh
# 检查架构、ELF 类别、解释器、动态依赖、glibc 符号版本、libstdc++ 符号、RPATH；任何一项不符合预期即退出码 1。
# 预期来自 native/README.md 的"构建基线"一节：只动态依赖 SDL2 与 glibc，glibc 符号版本不高于设备能保证的范围。
FAIL=0
expect() {  # expect <描述> <实际> <期望>
  if [ "$2" = "$3" ]; then echo "  ok   $1: $2"; else echo "  FAIL $1: '$2'（期望 '$3'）"; FAIL=$((FAIL+1)); fi
}
export LC_ALL=C

B=/p/dusk-patrol/bin/aarch64/dusk-patrol-probe
echo "== aarch64"
expect "ELF 类别" "$(readelf -h "$B" | awk '/Class:/{print $2}')" "ELF64"
expect "机器" "$(readelf -h "$B" | awk '/Machine:/{print $2}')" "AArch64"
expect "解释器" "$(readelf -l "$B" | grep -A3 INTERP | sed -n 's/.*interpreter: \([^]]*\).*/\1/p')" "/lib/ld-linux-aarch64.so.1"
# sort -f：忽略大小写排序，否则 C locale 下 libSDL2 会因为大写 S 排在 libc 前面
expect "动态依赖" "$(readelf -d "$B" | sed -n 's/.*(NEEDED).*Shared library: \[\(.*\)\]/\1/p' | sort -f | tr '\n' ' ' | sed 's/ $//')" \
       "libc.so.6 libm.so.6 libSDL2-2.0.so.0"
expect "最高 glibc 符号版本" "$(objdump -T "$B" | grep -o 'GLIBC_[0-9.]*' | sort -uV | tail -1)" "GLIBC_2.17"
expect "libstdc++ 符号数" "$(objdump -T "$B" | grep -c GLIBCXX)" "0"
expect "RPATH 条目数" "$(readelf -d "$B" | grep -ci 'rpath\|runpath')" "0"
echo "     大小 $(stat -c %s "$B") 字节"

B=/p/dusk-patrol/bin/armhf/dusk-patrol-probe
echo "== armhf"
expect "ELF 类别" "$(readelf -h "$B" | awk '/Class:/{print $2}')" "ELF32"
expect "机器" "$(readelf -h "$B" | awk '/Machine:/{print $2}')" "ARM"
expect "浮点调用约定 (hard-float)" "$(readelf -A "$B" | sed -n 's/.*Tag_ABI_VFP_args: *//p')" "VFP registers"
expect "解释器" "$(readelf -l "$B" | grep -A3 INTERP | sed -n 's/.*interpreter: \([^]]*\).*/\1/p')" "/lib/ld-linux-armhf.so.3"
expect "动态依赖" "$(readelf -d "$B" | sed -n 's/.*(NEEDED).*Shared library: \[\(.*\)\]/\1/p' | sort -f | tr '\n' ' ' | sed 's/ $//')" \
       "ld-linux-armhf.so.3 libc.so.6 libm.so.6 libSDL2-2.0.so.0"
expect "最高 glibc 符号版本" "$(objdump -T "$B" | grep -o 'GLIBC_[0-9.]*' | sort -uV | tail -1)" "GLIBC_2.17"
expect "libstdc++ 符号数" "$(objdump -T "$B" | grep -c GLIBCXX)" "0"
expect "RPATH 条目数" "$(readelf -d "$B" | grep -ci 'rpath\|runpath')" "0"
echo "     大小 $(stat -c %s "$B") 字节"

echo "== summary: $( [ $FAIL -eq 0 ] && echo PASS || echo "FAIL $FAIL" )"
[ $FAIL -eq 0 ]
