# syntax=docker/dockerfile:1
# DUSK PATROL Phase 0 实机探针的构建环境。
#
# Debian bullseye（glibc 2.31）是 PortMaster 移植常用的保守基线：设备固件的 glibc 通常 >= 2.31，
# 而新版发行版的 glibc 2.34+ 会引入设备上不存在的符号版本，二进制直接起不来。
# bullseye 停止维护后，它的包已从在线镜像（deb.debian.org 及其国内镜像，含 debian-security 的 pool）下架
# ——索引还在、.deb 全部 404——所以软件源默认指向 archive.debian.org；要加速只能换成它的归档镜像，例如
#   --build-arg DEBIAN_MIRROR=http://mirrors.aliyun.com/debian-archive/debian
# 用 --platform 切换目标架构（Docker Desktop 自带 QEMU，无需本机交叉工具链）：
#   linux/arm64  -> bin/aarch64   linux/arm/v7 -> bin/armhf   linux/amd64 -> 本地验证
# EGL / GLES 入口点在运行时加载，所以构建环境不需要 PowerVR / Mesa 的 GLES 开发包。
# python3 供 native/docker/tests/ 的回归测试核对报告（UTF-8、门槛项计数、性能推荐自洽性）。
# 构建上下文是仓库根目录（见仓库根目录的 .dockerignore）。

# ---- 工具链 + 本地验证依赖（Xvfb、Mesa 软件渲染）--------------------------------
FROM debian:bullseye-slim AS toolchain
ARG DEBIAN_FRONTEND=noninteractive
ARG DEBIAN_MIRROR=http://archive.debian.org/debian
ARG DEBIAN_SECURITY_MIRROR=http://archive.debian.org/debian-security
# 安装步骤整步重试：镜像站 / 代理偶尔连不上（Unable to connect），已下载的包留在 apt 缓存里，重试只补缺的；
# 最后用 dpkg 确认关键包确实装上了，免得重试耗尽后这一步被当成成功。
RUN printf 'deb %s bullseye main\ndeb %s bullseye-security main\n' "$DEBIAN_MIRROR" "$DEBIAN_SECURITY_MIRROR" > /etc/apt/sources.list \
    && apt-get -o Acquire::Check-Valid-Until=false -o Acquire::Retries=5 update \
    && for i in 1 2 3 4 5; do \
         apt-get -o Acquire::Retries=3 install -y --no-install-recommends \
           build-essential cmake pkg-config libsdl2-dev ca-certificates \
           xvfb xauth libegl1-mesa-dev libgles2-mesa-dev libgl1-mesa-dri mesa-utils alsa-utils \
           python3 \
         && break; \
         echo "==== apt-get install failed (attempt $i of 5), retrying in 10 s ===="; sleep 10; \
       done \
    && dpkg -s build-essential cmake libsdl2-dev xvfb libgles2-mesa-dev alsa-utils python3 > /dev/null \
    && rm -rf /var/lib/apt/lists/*
ENV LIBGL_ALWAYS_SOFTWARE=1 SDL_VIDEO_X11_FORCE_EGL=1
WORKDIR /src

# ---- 构建 ----------------------------------------------------------------------
FROM toolchain AS build
ARG JOBS=2
COPY native/ ./native/
RUN cmake -S native -B /build -DCMAKE_BUILD_TYPE=Release \
    && cmake --build /build -j"${JOBS}"

# ---- 只导出可执行文件（供 build.sh 组装 PortMaster 目录）----------------------
FROM scratch AS probe
COPY --from=build /build/dusk-patrol-probe /dusk-patrol-probe

# ---- 本地验证镜像：x86_64 + Xvfb + Mesa 软件渲染（llvmpipe）--------------------
FROM toolchain AS test
COPY --from=build /build/dusk-patrol-probe /usr/local/bin/dusk-patrol-probe
CMD ["xvfb-run", "-a", "-s", "-screen 0 1024x768x24", "dusk-patrol-probe", "--auto", "--out", "/out"]
