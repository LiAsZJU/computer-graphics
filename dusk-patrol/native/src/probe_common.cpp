// DUSK PATROL — Phase 0 实机探针：公共基础实现
#include "probe_common.hpp"

#include <sys/stat.h>

#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <ctime>

extern "C" {
#include <dirent.h>
#include <fcntl.h>
#include <limits.h>
#include <signal.h>
#include <unistd.h>
}

namespace probe {

// ================================================================ 时间
double nowSeconds() {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return static_cast<double>(ts.tv_sec) + static_cast<double>(ts.tv_nsec) * 1e-9;
}

std::string utcDateTime() {
    std::time_t t = std::time(nullptr);
    struct tm tmv;
    gmtime_r(&t, &tmv);
    char buf[64];
    strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M:%S UTC", &tmv);
    return buf;
}

std::string strprintf(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    va_list ap2;
    va_copy(ap2, ap);
    int n = vsnprintf(nullptr, 0, fmt, ap);
    va_end(ap);
    std::string s;
    if (n > 0) {
        s.resize(static_cast<size_t>(n));
        vsnprintf(&s[0], static_cast<size_t>(n) + 1, fmt, ap2);
    }
    va_end(ap2);
    return s;
}

// ================================================================ 文件 / sysfs
bool readFile(const std::string& path, std::string& out, size_t maxBytes) {
    int fd = open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) return false;
    out.clear();
    char buf[8192];
    while (out.size() < maxBytes) {
        size_t want = std::min(sizeof(buf), maxBytes - out.size());
        ssize_t n = read(fd, buf, want);
        if (n <= 0) break;
        out.append(buf, static_cast<size_t>(n));
        // sysfs 属性一次 read 即返回全部内容；普通文件继续读到 EOF
    }
    close(fd);
    return true;
}

std::string readFileTrimmed(const std::string& path) {
    std::string s;
    if (!readFile(path, s)) return "";
    return trim(s);
}

bool readFileLines(const std::string& path, std::vector<std::string>& lines) {
    std::string s;
    if (!readFile(path, s)) return false;
    lines.clear();
    size_t start = 0;
    while (start <= s.size()) {
        size_t end = s.find('\n', start);
        if (end == std::string::npos) {
            if (start < s.size()) lines.push_back(s.substr(start));
            break;
        }
        lines.push_back(s.substr(start, end - start));
        start = end + 1;
    }
    return true;
}

std::vector<std::string> listDir(const std::string& path) {
    std::vector<std::string> names;
    DIR* d = opendir(path.c_str());
    if (!d) return names;
    while (struct dirent* e = readdir(d)) {
        std::string n = e->d_name;
        if (n == "." || n == "..") continue;
        names.push_back(n);
    }
    closedir(d);
    std::sort(names.begin(), names.end());
    return names;
}

bool pathExists(const std::string& path) {
    struct stat st;
    return lstat(path.c_str(), &st) == 0;
}

bool isDirectory(const std::string& path) {
    struct stat st;
    return ::stat(path.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
}

bool isRegularFile(const std::string& path) {
    struct stat st;
    return ::stat(path.c_str(), &st) == 0 && S_ISREG(st.st_mode);
}

bool makeDirs(const std::string& path) {
    if (path.empty() || isDirectory(path)) return isDirectory(path);
    std::string cur;
    size_t start = 0;
    if (!path.empty() && path[0] == '/') cur = "/";
    while (start < path.size()) {
        size_t end = path.find('/', start);
        std::string part = (end == std::string::npos) ? path.substr(start) : path.substr(start, end - start);
        if (!part.empty()) {
            cur = joinPath(cur, part);
            if (!isDirectory(cur) && mkdir(cur.c_str(), 0755) != 0 && errno != EEXIST) return false;
        }
        if (end == std::string::npos) break;
        start = end + 1;
    }
    return isDirectory(path);
}

bool dirIsWritable(const std::string& path) {
    if (!isDirectory(path)) return false;
    std::string probeFile = joinPath(path, ".dusk-probe-write-test");
    int fd = open(probeFile.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd < 0) return false;
    ssize_t n = write(fd, "ok", 2);
    close(fd);
    unlink(probeFile.c_str());
    return n == 2;
}

std::string joinPath(const std::string& a, const std::string& b) {
    if (a.empty()) return b;
    if (b.empty()) return a;
    if (b[0] == '/') return b;
    if (a[a.size() - 1] == '/') return a + b;
    return a + "/" + b;
}

std::string parentDir(const std::string& path) {
    size_t p = path.rfind('/');
    if (p == std::string::npos) return ".";
    if (p == 0) return "/";
    return path.substr(0, p);
}

std::string exePath() {
    char buf[PATH_MAX];
    ssize_t n = readlink("/proc/self/exe", buf, sizeof(buf) - 1);
    if (n > 0) {
        buf[n] = '\0';
        return std::string(buf);
    }
    return "";
}

std::string realPath(const std::string& path) {
    char buf[PATH_MAX];
    if (realpath(path.c_str(), buf)) return std::string(buf);
    return path;
}

std::string trim(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && (s[a] == ' ' || s[a] == '\t' || s[a] == '\n' || s[a] == '\r')) a++;
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\n' || s[b - 1] == '\r')) b--;
    return s.substr(a, b - a);
}

std::vector<std::string> splitString(const std::string& s, char sep) {
    std::vector<std::string> out;
    size_t start = 0;
    while (true) {
        size_t end = s.find(sep, start);
        out.push_back(s.substr(start, end == std::string::npos ? std::string::npos : end - start));
        if (end == std::string::npos) break;
        start = end + 1;
    }
    return out;
}

std::string humanBytes(uint64_t bytes) {
    char buf[64];
    if (bytes >= (1ULL << 30)) snprintf(buf, sizeof(buf), "%.2f GiB", bytes / double(1ULL << 30));
    else if (bytes >= (1ULL << 20)) snprintf(buf, sizeof(buf), "%.1f MiB", bytes / double(1ULL << 20));
    else if (bytes >= (1ULL << 10)) snprintf(buf, sizeof(buf), "%.1f KiB", bytes / double(1ULL << 10));
    else snprintf(buf, sizeof(buf), "%llu B", (unsigned long long)bytes);
    return buf;
}

std::string octal(mode_t mode) {
    return strprintf("%04o", mode & 07777);
}

std::string gpioSysfsRoot() {
    const char* e = getenv("DUSK_PROBE_GPIO_ROOT");
    return e && *e ? e : "/sys/class/gpio";
}

bool writeFile(const std::string& path, const std::string& content) {
    FILE* f = fopen(path.c_str(), "wb");
    if (!f) return false;
    size_t n = fwrite(content.data(), 1, content.size(), f);
    fclose(f);
    return n == content.size();
}

// ================================================================ 日志
Log& Log::get() {
    static Log inst;
    return inst;
}

bool Log::open(const std::string& path, bool append) {
    close();
    file_ = fopen(path.c_str(), append ? "a" : "w");
    path_ = path;
    return file_ != nullptr;
}

void Log::close() {
    if (file_) fclose(file_);
    file_ = nullptr;
}

void Log::line(const std::string& level, const std::string& msg) {
    std::string line = strprintf("[%9.3f] %-5s %s", nowSeconds(), level.c_str(), msg.c_str());
    printf("%s\n", line.c_str());
    fflush(stdout);
    if (file_) {
        fprintf(file_, "%s\n", line.c_str());
        fflush(file_);
    }
}

void Log::block(const std::string& text) {
    printf("%s", text.c_str());
    if (!text.empty() && text[text.size() - 1] != '\n') printf("\n");
    fflush(stdout);
    if (file_) {
        fprintf(file_, "%s", text.c_str());
        if (!text.empty() && text[text.size() - 1] != '\n') fputc('\n', file_);
        fflush(file_);
    }
}

static void logV(const char* level, const char* fmt, va_list ap) {
    va_list ap2;
    va_copy(ap2, ap);
    int n = vsnprintf(nullptr, 0, fmt, ap);
    va_end(ap);
    std::string s;
    if (n > 0) {
        s.resize(static_cast<size_t>(n));
        vsnprintf(&s[0], static_cast<size_t>(n) + 1, fmt, ap2);
    }
    va_end(ap2);
    Log::get().line(level, s);
}

void logInfo(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    logV("INFO", fmt, ap);
    va_end(ap);
}

void logWarn(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    logV("WARN", fmt, ap);
    va_end(ap);
}

void logError(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    logV("ERROR", fmt, ap);
    va_end(ap);
}

void logBlock(const std::string& text) {
    Log::get().block(text);
}

// ================================================================ 卡死看门狗
namespace {
int g_alarmFd = -1;
size_t g_alarmLen = 0;
char g_alarmMsg[1024];
// 信号处理函数里只能用 async-signal-safe 的调用：write + _exit
void hangAlarmHandler(int) {
    if (g_alarmFd >= 0 && g_alarmLen > 0) {
        ssize_t ignored = write(g_alarmFd, g_alarmMsg, g_alarmLen);
        (void)ignored;
    }
    _exit(3);
}
}  // namespace

void setHangAlarm(int seconds, const char* what) {
    cancelHangAlarm();
    if (seconds <= 0) return;
    const std::string& path = Log::get().path();
    if (g_alarmFd < 0 && !path.empty()) g_alarmFd = open(path.c_str(), O_WRONLY | O_APPEND | O_CLOEXEC);
    std::string msg = strprintf("\n[WATCHDOG] %s did not return within %d s; aborting with exit code 3 "
                                "(results collected before this point are in the report checkpoint)\n",
                                what ? what : "driver call", seconds);
    g_alarmLen = msg.copy(g_alarmMsg, sizeof(g_alarmMsg) - 1);
    g_alarmMsg[g_alarmLen] = '\0';
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = hangAlarmHandler;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = 0;  // 不设 SA_RESTART：被打断的系统调用直接返回
    sigaction(SIGALRM, &sa, nullptr);
    alarm(static_cast<unsigned>(seconds));
}

void cancelHangAlarm() { alarm(0); }

// ================================================================ 报告模型
const char* statusLabel(Status s) {
    switch (s) {
        case Status::Pass: return "PASS";
        case Status::Fail: return "FAIL";
        case Status::Skip: return "SKIP";
        case Status::Warn: return "WARN";
        default: return "INFO";
    }
}

void Report::info(const std::string& sectionKey, const std::string& sectionTitle,
                  const std::string& key, const std::string& value) {
    InfoSection* sec = nullptr;
    for (auto& s : sections) {
        if (s.key == sectionKey) { sec = &s; break; }
    }
    if (!sec) {
        sections.push_back(InfoSection{sectionKey, sectionTitle, {}});
        sec = &sections.back();
    }
    sec->rows.push_back({key, value});
    logInfo("[%s] %s = %s", sectionKey.c_str(), key.c_str(), value.c_str());
}

void Report::note(const std::string& text) {
    notes.push_back(text);
    logInfo("%s", text.c_str());
}

Check& Report::add(const std::string& group, const std::string& name, const std::string& title,
                   Status s, const std::string& detail, bool required) {
    checks.push_back(Check{group, name, title, s, detail, required});
    Check& c = checks.back();
    logInfo("%-6s %-7s %s%s%s%s", statusLabel(s), name.c_str(), required ? "[浏览器版依赖] " : "",
            title.c_str(), detail.empty() ? "" : " -- ", detail.c_str());
    return c;
}

const Check* Report::find(const std::string& name) const {
    for (const auto& c : checks) {
        if (c.name == name) return &c;
    }
    return nullptr;
}

int Report::count(Status s, const std::string& group) const {
    int n = 0;
    for (const auto& c : checks) {
        if (c.status == s && (group.empty() || c.group == group)) n++;
    }
    return n;
}

void Report::stage(const std::string& name, const std::string& status) {
    for (auto& s : stages) {
        if (s.first == name) {
            s.second = status;
            logInfo("[stage] %s: %s", name.c_str(), status.c_str());
            return;
        }
    }
    stages.push_back({name, status});
    logInfo("[stage] %s: %s", name.c_str(), status.c_str());
}

bool Report::stageDone(const std::string& name) const {
    for (const auto& s : stages)
        if (s.first == name) return s.second.rfind("已执行", 0) == 0;
    return false;
}

// ================================================================ 像素 UI
Color Ui::fg() { return {236, 222, 199}; }
Color Ui::dim() { return {138, 126, 120}; }
Color Ui::ok() { return {146, 208, 120}; }
Color Ui::fail() { return {236, 98, 82}; }
Color Ui::warn() { return {240, 186, 92}; }
Color Ui::skip() { return {132, 150, 176}; }
Color Ui::accent() { return {244, 160, 84}; }
Color Ui::bg() { return {22, 20, 32}; }
Color Ui::panel() { return {16, 14, 26}; }

Ui::Ui(int w, int h) : w_(w), h_(h), px_(static_cast<size_t>(w) * h * 4, 0) {}

void Ui::clear(Color c) {
    for (size_t i = 0; i < px_.size(); i += 4) {
        px_[i] = c.r;
        px_[i + 1] = c.g;
        px_[i + 2] = c.b;
        px_[i + 3] = 255;
    }
}

void Ui::clearTransparent() {
    std::fill(px_.begin(), px_.end(), 0);
}

void Ui::putPixel(int x, int y, Color c, uint8_t a) {
    if (x < 0 || y < 0 || x >= w_ || y >= h_) return;
    uint8_t* p = &px_[(static_cast<size_t>(y) * w_ + x) * 4];
    if (a == 255 || p[3] == 0) {
        p[0] = c.r; p[1] = c.g; p[2] = c.b; p[3] = a;
    } else {
        unsigned sa = a, da = p[3];
        unsigned oa = sa + da * (255 - sa) / 255;
        if (oa == 0) { p[0] = p[1] = p[2] = p[3] = 0; return; }
        p[0] = static_cast<uint8_t>((c.r * sa + p[0] * da * (255 - sa) / 255) / oa);
        p[1] = static_cast<uint8_t>((c.g * sa + p[1] * da * (255 - sa) / 255) / oa);
        p[2] = static_cast<uint8_t>((c.b * sa + p[2] * da * (255 - sa) / 255) / oa);
        p[3] = static_cast<uint8_t>(oa);
    }
}

void Ui::fillRect(int x, int y, int w, int h, Color c, uint8_t a) {
    for (int yy = std::max(0, y); yy < std::min(h_, y + h); yy++)
        for (int xx = std::max(0, x); xx < std::min(w_, x + w); xx++) putPixel(xx, yy, c, a);
}

void Ui::frameRect(int x, int y, int w, int h, Color c) {
    hline(x, y, w, c);
    hline(x, y + h - 1, w, c);
    vline(x, y, h, c);
    vline(x + w - 1, y, h, c);
}

void Ui::hline(int x, int y, int w, Color c) {
    if (y < 0 || y >= h_) return;
    for (int xx = std::max(0, x); xx < std::min(w_, x + w); xx++) putPixel(xx, y, c, 255);
}

void Ui::vline(int x, int y, int h, Color c) {
    if (x < 0 || x >= w_) return;
    for (int yy = std::max(0, y); yy < std::min(h_, y + h); yy++) putPixel(x, yy, c, 255);
}

void Ui::blitIndexed(int x, int y, int w, int h, const uint8_t* idx, const Color* palette) {
    for (int yy = 0; yy < h; yy++) {
        int ty = y + yy;
        if (ty < 0 || ty >= h_) continue;
        for (int xx = 0; xx < w; xx++) {
            int tx = x + xx;
            if (tx < 0 || tx >= w_) continue;
            const Color& c = palette[idx[yy * w + xx]];
            uint8_t* p = &px_[(static_cast<size_t>(ty) * w_ + tx) * 4];
            p[0] = c.r; p[1] = c.g; p[2] = c.b; p[3] = 255;
        }
    }
}

int Ui::text(int x, int y, const std::string& s, Color c) {
    extern unsigned char font8x8Row(int codepoint, int row);  // 定义在 ui_font.cpp
    int cx = x;
    for (unsigned char ch : s) {
        if (ch >= 32 && ch < 127) {
            for (int r = 0; r < kGlyphH; r++) {
                unsigned char bits = font8x8Row(ch, r);
                for (int b = 0; b < kGlyphW; b++) {
                    if (bits & (1u << b)) putPixel(cx + b, y + r, c, 255);
                }
            }
        }
        cx += kGlyphW;
    }
    return cx;
}

int Ui::textf(int x, int y, Color c, const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    va_list ap2;
    va_copy(ap2, ap);
    int n = vsnprintf(nullptr, 0, fmt, ap);
    va_end(ap);
    std::string s;
    if (n > 0) {
        s.resize(static_cast<size_t>(n));
        vsnprintf(&s[0], static_cast<size_t>(n) + 1, fmt, ap2);
    }
    va_end(ap2);
    return text(x, y, s, c);
}

// ================================================================ 滚动终端
Console::Console(int maxLines) : max_(maxLines) {}

void Console::print(const std::string& text, Color c) {
    lines_.push_back(Line{text, c});
    while (static_cast<int>(lines_.size()) > max_) lines_.pop_front();
}

void Console::printf(Color c, const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    va_list ap2;
    va_copy(ap2, ap);
    int n = vsnprintf(nullptr, 0, fmt, ap);
    va_end(ap);
    std::string s;
    if (n > 0) {
        s.resize(static_cast<size_t>(n));
        vsnprintf(&s[0], static_cast<size_t>(n) + 1, fmt, ap2);
    }
    va_end(ap2);
    print(s, c);
}

void Console::clear() { lines_.clear(); }

void Console::draw(Ui& ui, int x, int y, int cols, int rows) const {
    int start = std::max(0, static_cast<int>(lines_.size()) - rows);
    int line = 0;
    for (int i = start; i < static_cast<int>(lines_.size()); i++, line++) {
        std::string t = lines_[i].text;
        if (static_cast<int>(t.size()) > cols) t = t.substr(0, cols);
        ui.text(x, y + line * Ui::kGlyphH, t, lines_[i].color);
    }
}

}  // namespace probe
