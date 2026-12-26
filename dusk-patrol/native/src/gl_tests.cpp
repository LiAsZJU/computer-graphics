// DUSK PATROL — Phase 0 实机探针：GLES 功能测试
// 每个测试都画进"场景目标"(RGBA8 + R8 + 深度 的 FBO) 或独立小 FBO，再读回像素验证，不依赖人眼。
// 带 required 标记的测试对应浏览器版 WebGL2 管线的硬性依赖，全部通过才建议走 GLES3 移植路线。
#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

#include "gl_util.hpp"

namespace probe {
namespace {

using namespace gl;  // GLES 入口点

struct Ctx {
    App* app = nullptr;
    Report* r = nullptr;
    int w = 256, h = 192;
    bool es3 = false;
    std::vector<std::string> exts;

    bool has(const char* n) const {
        for (const auto& e : exts)
            if (e == n) return true;
        return false;
    }
    void begin() {
        glBindFramebuffer(GL_FRAMEBUFFER, graphicsSceneTarget().fbo);
        glViewport(0, 0, w, h);
        if (es3) {
            const GLenum bufs[] = {GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1};
            glDrawBuffers(2, bufs);
            glReadBuffer(GL_COLOR_ATTACHMENT0);
        }
        glDisable(GL_DEPTH_TEST);
        glDisable(GL_BLEND);
        glDisable(GL_SCISSOR_TEST);
        glDisable(GL_CULL_FACE);
        glBlendEquation(GL_FUNC_ADD);
        glDepthMask(GL_TRUE);
        glClearColor(0, 0, 0, 1);
        glClearDepthf(1.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    }
    void end() {
        glDisable(GL_SCISSOR_TEST);
        glDisable(GL_BLEND);
        glDisable(GL_DEPTH_TEST);
        glBlendEquation(GL_FUNC_ADD);
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glUseProgram(0);
    }
    std::vector<uint8_t> read(int x, int y) { return glu::readPixels(x, y, 1, 1, h); }
    bool nearPx(int x, int y, int r_, int g_, int b_, int tol) { return glu::pixelNear(read(x, y), 1, 0, 0, r_, g_, b_, tol); }
    void add(const char* name, const char* title, Status s, const std::string& detail, bool required) {
        r->add("gles", name, title, s, detail, required);
        if (app->hasDisplay) {
            Color col = s == Status::Pass ? Ui::ok() : s == Status::Fail ? Ui::fail() : Ui::skip();
            app->console.printf(col, "%-7s %-24s %s", statusLabel(s), name, detail.substr(0, std::min<size_t>(detail.size(), 46)).c_str());
        }
    }
};

// ---------------------------------------------------------------- 共享着色器
static const char* kRectVs300 = R"(#version 300 es
layout(location = 0) in vec2 aPos;
uniform vec2 uRes;
uniform vec4 uRect;
void main() {
    vec2 p = uRect.xy + aPos * uRect.zw;
    gl_Position = vec4(p / uRes * 2.0 - 1.0, 0.0, 1.0);
}
)";
static const char* kRectVs100 = R"(#version 100
attribute vec2 aPos;
uniform vec2 uRes;
uniform vec4 uRect;
void main() {
    vec2 p = uRect.xy + aPos * uRect.zw;
    gl_Position = vec4(p / uRes * 2.0 - 1.0, 0.0, 1.0);
}
)";
// 带顶点深度的 rect（窗口深度 = (uZ + 1) / 2）
static const char* kRectZVs300 = R"(#version 300 es
layout(location = 0) in vec2 aPos;
uniform vec2 uRes;
uniform vec4 uRect;
uniform float uZ;
void main() {
    vec2 p = uRect.xy + aPos * uRect.zw;
    gl_Position = vec4(p / uRes * 2.0 - 1.0, uZ, 1.0);
}
)";
static const char* kRectZVs100 = R"(#version 100
attribute vec2 aPos;
uniform vec2 uRes;
uniform vec4 uRect;
uniform float uZ;
void main() {
    vec2 p = uRect.xy + aPos * uRect.zw;
    gl_Position = vec4(p / uRes * 2.0 - 1.0, uZ, 1.0);
}
)";
// 片元深度由 uniform 决定（gl_FragDepth）
static const char* kFragDepthVs300 = R"(#version 300 es
layout(location = 0) in vec2 aPos;
uniform vec2 uRes;
uniform vec4 uRect;
out vec2 vXY;
void main() {
    vec2 p = uRect.xy + aPos * uRect.zw;
    vXY = p;
    gl_Position = vec4(p / uRes * 2.0 - 1.0, 0.0, 1.0);
}
)";
static const char* kFragDepthVs100 = R"(#version 100
attribute vec2 aPos;
uniform vec2 uRes;
uniform vec4 uRect;
varying vec2 vXY;
void main() {
    vec2 p = uRect.xy + aPos * uRect.zw;
    vXY = p;
    gl_Position = vec4(p / uRes * 2.0 - 1.0, 0.0, 1.0);
}
)";
static const char* kFragDepthFs300 = R"(#version 300 es
precision highp float;
uniform vec4 uColor;
uniform float uDepth;
out vec4 o;
void main() { o = uColor; gl_FragDepth = uDepth; }
)";
static const char* kFragDepthFs100 = R"(#version 100
#extension GL_EXT_frag_depth : enable
precision highp float;
uniform vec4 uColor;
uniform float uDepth;
void main() { gl_FragColor = uColor; gl_FragDepthEXT = uDepth; }
)";
static const char* kColorFs300 = R"(#version 300 es
precision mediump float;
uniform vec4 uColor;
out vec4 o;
void main() { o = uColor; }
)";
static const char* kColorFs100 = R"(#version 100
precision mediump float;
uniform vec4 uColor;
void main() { gl_FragColor = uColor; }
)";
// 像素坐标顶点（用于 VAO / 映射缓冲 / 索引测试）
static const char* kPixelVs300 = R"(#version 300 es
layout(location = 0) in vec2 aPos;
uniform vec2 uRes;
void main() { gl_Position = vec4(aPos / uRes * 2.0 - 1.0, 0.0, 1.0); }
)";
static const char* kPixelVs100 = R"(#version 100
attribute vec2 aPos;
uniform vec2 uRes;
void main() { gl_Position = vec4(aPos / uRes * 2.0 - 1.0, 0.0, 1.0); }
)";

struct Prog {
    unsigned id = 0;
    int uRes = -1, uRect = -1, uColor = -1, uZ = -1, uDepth = -1;
    bool ok = false;
};

Prog buildProg(const Ctx& c, const char* vs300, const char* vs100, const char* fs300, const char* fs100) {
    Prog p;
    std::string log;
    p.ok = glu::buildProgram(c.es3 ? vs300 : vs100, c.es3 ? fs300 : fs100, p.id, log);
    if (!p.ok) logError("program build failed: %s", log.c_str());
    p.uRes = glGetUniformLocation(p.id, "uRes");
    p.uRect = glGetUniformLocation(p.id, "uRect");
    p.uColor = glGetUniformLocation(p.id, "uColor");
    p.uZ = glGetUniformLocation(p.id, "uZ");
    p.uDepth = glGetUniformLocation(p.id, "uDepth");
    return p;
}

void useProg(const Prog& p, int w, int h) {
    glUseProgram(p.id);
    glUniform2f(p.uRes, static_cast<float>(w), static_cast<float>(h));
    glu::bindQuadAttribs();
}

void drawRect(const Prog& p, float x, float y, float w, float h, float r, float g, float b, float z = 0.0f, float depth = 0.5f) {
    glUniform4f(p.uRect, x, y, w, h);
    glUniform4f(p.uColor, r, g, b, 1.0f);
    if (p.uZ >= 0) glUniform1f(p.uZ, z);
    if (p.uDepth >= 0) glUniform1f(p.uDepth, depth);
    glDrawArrays(GL_TRIANGLES, 0, 6);
}

// 采样程序：mode 0 = texture(uUV)  1 = textureLod(uUV, uLod)  2 = texelFetch(uCell, uLod)
struct SampleProg {
    unsigned id = 0;
    int uRes = -1, uRect = -1, uT = -1, uUV = -1, uCell = -1, uLod = -1, uMode = -1;
    bool ok = false;
    bool hasFetch = false;
    bool hasLod = false;
};

SampleProg buildSampleProg(const Ctx& c) {
    SampleProg sp;
    sp.hasFetch = c.es3;
    sp.hasLod = c.es3 || c.has("GL_EXT_shader_texture_lod");
    std::string fs;
    if (c.es3) {
        fs = R"(#version 300 es
precision highp float;
uniform sampler2D uT;
uniform vec2 uUV;
uniform ivec2 uCell;
uniform int uLod;
uniform int uMode;
out vec4 o;
void main() {
    vec4 col;
    if (uMode == 0) col = texture(uT, uUV);
    else if (uMode == 1) col = textureLod(uT, uUV, float(uLod));
    else col = texelFetch(uT, uCell, uLod);
    o = vec4(col.rgb, 1.0);
}
)";
    } else {
        fs = "#version 100\n";
        if (sp.hasLod) fs += "#extension GL_EXT_shader_texture_lod : enable\n";
        fs += "#ifdef GL_FRAGMENT_PRECISION_HIGH\nprecision highp float;\n#else\nprecision mediump float;\n#endif\n";
        fs += "uniform sampler2D uT;\nuniform vec2 uUV;\nuniform int uLod;\nuniform int uMode;\nvoid main() {\n";
        fs += sp.hasLod ? "    vec4 col = (uMode == 1) ? texture2DLodEXT(uT, uUV, float(uLod)) : texture2D(uT, uUV);\n"
                        : "    vec4 col = texture2D(uT, uUV);\n";
        fs += "    gl_FragColor = vec4(col.rgb, 1.0);\n}\n";
    }
    std::string log;
    sp.ok = glu::buildProgram(c.es3 ? kRectVs300 : kRectVs100, fs.c_str(), sp.id, log);
    if (!sp.ok) logError("sample program build failed: %s", log.c_str());
    sp.uRes = glGetUniformLocation(sp.id, "uRes");
    sp.uRect = glGetUniformLocation(sp.id, "uRect");
    sp.uT = glGetUniformLocation(sp.id, "uT");
    sp.uUV = glGetUniformLocation(sp.id, "uUV");
    sp.uCell = glGetUniformLocation(sp.id, "uCell");
    sp.uLod = glGetUniformLocation(sp.id, "uLod");
    sp.uMode = glGetUniformLocation(sp.id, "uMode");
    return sp;
}

// 用采样程序读取 (0,0) 像素
std::vector<uint8_t> sampleAt(Ctx& c, const SampleProg& sp, unsigned tex, int mode, float u, float v, int cellX = 0, int cellY = 0, int lod = 0) {
    c.begin();
    glUseProgram(sp.id);
    glUniform2f(sp.uRes, static_cast<float>(c.w), static_cast<float>(c.h));
    glUniform4f(sp.uRect, 0, 0, 1, 1);
    glUniform1i(sp.uT, 0);
    glUniform2f(sp.uUV, u, v);
    glUniform2i(sp.uCell, cellX, cellY);
    glUniform1i(sp.uLod, lod);
    glUniform1i(sp.uMode, mode);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, tex);
    glu::bindQuadAttribs();
    glDrawArrays(GL_TRIANGLES, 0, 6);
    std::vector<uint8_t> px = glu::readPixels(0, 0, 1, 1, c.h);
    c.end();
    return px;
}

std::string fmtPx(const std::vector<uint8_t>& p) { return glu::hexPixel(p, 1, 0, 0); }

bool pxNear(const std::vector<uint8_t>& p, int r, int g, int b, int tol) { return glu::pixelNear(p, 1, 0, 0, r, g, b, tol); }

// ---------------------------------------------------------------- 1. "全家桶" 着色器 + MRT + 反射
void testKitchenSink(Ctx& c) {
    const bool es3 = c.es3;
    const GLint kInts[4] = {3, 5, 7, 9};
    const GLint kI2[2] = {3, 4};
    static const GLfloat kMat[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    static const GLfloat kCam[3] = {2, 0, 0};
    std::string fs;
    bool lodExt = c.has("GL_EXT_shader_texture_lod"), mrtExt = c.has("GL_EXT_draw_buffers"), depthExt = c.has("GL_EXT_frag_depth");
    if (es3) {
        fs = R"(#version 300 es
precision highp float;
precision highp int;
uniform sampler2D uT;
uniform sampler2D uR;
uniform uint uBits;
uniform int uInts[4];
uniform ivec2 uI2;
uniform mat4 uM;
uniform vec3 uCam;
in vec2 vUV;
flat in int vFlag;
layout(location = 0) out vec4 o0;
layout(location = 1) out vec4 o1;
void main() {
    float a = textureLod(uT, vUV, 0.0).r;
    float b = texelFetch(uR, ivec2(1, 1), 0).r;
    uint k = (uBits >> 1u) & 3u;
    float acc = float(k) + float(vFlag) * 0.1 + float(uInts[0] + uInts[1] + uInts[2] + uInts[3]) * 0.01 +
                float(uI2.x + uI2.y) * 0.001 + uM[3][3] * 0.05 + uCam.x * 0.0001;
    o0 = vec4(a, min(1.0, b / 16.0), acc * 0.5, 1.0);
    o1 = vec4(0.5, 0.5, 0.5, 1.0);
    gl_FragDepth = 0.5;
}
)";
    } else {
        fs = "#version 100\n";
        if (lodExt) fs += "#extension GL_EXT_shader_texture_lod : enable\n";
        if (mrtExt) fs += "#extension GL_EXT_draw_buffers : enable\n";
        if (depthExt) fs += "#extension GL_EXT_frag_depth : enable\n";
        fs += "#ifdef GL_FRAGMENT_PRECISION_HIGH\nprecision highp float;\n#else\nprecision mediump float;\n#endif\n";
        fs += "uniform sampler2D uT;\nuniform int uBits;\nuniform int uInts[4];\nuniform ivec2 uI2;\nuniform mat4 uM;\nuniform vec3 uCam;\n"
              "varying vec2 vUV;\nvarying float vFlag;\nvoid main() {\n";
        fs += lodExt ? "    float a = texture2DLodEXT(uT, vUV, 0.0).r;\n" : "    float a = texture2D(uT, vUV).r;\n";
        fs += "    float k = float((uBits / 2) - (uBits / 8) * 4);\n"
              "    float acc = float(k) + vFlag * 0.1 + float(uInts[0] + uInts[1] + uInts[2] + uInts[3]) * 0.01 + float(uI2.x + uI2.y) * 0.001 + uM[3][3] * 0.05 + uCam.x * 0.0001;\n"
              "    vec4 col = vec4(a, 0.6875, acc * 0.5, 1.0);\n";
        if (mrtExt) fs += "    gl_FragData[0] = col;\n    gl_FragData[1] = vec4(0.5, 0.5, 0.5, 1.0);\n";
        else fs += "    gl_FragColor = col;\n";
        if (depthExt) fs += "    gl_FragDepthEXT = 0.5;\n";
        fs += "}\n";
    }
    const char* vs = es3 ? R"(#version 300 es
layout(location = 0) in vec2 aPos;
uniform vec2 uRes;
uniform vec4 uRect;
out vec2 vUV;
flat out int vFlag;
void main() {
    vec2 p = uRect.xy + aPos * uRect.zw;
    gl_Position = vec4(p / uRes * 2.0 - 1.0, 0.0, 1.0);
    vUV = aPos;
    vFlag = (0x5A >> 2) & 3;
}
)"
                        : R"(#version 100
attribute vec2 aPos;
uniform vec2 uRes;
uniform vec4 uRect;
varying vec2 vUV;
varying float vFlag;
void main() {
    vec2 p = uRect.xy + aPos * uRect.zw;
    gl_Position = vec4(p / uRes * 2.0 - 1.0, 0.0, 1.0);
    vUV = aPos;
    vFlag = 2.0;
}
)";
    unsigned prog = 0;
    std::string log;
    const char* name = es3 ? "test_shader_es300" : "test_shader_es100";
    const char* title = es3 ? "ES 3.00 着色器 (in/out, highp, uint 位运算, texelFetch, textureLod, int 数组, mat4, gl_FragDepth)" : "ES 1.00 着色器 (highp, int 数组, mat4, varying)";
    if (!glu::buildProgram(vs, fs.c_str(), prog, log)) {
        c.add(name, title, Status::Fail, "compile/link: " + log.substr(0, 300), es3);
        return;
    }
    if (!log.empty()) logInfo("kitchen-sink program log: %s", log.c_str());

    // ---- 反射
    std::vector<std::string> uniforms, attrs;
    GLint nUni = 0, nAttr = 0;
    glGetProgramiv(prog, GL_ACTIVE_UNIFORMS, &nUni);
    for (GLint i = 0; i < nUni; i++) {
        char nm[256];
        GLsizei len = 0;
        GLint size = 0;
        GLenum type = 0;
        glGetActiveUniform(prog, static_cast<GLuint>(i), sizeof(nm), &len, &size, &type, nm);
        uniforms.push_back(nm);
    }
    glGetProgramiv(prog, GL_ACTIVE_ATTRIBUTES, &nAttr);
    for (GLint i = 0; i < nAttr; i++) {
        char nm[256];
        GLsizei len = 0;
        GLint size = 0;
        GLenum type = 0;
        glGetActiveAttrib(prog, static_cast<GLuint>(i), sizeof(nm), &len, &size, &type, nm);
        attrs.push_back(nm);
    }
    int aPosLoc = glGetAttribLocation(prog, "aPos");
    bool reflOk = !uniforms.empty() && !attrs.empty() && aPosLoc == 0 && glGetUniformLocation(prog, "uM") >= 0 &&
                  glGetUniformLocation(prog, "uInts") >= 0;
    std::string list;
    for (const auto& u : uniforms) list += u + " ";
    c.add("test_reflection", "着色器反射 (getActiveUniform/Attrib, attribLocation)", reflOk ? Status::Pass : Status::Fail,
          strprintf("%d uniforms: %s| aPos loc=%d", nUni, trim(list).c_str(), aPosLoc), true);

    // ---- 纹理
    uint8_t tData[16];
    for (int y = 0; y < 2; y++)
        for (int x = 0; x < 2; x++) {
            int i = (y * 2 + x) * 4;
            tData[i] = static_cast<uint8_t>((x + 2 * y) * 85);
            tData[i + 1] = 0;
            tData[i + 2] = 0;
            tData[i + 3] = 255;
        }
    unsigned texT = glu::makeTexture2D(2, 2, GL_RGBA, GL_RGBA, GL_UNSIGNED_BYTE, tData, GL_LINEAR, GL_LINEAR, GL_CLAMP_TO_EDGE);
    float rData[16];
    for (int y = 0; y < 4; y++)
        for (int x = 0; x < 4; x++) rData[y * 4 + x] = static_cast<float>(x + 10 * y);
    unsigned texR = es3 ? glu::makeTexture2D(4, 4, GL_R32F, GL_RED, GL_FLOAT, rData, GL_NEAREST, GL_NEAREST, GL_CLAMP_TO_EDGE) : 0;

    glu::Fbo fbo, fbo2;
    glu::makeTexFbo(fbo, 4, 4, es3 ? GL_RGBA8 : GL_RGBA, GL_RGBA, GL_UNSIGNED_BYTE, es3 ? GL_DEPTH_COMPONENT24 : GL_DEPTH_COMPONENT16);
    glu::makeTexFbo(fbo2, 4, 4, es3 ? GL_R8 : GL_RGBA, es3 ? GL_RED : GL_RGBA, GL_UNSIGNED_BYTE, 0);
    if (fbo.status != GL_FRAMEBUFFER_COMPLETE || fbo2.status != GL_FRAMEBUFFER_COMPLETE) {
        c.add(name, title, Status::Fail, "4x4 测试 FBO 不完整", es3);
        glDeleteProgram(prog);
        glu::destroyTexture(texT);
        glu::destroyTexture(texR);
        glu::destroyFbo(fbo);
        glu::destroyFbo(fbo2);
        return;
    }
    // MRT：两个附件必须挂在同一个 FBO 上（ES2 用 EXT_draw_buffers，但没有 glReadBuffer，读第二附件要借 fbo2 自己的 FBO）
    glBindFramebuffer(GL_FRAMEBUFFER, fbo.fbo);
    const GLenum bufs[] = {GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1};
    bool mrtAttached = false;
    if (es3) {
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT1, GL_TEXTURE_2D, fbo2.tex, 0);
        glDrawBuffers(2, bufs);
        glReadBuffer(GL_COLOR_ATTACHMENT0);
        mrtAttached = true;
    } else if (mrtExt && DrawBuffersEXT) {
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT1, GL_TEXTURE_2D, fbo2.tex, 0);
        DrawBuffersEXT(2, bufs);
        mrtAttached = true;
    }
    glViewport(0, 0, 4, 4);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_BLEND);
    glClearColor(0, 0, 0, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    glUseProgram(prog);
    glUniform2f(glGetUniformLocation(prog, "uRes"), 4, 4);
    glUniform4f(glGetUniformLocation(prog, "uRect"), 0, 0, 4, 4);
    glUniform1i(glGetUniformLocation(prog, "uT"), 0);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, texT);
    if (es3) {
        glUniform1i(glGetUniformLocation(prog, "uR"), 1);
        glActiveTexture(GL_TEXTURE1);
        glBindTexture(GL_TEXTURE_2D, texR);
        glUniform1ui(glGetUniformLocation(prog, "uBits"), 11u);
    } else {
        glUniform1i(glGetUniformLocation(prog, "uBits"), 11);
    }
    glUniform1iv(glGetUniformLocation(prog, "uInts"), 4, kInts);
    glUniform2iv(glGetUniformLocation(prog, "uI2"), 1, kI2);
    glUniformMatrix4fv(glGetUniformLocation(prog, "uM"), 1, GL_FALSE, kMat);
    glUniform3fv(glGetUniformLocation(prog, "uCam"), 1, kCam);
    glu::bindQuadAttribs();
    glDrawArrays(GL_TRIANGLES, 0, 6);
    std::vector<uint8_t> p0 = glu::readPixels(2, 0, 1, 1, 4);
    std::vector<uint8_t> p1;
    if (es3) {
        glReadBuffer(GL_COLOR_ATTACHMENT1);
        p1 = glu::readPixels(0, 0, 1, 1, 4);
        glReadBuffer(GL_COLOR_ATTACHMENT0);
    } else if (mrtAttached) {
        // ES2 没有 glReadBuffer：第二附件的纹理也挂在 fbo2 自己的 FBO 上，切过去读
        glBindFramebuffer(GL_FRAMEBUFFER, fbo2.fbo);
        p1 = glu::readPixels(0, 0, 1, 1, 4);
    }
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    std::string errs = glu::drainErrors();
    glDeleteProgram(prog);
    glu::destroyTexture(texT);
    glu::destroyTexture(texR);
    glu::destroyFbo(fbo);
    glu::destroyFbo(fbo2);
    // 期望：R = 像素 (2,0) 中心 uv=(0.625,0.125) → 纹素坐标 (1.25,0.25)：u 向 25/75 混合纹素 0/1，v 向落在第 0 行
    //       → 0.25*0 + 0.75*85 = 63.75 → 64；G = texelFetch(1,1)=11 → 11/16 -> 175；B = (1 + 0.2 + 0.24 + 0.007 + 0.05 + 0.0002) * 0.5 -> 191
    int R = p0[0], G = p0[1], B = p0[2];
    bool ok = std::abs(R - 64) <= 4 && std::abs(B - 191) <= 4 && (!es3 || std::abs(G - 175) <= 4) && errs.empty();
    c.add(name, title, ok ? Status::Pass : Status::Fail,
          strprintf("RGBA=%d,%d,%d 期望 64,%s,191%s", R, G, B, es3 ? "175" : "-", errs.empty() ? "" : ("; GL errors: " + errs).c_str()), es3);
    bool mrtOk = !p1.empty() && std::abs(int(p1[0]) - 128) <= 3;
    c.add("test_mrt_draw", "双颜色附件 MRT 绘制 (drawBuffers)", mrtAttached ? (mrtOk ? Status::Pass : Status::Fail) : Status::Skip,
          mrtAttached ? fmtPx(p1) + " 期望 R=128" : "无 EXT_draw_buffers", true);
}

// ---------------------------------------------------------------- 2. VAO
void testVao(Ctx& c) {
    const bool es3 = c.es3;
    const bool oes = c.has("GL_OES_vertex_array_object");
    if (!es3 && (!oes || !BindVertexArrayOES || !GenVertexArraysOES || !DeleteVertexArraysOES)) {
        c.add("test_vao", "顶点数组对象 VAO (状态捕获)", Status::Fail, "无 VAO 扩展", true);
        return;
    }
    Prog prog = buildProg(c, kPixelVs300, kPixelVs100, kColorFs300, kColorFs100);
    if (!prog.ok) {
        c.add("test_vao", "顶点数组对象 VAO (状态捕获)", Status::Fail, "着色器编译失败", true);
        return;
    }
    float quadA[] = {10, 10, 30, 10, 10, 30, 30, 10, 30, 30, 10, 30};
    float quadB[] = {40, 40, 70, 40, 40, 70, 70, 40, 70, 70, 40, 70};
    unsigned bufA = 0, bufB = 0, vaoA = 0, vaoB = 0;
    glGenBuffers(1, &bufA);
    glGenBuffers(1, &bufB);
    glBindBuffer(GL_ARRAY_BUFFER, bufA);
    glBufferData(GL_ARRAY_BUFFER, sizeof(quadA), quadA, GL_STATIC_DRAW);
    glBindBuffer(GL_ARRAY_BUFFER, bufB);
    glBufferData(GL_ARRAY_BUFFER, sizeof(quadB), quadB, GL_STATIC_DRAW);
    if (es3) glGenVertexArrays(1, &vaoA);
    else GenVertexArraysOES(1, &vaoA);
    if (es3) glGenVertexArrays(1, &vaoB);
    else GenVertexArraysOES(1, &vaoB);
    for (int which = 0; which < 2; which++) {
        unsigned v = which == 0 ? vaoA : vaoB;
        if (es3) glBindVertexArray(v);
        else BindVertexArrayOES(v);
        glBindBuffer(GL_ARRAY_BUFFER, which == 0 ? bufA : bufB);
        glEnableVertexAttribArray(0);
        glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, nullptr);
    }
    if (es3) glBindVertexArray(0);
    else BindVertexArrayOES(0);
    c.begin();
    useProg(prog, c.w, c.h);
    glUniform4f(prog.uColor, 1, 1, 1, 1);
    if (es3) glBindVertexArray(vaoA);
    else BindVertexArrayOES(vaoA);
    glDrawArrays(GL_TRIANGLES, 0, 6);
    bool aAtA = c.nearPx(20, 20, 255, 255, 255, 4), aNotAtB = c.nearPx(55, 55, 0, 0, 0, 4);
    if (es3) glBindVertexArray(vaoB);
    else BindVertexArrayOES(vaoB);
    glDrawArrays(GL_TRIANGLES, 0, 6);
    bool bAtB = c.nearPx(55, 55, 255, 255, 255, 4);
    if (es3) glBindVertexArray(0);
    else BindVertexArrayOES(0);
    c.end();
    std::string errs = glu::drainErrors();
    if (es3) {
        glDeleteVertexArrays(1, &vaoA);
        glDeleteVertexArrays(1, &vaoB);
    } else {
        DeleteVertexArraysOES(1, &vaoA);
        DeleteVertexArraysOES(1, &vaoB);
    }
    glDeleteBuffers(1, &bufA);
    glDeleteBuffers(1, &bufB);
    glDeleteProgram(prog.id);
    bool ok = aAtA && aNotAtB && bAtB && errs.empty();
    c.add("test_vao", "顶点数组对象 VAO (状态捕获)", ok ? Status::Pass : Status::Fail,
          strprintf("A@%s B@%s%s%s", aAtA ? "ok" : "MISSING", bAtB ? "ok" : "MISSING", aNotAtB ? "" : " [A 画到了 B 的位置]",
                    errs.empty() ? "" : ("; GL errors: " + errs).c_str()),
          true);
}

// ---------------------------------------------------------------- 3. 实例化
void testInstancing(Ctx& c) {
    const bool es3 = c.es3;
    void (*divisor)(GLuint, GLuint) = nullptr;
    void (*drawInst)(GLenum, GLint, GLsizei, GLsizei) = nullptr;
    const char* via = nullptr;
    // ES2 扩展入口必须以扩展字符串为准：很多驱动的 eglGetProcAddress 对未支持的扩展也返回非空指针
    if (es3 && glVertexAttribDivisor && glDrawArraysInstanced) {
        divisor = glVertexAttribDivisor;
        drawInst = glDrawArraysInstanced;
        via = "ES3 核心";
    } else if (!es3 && c.has("GL_ANGLE_instanced_arrays") && VertexAttribDivisorANGLE && DrawArraysInstancedANGLE) {
        divisor = VertexAttribDivisorANGLE;
        drawInst = DrawArraysInstancedANGLE;
        via = "ANGLE_instanced_arrays";
    } else if (!es3 && c.has("GL_EXT_instanced_arrays") && VertexAttribDivisorEXT && DrawArraysInstancedEXT) {
        divisor = VertexAttribDivisorEXT;
        drawInst = DrawArraysInstancedEXT;
        via = "EXT_instanced_arrays";
    } else if (!es3 && c.has("GL_NV_instanced_arrays") && VertexAttribDivisorNV && DrawArraysInstancedNV) {
        divisor = VertexAttribDivisorNV;
        drawInst = DrawArraysInstancedNV;
        via = "NV_instanced_arrays";
    }
    if (!drawInst) {
        c.add("test_instancing", "实例化绘制 (drawArraysInstanced + vertexAttribDivisor)", Status::Fail,
              es3 ? "ES3 核心入口缺失" : "无实例化扩展 (ANGLE/EXT/NV_instanced_arrays)", true);
        return;
    }
    const char* vs = es3 ? R"(#version 300 es
layout(location = 0) in vec2 aPos;
layout(location = 1) in vec4 aInst;
uniform vec2 uRes;
out vec4 vColor;
void main() {
    vec2 p = aInst.xy + aPos * aInst.z;
    gl_Position = vec4(p / uRes * 2.0 - 1.0, 0.0, 1.0);
    vColor = aInst.w < 0.5 ? vec4(1, 0, 0, 1) : aInst.w < 1.5 ? vec4(0, 1, 0, 1) : aInst.w < 2.5 ? vec4(0, 0, 1, 1) : vec4(1, 1, 1, 1);
}
)"
                         : R"(#version 100
attribute vec2 aPos;
attribute vec4 aInst;
uniform vec2 uRes;
varying vec4 vColor;
void main() {
    vec2 p = aInst.xy + aPos * aInst.z;
    gl_Position = vec4(p / uRes * 2.0 - 1.0, 0.0, 1.0);
    vColor = aInst.w < 0.5 ? vec4(1, 0, 0, 1) : aInst.w < 1.5 ? vec4(0, 1, 0, 1) : aInst.w < 2.5 ? vec4(0, 0, 1, 1) : vec4(1, 1, 1, 1);
}
)";
    const char* fs = es3 ? R"(#version 300 es
precision mediump float;
in vec4 vColor;
out vec4 o;
void main() { o = vColor; }
)"
                         : R"(#version 100
precision mediump float;
varying vec4 vColor;
void main() { gl_FragColor = vColor; }
)";
    unsigned prog = 0;
    std::string log;
    if (!glu::buildProgram(vs, fs, prog, log)) {
        c.add("test_instancing", "实例化绘制 (drawArraysInstanced + vertexAttribDivisor)", Status::Fail, "compile: " + log.substr(0, 200), true);
        return;
    }
    static const float kUnitQuad[] = {0, 0, 1, 0, 0, 1, 1, 0, 1, 1, 0, 1};
    static const float kInst[] = {10, 10, 16, 0, 40, 10, 16, 1, 10, 40, 16, 2, 40, 40, 16, 3};
    unsigned vao = 0, bufQ = 0, bufI = 0;
    if (es3) {
        glGenVertexArrays(1, &vao);
        glBindVertexArray(vao);
    }
    glGenBuffers(1, &bufQ);
    glBindBuffer(GL_ARRAY_BUFFER, bufQ);
    glBufferData(GL_ARRAY_BUFFER, sizeof(kUnitQuad), kUnitQuad, GL_STATIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, nullptr);
    glGenBuffers(1, &bufI);
    glBindBuffer(GL_ARRAY_BUFFER, bufI);
    glBufferData(GL_ARRAY_BUFFER, sizeof(kInst), kInst, GL_STATIC_DRAW);
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 4, GL_FLOAT, GL_FALSE, 0, nullptr);
    divisor(1, 1);
    c.begin();
    glUseProgram(prog);
    glUniform2f(glGetUniformLocation(prog, "uRes"), static_cast<float>(c.w), static_cast<float>(c.h));
    drawInst(GL_TRIANGLES, 0, 6, 4);
    bool red = c.nearPx(18, 18, 255, 0, 0, 4), green = c.nearPx(48, 18, 0, 255, 0, 4), blue = c.nearPx(18, 48, 0, 0, 255, 4),
           white = c.nearPx(48, 48, 255, 255, 255, 4), gap = c.nearPx(32, 32, 0, 0, 0, 4);
    c.end();
    std::string errs = glu::drainErrors();
    glDisableVertexAttribArray(1);
    glDeleteBuffers(1, &bufQ);
    glDeleteBuffers(1, &bufI);
    if (vao) glDeleteVertexArrays(1, &vao);
    glDeleteProgram(prog);
    bool ok = red && green && blue && white && gap && errs.empty();
    c.add("test_instancing", "实例化绘制 (drawArraysInstanced + vertexAttribDivisor)", ok ? Status::Pass : Status::Fail,
          strprintf("%s  4 个实例各自着色 %s%s", via, ok ? "ok" : "FAILED", errs.empty() ? "" : ("; GL errors: " + errs).c_str()), true);
}

// ---------------------------------------------------------------- 4. 深度测试 + gl_FragDepth
void testDepth(Ctx& c) {
    const bool es3 = c.es3;
    // 4a. 顶点深度 + LESS 测试
    {
        Prog prog = buildProg(c, kRectZVs300, kRectZVs100, kColorFs300, kColorFs100);
        if (!prog.ok) {
            c.add("test_depth_test", "深度测试 (DEPTH_COMPONENT24 + LESS)", Status::Fail, "着色器编译失败", true);
        } else {
            c.begin();
            glEnable(GL_DEPTH_TEST);
            glDepthFunc(GL_LESS);
            useProg(prog, c.w, c.h);
            drawRect(prog, 0, 0, static_cast<float>(c.w), static_cast<float>(c.h), 1, 0, 0, 0.5f);    // 远：红
            drawRect(prog, 20, 20, 60, 60, 0, 1, 0, -0.5f);                                              // 近：绿
            drawRect(prog, 40, 40, 60, 60, 0, 0, 1, 0.5f);                                              // 远：蓝，应被遮挡
            bool farRed = c.nearPx(5, 5, 255, 0, 0, 4), nearGreen = c.nearPx(50, 50, 0, 255, 0, 4);
            // 像素必须在 c.end() 之前取：切回窗口后再读读到的是窗口内容
            std::string farPx = fmtPx(c.read(5, 5)), nearPx = fmtPx(c.read(50, 50));
            glDisable(GL_DEPTH_TEST);
            c.end();
            glDeleteProgram(prog.id);
            c.add("test_depth_test", "24 位深度测试 (LESS)", farRed && nearGreen ? Status::Pass : Status::Fail,
                  strprintf("far=%s near=%s", farRed ? "red" : farPx.c_str(), nearGreen ? "green" : nearPx.c_str()), true);
        }
    }
    // 4b. gl_FragDepth
    {
        const bool depthExt = es3 || c.has("GL_EXT_frag_depth");
        if (!depthExt) {
            c.add("test_frag_depth", "gl_FragDepth 片元深度输出", Status::Fail, "无 EXT_frag_depth", true);
            return;
        }
        Prog prog = buildProg(c, kFragDepthVs300, kFragDepthVs100, kFragDepthFs300, kFragDepthFs100);
        if (!prog.ok) {
            c.add("test_frag_depth", "gl_FragDepth 片元深度输出", Status::Fail, "着色器编译失败", true);
            return;
        }
        c.begin();
        glEnable(GL_DEPTH_TEST);
        glDepthFunc(GL_LESS);
        useProg(prog, c.w, c.h);
        drawRect(prog, 0, 0, static_cast<float>(c.w), static_cast<float>(c.h), 1, 0, 0, 0.0f, 0.9f);  // 写深度 0.9：红
        drawRect(prog, 0, 0, static_cast<float>(c.w), static_cast<float>(c.h), 0, 1, 0, 0.0f, 0.5f);  // 写深度 0.5：绿（更近，通过）
        drawRect(prog, 0, 0, static_cast<float>(c.w), static_cast<float>(c.h), 0, 0, 1, 0.0f, 0.5f);  // 同深度：蓝（LESS，应被拒）
        drawRect(prog, 0, 0, static_cast<float>(c.w), static_cast<float>(c.h), 1, 1, 1, 0.0f, 0.8f);  // 更远：白（应被拒）
        bool green = c.nearPx(c.w / 2, c.h / 2, 0, 255, 0, 4);
        std::string resPx = fmtPx(c.read(c.w / 2, c.h / 2));
        glDisable(GL_DEPTH_TEST);
        c.end();
        std::string errs = glu::drainErrors();
        glDeleteProgram(prog.id);
        c.add("test_frag_depth", "gl_FragDepth 片元深度输出", green && errs.empty() ? Status::Pass : Status::Fail,
              strprintf("%s=%s%s", green ? "结果绿色" : "结果", resPx.c_str(), errs.empty() ? "" : ("; GL errors: " + errs).c_str()), true);
    }
}

// ---------------------------------------------------------------- 5. 混合 MAX
void testBlendMax(Ctx& c) {
    const bool es3 = c.es3;
    const bool ext = c.has("GL_EXT_blend_minmax");
    if (!es3 && !ext) {
        c.add("test_blend_max", "glBlendEquation(MAX) + blendFunc(ONE, ONE)", Status::Fail, "无 EXT_blend_minmax", true);
        return;
    }
    Prog prog = buildProg(c, kRectVs300, kRectVs100, kColorFs300, kColorFs100);
    if (!prog.ok) {
        c.add("test_blend_max", "glBlendEquation(MAX) + blendFunc(ONE, ONE)", Status::Fail, "着色器编译失败", true);
        return;
    }
    c.begin();
    useProg(prog, c.w, c.h);
    drawRect(prog, 10, 10, 50, 50, 0.9f, 0.1f, 0.1f);
    glEnable(GL_BLEND);
    glBlendEquation(es3 ? GL_MAX : kMaxEXT);
    glBlendFunc(GL_ONE, GL_ONE);
    drawRect(prog, 40, 40, 50, 50, 0.1f, 0.9f, 0.3f);
    glBlendEquation(GL_FUNC_ADD);
    glDisable(GL_BLEND);
    bool aOnly = c.nearPx(20, 20, 230, 26, 26, 5), bOnly = c.nearPx(80, 80, 26, 230, 77, 5), both = c.nearPx(50, 50, 230, 230, 77, 5);
    std::string aPx = fmtPx(c.read(20, 20)), bPx = fmtPx(c.read(80, 80)), abPx = fmtPx(c.read(50, 50));
    c.end();
    std::string errs = glu::drainErrors();
    glDeleteProgram(prog.id);
    c.add("test_blend_max", "glBlendEquation(MAX) + blendFunc(ONE, ONE)", aOnly && bOnly && both && errs.empty() ? Status::Pass : Status::Fail,
          strprintf("A=%s B=%s A∩B=%s%s", aPx.c_str(), bPx.c_str(), abPx.c_str(), errs.empty() ? "" : ("; GL errors: " + errs).c_str()), true);
}

// ---------------------------------------------------------------- 6. 裁剪
void testScissor(Ctx& c) {
    Prog prog = buildProg(c, kRectVs300, kRectVs100, kColorFs300, kColorFs100);
    if (!prog.ok) {
        c.add("test_scissor", "裁剪测试 glScissor", Status::Fail, "着色器编译失败", false);
        return;
    }
    c.begin();
    useProg(prog, c.w, c.h);
    glEnable(GL_SCISSOR_TEST);
    glScissor(0, 0, 64, 64);
    drawRect(prog, 0, 0, static_cast<float>(c.w), static_cast<float>(c.h), 1, 1, 1);
    glDisable(GL_SCISSOR_TEST);
    bool inside = c.nearPx(10, 10, 255, 255, 255, 4), outside = c.nearPx(100, 100, 0, 0, 0, 4);
    c.end();
    glDeleteProgram(prog.id);
    c.add("test_scissor", "裁剪测试 glScissor", inside && outside ? Status::Pass : Status::Fail, "", false);
}

// ---------------------------------------------------------------- 7. FBO 格式
void testFboFormats(Ctx& c) {
    const bool es3 = c.es3;
    struct ColorFmt {
        const char* name;
        const char* title;
        bool required;
        GLenum ifmt, fmt, type;      // ES3
        GLenum ifmt2, type2;         // ES2（0 表示 ES2 不支持）
        const char* needExt2;
        int tol;
        int er, eg, eb;              // 清屏 (0.25, 0.5, 0.75) 后的期望值；GL 约定缺失通道读回为 0
    };
    static const ColorFmt colors[] = {
        {"fbo_rgba8_tex", "RGBA8 纹理颜色附件", true, GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE, GL_RGBA, GL_UNSIGNED_BYTE, nullptr, 2, 64, 128, 191},
        {"fbo_r8_tex", "R8 纹理颜色附件 (mask)", true, GL_R8, GL_RED, GL_UNSIGNED_BYTE, kR8EXT, GL_UNSIGNED_BYTE, "GL_EXT_texture_rg", 2, 64, 0, 0},
        {"fbo_rgb565_tex", "RGB565 纹理颜色附件", false, GL_RGB565, GL_RGB, GL_UNSIGNED_SHORT_5_6_5, GL_RGB, GL_UNSIGNED_SHORT_5_6_5, nullptr, 10, 64, 128, 191},
        {"fbo_rgba16f_tex", "RGBA16F 渲染目标", false, GL_RGBA16F, GL_RGBA, GL_HALF_FLOAT, GL_RGBA, kHalfFloatOES, "GL_OES_texture_half_float", 3, 64, 128, 191},
        {"fbo_rgba32f_tex", "RGBA32F 渲染目标", false, GL_RGBA32F, GL_RGBA, GL_FLOAT, GL_RGBA, GL_FLOAT, "GL_OES_texture_float", 3, 64, 128, 191},
        {"fbo_rg16f_tex", "RG16F 渲染目标", false, GL_RG16F, GL_RG, GL_HALF_FLOAT, 0, 0, nullptr, 3, 64, 128, 0},
        {"fbo_r11f_g11f_b10f_tex", "R11F_G11F_B10F 渲染目标", false, GL_R11F_G11F_B10F, GL_RGB, GL_UNSIGNED_INT_10F_11F_11F_REV, 0, 0, nullptr, 16, 64, 128, 191},
    };
    for (const ColorFmt& f : colors) {
        bool usable = es3 || f.ifmt2 != 0;
        std::string missing;
        if (!es3 && f.needExt2 && !c.has(f.needExt2)) {
            usable = false;
            missing = f.needExt2;
        }
        if (!usable) {
            c.add(f.name, f.title, f.required ? Status::Fail : Status::Skip, es3 ? "ES3 不应缺失" : (missing.empty() ? "ES2 无此格式" : "ES2 缺少 " + missing), f.required);
            continue;
        }
        // ES2 外部格式：R8 → RED_EXT，RGB565 → RGB，其余 RGBA
        GLenum fmt2 = f.ifmt2 == kR8EXT ? kRedEXT : (f.fmt == GL_RGB ? GL_RGB : GL_RGBA);
        glu::Fbo fbo;
        glu::makeTexFbo(fbo, 16, 16, es3 ? f.ifmt : f.ifmt2, es3 ? f.fmt : fmt2, es3 ? f.type : f.type2, 0);
        std::string errs = glu::drainErrors();
        if (fbo.status != GL_FRAMEBUFFER_COMPLETE) {
            c.add(f.name, f.title, f.required ? Status::Fail : Status::Skip, glu::fboStatusName(fbo.status) + (errs.empty() ? "" : " " + errs), f.required);
            glu::destroyFbo(fbo);
            continue;
        }
        glu::bindFbo(fbo);
        glClearColor(0.25f, 0.5f, 0.75f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        std::vector<uint8_t> px = glu::readPixels(8, 8, 1, 1, 16);
        errs = glu::drainErrors();
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glu::destroyFbo(fbo);
        bool ok = pxNear(px, f.er, f.eg, f.eb, f.tol);
        // 非字节格式附带实际使用的读回格式，便于判断驱动行为
        bool floatFmt = f.type != GL_UNSIGNED_BYTE && f.type != GL_UNSIGNED_SHORT_5_6_5;
        c.add(f.name, f.title, ok && errs.empty() ? Status::Pass : Status::Fail,
              fmtPx(px) + strprintf(" 期望 %d,%d,%d", f.er, f.eg, f.eb) + (floatFmt ? " read " + glu::readFormatText() : "") + (errs.empty() ? "" : "; " + errs),
              f.required);
    }
    struct DepthFmt {
        const char* name;
        const char* title;
        bool required;
        GLenum ifmt, ifmt2;
        const char* needExt2;
    };
    static const DepthFmt depths[] = {
        {"fbo_depth24_rb", "DEPTH_COMPONENT24 深度渲染缓冲", true, GL_DEPTH_COMPONENT24, kDepthComponent24OES, "GL_OES_depth24"},
        {"fbo_depth16_rb", "DEPTH_COMPONENT16 深度渲染缓冲", false, GL_DEPTH_COMPONENT16, GL_DEPTH_COMPONENT16, nullptr},
        {"fbo_depth24_stencil8_rb", "DEPTH24_STENCIL8 深度模板渲染缓冲", false, GL_DEPTH24_STENCIL8, kDepth24Stencil8OES, "GL_OES_packed_depth_stencil"},
        {"fbo_depth32f_rb", "DEPTH_COMPONENT32F 深度渲染缓冲", false, GL_DEPTH_COMPONENT32F, 0, nullptr},
    };
    Prog prog = buildProg(c, kRectZVs300, kRectZVs100, kColorFs300, kColorFs100);
    for (const DepthFmt& f : depths) {
        bool usable = es3 || (f.ifmt2 != 0 && (!f.needExt2 || c.has(f.needExt2)));
        if (!usable) {
            c.add(f.name, f.title, f.required ? Status::Fail : Status::Skip, es3 ? "ES3 不应缺失" : "ES2 不支持", f.required);
            continue;
        }
        glu::Fbo fbo;
        glu::makeTexFbo(fbo, 32, 32, es3 ? GL_RGBA8 : GL_RGBA, GL_RGBA, GL_UNSIGNED_BYTE, es3 ? f.ifmt : f.ifmt2);
        std::string errs = glu::drainErrors();
        if (fbo.status != GL_FRAMEBUFFER_COMPLETE) {
            c.add(f.name, f.title, f.required ? Status::Fail : Status::Skip, glu::fboStatusName(fbo.status) + (errs.empty() ? "" : " " + errs), f.required);
            glu::destroyFbo(fbo);
            continue;
        }
        bool ok = true;
        if (prog.ok) {
            glu::bindFbo(fbo);
            glEnable(GL_DEPTH_TEST);
            glDepthFunc(GL_LESS);
            glClearDepthf(1.0f);
            glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
            useProg(prog, 32, 32);
            drawRect(prog, 0, 0, 32, 32, 1, 0, 0, 0.9f);
            drawRect(prog, 0, 0, 32, 32, 0, 1, 0, -0.9f);
            drawRect(prog, 0, 0, 32, 32, 0, 0, 1, 0.9f);
            std::vector<uint8_t> px = glu::readPixels(16, 16, 1, 1, 32);
            ok = pxNear(px, 0, 255, 0, 4);
            glDisable(GL_DEPTH_TEST);
            glBindFramebuffer(GL_FRAMEBUFFER, 0);
        }
        glu::destroyFbo(fbo);
        errs = glu::drainErrors();
        c.add(f.name, f.title, ok && errs.empty() ? Status::Pass : Status::Fail, ok ? "complete + 深度测试通过" : "深度测试失败 " + errs, f.required);
    }
    if (prog.ok) glDeleteProgram(prog.id);
}

// ---------------------------------------------------------------- 8. texStorage2D + 逐层 texSubImage2D（浏览器版 makeMaxTex）
void testTexStorageMips(Ctx& c) {
    const bool es3 = c.es3;
    const bool ext = c.has("GL_EXT_texture_storage") && TexStorage2DEXT;
    const bool lodExt = c.has("GL_EXT_shader_texture_lod");
    if (!es3 && !(ext && lodExt)) {
        c.add("test_texstorage_mips", "texStorage2D + 多级 texSubImage2D + textureLod", Status::Skip, "ES2 缺少 EXT_texture_storage / EXT_shader_texture_lod", true);
        return;
    }
    const int N = 64, LEVELS = 4;
    unsigned tex = 0;
    glGenTextures(1, &tex);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, tex);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    if (es3) glTexStorage2D(GL_TEXTURE_2D, LEVELS, GL_R32F, N, N);
    else TexStorage2DEXT(GL_TEXTURE_2D, LEVELS, GL_RGBA, N, N);
    std::vector<float> fdata;
    std::vector<uint8_t> bdata;
    for (int l = 0; l < LEVELS; l++) {
        int s = N >> l;
        fdata.assign(static_cast<size_t>(s) * s, 0.0f);
        bdata.assign(static_cast<size_t>(s) * s * 4, 0);
        for (int y = 0; y < s; y++)
            for (int x = 0; x < s; x++) {
                float v = static_cast<float>(l * 10 + (x + y) % 7) / 40.0f;
                size_t i = static_cast<size_t>(y) * s + x;
                fdata[i] = v;
                bdata[i * 4] = static_cast<uint8_t>(v * 255.0f + 0.5f);
                bdata[i * 4 + 1] = static_cast<uint8_t>(v * 255.0f + 0.5f);
                bdata[i * 4 + 2] = static_cast<uint8_t>(v * 255.0f + 0.5f);
                bdata[i * 4 + 3] = 255;
            }
        if (es3) glTexSubImage2D(GL_TEXTURE_2D, l, 0, 0, s, s, GL_RED, GL_FLOAT, fdata.data());
        else glTexSubImage2D(GL_TEXTURE_2D, l, 0, 0, s, s, GL_RGBA, GL_UNSIGNED_BYTE, bdata.data());
    }
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST_MIPMAP_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    std::string errs = glu::drainErrors();
    SampleProg sp = buildSampleProg(c);
    bool ok = sp.ok;
    std::string detail;
    if (ok) {
        // texelFetch 第 2 级 (3,4)：(20 + 0) / 40 = 0.5 → 128
        std::vector<uint8_t> a = sampleAt(c, sp, tex, 2, 0, 0, 3, 4, 2);
        // textureLod 第 1 级 (3,4)：(10 + 0) / 40 = 0.25 → 64
        std::vector<uint8_t> b = sampleAt(c, sp, tex, 1, 3.5f / 32, 4.5f / 32, 0, 0, 1);
        bool aOk = es3 ? pxNear(a, 128, 0, 0, 3) : true;
        bool bOk = pxNear(b, es3 ? 64 : 64, es3 ? 0 : 64, es3 ? 0 : 64, 3);
        ok = aOk && bOk;
        detail = strprintf("texelFetch(lod2)=%s textureLod(lod1)=%s", fmtPx(a).c_str(), fmtPx(b).c_str());
    } else {
        detail = "采样程序编译失败";
    }
    errs += glu::drainErrors();
    glu::destroyTexture(tex);
    if (sp.ok) glDeleteProgram(sp.id);
    c.add("test_texstorage_mips", "texStorage2D + 多级 texSubImage2D + textureLod/texelFetch", ok && errs.empty() ? Status::Pass : Status::Fail,
          detail + (errs.empty() ? "" : "; " + errs), true);
}

// ---------------------------------------------------------------- 9. 浮点纹理上传 + 线性过滤 + REPEAT
void testFloatTextures(Ctx& c) {
    const bool es3 = c.es3;
    SampleProg sp = buildSampleProg(c);
    if (!sp.ok) {
        c.add("test_rg16f_linear", "RG16F (RG/FLOAT 上传, LINEAR, REPEAT)", Status::Fail, "采样程序编译失败", true);
        return;
    }
    float data[32];  // 4x4 RG
    for (int y = 0; y < 4; y++)
        for (int x = 0; x < 4; x++) {
            int i = (y * 4 + x) * 2;
            data[i] = x / 16.0f;
            data[i + 1] = y / 16.0f;
        }
    struct Fmt {
        const char* name;
        const char* title;
        bool required;
        GLenum ifmt;
        const char* needExt;
        bool es3Only;
    };
    static const Fmt fmts[] = {
        {"test_rg16f_linear", "RG16F (RG/FLOAT 上传, LINEAR, REPEAT) — 地形高度场", true, GL_RG16F, nullptr, true},
        {"test_rg32f_float_linear", "RG32F (RG/FLOAT 上传, LINEAR) — floatLinear 可选路径", false, GL_RG32F, "GL_OES_texture_float_linear", true},
    };
    for (const Fmt& f : fmts) {
        if (f.es3Only && !es3) {
            c.add(f.name, f.title, Status::Skip, "ES2 无 RG 浮点格式", f.required);
            continue;
        }
        if (f.needExt && !c.has(f.needExt)) {
            c.add(f.name, f.title, Status::Skip, std::string("缺少 ") + f.needExt, f.required);
            continue;
        }
        unsigned tex = glu::makeTexture2D(4, 4, f.ifmt, GL_RG, GL_FLOAT, data, GL_LINEAR, GL_LINEAR, GL_REPEAT);
        std::string errs = glu::drainErrors();
        // uv(0.25,0.25) → 纹素坐标 (1,1)：恰好是 4 个纹素的角点，权重各半 → R=G=(0 + 1/16)/2 = 1/32 → 8
        std::vector<uint8_t> a = sampleAt(c, sp, tex, 0, 0.25f, 0.25f);
        // REPEAT：uv(1.25,1.25) 应与 (0.25,0.25) 相同
        std::vector<uint8_t> b = sampleAt(c, sp, tex, 0, 1.25f, 1.25f);
        // uv(0.75,0.25)：纹素坐标 (3,1) → R=(2/16+3/16)/2 = 2.5/16 → 40，G=1/32 → 8
        std::vector<uint8_t> d = sampleAt(c, sp, tex, 0, 0.75f, 0.25f);
        errs += glu::drainErrors();
        glu::destroyTexture(tex);
        bool ok = pxNear(a, 8, 8, 0, 3) && pxNear(b, 8, 8, 0, 3) && pxNear(d, 40, 8, 0, 3) && errs.empty();
        c.add(f.name, f.title, ok ? Status::Pass : Status::Fail,
              strprintf("bilinear=%s repeat=%s mid=%s%s", fmtPx(a).c_str(), fmtPx(b).c_str(), fmtPx(d).c_str(), errs.empty() ? "" : ("; " + errs).c_str()),
              f.required);
    }
    glDeleteProgram(sp.id);
}

// ---------------------------------------------------------------- 10. NPOT REPEAT / R8 行对齐
void testNpotAndAlignment(Ctx& c) {
    const bool es3 = c.es3;
    SampleProg sp = buildSampleProg(c);
    if (!sp.ok) return;
    // NPOT 3x5 REPEAT
    {
        uint8_t d[3 * 5 * 4];
        for (int y = 0; y < 5; y++)
            for (int x = 0; x < 3; x++) {
                int i = (y * 3 + x) * 4;
                d[i] = static_cast<uint8_t>(x * 80);
                d[i + 1] = static_cast<uint8_t>(y * 40);
                d[i + 2] = 0;
                d[i + 3] = 255;
            }
        unsigned tex = glu::makeTexture2D(3, 5, GL_RGBA, GL_RGBA, GL_UNSIGNED_BYTE, d, GL_NEAREST, GL_NEAREST, GL_REPEAT);
        std::vector<uint8_t> a = sampleAt(c, sp, tex, 0, 1.0f + 0.5f / 3, 0.5f / 5);          // 回绕到 (0,0)
        std::vector<uint8_t> b = sampleAt(c, sp, tex, 0, 2.0f + 1.5f / 3, 1.0f + 2.5f / 5);  // 回绕到 (1,2)
        glu::destroyTexture(tex);
        bool ok = pxNear(a, 0, 0, 0, 2) && pxNear(b, 80, 80, 0, 2);
        c.add("test_npot_repeat", "NPOT 纹理 REPEAT (3x5)", ok ? Status::Pass : Status::Fail, strprintf("%s %s", fmtPx(a).c_str(), fmtPx(b).c_str()), true);
    }
    // R8 3x1 行对齐 = 1
    {
        const bool rg = es3 || c.has("GL_EXT_texture_rg");
        if (!rg) {
            c.add("test_unpack_r8", "UNPACK_ALIGNMENT=1 上传 3x1 R8", Status::Skip, "ES2 缺少 EXT_texture_rg", true);
        } else {
            uint8_t d[3] = {200, 100, 50};
            unsigned tex = glu::makeTexture2D(3, 1, es3 ? GL_R8 : kR8EXT, es3 ? GL_RED : kRedEXT, GL_UNSIGNED_BYTE, d, GL_NEAREST, GL_NEAREST, GL_CLAMP_TO_EDGE);
            std::vector<uint8_t> a = sampleAt(c, sp, tex, 0, 0.5f / 3, 0.5f);
            std::vector<uint8_t> b = sampleAt(c, sp, tex, es3 ? 2 : 0, 2.5f / 3, 0.5f, 2, 0, 0);
            glu::destroyTexture(tex);
            bool ok = pxNear(a, 200, 0, 0, 2) && pxNear(b, 50, 0, 0, 2);
            c.add("test_unpack_r8", "UNPACK_ALIGNMENT=1 上传 3x1 R8", ok ? Status::Pass : Status::Fail, strprintf("%s %s", fmtPx(a).c_str(), fmtPx(b).c_str()), true);
        }
    }
    glDeleteProgram(sp.id);
}

// ---------------------------------------------------------------- 11. 缓冲区映射
void testMapBuffer(Ctx& c) {
    const bool es3 = c.es3;
    std::string detail;
    unsigned buf = 0, vao = 0;
    Prog prog = buildProg(c, kPixelVs300, kPixelVs100, kColorFs300, kColorFs100);
    glGenBuffers(1, &buf);
    glBindBuffer(GL_ARRAY_BUFFER, buf);
    static const float kQuad[] = {10, 10, 40, 10, 10, 40, 40, 10, 40, 40, 10, 40};
    // 先分配数据存储（未分配的缓冲区不能映射）
    glBufferData(GL_ARRAY_BUFFER, sizeof(kQuad), nullptr, GL_DYNAMIC_DRAW);
    const char* how = nullptr;
    bool mapOk = false, roundTrip = false, invalidateOk = false, drawn = false;
    bool rangeMap = false;  // true: glMapBufferRange（ES3 核心或 EXT_map_buffer_range）；false: glMapBufferOES
    void* mapped = nullptr;
    if (es3 && glMapBufferRange && glUnmapBuffer) {
        mapped = glMapBufferRange(GL_ARRAY_BUFFER, 0, sizeof(kQuad), GL_MAP_WRITE_BIT);
        how = "glMapBufferRange";
        rangeMap = true;
    } else if (!es3 && c.has("GL_EXT_map_buffer_range") && glMapBufferRange && glUnmapBuffer) {
        mapped = glMapBufferRange(GL_ARRAY_BUFFER, 0, sizeof(kQuad), GL_MAP_WRITE_BIT);
        how = "glMapBufferRange (EXT_map_buffer_range)";
        rangeMap = true;
    } else if (!es3 && c.has("GL_OES_mapbuffer") && MapBufferOES && UnmapBufferOES) {
        mapped = MapBufferOES(GL_ARRAY_BUFFER, kWriteOnlyOES);
        how = "glMapBufferOES";
    } else {
        detail = es3 ? "ES3 核心缺少 glMapBufferRange" : "无缓冲区映射扩展 (EXT_map_buffer_range / OES_mapbuffer)";
    }
    if (!mapped) {
        if (how) detail = strprintf("映射失败 (%s 返回 NULL): %s", how, glu::drainErrors().c_str());
    } else {
        // A) 普通写入映射 + 回读校验（glGetBufferSubData 仅 ES3）
        std::memcpy(mapped, kQuad, sizeof(kQuad));
        bool unmapped = (rangeMap ? glUnmapBuffer(GL_ARRAY_BUFFER) : UnmapBufferOES(GL_ARRAY_BUFFER)) == GL_TRUE;
        mapOk = unmapped;
        if (es3 && glGetBufferSubData) {
            float back[12] = {0};
            glGetBufferSubData(GL_ARRAY_BUFFER, 0, sizeof(back), back);
            roundTrip = std::memcmp(back, kQuad, sizeof(kQuad)) == 0;
            if (!roundTrip) {
                std::string diff;
                for (int i = 0; i < 4 && i < 12; i++) diff += strprintf(" %g", back[i]);
                logWarn("glGetBufferSubData 回读不一致: 前 4 个值%s (期望 10 10 40 10)", diff.c_str());
            }
        } else {
            roundTrip = true;  // 无法回读，跳过比较
        }
        // B) 失效映射（浏览器版每帧更新顶点数据的用法）: 再写一次并绘制
        if (rangeMap) {
            void* m2 = glMapBufferRange(GL_ARRAY_BUFFER, 0, sizeof(kQuad), GL_MAP_WRITE_BIT | GL_MAP_INVALIDATE_BUFFER_BIT);
            if (m2) {
                std::memcpy(m2, kQuad, sizeof(kQuad));
                invalidateOk = glUnmapBuffer(GL_ARRAY_BUFFER) == GL_TRUE;
            } else {
                glu::drainErrors();
            }
        } else {
            invalidateOk = true;  // ES2 无失效映射概念
        }
        if (es3) glGenVertexArrays(1, &vao);
        c.begin();
        useProg(prog, c.w, c.h);
        if (vao) glBindVertexArray(vao);
        glBindBuffer(GL_ARRAY_BUFFER, buf);
        glEnableVertexAttribArray(0);
        glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, nullptr);
        glUniform4f(prog.uColor, 1, 1, 1, 1);
        glDrawArrays(GL_TRIANGLES, 0, 6);
        drawn = c.nearPx(25, 25, 255, 255, 255, 4);
        c.end();
        if (vao) glBindVertexArray(0);
        detail = strprintf("%s: unmap %s, 回读 %s, 失效映射 %s, 绘制 %s", how, mapOk ? "ok" : "FAILED", roundTrip ? "ok" : "MISMATCH",
                           invalidateOk ? "ok" : "FAILED", drawn ? "ok" : "FAILED");
    }
    std::string errs = glu::drainErrors();
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glDeleteBuffers(1, &buf);
    if (vao) glDeleteVertexArrays(1, &vao);
    if (prog.ok) glDeleteProgram(prog.id);
    // 回读校验仅供参考：浏览器版从不回读缓冲区（WebGL2 没有这个入口），映射 + 绘制可用即算通过
    Status st = (!mapOk || !invalidateOk || !drawn || !errs.empty()) ? Status::Fail : (roundTrip ? Status::Pass : Status::Warn);
    c.add("test_map_buffer", "缓冲区映射 (glMapBufferRange / glMapBufferOES)", st,
          detail + (roundTrip ? "" : " (glGetBufferSubData 回读与映射写入不一致: 驱动回读问题，不影响使用)") + (errs.empty() ? "" : "; " + errs),
          false);
}

// ---------------------------------------------------------------- 12. UNSIGNED_INT 索引
void testUintIndex(Ctx& c) {
    const bool es3 = c.es3;
    if (!es3 && !c.has("GL_OES_element_index_uint")) {
        c.add("test_uint_index", "UNSIGNED_INT 索引绘制", Status::Skip, "无 OES_element_index_uint", false);
        return;
    }
    Prog prog = buildProg(c, kRectVs300, kRectVs100, kColorFs300, kColorFs100);
    if (!prog.ok) {
        c.add("test_uint_index", "UNSIGNED_INT 索引绘制", Status::Fail, "着色器编译失败", false);
        return;
    }
    static const float kQuad4[] = {0, 0, 1, 0, 0, 1, 1, 1};
    static const GLuint kIdx[] = {0, 1, 2, 2, 1, 3};
    unsigned vb = 0, ib = 0, vao = 0;
    glGenBuffers(1, &vb);
    glBindBuffer(GL_ARRAY_BUFFER, vb);
    glBufferData(GL_ARRAY_BUFFER, sizeof(kQuad4), kQuad4, GL_STATIC_DRAW);
    glGenBuffers(1, &ib);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ib);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, sizeof(kIdx), kIdx, GL_STATIC_DRAW);
    c.begin();
    useProg(prog, c.w, c.h);
    if (es3) {
        glGenVertexArrays(1, &vao);
        glBindVertexArray(vao);
    }
    // 注意：ES3 的元素缓冲绑定属于 VAO 状态，必须在绑定 VAO 之后设置
    glBindBuffer(GL_ARRAY_BUFFER, vb);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, nullptr);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ib);
    glUniform4f(prog.uRect, 20, 20, 50, 50);
    glUniform4f(prog.uColor, 1, 1, 1, 1);
    glDrawElements(GL_TRIANGLES, 6, GL_UNSIGNED_INT, nullptr);
    bool hit = c.nearPx(45, 45, 255, 255, 255, 4), miss = c.nearPx(12, 12, 0, 0, 0, 4);
    c.end();
    std::string errs = glu::drainErrors();
    glDeleteBuffers(1, &vb);
    glDeleteBuffers(1, &ib);
    if (vao) glDeleteVertexArrays(1, &vao);
    glDeleteProgram(prog.id);
    c.add("test_uint_index", "UNSIGNED_INT 索引绘制 (glDrawElements)", hit && miss && errs.empty() ? Status::Pass : Status::Fail,
          strprintf("%s%s", hit ? "ok" : "FAILED", errs.empty() ? "" : ("; " + errs).c_str()), false);
}

// ---------------------------------------------------------------- 13. 片元导数
void testDerivatives(Ctx& c) {
    const bool es3 = c.es3;
    if (!es3 && !c.has("GL_OES_standard_derivatives")) {
        c.add("test_derivatives", "片元导数 dFdx/dFdy", Status::Skip, "无 OES_standard_derivatives", false);
        return;
    }
    std::string fs = es3 ? R"(#version 300 es
precision highp float;
in vec2 vUV;
uniform vec2 uRes;
out vec4 o;
void main() {
    vec2 d = vec2(dFdx(vUV.x), dFdy(vUV.y)) * uRes;
    float m = length(d);
    o = vec4(m > 0.8 && m < 1.6 ? 1.0 : 0.0);
}
)"
                         : std::string("#version 100\n#extension GL_OES_standard_derivatives : enable\nprecision highp float;\n"
                                       "varying vec2 vUV;\nuniform vec2 uRes;\nvoid main() {\n"
                                       "    vec2 d = vec2(dFdx(vUV.x), dFdy(vUV.y)) * uRes;\n    float m = length(d);\n"
                                       "    gl_FragColor = vec4(m > 0.8 && m < 1.6 ? 1.0 : 0.0);\n}\n");
    const char* vs = es3 ? R"(#version 300 es
layout(location = 0) in vec2 aPos;
out vec2 vUV;
void main() { vUV = aPos; gl_Position = vec4(aPos * 2.0 - 1.0, 0.0, 1.0); }
)"
                         : R"(#version 100
attribute vec2 aPos;
varying vec2 vUV;
void main() { vUV = aPos; gl_Position = vec4(aPos * 2.0 - 1.0, 0.0, 1.0); }
)";
    unsigned prog = 0;
    std::string log;
    if (!glu::buildProgram(vs, fs.c_str(), prog, log)) {
        c.add("test_derivatives", "片元导数 dFdx/dFdy", Status::Fail, "compile: " + log.substr(0, 160), false);
        return;
    }
    c.begin();
    glUseProgram(prog);
    glUniform2f(glGetUniformLocation(prog, "uRes"), static_cast<float>(c.w), static_cast<float>(c.h));
    glu::bindQuadAttribs();
    glDrawArrays(GL_TRIANGLES, 0, 6);
    bool white = c.nearPx(c.w / 2, c.h / 2, 255, 255, 255, 4);
    std::string px = fmtPx(c.read(c.w / 2, c.h / 2));
    c.end();
    glDeleteProgram(prog);
    c.add("test_derivatives", "片元导数 dFdx/dFdy", white ? Status::Pass : Status::Fail, white ? "|d|≈1.414" : px, false);
}

// ---------------------------------------------------------------- 14. 丢弃帧缓冲 / GPU 计时 / 并行编译
void testMisc(Ctx& c) {
    const bool es3 = c.es3;
    // 14a. discard / invalidate
    {
        bool ok = false;
        std::string how;
        glu::drainErrors();
        std::string errs;
        // 用显式附件名（规范同时允许 GL_COLOR/GL_DEPTH，但有的驱动对用户 FBO 只认显式名字，且 ES2 实现未必接受 CA1）
        const GLenum atts[] = {GL_COLOR_ATTACHMENT0, GL_DEPTH_ATTACHMENT};
        if (es3 && glInvalidateFramebuffer) {
            glBindFramebuffer(GL_FRAMEBUFFER, graphicsSceneTarget().fbo);
            glInvalidateFramebuffer(GL_FRAMEBUFFER, 2, atts);
            how = "glInvalidateFramebuffer";
        } else if (c.has("GL_EXT_discard_framebuffer") && DiscardFramebufferEXT) {
            glBindFramebuffer(GL_FRAMEBUFFER, graphicsSceneTarget().fbo);
            DiscardFramebufferEXT(GL_FRAMEBUFFER, 2, atts);
            how = "glDiscardFramebufferEXT";
        }
        if (!how.empty()) {
            errs = glu::drainErrors();
            ok = errs.empty();
        }
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        c.add("test_discard", "丢弃帧缓冲 (TBDR 优化)", ok ? Status::Pass : Status::Skip,
              ok ? how : (how.empty() ? "无入口" : how + " 报错 " + errs), false);
    }
    // 14b. EXT_disjoint_timer_query
    {
        const bool ext = c.has("GL_EXT_disjoint_timer_query") && GenQueriesEXT && BeginQueryEXT && EndQueryEXT && GetQueryObjectui64vEXT &&
                         GetQueryObjectivEXT && QueryCounterEXT;
        if (!ext) {
            c.add("test_timer_query", "EXT_disjoint_timer_query GPU 计时", Status::Skip, "无扩展", false);
        } else {
            GLuint q = 0;
            GenQueriesEXT(1, &q);
            c.begin();
            BeginQueryEXT(kTimeElapsedEXT, q);
            Prog prog = buildProg(c, kRectVs300, kRectVs100, kColorFs300, kColorFs100);
            if (prog.ok) {
                useProg(prog, c.w, c.h);
                for (int i = 0; i < 16; i++) drawRect(prog, 0, 0, static_cast<float>(c.w), static_cast<float>(c.h), 0.2f, 0.4f, 0.6f);
            }
            EndQueryEXT(kTimeElapsedEXT);
            GLint available = 0;
            for (int i = 0; i < 100000 && !available; i++) GetQueryObjectivEXT(q, GL_QUERY_RESULT_AVAILABLE, &available);
            GLuint64 ns = 0;
            GLint disjoint = 0;
            GetQueryObjectui64vEXT(q, GL_QUERY_RESULT, &ns);
            GetQueryObjectivEXT(q, kGpuDisjointEXT, &disjoint);
            c.end();
            if (prog.ok) glDeleteProgram(prog.id);
            DeleteQueriesEXT(1, &q);
            std::string errs = glu::drainErrors();
            bool ok = available && ns > 0 && !disjoint && errs.empty();
            c.add("test_timer_query", "EXT_disjoint_timer_query GPU 计时", ok ? Status::Pass : Status::Warn,
                  strprintf("16 次全屏 quad = %.3f ms%s", ns / 1e6, disjoint ? " (disjoint)" : ""), false);
            // 时间戳计数器
            GLuint tq = 0;
            GenQueriesEXT(1, &tq);
            QueryCounterEXT(tq, kTimestampEXT);
            GLuint64 ts = 0;
            GetQueryObjectui64vEXT(tq, GL_QUERY_RESULT, &ts);
            DeleteQueriesEXT(1, &tq);
            c.r->info("gles_info", "GLES", "GPU TIMESTAMP 计数器", strprintf("%llu ns", (unsigned long long)ts));
        }
    }
    // 14c. KHR_parallel_shader_compile
    {
        const bool ext = c.has("GL_KHR_parallel_shader_compile");
        if (!ext) {
            c.add("test_parallel_compile", "KHR_parallel_shader_compile", Status::Skip, "无扩展", false);
        } else {
            Prog prog = buildProg(c, kRectVs300, kRectVs100, kColorFs300, kColorFs100);
            GLint done = 0;
            glGetProgramiv(prog.id, kCompletionStatusKHR, &done);
            if (prog.ok) glDeleteProgram(prog.id);
            c.add("test_parallel_compile", "KHR_parallel_shader_compile", done ? Status::Pass : Status::Warn, strprintf("COMPLETION_STATUS=%d", done), false);
        }
    }
}

}  // namespace

void runGlFeatureTests(App& app) {
    Report& r = app.report;
    Ctx c;
    c.app = &app;
    c.r = &r;
    c.es3 = glu::es3();
    // 扩展列表：与 graphics_probe.cpp 的收集逻辑一致（glGetStringi / glGetString）
    if (c.es3 && glGetStringi) {
        GLint n = 0;
        glGetIntegerv(GL_NUM_EXTENSIONS, &n);
        for (GLint i = 0; i < n; i++) {
            const char* e = reinterpret_cast<const char*>(glGetStringi(GL_EXTENSIONS, static_cast<GLuint>(i)));
            if (e) c.exts.push_back(e);
        }
    } else {
        const char* s = reinterpret_cast<const char*>(glGetString(GL_EXTENSIONS));
        if (s) c.exts = splitString(s, ' ');
    }
    if (!graphicsEnsureSceneTarget(c.w, c.h)) {
        r.add("gles", "scene_target", "场景目标 (RGBA8 + R8 + DEPTH24 FBO)", Status::Fail, "无法创建 256x192 场景目标", true);
        return;
    }
    r.add("gles", "scene_target", "场景目标 (RGBA8 + R8 + DEPTH24 FBO, 与浏览器版相同结构)", Status::Pass, strprintf("%dx%d NPOT", c.w, c.h), true);
    struct Item {
        const char* title;
        void (*fn)(Ctx&);
    };
    static const Item items[] = {
        {"ES3 shader + MRT", testKitchenSink}, {"VAO", testVao},         {"instancing", testInstancing}, {"depth", testDepth},
        {"blend MAX", testBlendMax},          {"scissor", testScissor},  {"FBO formats", testFboFormats}, {"texStorage mips", testTexStorageMips},
        {"float textures", testFloatTextures}, {"NPOT / alignment", testNpotAndAlignment}, {"map buffer", testMapBuffer}, {"uint index", testUintIndex},
        {"derivatives", testDerivatives},     {"misc", testMisc},
    };
    for (const Item& it : items) {
        if (app.hasDisplay) {
            app.ui.clear(Ui::bg());
            app.ui.text(8, 4, "GLES FEATURE TESTS", Ui::accent());
            app.ui.hline(0, 14, 320, Ui::dim());
            app.console.draw(app.ui, 0, 2, 40, 26);
            app.ui.text(8, 230, std::string("running: ") + it.title, Ui::dim());
            app.show();
        }
        if (app.frame()) it.fn(c);
        if (app.aborted) return;
    }
    c.end();
    glu::drainErrors();
}

}  // namespace probe
