# 第三方文件说明

本目录只放头文件（源码级依赖），不放任何二进制库。EGL / GLES 入口点全部在运行时加载
（见 `../src/gl_dyn.hpp`），二进制不链接 libEGL / libGLESv2。

| 文件 | 来源 | 许可证 | 用途 | 本地改动 |
|---|---|---|---|---|
| `khronos/EGL/egl.h` | [KhronosGroup/EGL-Registry](https://github.com/KhronosGroup/EGL-Registry) `api/EGL/egl.h`（EGL 1.5） | Apache-2.0 | EGL 类型与枚举（`EGLDisplay`、`EGL_CONTEXT_CLIENT_VERSION`、`EGL_OPENGL_ES3_BIT_KHR` …） | 无 |
| `khronos/EGL/eglext.h` | 同上 `api/EGL/eglext.h` | Apache-2.0 | `EGL_KHR_create_context`、`EGL_EXT_platform_base`、`EGL_KHR_platform_gbm` 等扩展类型 | 无 |
| `khronos/EGL/eglplatform.h` | 同上 `api/EGL/eglplatform.h` | Apache-2.0 | `EGLNativeDisplayType` 等平台类型（`__unix__` 下为 `void*`，不拉 X11 头） | 无 |
| `khronos/KHR/khrplatform.h` | [KhronosGroup/Khronos-API](https://github.com/KhronosGroup/Khronos-API) `api/KHR/khrplatform.h` | MIT（Khronos 原文） | `khronos_int32_t`、`KHRONOS_APIENTRY` 等基础类型 | 无 |
| `khronos/GLES3/gl3.h` | [KhronosGroup/OpenGL-Registry](https://github.com/KhronosGroup/OpenGL-Registry) `api/GLES3/gl3.h` | MIT | ES 2.0 / 3.0 / 3.1 / 3.2 的类型、枚举与函数原型（用 `decltype(&::glXxx)` 取入口点类型） | 无 |
| `khronos/GLES3/gl3platform.h` | 同上 `api/GLES3/gl3platform.h` | Apache-2.0 | `GLAPIENTRY` / `GLAPI` 定义 | 无 |
| `font8x8/font8x8_basic.h` | [dhepper/font8x8](https://github.com/dhepper/font8x8) `font8x8_basic.h` | Public Domain | 探针屏幕文字的 8×8 位图字体（ASCII 0x20–0x7E） | 仅把声明从 `char` 改为 `unsigned char`（避免 `0xFF` 触发 C++ 窄化错误），数据未改，文件内有注释说明 |

更新头文件时直接覆盖对应文件即可；`gl3.h` 的 `GL_GLES_PROTOTYPES` 默认为 1，本项目只取类型、
不链接系统 libGLESv2，所以原型存在也不会产生链接依赖。
