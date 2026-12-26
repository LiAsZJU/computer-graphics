// DUSK PATROL — Phase 0 实机探针：公共基础（时间 / 文件 / 日志 / 报告模型 / 像素 UI）
#pragma once

#include <cstdint>
#include <deque>
#include <functional>
#include <string>
#include <sys/types.h>
#include <utility>
#include <vector>

namespace probe {

// 0.2.0：报告给门槛项加 ★ 标记并按"只有 PASS 才算通过"计数；各阶段执行情况与"测试不完整"判定；性能推荐按完整帧预算
// 0.2.1：日志每次运行从空文件开始；输入阶段只有向导生成了映射才算执行完；--script 的报告标明「开发机脚本化自检」
constexpr const char* kProbeVersion = "0.2.1";

// ---------------------------------------------------------------- 时间
double nowSeconds();            // 单调时钟，单位秒
std::string utcDateTime();      // 设备墙钟，UTC（设备时钟可能未校准）
std::string strprintf(const char* fmt, ...);

// ---------------------------------------------------------------- 文件 / sysfs
bool readFile(const std::string& path, std::string& out, size_t maxBytes = 256 * 1024);
std::string readFileTrimmed(const std::string& path);               // 不存在返回 ""
std::vector<std::string> listDir(const std::string& path);           // 排序后的条目名；目录不存在返回空
bool pathExists(const std::string& path);
bool isDirectory(const std::string& path);
bool isRegularFile(const std::string& path);
bool makeDirs(const std::string& path);                              // mkdir -p
bool dirIsWritable(const std::string& path);
std::string joinPath(const std::string& a, const std::string& b);
std::string parentDir(const std::string& path);
std::string exePath();
std::string realPath(const std::string& path);
std::string trim(const std::string& s);
std::vector<std::string> splitString(const std::string& s, char sep);
std::string humanBytes(uint64_t bytes);
std::string octal(mode_t mode);
// sysfs GPIO 根目录（默认 /sys/class/gpio）。DUSK_PROBE_GPIO_ROOT 只供本地自检：容器里改不了 /sys，
// 用它把 GPIO 节点指到一个普通目录来验证震动测试的写入顺序
std::string gpioSysfsRoot();
bool readFileLines(const std::string& path, std::vector<std::string>& lines);
bool writeFile(const std::string& path, const std::string& content);

// ---------------------------------------------------------------- 日志
class Log {
public:
    static Log& get();
    // append=false 覆盖旧日志：新的运行从空日志开始，日志才与报告对应；append=true 接着写（同一次运行内的重新执行）
    bool open(const std::string& path, bool append);
    void close();
    const std::string& path() const { return path_; }
    void line(const std::string& level, const std::string& msg);
    void block(const std::string& text);  // 多行原文，不加时间戳
private:
    FILE* file_ = nullptr;
    std::string path_;
};

void logInfo(const char* fmt, ...);
void logWarn(const char* fmt, ...);
void logError(const char* fmt, ...);
void logBlock(const std::string& text);

// 卡死看门狗：同步的驱动调用（大着色器编译、上下文重建）可能不返回，线程看门狗无法中断它。
// setHangAlarm 在 seconds 秒后向日志写一行并以退出码 3 结束进程（结果已由 App::checkpoint 落盘）；0 = 取消
void setHangAlarm(int seconds, const char* what);
void cancelHangAlarm();

// ---------------------------------------------------------------- 报告模型
enum class Status { Pass, Fail, Skip, Warn, Info };
const char* statusLabel(Status s);

struct Check {
    std::string group;    // platform / sdl / egl / gles / display / perf / input / audio / haptic / portmaster
    std::string name;     // 稳定的英文短标识
    std::string title;    // 显示名
    Status status = Status::Info;
    std::string detail;
    bool required = false;  // 浏览器版渲染管线的硬性依赖（移植门槛）
};

struct InfoSection {
    std::string key;
    std::string title;
    std::vector<std::pair<std::string, std::string>> rows;
};

class Report {
public:
    std::vector<InfoSection> sections;
    std::vector<Check> checks;
    std::vector<std::string> notes;  // 自由文本，按时间顺序

    void info(const std::string& sectionKey, const std::string& sectionTitle,
              const std::string& key, const std::string& value);
    void note(const std::string& text);
    Check& add(const std::string& group, const std::string& name, const std::string& title,
               Status s, const std::string& detail, bool required = false);
    const Check* find(const std::string& name) const;
    int count(Status s, const std::string& group = "") const;

    // 各阶段的执行情况（名称 -> 状态文本）。只有以"已执行"开头的才算完成：
    // 自动判定据此区分"没测"和"测了没过"，被 --skip 跳过或中途被中止的阶段不会让结论变成"可行"
    std::vector<std::pair<std::string, std::string>> stages;
    void stage(const std::string& name, const std::string& status);
    bool stageDone(const std::string& name) const;
};

// ---------------------------------------------------------------- 像素 UI
struct Color {
    uint8_t r, g, b;
};

class Ui {
public:
    static constexpr int kGlyphW = 8;
    static constexpr int kGlyphH = 8;

    explicit Ui(int w = 320, int h = 240);
    int width() const { return w_; }
    int height() const { return h_; }
    int cols() const { return w_ / kGlyphW; }
    int rows() const { return h_ / kGlyphH; }
    const uint8_t* pixels() const { return px_.data(); }  // RGBA8

    void clear(Color c);
    void clearTransparent();
    void fillRect(int x, int y, int w, int h, Color c, uint8_t a = 255);
    void frameRect(int x, int y, int w, int h, Color c);
    void hline(int x, int y, int w, Color c);
    void vline(int x, int y, int h, Color c);
    void putPixel(int x, int y, Color c, uint8_t a);
    void blitIndexed(int x, int y, int w, int h, const uint8_t* idx, const Color* palette);  // 测试图案用
    int text(int x, int y, const std::string& s, Color c);  // 返回结束位置的 x
    int textf(int x, int y, Color c, const char* fmt, ...);

    // 调色板（与 DUSK PATROL 的秋日黄昏气质一致）
    static Color fg();
    static Color dim();
    static Color ok();
    static Color fail();
    static Color warn();
    static Color skip();
    static Color accent();
    static Color bg();
    static Color panel();

private:
    int w_, h_;
    std::vector<uint8_t> px_;
};

// 滚动终端：每屏显示最后 N 行
class Console {
public:
    explicit Console(int maxLines = 400);
    void print(const std::string& text, Color c);
    void printf(Color c, const char* fmt, ...);
    void clear();
    void draw(Ui& ui, int x, int y, int cols, int rows) const;
    int lineCount() const { return static_cast<int>(lines_.size()); }

private:
    struct Line {
        std::string text;
        Color color;
    };
    std::deque<Line> lines_;
    int max_;
};

// ---------------------------------------------------------------- 探针流程上下文
// main.cpp 负责实现 pump / present / wait / frame；各探测模块只通过 App 交互。
struct App {
    Report report;
    Console console{600};
    Ui ui{320, 240};
    bool hasDisplay = false;    // 能否在屏幕上显示
    bool autoMode = false;      // --auto：不等用户按键
    bool aborted = false;
    std::string abortReason;
    std::string outDir;
    double tStart = 0;
    double watchdogSeconds = 900;
    double holdToAbortSeconds = 5.0;  // 长按任意原始按键超过该时长 => 用户中止
    bool holdAbortEnabled = true;     // 需要用户刻意长按的阶段（向导确认）临时关闭
    std::function<bool()> pump;        // 处理 SDL 事件；返回 false 表示请求退出
    std::function<void()> present;     // 合成 UI 并交换缓冲（无显示时为空操作）
    // 阶段通知（仅 --script 本地自检使用：脚本化虚拟手柄据此决定何时"按键"）
    std::function<void(const char* stage, int detail)> onStage;
    // 把到目前为止的结果写盘（main.cpp 设置）。耗时的驱动调用（着色器编译 / 上下文重建）之前调用，
    // 这样驱动一旦卡死并被 SIGALRM 看门狗结束，已有结果不丢
    std::function<void()> checkpoint;

    bool interactive() const { return hasDisplay && !autoMode; }
    // 处理一帧（pump + 看门狗 + 长按中止检测，不绘制）。返回 false 表示应当退出
    bool frame();
    // 把 ui 合成到屏幕（无显示时空操作）
    void show();
    // 循环 frame()+show()，直到 seconds 用尽；交互模式且 allowSkip 时任意按键提前结束。
    // 返回 false 表示应当退出（被中止）
    bool wait(double seconds, bool allowSkip = true, const std::function<void()>& onDraw = nullptr);
    // 等到所有原始按键抬起且轴回中（有超时）
    bool waitRelease(double timeoutSeconds = 4.0);
    void abort(const std::string& reason);
};

}  // namespace probe
