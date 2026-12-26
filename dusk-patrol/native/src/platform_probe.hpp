// DUSK PATROL — Phase 0 实机探针：平台探测（系统 / ABI / 固件 / 显示栈 / PortMaster）
#pragma once

#include <string>

#include "probe_common.hpp"

namespace probe {

// 把系统环境写入 report；outDir 为探针输出目录（用于检查可写性）
void runPlatformProbe(Report& report, const std::string& outDir);

// 找到的 PortMaster 目录；找不到返回 ""
std::string detectPortMasterDir();

// 某个地址（如库函数指针）所在映射文件的实际路径：解析 /proc/self/maps，不依赖 libdl；找不到返回 ""
std::string libraryPathOf(const void* address);
// 把"实际加载的库路径"记入报告的运行库一节（SDL / EGL / GLES 初始化后调用；path 取自 libraryPathOf）
void reportLoadedLibrary(Report& report, const char* label, const std::string& path);
// 进程当前映射着的图形相关库（libEGL / libGLES / libGLdispatch / libgbm / libdrm / libpvr* / libmali* / libSDL2），去重
std::vector<std::string> mappedGraphicLibraries();
void reportMappedGraphicLibraries(Report& report);  // 把上面的列表记入报告的运行库一节

// 记录一次温度 / 调频策略 / 当前频率快照（性能测试前后各取一次）
void thermalSnapshot(Report& report, const std::string& keySuffix);

}  // namespace probe
