// DUSK PATROL — Phase 0 实机探针：GLES 测试工具实现
#include "gl_util.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>

namespace probe {
namespace glu {

namespace {
constexpr GLenum kFramebufferIncompleteMultisample = 0x8D56;
constexpr GLenum kBGRACheck = 0x80E1;  // GL_BGRA_EXT / GL_BGRA
constexpr GLenum kUnsignedInt8888 = 0x8035;      // GL_UNSIGNED_INT_8_8_8_8（GL_OES_read_format）
constexpr GLenum kUnsignedInt8888Rev = 0x8367;   // GL_UNSIGNED_INT_8_8_8_8_REV
unsigned s_quadProg = 0;
unsigned s_quadBuf = 0;
unsigned s_quadVao = 0;
int s_uRes = -1, s_uRect = -1, s_uColor = -1;
std::string s_lastReadFormat;  // 最近一次读回实际使用的 实现读回格式/类型（诊断用）

std::vector<uint8_t> flipRows(const std::vector<uint8_t>& in, int w, int h) {
    std::vector<uint8_t> out(in.size());
    size_t row = static_cast<size_t>(w) * 4;
    for (int r = 0; r < h; r++) std::memcpy(&out[static_cast<size_t>(r) * row], &in[static_cast<size_t>(h - 1 - r) * row], row);
    return out;
}

int componentCount(GLenum format) {
    switch (format) {
        case GL_RED: return 1;
        case gl::kRGEXT: return 2;
        case GL_RGB: return 3;
        default: return 4;  // RGBA / BGRA
    }
}

size_t bytesPerPixel(GLenum format, GLenum type) {
    switch (type) {
        case GL_FLOAT:
        case GL_UNSIGNED_INT:
            return static_cast<size_t>(componentCount(format)) * 4;
        case GL_UNSIGNED_INT_10F_11F_11F_REV:
            return 4;  // 每像素 32 位打包
        case GL_HALF_FLOAT:
        case gl::kHalfFloatOES:
        case GL_UNSIGNED_SHORT:
        case GL_UNSIGNED_SHORT_5_6_5:
        case GL_UNSIGNED_SHORT_5_5_5_1:
        case GL_UNSIGNED_SHORT_4_4_4_4:
            return static_cast<size_t>(componentCount(format)) * 2;
        case GL_UNSIGNED_BYTE:
        case kUnsignedInt8888:
        case kUnsignedInt8888Rev:
            return static_cast<size_t>(componentCount(format));
        default:
            return 4;
    }
}

float halfToFloat(uint16_t h) {
    uint32_t sign = static_cast<uint32_t>(h & 0x8000) << 16;
    uint32_t exp = (h >> 10) & 0x1F;
    uint32_t mant = h & 0x3FF;
    uint32_t bits;
    if (exp == 0) {
        if (mant == 0) {
            bits = sign;
        } else {  // 非规格化：规范化到 float
            int e = -1;
            do {
                e++;
                mant <<= 1;
            } while ((mant & 0x400) == 0);
            mant &= 0x3FF;
            bits = sign | (static_cast<uint32_t>(127 - 15 - e) << 23) | (mant << 13);
        }
    } else if (exp == 31) {
        bits = sign | 0x7F800000u | (mant << 13);
    } else {
        bits = sign | ((exp + 127 - 15) << 23) | (mant << 13);
    }
    float f;
    std::memcpy(&f, &bits, 4);
    return f;
}

// 无符号 11 位 / 10 位浮点（R11F_G11F_B10F 打包格式用）：5 位指数 + 6 / 5 位尾数，无符号位，偏置 15
float unpackUnsignedFloat(uint32_t v, int mantBits) {
    const int expBits = 5;
    uint32_t exp = v >> mantBits;
    uint32_t mant = v & ((1u << mantBits) - 1);
    const int bias = (1 << (expBits - 1)) - 1;
    if (exp == 0) return std::ldexp(static_cast<float>(mant), 1 - bias - mantBits);
    if (exp == (1u << expBits) - 1) return mant ? std::nanf("") : std::numeric_limits<float>::infinity();
    return std::ldexp(1.0f + static_cast<float>(mant) / static_cast<float>(1u << mantBits), static_cast<int>(exp) - bias);
}

// 把常见读回格式转成 RGBA8。缺失通道按 GL 约定补 0、alpha 补 255；浮点 / 半精度按 0..1 截断后 ×255。
void convertToRGBA8(std::vector<uint8_t>& buf, GLenum format, GLenum type, int n) {
    std::vector<uint8_t> out(static_cast<size_t>(n) * 4, 0);
    const uint8_t* p = buf.data();
    int comps = componentCount(format);
    bool bgra = format == kBGRACheck;
    auto toByte = [](float v) { return !(v > 0.0f) ? 0 : static_cast<uint8_t>(std::min(1.0f, v) * 255.0f + 0.5f); };
    for (int i = 0; i < n; i++) {
        uint8_t* o = &out[static_cast<size_t>(i) * 4];
        switch (type) {
            case GL_FLOAT:
            case GL_HALF_FLOAT:
            case gl::kHalfFloatOES:
                for (int k = 0; k < comps && k < 4; k++) {
                    float v = type == GL_FLOAT ? reinterpret_cast<const float*>(p)[i * comps + k]
                                               : halfToFloat(reinterpret_cast<const uint16_t*>(p)[i * comps + k]);
                    o[bgra && k < 3 ? 2 - k : k] = toByte(v);
                }
                o[3] = 255;
                break;
            case GL_UNSIGNED_INT_10F_11F_11F_REV: {
                uint32_t v;
                std::memcpy(&v, p + i * 4, 4);
                o[0] = toByte(unpackUnsignedFloat(v & 0x7FF, 6));
                o[1] = toByte(unpackUnsignedFloat((v >> 11) & 0x7FF, 6));
                o[2] = toByte(unpackUnsignedFloat(v >> 22, 5));
                o[3] = 255;
                break;
            }
            case GL_UNSIGNED_BYTE:
            case kUnsignedInt8888:
            case kUnsignedInt8888Rev:
                if (comps == 4) {
                    // UNSIGNED_INT_8_8_8_8 从高位到低位是 R,G,B,A；小端机器上字节序为 A,B,G,R
                    bool rev = type == kUnsignedInt8888Rev;
                    int r = rev ? (bgra ? 0 : 2) : (bgra ? 2 : 0);
                    o[0] = p[i * 4 + r];
                    o[1] = p[i * 4 + 1];
                    o[2] = p[i * 4 + 2 - r];
                    o[3] = p[i * 4 + 3];
                } else if (comps == 3) {
                    o[0] = p[i * 3 + 0];
                    o[1] = p[i * 3 + 1];
                    o[2] = p[i * 3 + 2];
                    o[3] = 255;
                } else {
                    for (int k = 0; k < comps && k < 4; k++) o[k] = p[i * comps + k];
                    o[3] = 255;
                }
                break;
            case GL_UNSIGNED_SHORT_5_6_5: {
                uint16_t v;
                std::memcpy(&v, p + i * 2, 2);
                o[0] = static_cast<uint8_t>(((v >> 11) & 31) * 255 / 31);
                o[1] = static_cast<uint8_t>(((v >> 5) & 63) * 255 / 63);
                o[2] = static_cast<uint8_t>((v & 31) * 255 / 31);
                o[3] = 255;
                break;
            }
            case GL_UNSIGNED_SHORT_5_5_5_1: {
                uint16_t v;
                std::memcpy(&v, p + i * 2, 2);
                o[0] = static_cast<uint8_t>(((v >> 11) & 31) * 255 / 31);
                o[1] = static_cast<uint8_t>(((v >> 6) & 31) * 255 / 31);
                o[2] = static_cast<uint8_t>(((v >> 1) & 31) * 255 / 31);
                o[3] = (v & 1) ? 255 : 0;
                break;
            }
            case GL_UNSIGNED_SHORT_4_4_4_4: {
                uint16_t v;
                std::memcpy(&v, p + i * 2, 2);
                o[0] = static_cast<uint8_t>(((v >> 12) & 15) * 255 / 15);
                o[1] = static_cast<uint8_t>(((v >> 8) & 15) * 255 / 15);
                o[2] = static_cast<uint8_t>(((v >> 4) & 15) * 255 / 15);
                o[3] = static_cast<uint8_t>((v & 15) * 255 / 15);
                break;
            }
            default:
                o[0] = o[1] = o[2] = o[3] = 255;  // 未知类型：标记为"不可读"
                break;
        }
    }
    buf.swap(out);
}

std::vector<uint8_t> readPixelsImpl(int x, int glY, int w, int h, bool flip) {
    std::vector<uint8_t> out(static_cast<size_t>(std::max(0, w)) * std::max(0, h) * 4, 0);
    if (w <= 0 || h <= 0 || !gl::glReadPixels) return out;
    // 归一化附件保证可用 RGBA / UNSIGNED_BYTE 读取；浮点附件则只保证"实现读回格式"（通常是 RGBA/FLOAT），
    // 用 UNSIGNED_BYTE 读浮点缓冲有些驱动不报错但给出无意义数据，所以先查询再决定。
    drainErrors();
    GLint implFmt = GL_RGBA, implType = GL_UNSIGNED_BYTE;
    gl::glGetIntegerv(GL_IMPLEMENTATION_COLOR_READ_FORMAT, &implFmt);
    gl::glGetIntegerv(GL_IMPLEMENTATION_COLOR_READ_TYPE, &implType);
    if (!drainErrors().empty()) {
        implFmt = GL_RGBA;
        implType = GL_UNSIGNED_BYTE;
    }
    s_lastReadFormat = strprintf("0x%04X/0x%04X", implFmt, implType);
    if (implFmt == GL_RGBA && implType == GL_UNSIGNED_BYTE) {
        gl::glReadPixels(x, glY, w, h, GL_RGBA, GL_UNSIGNED_BYTE, out.data());
        if (gl::glGetError() == GL_NO_ERROR) return flip ? flipRows(out, w, h) : out;
        drainErrors();
    }
    std::vector<uint8_t> raw(static_cast<size_t>(w) * h * bytesPerPixel(static_cast<GLenum>(implFmt), static_cast<GLenum>(implType)), 0);
    gl::glReadPixels(x, glY, w, h, static_cast<GLenum>(implFmt), static_cast<GLenum>(implType), raw.data());
    if (!check("glReadPixels(impl format)")) return out;
    convertToRGBA8(raw, static_cast<GLenum>(implFmt), static_cast<GLenum>(implType), w * h);
    return flip ? flipRows(raw, w, h) : raw;
}
}  // namespace

const char* errorName(GLenum e) {
    switch (e) {
        case GL_NO_ERROR: return "GL_NO_ERROR";
        case GL_INVALID_ENUM: return "GL_INVALID_ENUM";
        case GL_INVALID_VALUE: return "GL_INVALID_VALUE";
        case GL_INVALID_OPERATION: return "GL_INVALID_OPERATION";
        case GL_INVALID_FRAMEBUFFER_OPERATION: return "GL_INVALID_FRAMEBUFFER_OPERATION";
        case GL_OUT_OF_MEMORY: return "GL_OUT_OF_MEMORY";
        default: return "GL_UNKNOWN";
    }
}

std::string fboStatusName(GLenum s) {
    switch (s) {
        case GL_FRAMEBUFFER_COMPLETE: return "COMPLETE";
        case GL_FRAMEBUFFER_INCOMPLETE_ATTACHMENT: return "INCOMPLETE_ATTACHMENT";
        case GL_FRAMEBUFFER_INCOMPLETE_MISSING_ATTACHMENT: return "INCOMPLETE_MISSING_ATTACHMENT";
        case GL_FRAMEBUFFER_INCOMPLETE_DIMENSIONS: return "INCOMPLETE_DIMENSIONS";
        case GL_FRAMEBUFFER_UNSUPPORTED: return "UNSUPPORTED";
        case kFramebufferIncompleteMultisample: return "INCOMPLETE_MULTISAMPLE";
        default: return strprintf("0x%04x", s);
    }
}

std::string drainErrors() {
    std::string out;
    for (int i = 0; i < 16; i++) {
        GLenum e = gl::glGetError();
        if (e == GL_NO_ERROR) break;
        if (!out.empty()) out += ", ";
        out += errorName(e);
    }
    return out;
}

bool check(const char* where) {
    std::string errs = drainErrors();
    if (errs.empty()) return true;
    logWarn("GL error after %s: %s", where, errs.c_str());
    return false;
}

// ---------------------------------------------------------------- 程序
static bool compileStage(GLenum type, const char* src, unsigned& shader, std::string& log) {
    shader = gl::glCreateShader(type);
    gl::glShaderSource(shader, 1, &src, nullptr);
    gl::glCompileShader(shader);
    GLint ok = 0;
    gl::glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        GLint len = 0;
        gl::glGetShaderiv(shader, GL_INFO_LOG_LENGTH, &len);
        std::string info(len > 0 ? static_cast<size_t>(len) : 0, '\0');
        if (len > 0) gl::glGetShaderInfoLog(shader, len, nullptr, &info[0]);
        log += std::string(type == GL_VERTEX_SHADER ? "VS: " : "FS: ") + info;
        gl::glDeleteShader(shader);
        shader = 0;
        return false;
    }
    return true;
}

bool buildProgram(const char* vsSrc, const char* fsSrc, unsigned& prog, std::string& log) {
    drainErrors();
    unsigned vs = 0, fs = 0;
    bool ok = compileStage(GL_VERTEX_SHADER, vsSrc, vs, log) && compileStage(GL_FRAGMENT_SHADER, fsSrc, fs, log);
    if (!ok) {
        if (vs) gl::glDeleteShader(vs);
        if (fs) gl::glDeleteShader(fs);
        return false;
    }
    prog = gl::glCreateProgram();
    gl::glAttachShader(prog, vs);
    gl::glAttachShader(prog, fs);
    if (!es3()) gl::glBindAttribLocation(prog, 0, "aPos");
    gl::glLinkProgram(prog);
    gl::glDeleteShader(vs);
    gl::glDeleteShader(fs);
    GLint linked = 0;
    gl::glGetProgramiv(prog, GL_LINK_STATUS, &linked);
    GLint len = 0;
    gl::glGetProgramiv(prog, GL_INFO_LOG_LENGTH, &len);
    if (len > 1) {
        std::string info(static_cast<size_t>(len), '\0');
        gl::glGetProgramInfoLog(prog, len, nullptr, &info[0]);
        log += "LINK: " + info;
    }
    if (!linked) {
        gl::glDeleteProgram(prog);
        prog = 0;
        return false;
    }
    return true;
}

// ---------------------------------------------------------------- 纯色 quad
// 纯色 quad：像素坐标（y 向下，行 0 = 顶部）。p.y=0 映射到 NDC y=-1，即 FBO 的第 0 行，
// 因此 FBO 纹理与 CPU 图像一样"行 0 = 顶部"；只有输出到窗口时才由 blit 翻转。
static const char* kQuadVs300 = R"(#version 300 es
layout(location = 0) in vec2 aPos;
uniform vec2 uRes;
uniform vec4 uRect;
void main() {
    vec2 p = uRect.xy + aPos * uRect.zw;
    vec2 n = p / uRes * 2.0 - 1.0;
    gl_Position = vec4(n, 0.0, 1.0);
}
)";
static const char* kQuadFs300 = R"(#version 300 es
precision mediump float;
uniform vec4 uColor;
out vec4 o;
void main() { o = uColor; }
)";
static const char* kQuadVs100 = R"(#version 100
attribute vec2 aPos;
uniform vec2 uRes;
uniform vec4 uRect;
void main() {
    vec2 p = uRect.xy + aPos * uRect.zw;
    vec2 n = p / uRes * 2.0 - 1.0;
    gl_Position = vec4(n, 0.0, 1.0);
}
)";
static const char* kQuadFs100 = R"(#version 100
precision mediump float;
uniform vec4 uColor;
void main() { gl_FragColor = uColor; }
)";

bool initQuadProgram() {
    if (s_quadProg) return true;
    std::string log;
    bool ok = buildProgram(es3() ? kQuadVs300 : kQuadVs100, es3() ? kQuadFs300 : kQuadFs100, s_quadProg, log);
    if (!ok) {
        logError("quad program build failed: %s", log.c_str());
        return false;
    }
    s_uRes = gl::glGetUniformLocation(s_quadProg, "uRes");
    s_uRect = gl::glGetUniformLocation(s_quadProg, "uRect");
    s_uColor = gl::glGetUniformLocation(s_quadProg, "uColor");
    static const float kQuad[] = {0, 0, 1, 0, 0, 1, 1, 0, 1, 1, 0, 1};
    gl::glGenBuffers(1, &s_quadBuf);
    gl::glBindBuffer(GL_ARRAY_BUFFER, s_quadBuf);
    gl::glBufferData(GL_ARRAY_BUFFER, sizeof(kQuad), kQuad, GL_STATIC_DRAW);
    if (es3() && gl::glGenVertexArrays) {
        gl::glGenVertexArrays(1, &s_quadVao);
        gl::glBindVertexArray(s_quadVao);
        gl::glEnableVertexAttribArray(0);
        gl::glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, nullptr);
        gl::glBindVertexArray(0);
    }
    gl::glBindBuffer(GL_ARRAY_BUFFER, 0);
    return check("initQuadProgram");
}

void resetCachedObjects() {
    // 上下文已销毁：quad 程序 / 缓冲 / VAO 的名字随之失效，清零后下次 bindQuadAttribs() 重新创建
    s_quadProg = s_quadBuf = s_quadVao = 0;
    s_uRes = s_uRect = s_uColor = -1;
}

void bindQuadAttribs() {
    // 顶点缓冲 / VAO 随程序一起惰性创建：blit 与各测试都会直接调用本函数，不能假定 useQuadProgram 已被调用
    if (!s_quadBuf && !initQuadProgram()) return;
    if (es3() && s_quadVao) {
        gl::glBindVertexArray(s_quadVao);
        return;
    }
    gl::glBindBuffer(GL_ARRAY_BUFFER, s_quadBuf);
    gl::glEnableVertexAttribArray(0);
    gl::glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, nullptr);
}

void useQuadProgram(int targetW, int targetH) {
    initQuadProgram();
    gl::glUseProgram(s_quadProg);
    gl::glUniform2f(s_uRes, static_cast<float>(targetW), static_cast<float>(targetH));
    bindQuadAttribs();
}

void drawQuadRect(float x, float y, float w, float h, float r, float g, float b, float a) {
    if (!s_quadProg) return;
    gl::glUniform4f(s_uRect, x, y, w, h);
    gl::glUniform4f(s_uColor, r, g, b, a);
    gl::glDrawArrays(GL_TRIANGLES, 0, 6);
}

// ---------------------------------------------------------------- 纹理 / FBO
unsigned makeTexture2D(int w, int h, GLenum internalformat, GLenum format, GLenum type, const void* data, GLenum minFilter,
                       GLenum magFilter, GLenum wrap) {
    drainErrors();
    unsigned tex = 0;
    gl::glGenTextures(1, &tex);
    gl::glActiveTexture(GL_TEXTURE0);
    gl::glBindTexture(GL_TEXTURE_2D, tex);
    gl::glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    gl::glTexImage2D(GL_TEXTURE_2D, 0, static_cast<GLint>(internalformat), w, h, 0, format, type, data);
    gl::glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, static_cast<GLint>(minFilter));
    gl::glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, static_cast<GLint>(magFilter));
    gl::glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, static_cast<GLint>(wrap));
    gl::glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, static_cast<GLint>(wrap));
    gl::glBindTexture(GL_TEXTURE_2D, 0);
    return tex;
}

void destroyTexture(unsigned& tex) {
    if (tex) gl::glDeleteTextures(1, &tex);
    tex = 0;
}

static void attachDepthRb(Fbo& f, GLenum depthFormat) {
    if (!depthFormat) return;
    gl::glGenRenderbuffers(1, &f.rb);
    gl::glBindRenderbuffer(GL_RENDERBUFFER, f.rb);
    gl::glRenderbufferStorage(GL_RENDERBUFFER, depthFormat, f.w, f.h);
    gl::glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, f.rb);
}

bool makeTexFbo(Fbo& f, int w, int h, GLenum internalformat, GLenum format, GLenum type, GLenum depthFormat) {
    destroyFbo(f);
    f.w = w;
    f.h = h;
    f.tex = makeTexture2D(w, h, internalformat, format, type, nullptr, GL_NEAREST, GL_NEAREST, GL_CLAMP_TO_EDGE);
    gl::glGenFramebuffers(1, &f.fbo);
    gl::glBindFramebuffer(GL_FRAMEBUFFER, f.fbo);
    gl::glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, f.tex, 0);
    attachDepthRb(f, depthFormat);
    if (es3()) {
        const GLenum buf = GL_COLOR_ATTACHMENT0;
        gl::glDrawBuffers(1, &buf);
    }
    f.status = gl::glCheckFramebufferStatus(GL_FRAMEBUFFER);
    gl::glBindFramebuffer(GL_FRAMEBUFFER, 0);
    return f.status == GL_FRAMEBUFFER_COMPLETE;
}

bool makeRbFbo(Fbo& f, int w, int h, GLenum internalformat, GLenum depthFormat) {
    destroyFbo(f);
    f.w = w;
    f.h = h;
    gl::glGenFramebuffers(1, &f.fbo);
    gl::glBindFramebuffer(GL_FRAMEBUFFER, f.fbo);
    gl::glGenRenderbuffers(1, &f.tex);  // 用 tex 字段保存颜色渲染缓冲
    gl::glBindRenderbuffer(GL_RENDERBUFFER, f.tex);
    gl::glRenderbufferStorage(GL_RENDERBUFFER, internalformat, w, h);
    gl::glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, f.tex);
    attachDepthRb(f, depthFormat);
    if (es3()) {
        const GLenum buf = GL_COLOR_ATTACHMENT0;
        gl::glDrawBuffers(1, &buf);
    }
    f.status = gl::glCheckFramebufferStatus(GL_FRAMEBUFFER);
    gl::glBindFramebuffer(GL_FRAMEBUFFER, 0);
    return f.status == GL_FRAMEBUFFER_COMPLETE;
}

void destroyFbo(Fbo& f) {
    if (f.fbo) gl::glDeleteFramebuffers(1, &f.fbo);
    if (f.tex) gl::glDeleteTextures(1, &f.tex);
    if (f.rb) gl::glDeleteRenderbuffers(1, &f.rb);
    f = Fbo();
}

void bindFbo(const Fbo& f) {
    gl::glBindFramebuffer(GL_FRAMEBUFFER, f.fbo);
    gl::glViewport(0, 0, f.w, f.h);
    if (es3() && gl::glReadBuffer) {
        const GLenum buf = GL_COLOR_ATTACHMENT0;
        gl::glDrawBuffers(1, &buf);
        gl::glReadBuffer(GL_COLOR_ATTACHMENT0);
    }
}

// ---------------------------------------------------------------- 读回
std::vector<uint8_t> readPixels(int x, int yTop, int w, int h, int fbHeight) {
    (void)fbHeight;  // 本探针的 FBO 约定"行 0 = 顶部"，与 glReadPixels 行序一致
    return readPixelsImpl(x, yTop, w, h, false);
}

std::vector<uint8_t> readWindowPixels(int x, int yTop, int w, int h, int winH) {
    return readPixelsImpl(x, winH - (yTop + h), w, h, true);
}

std::string readFormatText() { return s_lastReadFormat; }

bool pixelNear(const std::vector<uint8_t>& rgba, int w, int x, int y, int r, int g, int b, int tol, int a) {
    size_t i = (static_cast<size_t>(y) * w + x) * 4;
    if (i + 3 >= rgba.size()) return false;
    auto near = [tol](int p, int q) { return std::abs(p - q) <= tol; };
    if (!(near(rgba[i], r) && near(rgba[i + 1], g) && near(rgba[i + 2], b))) return false;
    return a < 0 || near(rgba[i + 3], a);
}

std::string hexPixel(const std::vector<uint8_t>& rgba, int w, int x, int y) {
    size_t i = (static_cast<size_t>(y) * w + x) * 4;
    if (i + 3 >= rgba.size()) return "(oob)";
    return strprintf("(%d,%d,%d,%d)", rgba[i], rgba[i + 1], rgba[i + 2], rgba[i + 3]);
}

}  // namespace glu
}  // namespace probe
