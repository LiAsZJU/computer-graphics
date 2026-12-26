// DUSK PATROL — Phase 0 实机探针：平台探测实现
#include "platform_probe.hpp"

#include <elf.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/resource.h>
#include <sys/statvfs.h>
#include <sys/utsname.h>

#include <linux/input.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <set>
#include <sstream>

extern "C" {
#include <dirent.h>
#include <fcntl.h>
#include <limits.h>
#include <unistd.h>
}

#if defined(__GLIBC__)
#include <gnu/libc-version.h>
#endif

extern char** environ;

namespace probe {
namespace {

const char* kSys = "system";
const char* kAbi = "abi";
const char* kCpu = "cpu";
const char* kMem = "memory";
const char* kDisplay = "display";
const char* kEnv = "env";
const char* kPm = "portmaster";
const char* kLibs = "libs";
const char* kInput = "input";
const char* kAlsa = "alsa";
const char* kPower = "power";

std::string lower(std::string s) {
    for (auto& c : s) c = static_cast<char>(tolower(static_cast<unsigned char>(c)));
    return s;
}

bool startsWith(const std::string& s, const std::string& p) { return s.rfind(p, 0) == 0; }
bool contains(const std::string& hay, const std::string& needle) { return hay.find(needle) != std::string::npos; }

std::string readLink(const std::string& path) {
    char buf[PATH_MAX];
    ssize_t n = readlink(path.c_str(), buf, sizeof(buf) - 1);
    if (n <= 0) return "";
    buf[n] = '\0';
    return std::string(buf);
}

std::string baseName(const std::string& p) {
    size_t s = p.rfind('/');
    return s == std::string::npos ? p : p.substr(s + 1);
}

std::string joinUnique(const std::vector<std::string>& v, size_t maxChars = 300) {
    std::string out;
    std::set<std::string> seen;
    for (const auto& s : v) {
        if (s.empty() || !seen.insert(s).second) continue;
        if (!out.empty()) out += " | ";
        out += s;
        if (out.size() > maxChars) { out += " ..."; break; }
    }
    return out;
}

std::string modeString(const std::string& path) {
    struct stat st;
    if (::stat(path.c_str(), &st) != 0) return "";
    return strprintf("%s uid=%u gid=%u", octal(st.st_mode).c_str(), (unsigned)st.st_uid, (unsigned)st.st_gid);
}

// 解析自身 ELF 头，取 PT_INTERP（解释器 / 动态加载器路径）
std::string elfInterp(const std::string& path, std::string* elfClass) {
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) return "";
    std::string interp;
    do {
        unsigned char ident[EI_NIDENT];
        if (fread(ident, 1, sizeof(ident), f) != sizeof(ident)) break;
        if (memcmp(ident, ELFMAG, SELFMAG) != 0) break;
        if (elfClass) *elfClass = (ident[EI_CLASS] == ELFCLASS64) ? "ELF64" : (ident[EI_CLASS] == ELFCLASS32) ? "ELF32" : "unknown";
        if (ident[EI_CLASS] == ELFCLASS64) {
            Elf64_Ehdr eh;
            memcpy(eh.e_ident, ident, EI_NIDENT);
            if (fread(reinterpret_cast<char*>(&eh) + EI_NIDENT, 1, sizeof(eh) - EI_NIDENT, f) != sizeof(eh) - EI_NIDENT) break;
            std::vector<unsigned char> ph(static_cast<size_t>(eh.e_phentsize) * eh.e_phnum);
            if (fseek(f, static_cast<long>(eh.e_phoff), SEEK_SET) != 0) break;
            if (!ph.empty() && fread(ph.data(), 1, ph.size(), f) != ph.size()) break;
            for (int i = 0; i < eh.e_phnum; i++) {
                Elf64_Phdr p;
                memcpy(&p, ph.data() + static_cast<size_t>(i) * eh.e_phentsize, sizeof(p));
                if (p.p_type != PT_INTERP) continue;
                std::string s(p.p_filesz, '\0');
                if (fseek(f, static_cast<long>(p.p_offset), SEEK_SET) == 0 &&
                    fread(&s[0], 1, s.size(), f) == s.size()) interp = s;
            }
        } else {
            Elf32_Ehdr eh;
            memcpy(eh.e_ident, ident, EI_NIDENT);
            if (fread(reinterpret_cast<char*>(&eh) + EI_NIDENT, 1, sizeof(eh) - EI_NIDENT, f) != sizeof(eh) - EI_NIDENT) break;
            std::vector<unsigned char> ph(static_cast<size_t>(eh.e_phentsize) * eh.e_phnum);
            if (fseek(f, static_cast<long>(eh.e_phoff), SEEK_SET) != 0) break;
            if (!ph.empty() && fread(ph.data(), 1, ph.size(), f) != ph.size()) break;
            for (int i = 0; i < eh.e_phnum; i++) {
                Elf32_Phdr p;
                memcpy(&p, ph.data() + static_cast<size_t>(i) * eh.e_phentsize, sizeof(p));
                if (p.p_type != PT_INTERP) continue;
                std::string s(p.p_filesz, '\0');
                if (fseek(f, static_cast<long>(p.p_offset), SEEK_SET) == 0 &&
                    fread(&s[0], 1, s.size(), f) == s.size()) interp = s;
            }
        }
    } while (false);
    fclose(f);
    return interp;
}

// ---------------------------------------------------------------- system / abi
void probeSystem(Report& r) {
    struct utsname u;
    if (uname(&u) == 0) {
        r.info(kSys, "系统与内核", "uname -a", strprintf("%s %s %s %s %s", u.sysname, u.nodename, u.release, u.version, u.machine));
        r.info(kSys, "系统与内核", "machine (uname -m)", u.machine);
        r.info(kSys, "系统与内核", "domainname", u.domainname);
    }
    r.info(kSys, "系统与内核", "/proc/version", readFileTrimmed("/proc/version"));
    r.info(kSys, "系统与内核", "设备墙钟 (UTC)", utcDateTime());
    std::vector<std::string> osr;
    if (readFileLines("/etc/os-release", osr)) {
        for (const auto& l : osr) {
            size_t eq = l.find('=');
            if (eq == std::string::npos) continue;
            std::string k = trim(l.substr(0, eq)), v = trim(l.substr(eq + 1));
            if (!v.empty() && v.front() == '"') v = v.substr(1, v.size() - 2);
            if (k == "PRETTY_NAME" || k == "NAME" || k == "ID" || k == "VERSION_ID" || k == "BUILD_ID" || k == "VERSION_CODENAME" ||
                k == "HOME_URL" || k == "variant" || k == "VARIANT")
                r.info(kSys, "系统与内核", "/etc/os-release " + k, v);
            else if (k == "VERSION" || (k.find_first_of("ABCDEFGHIJKLMNOPQRSTUVWXYZ") != std::string::npos && k.rfind("_URL") != k.size() - 4))
                r.info(kSys, "系统与内核", "/etc/os-release " + k, v.substr(0, 200));  // 未列出的字段（固件自定义，如 SPRUCE_PLATFORM）
        }
    } else {
        r.info(kSys, "系统与内核", "/etc/os-release", "(missing)");
    }
    // 设备树里的机型（arm 设备通常没有 DMI 信息）
    for (const char* f : {"model", "compatible"}) {
        std::string raw;
        if (!readFile(std::string("/proc/device-tree/") + f, raw, 512)) continue;
        for (auto& c : raw) c = c == '\0' ? ',' : c;  // compatible 列表以 NUL 分隔
        std::string v = trim(raw);
        if (!v.empty() && v.back() == ',') v.pop_back();
        if (!v.empty()) r.info(kSys, "系统与内核", std::string("/proc/device-tree/") + f, v.substr(0, 200));
    }
    // 固件把版本写在 SD 卡 / 系统目录的小文件里：按文件名找，不猜具体文件名
    int versions = 0;
    for (const char* d : {"/mnt/SDCARD/spruce", "/mnt/SDCARD/spruce/flip", "/mnt/SDCARD/.system", "/etc", "/mnt/SDCARD"}) {
        for (const auto& n : listDir(d)) {
            std::string ln = lower(n);
            if (!contains(ln, "version") && !contains(ln, "release")) continue;
            std::string p = joinPath(d, n);
            if (!isRegularFile(realPath(p))) continue;
            std::string raw;
            if (!readFile(p, raw, 4096)) continue;
            for (auto& c : raw) c = (c == '\0' || c == '\n' || c == '\r') ? ' ' : c;
            std::string v = trim(raw);
            if (v.empty() || v.size() > 300) continue;
            r.info(kSys, "系统与内核", "固件版本文件 " + p, v);
            if (++versions >= 6) break;
        }
        if (versions >= 6) break;
    }
    // 常见掌机固件标识文件
    static const char* markers[] = {"/.os_arch", "/storage/.config/.OS_ARCH", "/etc/os-version", "/etc/version",
                                    "/etc/trimui_version", "/etc/muos_version", "/etc/spruce", "/etc/arkos", "/etc/.batocera",
                                    "/etc/device", "/etc/hostname", "/etc/brand"};
    for (const char* m : markers) {
        std::string v = readFileTrimmed(m);
        if (!v.empty()) r.info(kSys, "系统与内核", std::string("固件标识 ") + m, v.substr(0, 200));
    }
    std::string hostname = readFileTrimmed("/proc/sys/kernel/hostname");
    if (!hostname.empty()) r.info(kSys, "系统与内核", "hostname", hostname);
    r.info(kSys, "系统与内核", "page size", strprintf("%ld", (long)sysconf(_SC_PAGESIZE)));

    // 相关内核模块
    std::vector<std::string> mods;
    std::vector<std::string> ml;
    if (readFileLines("/proc/modules", ml)) {
        for (const auto& l : ml) {
            std::string name = l.substr(0, l.find(' '));
            std::string ln = lower(name);
            static const char* keys[] = {"pvr", "mali", "drm", "disp", "gbm", "ump", "ion", "sunxi", "aw_", "lcd", "dsi",
                                         "joydev", "evdev", "gpio_keys", "goodix", "sensor", "accel", "gyro", "vibr",
                                         "pwm", "codec", "snd", "gpu"};
            for (const char* k : keys) {
                if (contains(ln, k)) { mods.push_back(l.substr(0, std::min<size_t>(l.size(), 60))); break; }
            }
        }
    }
    r.info(kSys, "系统与内核", "相关内核模块 (/proc/modules)", mods.empty() ? "(none matched or unreadable)" : strprintf("%zu 个", mods.size()));
    if (!mods.empty()) {
        std::string all;
        for (const auto& m : mods) all += "  " + m + "\n";
        r.note("内核模块（匹配 pvr/mali/drm/disp/sunxi/input/audio 关键字）:\n" + all);
    }

    struct rlimit rl;
    if (getrlimit(RLIMIT_NOFILE, &rl) == 0) r.info(kSys, "系统与内核", "RLIMIT_NOFILE", strprintf("%ld", (long)rl.rlim_cur));
    if (getrlimit(RLIMIT_STACK, &rl) == 0)
        r.info(kSys, "系统与内核", "RLIMIT_STACK", rl.rlim_cur == RLIM_INFINITY ? "unlimited" : humanBytes(rl.rlim_cur));
    if (getrlimit(RLIMIT_AS, &rl) == 0) r.info(kSys, "系统与内核", "RLIMIT_AS", rl.rlim_cur == RLIM_INFINITY ? "unlimited" : humanBytes(rl.rlim_cur));
}

void probeAbi(Report& r) {
    const int bits = static_cast<int>(sizeof(void*) * 8);
    // GCC 在 32 位 ARM 上只定义 __ARM_ARCH，Clang 定义 __ARM_ARCH__
#if defined(__arm__) && defined(__ARM_ARCH)
    const int kArmArch = __ARM_ARCH;
    const char* const kArmArchName = "arm (ARMv%d)";
#elif defined(__arm__) && defined(__ARM_ARCH__)
    const int kArmArch = __ARM_ARCH__;
    const char* const kArmArchName = "arm (ARMv%d)";
#endif
    std::string arch =
#if defined(__aarch64__)
        "aarch64";
#elif defined(__arm__)
        strprintf(kArmArchName, kArmArch);
#elif defined(__x86_64__) || defined(__amd64__)
        "x86_64";
#else
        "other";
#endif
    bool hardFloat = false;
#if defined(__ARM_PCS_VFP)
    hardFloat = true;
#endif
    std::string compiler =
#if defined(__GNUC__)
        strprintf("gcc %d.%d.%d (%s)", __GNUC__, __GNUC_MINOR__, __GNUC_PATCHLEVEL__, __VERSION__);
#else
        "unknown";
#endif
    std::string buildLibc =
#if defined(__GLIBC__)
        strprintf("glibc %d.%d", __GLIBC__, __GLIBC_MINOR__);
#else
        "unknown";
#endif
    std::string runtimeLibc =
#if defined(__GLIBC__)
        strprintf("glibc %s", gnu_get_libc_version());
#else
        "unknown";
#endif
    std::string exe = exePath();
    std::string elfClass;
    std::string interp = exe.empty() ? "" : elfInterp(exe, &elfClass);
    std::string loaderNote;
    static const char* loaders[] = {"/lib/ld-linux-aarch64.so.1", "/lib/ld-linux-armhf.so.3", "/lib/ld-linux.so.3",
                                    "/lib/ld-musl-aarch64.so.1", "/lib/ld-musl-arm.so.1", "/lib/ld-musl-armhf.so.1"};
    for (const char* l : loaders) {
        if (pathExists(l)) loaderNote += std::string(loaderNote.empty() ? "" : ", ") + l;
    }

    const long longBit = sysconf(_SC_LONG_BIT);
    r.info(kAbi, "ABI 与运行库", "进程指针宽度", strprintf("%d-bit", bits));
    r.info(kAbi, "ABI 与运行库", "getconf LONG_BIT (sysconf)", longBit > 0 ? strprintf("%ld", longBit) : "(unavailable)");
    r.info(kAbi, "ABI 与运行库", "编译目标架构", arch + (hardFloat ? ", hard-float (armhf)" : ""));
    r.info(kAbi, "ABI 与运行库", "探针构建编译器", compiler);
    r.info(kAbi, "ABI 与运行库", "探针构建 glibc (头文件)", buildLibc);
    r.info(kAbi, "ABI 与运行库", "设备运行时 glibc", runtimeLibc);
    r.info(kAbi, "ABI 与运行库", "libstdc++", "statically linked");
    r.info(kAbi, "ABI 与运行库", "探针 ELF 类别", elfClass.empty() ? "(unknown)" : elfClass);
    r.info(kAbi, "ABI 与运行库", "探针 ELF 解释器 (PT_INTERP)", interp);
    r.info(kAbi, "ABI 与运行库", "系统中存在的加载器", loaderNote.empty() ? "(none of the known loaders found)" : loaderNote);
    r.add("platform", "ptr_width", "进程指针宽度", Status::Info, strprintf("%d-bit", bits));
    // 用户态 64 位而内核 32 位（或相反）时 LONG_BIT 与指针宽度不一致：说明跑在 compat 层上
    r.add("platform", "long_bit", "getconf LONG_BIT", longBit == bits ? Status::Pass : Status::Warn,
          strprintf("%ld%s", longBit, longBit == bits ? " (与指针宽度一致)" : " (与指针宽度不一致：兼容层或混合 ABI 环境)"));
    bool interpOk = !interp.empty() && pathExists(interp);
    r.add("platform", "elf_interp", "动态加载器可用", interpOk ? Status::Pass : Status::Fail,
          interp.empty() ? "无法读取 ELF 解释器" : interp + (interpOk ? "" : " (文件不存在)"));
    r.add("platform", "libc", "C 运行库", Status::Info, runtimeLibc + " (构建基线 " + buildLibc + ")");
    if (!exe.empty()) r.info(kAbi, "ABI 与运行库", "探针可执行文件", realPath(exe));
}

// ---------------------------------------------------------------- cpu / memory
void probeCpu(Report& r) {
    std::vector<std::string> lines;
    int nproc = 0;
    std::map<std::string, std::vector<std::string>> vals;
    if (readFileLines("/proc/cpuinfo", lines)) {
        for (const auto& l : lines) {
            size_t colon = l.find(':');
            if (colon == std::string::npos) continue;
            std::string k = trim(l.substr(0, colon)), v = trim(l.substr(colon + 1));
            if (k == "processor") { nproc++; continue; }
            if (k == "Hardware" || k == "Revision" || k == "Serial" || k == "model name" || k == "CPU implementer" ||
                k == "CPU architecture" || k == "CPU variant" || k == "CPU part" || k == "CPU revision" || k == "Features" ||
                k == "flags" || k == "CPU MHz" || k == "BogoMIPS")
                vals[k].push_back(v);
        }
    }
    r.info(kCpu, "CPU / 频率 / 温度", "逻辑核心数 (/proc/cpuinfo)", strprintf("%d", nproc));
    r.info(kCpu, "CPU / 频率 / 温度", "sysconf(_SC_NPROCESSORS_ONLN)", strprintf("%ld", (long)sysconf(_SC_NPROCESSORS_ONLN)));
    r.info(kCpu, "CPU / 频率 / 温度", "possible / present", readFileTrimmed("/sys/devices/system/cpu/possible") + " / " +
                                                     readFileTrimmed("/sys/devices/system/cpu/present"));
    for (const auto& kv : vals) r.info(kCpu, "CPU / 频率 / 温度", "cpuinfo " + kv.first, joinUnique(kv.second));
    for (const char* f : {"scaling_driver", "scaling_governor", "scaling_cur_freq", "scaling_min_freq", "scaling_max_freq",
                          "cpuinfo_min_freq", "cpuinfo_max_freq", "scaling_available_governors", "related_cpus"}) {
        std::string v = readFileTrimmed(std::string("/sys/devices/system/cpu/cpu0/cpufreq/") + f);
        if (!v.empty()) r.info(kCpu, "CPU / 频率 / 温度", std::string("cpu0 ") + f, v);
    }
    // 每核当前频率（判断是否大小核 / 是否被限频）
    std::string perCpu;
    for (int i = 0; i < 8; i++) {
        std::string v = readFileTrimmed(strprintf("/sys/devices/system/cpu/cpu%d/cpufreq/scaling_cur_freq", i));
        if (v.empty()) break;
        perCpu += strprintf("cpu%d=%s ", i, v.c_str());
    }
    if (!perCpu.empty()) r.info(kCpu, "CPU / 频率 / 温度", "各核 scaling_cur_freq", trim(perCpu));
}

void thermalSnapshotImpl(Report& r, const std::string& keySuffix) {
    std::string out;
    for (const auto& n : listDir("/sys/class/thermal")) {
        if (!startsWith(n, "thermal_zone")) continue;
        std::string base = std::string("/sys/class/thermal/") + n + "/";
        std::string type = readFileTrimmed(base + "type");
        std::string temp = readFileTrimmed(base + "temp");
        if (temp.empty()) continue;
        double c = atof(temp.c_str()) / 1000.0;
        out += strprintf("%s=%s(%.1fC) ", n.c_str(), type.c_str(), c);
    }
    std::string gov = readFileTrimmed("/sys/class/thermal/thermal_zone0/policy");
    std::string freq = readFileTrimmed("/sys/devices/system/cpu/cpu0/cpufreq/scaling_cur_freq");
    r.info(kCpu, "CPU / 频率 / 温度", "温度" + keySuffix,
           trim(out) + (gov.empty() ? "" : "  policy=" + gov) + (freq.empty() ? "" : "  cpu0_freq=" + freq));
}

void probeMemory(Report& r, const std::string& outDir) {
    std::vector<std::string> lines;
    if (readFileLines("/proc/meminfo", lines)) {
        for (const auto& l : lines) {
            size_t colon = l.find(':');
            if (colon == std::string::npos) continue;
            std::string k = trim(l.substr(0, colon));
            if (k == "MemTotal" || k == "MemFree" || k == "MemAvailable" || k == "Buffers" || k == "Cached" || k == "SwapTotal" ||
                k == "SwapFree" || k == "CmaTotal" || k == "CmaFree")
                r.info(kMem, "内存 / 存储", "meminfo " + k, trim(l.substr(colon + 1)));
        }
    }
    r.info(kMem, "内存 / 存储", "sysconf(_SC_PHYS_PAGES)", humanBytes(static_cast<uint64_t>(sysconf(_SC_PHYS_PAGES)) * sysconf(_SC_PAGESIZE)));

    std::set<std::string> targets = {"/", outDir, parentDir(outDir)};
    for (const auto& t : targets) {
        struct statvfs st;
        if (statvfs(t.c_str(), &st) != 0) continue;
        uint64_t total = static_cast<uint64_t>(st.f_blocks) * st.f_frsize;
        uint64_t freeb = static_cast<uint64_t>(st.f_bavail) * st.f_frsize;
        r.info(kMem, "内存 / 存储", "statvfs " + t, strprintf("total %s, free %s", humanBytes(total).c_str(), humanBytes(freeb).c_str()));
    }
    std::vector<std::string> mounts;
    if (readFileLines("/proc/mounts", mounts)) {
        static const char* interesting[] = {"/roms", "/storage", "/mnt", "/media", "/sdcard", "/tmp", "/opt", "/var", "/data", "/flash",
                                            "/overlay", "/usr", "/dev/shm"};
        for (const auto& m : mounts) {
            std::vector<std::string> f = splitString(m, ' ');
            std::vector<std::string> parts;
            for (auto& x : f)
                if (!x.empty()) parts.push_back(x);
            if (parts.size() < 4) continue;
            const std::string& mp = parts[1];
            bool keep = mp == "/" || startsWith(outDir, mp);
            for (const char* p : interesting)
                if (startsWith(mp, p)) keep = true;
            if (!keep) continue;
            std::string opts = parts[3];
            std::string rw = contains(opts, "rw") ? "rw" : "ro";
            std::string optsShort;
            for (const auto& o : splitString(opts, ',')) {
                if (contains(o, "umask") || o == "rw" || o == "ro" || contains(o, "uid=") || contains(o, "fmask") || contains(o, "shortname") ||
                    contains(o, "iocharset") || contains(o, "flush"))
                    optsShort += (optsShort.empty() ? "" : ",") + o;
            }
            r.info(kMem, "内存 / 存储", "mount " + mp, strprintf("%s (%s, %s; %s)", parts[0].c_str(), parts[2].c_str(), rw.c_str(),
                                                                   optsShort.c_str()));
        }
    }
}

// ---------------------------------------------------------------- display stack / env
void probeDisplay(Report& r) {
    std::string fbInfo;
    for (const auto& n : listDir("/sys/class/graphics")) {
        if (!startsWith(n, "fb")) continue;
        std::string base = std::string("/sys/class/graphics/") + n + "/";
        fbInfo += strprintf("%s: %s x %dbpp stride=%s; ", n.c_str(), readFileTrimmed(base + "virtual_size").c_str(),
                            atoi(readFileTrimmed(base + "bits_per_pixel").c_str()), readFileTrimmed(base + "stride").c_str());
    }
    r.info(kDisplay, "显示栈", "framebuffer (sysfs)", fbInfo.empty() ? "(none)" : trim(fbInfo));
    std::string nodes;
    for (const char* n : {"/dev/fb0", "/dev/fb1", "/dev/disp", "/dev/graphics/fb0", "/dev/screen", "/dev/galcore", "/dev/pvr_sync"}) {
        if (pathExists(n)) nodes += std::string(nodes.empty() ? "" : ", ") + n + " " + modeString(n);
    }
    r.info(kDisplay, "显示栈", "显示设备节点", nodes.empty() ? "(none)" : nodes);

    std::vector<std::string> dri = listDir("/dev/dri");
    std::string driList;
    for (const auto& n : dri) driList += std::string(driList.empty() ? "" : ", ") + n;
    r.info(kDisplay, "显示栈", "/dev/dri", driList.empty() ? "(none)" : driList);
    for (const auto& n : listDir("/sys/class/drm")) {
        if (!startsWith(n, "card")) continue;
        std::string base = std::string("/sys/class/drm/") + n + "/device/";
        std::string driver = baseName(readLink(base + "driver"));
        if (driver.empty()) driver = baseName(readLink(base));
        r.info(kDisplay, "显示栈", "DRM " + n,
               strprintf("driver=%s vendor=%s device=%s", driver.c_str(), readFileTrimmed(base + "vendor").c_str(),
                         readFileTrimmed(base + "device").c_str()));
    }
    // 各 DRM connector 状态
    std::string conn;
    for (const auto& n : listDir("/sys/class/drm")) {
        if (startsWith(n, "card") && contains(n, "-")) {
            std::string status = readFileTrimmed(std::string("/sys/class/drm/") + n + "/status");
            std::string enabled = readFileTrimmed(std::string("/sys/class/drm/") + n + "/enabled");
            conn += strprintf("%s=%s/%s ", n.c_str(), status.c_str(), enabled.c_str());
        }
    }
    if (!conn.empty()) r.info(kDisplay, "显示栈", "DRM connectors (status/enabled)", trim(conn));

    // 正在运行的显示服务 / 前端
    static const char* keywords[] = {"xorg", "xwayland", "x ", "weston", "sway", "cage", "gamescope", "wayfire", "labwc", "minui",
                                     "retroarch", "emulationstation", "batocera", "muos", "spruce", "gptokeyb", "oga_controls",
                                     "pipewire", "pulseaudio", "wireplumber", "kmscon", "fbterm", "slim", "lightdm", "gdm", "sddm"};
    std::string procs;
    for (const auto& n : listDir("/proc")) {
        if (n.empty() || !isdigit(static_cast<unsigned char>(n[0]))) continue;
        std::string comm = readFileTrimmed("/proc/" + n + "/comm");
        std::string lc = lower(comm);
        for (const char* k : keywords) {
            if (contains(lc, k)) {
                procs += strprintf("%s(pid %s) ", comm.c_str(), n.c_str());
                break;
            }
        }
        if (procs.size() > 900) break;
    }
    r.info(kDisplay, "显示栈", "显示相关进程", procs.empty() ? "(none matched)" : trim(procs));
    r.add("platform", "display_nodes", "显示设备节点", Status::Info,
          strprintf("fb: %s; dri: %s", fbInfo.empty() ? "none" : "present", driList.empty() ? "none" : driList.c_str()));
}

void probeEnv(Report& r) {
    static const char* keys[] = {"DISPLAY", "WAYLAND_DISPLAY", "XDG_RUNTIME_DIR", "XDG_SESSION_TYPE", "SDL_VIDEODRIVER", "SDL_AUDIODRIVER",
                                 "SDL_GAMECONTROLLERCONFIG", "SDL_GAMECONTROLLERCONFIG_FILE", "LD_LIBRARY_PATH", "LD_PRELOAD",
                                 "PORTMASTER_DIR", "HOME", "USER", "LOGNAME", "PWD", "TERM", "PATH", "LANG", "GPTOKEYB", "ESUDO",
                                 "TASKSET", "controlfolder", "directory", "device", "PLATFORM", "ARCH", "SDL_OPENGL_ES_DRIVER"};
    for (const char* k : keys) {
        const char* v = getenv(k);
        if (!v) continue;
        std::string s(v);
        if (s.size() > 600) s = s.substr(0, 600) + strprintf("... (%zu chars)", strlen(v));
        r.info(kEnv, "环境变量", k, s);
    }
    // 其余与 PortMaster / SDL 相关的变量名
    std::string extra;
    for (char** e = environ; e && *e; e++) {
        std::string kv(*e);
        std::string lk = lower(kv.substr(0, kv.find('=')));
        if (contains(lk, "portmaster") || contains(lk, "sdl_") || contains(lk, "gptokeyb") || contains(lk, "pm_")) {
            std::string name = kv.substr(0, kv.find('='));
            bool listed = false;
            for (const char* k : keys)
                if (name == k) listed = true;
            if (!listed) extra += name + " ";
        }
    }
    if (!extra.empty()) r.info(kEnv, "环境变量", "其它相关变量名", trim(extra));
    r.info(kEnv, "环境变量", "euid / egid", strprintf("%d / %d", (int)geteuid(), (int)getegid()));
}

// ---------------------------------------------------------------- portmaster / libs
// 与 port/dusk-patrol.sh 的 find_portmaster 同一份候选表（顺序一致）：启动脚本把最终结果导出为 controlfolder
std::vector<std::string> portMasterCandidates() {
    std::vector<std::string> c;
    auto expand = [&](std::string t) {
        // 支持 ${VAR} 展开（候选表里的 XDG_DATA_HOME / HOME / PORTS_DIR 取自当前环境）
        size_t p = 0;
        while ((p = t.find("${", p)) != std::string::npos) {
            size_t e = t.find('}', p + 2);
            if (e == std::string::npos) break;
            const char* v = getenv(t.substr(p + 2, e - p - 2).c_str());
            t = t.substr(0, p) + (v ? v : "") + t.substr(e + 1);
        }
        return t;
    };
    for (const char* k : {"controlfolder", "PORTMASTER_DIR"}) {
        const char* v = getenv(k);
        if (v && *v) c.push_back(v);
    }
    static const char* fixed[] = {"${XDG_DATA_HOME}/PortMaster", "${HOME}/.local/share/PortMaster", "/PortMaster", "/opt/system/Tools/PortMaster",
                                  "/opt/tools/PortMaster", "/mnt/SDCARD/Persistent/portmaster/PortMaster", "${PORTS_DIR}/PortMaster",
                                  "/roms/ports/PortMaster", "/roms2/ports/PortMaster", "/storage/roms/ports/PortMaster",
                                  "/mnt/mmc/PORTS/PortMaster", "/mnt/mmc/ports/PortMaster", "/sdcard/Ports/PortMaster",
                                  "/mnt/SDCARD/Ports/PortMaster", "/mnt/SDCARD/PORTS/PortMaster", "/mnt/SDCARD/Roms/ports/PortMaster",
                                  "/opt/PortMaster"};
    for (const char* p : fixed) {
        std::string t = expand(p);
        bool dup = false;
        for (const auto& x : c)
            if (x == t) dup = true;
        if (!dup && !t.empty() && t[0] == '/') c.push_back(t);
    }
    return c;
}

std::string pmArchDir(const std::string& pmDir, std::string* archName) {
    std::vector<std::string> wanted;
#if defined(__aarch64__)
    wanted = {"aarch64", "arm64"};
#else
    wanted = {"armhf", "arm7hf", "armv7", "armv7l", "arm", "armel"};
#endif
    for (const auto& w : wanted) {
        std::string d = joinPath(pmDir, "libs/" + w);
        if (isDirectory(d)) {
            if (archName) *archName = w;
            return d;
        }
    }
    return "";
}

std::vector<std::string> libSearchDirs(const std::string& pmDir) {
    std::vector<std::string> dirs;
    for (const auto& e : splitString(getenv("LD_LIBRARY_PATH") ? getenv("LD_LIBRARY_PATH") : "", ':')) {
        std::string t = trim(e);
        if (!t.empty() && t[0] == '/') dirs.push_back(t);
    }
    if (!pmDir.empty()) {
        std::string arch = pmArchDir(pmDir, nullptr);
        if (!arch.empty()) dirs.push_back(arch);
        dirs.push_back(joinPath(pmDir, "libs"));
    }
    for (const char* d : {"/lib", "/usr/lib", "/usr/local/lib", "/opt/lib", "/usr/lib32", "/lib32"}) dirs.push_back(d);
    for (const auto& n : listDir("/usr/lib")) {
        if (contains(n, "-linux-") || contains(n, "gnueabi") || contains(n, "musl")) dirs.push_back("/usr/lib/" + n);
    }
    for (const auto& n : listDir("/lib")) {
        if (contains(n, "-linux-") || contains(n, "gnueabi") || contains(n, "musl")) dirs.push_back("/lib/" + n);
    }
    return dirs;
}

std::string findLib(const std::string& soname, const std::vector<std::string>& dirs, std::string* all) {
    std::string first;
    for (const auto& d : dirs) {
        for (const auto& n : listDir(d)) {
            if (!startsWith(n, soname)) continue;
            std::string full = realPath(joinPath(d, n));
            if (first.empty()) first = full;
            if (all && !contains(*all, full)) {
                if (!all->empty()) *all += ", ";
                *all += full;
            }
        }
    }
    return first;
}

void probePortMaster(Report& r, std::string& foundDir, std::string& archLibDir) {
    // 优先取带 control.txt 的目录（与启动脚本一致）；只有目录存在时作为次选
    std::vector<std::string> existing = portMasterCandidates();
    for (const auto& c : existing)
        if (pathExists(joinPath(c, "control.txt"))) {
            foundDir = c;
            break;
        }
    if (foundDir.empty())
        for (const auto& c : existing)
            if (isDirectory(c)) {
                foundDir = c;
                break;
            }
    std::string archName;
    if (!foundDir.empty()) archLibDir = pmArchDir(foundDir, &archName);
    r.info(kPm, "PortMaster", "controlfolder (env)", getenv("controlfolder") ? getenv("controlfolder") : "(unset)");
    r.info(kPm, "PortMaster", "PORTMASTER_DIR (env)", getenv("PORTMASTER_DIR") ? getenv("PORTMASTER_DIR") : "(unset)");
    std::string list;
    for (const auto& c : portMasterCandidates()) {
        bool hasControl = pathExists(joinPath(c, "control.txt"));
        list += strprintf("%s%s ", hasControl ? "[OK] " : (isDirectory(c) ? "[dir, no control.txt] " : "[--] "), c.c_str());
        if (list.size() > 900) break;
    }
    r.info(kPm, "PortMaster", "候选目录", trim(list));
    r.info(kPm, "PortMaster", "version.txt", foundDir.empty() ? "" : readFileTrimmed(joinPath(foundDir, "version.txt")));
    std::string libs;
    if (!foundDir.empty()) {
        for (const auto& n : listDir(joinPath(foundDir, "libs"))) libs += n + " ";
        r.info(kPm, "PortMaster", "libs/ 子目录", trim(libs));
        r.info(kPm, "PortMaster", "本机架构 libs 目录", archLibDir.empty() ? "(未找到与本机架构匹配的目录)" : archLibDir);
        for (const char* f : {"control.txt", "tasksetter", "gptokeyb", "esudo", "PortMaster.sh"}) {
            if (pathExists(joinPath(foundDir, f))) r.info(kPm, "PortMaster", "存在", f);
        }
    }
    r.add("portmaster", "pm_dir", "PortMaster 目录", foundDir.empty() ? Status::Warn : Status::Pass,
          foundDir.empty() ? "未找到 PortMaster（手动 SSH 运行时属正常）" : foundDir + (pathExists(joinPath(foundDir, "control.txt")) ? "" : "（无 control.txt）"));
    r.add("portmaster", "pm_arch_libs", "PortMaster 本架构 libs", archLibDir.empty() ? Status::Warn : Status::Pass,
          archLibDir.empty() ? "未找到" : archLibDir);
}

void probeLibs(Report& r, const std::string& pmDir) {
    std::vector<std::string> dirs = libSearchDirs(pmDir);
    std::string dirList;
    for (const auto& d : dirs) dirList += d + "\n  ";
    r.info(kLibs, "图形 / 音频运行库", "库搜索目录 (LD_LIBRARY_PATH → PortMaster libs → 系统目录)", "\n  " + trim(dirList));
    struct Entry {
        const char* soname;
        const char* label;
        const char* check;
        const char* title;
        bool critical;
    };
    static const Entry entries[] = {
        {"libSDL2-2.0.so.0", "SDL2", "sdl2_lib", "SDL2 运行库", true},
        {"libEGL.so", "EGL", "egl_lib", "EGL 运行库", true},
        {"libGLESv2.so", "OpenGL ES", "gles_lib", "GLES 运行库", true},
        {"libGLESv1_CM.so", "OpenGL ES 1.x", nullptr, nullptr, false},
        {"libGL.so", "桌面 OpenGL / GL4ES", nullptr, nullptr, false},
        {"libgbm.so", "GBM", "gbm_lib", "GBM 运行库 (SDL KMSDRM 后端依赖)", false},
        {"libdrm.so", "libdrm", "drm_lib", "libdrm 运行库 (SDL KMSDRM 后端依赖)", false},
        {"libasound.so", "ALSA", "asound_lib", "ALSA 运行库 (SDL 音频后端依赖)", false},
        {"libpulse.so", "PulseAudio", nullptr, nullptr, false},
        {"libmali.so", "Mali (移植版 GPU 驱动)", nullptr, nullptr, false},
        {"libpvr", "PowerVR 服务", nullptr, nullptr, false},
        {"libwayland-client.so", "Wayland 客户端", nullptr, nullptr, false},
        {"libX11.so", "X11 客户端", nullptr, nullptr, false},
    };
    for (const auto& e : entries) {
        std::string all;
        std::string first = findLib(e.soname, dirs, &all);
        std::string value = first.empty() ? "(not found in search dirs)" : realPath(first);
        if (!first.empty() && !isRegularFile(realPath(first))) value += " [target missing]";
        std::vector<std::string> extra;
        if (first.empty()) {
            for (const auto& n : listDir("/usr/lib"))
                if (startsWith(n, e.soname)) extra.push_back(n);
        }
        r.info(kLibs, "图形 / 音频运行库", std::string(e.label) + " (" + e.soname + ")", value);
        if (all.size() < 900 && contains(all, ",")) r.info(kLibs, "图形 / 音频运行库", "  所有匹配", all);
        if (e.check) {
            Status s = first.empty() ? (e.critical ? Status::Warn : Status::Info) : Status::Pass;
            std::string detail = first.empty() ? "搜索目录中未找到；将在后续阶段由 SDL/dlopen 进一步确认" : value;
            if (!extra.empty()) detail += " (但存在: " + joinUnique(extra, 120) + ")";
            r.add("platform", e.check, e.title, s, detail);
        }
    }
}

// ---------------------------------------------------------------- input / audio / power
void probeInput(Report& r) {
    std::string dev;
    if (readFile("/proc/bus/input/devices", dev)) r.note("输入设备 (/proc/bus/input/devices):\n" + dev);
    int opened = 0, total = 0, ffDevices = 0;
    std::string rows;
    for (const auto& n : listDir("/dev/input")) {
        if (!startsWith(n, "event")) continue;
        total++;
        std::string path = std::string("/dev/input/") + n;
        std::string name = readFileTrimmed(std::string("/sys/class/input/") + n + "/device/name");
        int fd = open(path.c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        bool ok = fd >= 0;
        std::string ff;  // evdev 力反馈能力：SDL 的 linux 震动后端只为声明 EV_FF 且可写的设备建 haptic
        if (ok) {
            opened++;
            unsigned char bits[EV_MAX / 8 + 1] = {};
            int effects = -1;
            if (ioctl(fd, EVIOCGBIT(0, sizeof(bits)), bits) == 0 && (bits[EV_FF / 8] & (1 << (EV_FF % 8)))) {
                ffDevices++;
                ioctl(fd, EVIOCGEFFECTS, &effects);
                ff = effects >= 0 ? strprintf(" FF(%d effects)", effects) : " FF";
            }
            close(fd);
        }
        rows += strprintf("%s \"%s\" %s %s%s%s; ", n.c_str(), name.c_str(), modeString(path).c_str(), ok ? "[可读]" : "[无法打开]",
                          access(path.c_str(), W_OK) == 0 ? "[可写]" : "[不可写]", ff.c_str());
    }
    r.info(kInput, "输入设备", "/dev/input/event*", rows.empty() ? "(none)" : rows);
    r.add("platform", "input_ff", "evdev 力反馈设备", Status::Info,
          strprintf("%d 个 event 设备声明 EV_FF（无 EV_FF 时 SDL_NumHaptics 必为 0，震动需走 GPIO）", ffDevices));
    // GPIO 震动：TrimUI / SpruceOS 由固件导出 RUMBLE_GPIO，往 /sys/class/gpio/<name>/value 写 1 / 0（不经 evdev）
    const char* rumbleGpio = getenv("RUMBLE_GPIO");
    const std::string gpioRoot = gpioSysfsRoot();
    std::string gpioRow;
    if (rumbleGpio && *rumbleGpio) {
        std::string base = gpioRoot + "/" + rumbleGpio;
        gpioRow = pathExists(base + "/value")
                      ? base + ": direction=" + readFileTrimmed(base + "/direction") + " value=" + readFileTrimmed(base + "/value") + " " +
                            modeString(base + "/value")
                      : base + " (未导出)";
    } else {
        gpioRow = "(RUMBLE_GPIO 未设置)";
    }
    r.info(kInput, "输入设备", "固件声明的震动 GPIO (RUMBLE_GPIO)", gpioRow);
    for (const auto& n : listDir(gpioRoot)) {
        if (!startsWith(n, "gpio")) continue;
        std::string base = gpioRoot + "/" + n + "/";
        std::string label = lower(readFileTrimmed(base + "label"));
        bool named = rumbleGpio && n == rumbleGpio;
        if (!named && !contains(label, "vib") && !contains(label, "motor") && !contains(label, "rumble")) continue;
        r.info(kInput, "输入设备", "震动 GPIO 节点", n + " label=" + label + " direction=" + readFileTrimmed(base + "direction") +
                                                     " value=" + readFileTrimmed(base + "value"));
    }
    std::string js;
    for (const auto& n : listDir("/dev/input"))
        if (startsWith(n, "js") || startsWith(n, "by-path")) js += n + " ";
    r.info(kInput, "输入设备", "其它 /dev/input 条目", trim(js));
    r.info(kInput, "输入设备", "/dev/uinput", pathExists("/dev/uinput") ? modeString("/dev/uinput") : "(missing)");
    for (const char* cls : {"/sys/class/leds", "/sys/class/timed_output", "/sys/class/haptics", "/sys/class/rc"}) {
        std::string items;
        for (const auto& n : listDir(cls)) items += n + " ";
        if (!items.empty()) r.info(kInput, "输入设备", std::string(cls) + " (震动/指示灯线索)", trim(items));
    }
    for (const auto& n : listDir("/sys/class/leds")) {
        std::string max = readFileTrimmed(std::string("/sys/class/leds/") + n + "/max_brightness");
        if (!max.empty() && (contains(lower(n), "vib") || contains(lower(n), "motor") || contains(lower(n), "rumble")))
            r.info(kInput, "输入设备", "震动 LED 节点", n + " max_brightness=" + max);
    }
    r.add("platform", "input_access", "输入设备可读", total == 0 ? Status::Warn : (opened > 0 ? Status::Pass : Status::Fail),
          strprintf("%d/%d 个 event 设备可打开", opened, total));
}

void probeAudio(Report& r) {
    std::string cards;
    if (readFile("/proc/asound/cards", cards)) r.note("声卡 (/proc/asound/cards):\n" + cards);
    std::string pcm;
    std::vector<std::string> pcmLines;
    if (readFileLines("/proc/asound/pcm", pcmLines)) {
        for (size_t i = 0; i < pcmLines.size() && i < 24; i++) pcm += "  " + pcmLines[i] + "\n";
        r.note("ALSA PCM 设备 (/proc/asound/pcm, 前 24 行):\n" + pcm);
    }
    // ALSA 用户态配置：固件常把 default PCM 指到专用插件（SpruceOS 写 $HOME/.asoundrc），并用 /tmp/system/set_volume 调音量
    const char* home = getenv("HOME");
    std::string userCfg = home ? std::string(home) + "/.asoundrc" : "";
    if (!userCfg.empty()) r.info(kAlsa, "ALSA / 音频设备", "~/.asoundrc", isRegularFile(userCfg) ? userCfg + " " + modeString(userCfg) : "(none)");
    r.info(kAlsa, "ALSA / 音频设备", "/etc/asound.conf", isRegularFile("/etc/asound.conf") ? "present" : "(none)");
    r.info(kAlsa, "ALSA / 音频设备", "/tmp/system/set_volume", pathExists("/tmp/system/set_volume") ? "present" : "(none)");
    r.info(kAlsa, "ALSA / 音频设备", "AUDIODEV (env)", getenv("AUDIODEV") ? getenv("AUDIODEV") : "(unset)");
}

void probePower(Report& r) {
    for (const auto& n : listDir("/sys/class/power_supply")) {
        std::string base = std::string("/sys/class/power_supply/") + n + "/";
        std::string type = readFileTrimmed(base + "type");
        std::string cap = readFileTrimmed(base + "capacity");
        std::string status = readFileTrimmed(base + "status");
        std::string volt = readFileTrimmed(base + "voltage_now");
        std::string temp = readFileTrimmed(base + "temp");
        if (!volt.empty()) volt = strprintf("%.3fV", atof(volt.c_str()) / 1e6);
        if (!temp.empty()) temp = strprintf("%.1fC", atof(temp.c_str()) / 10.0);
        r.info(kPower, "电源", n, strprintf("%s capacity=%s status=%s %s %s", type.c_str(), cap.c_str(), status.c_str(), volt.c_str(),
                                             temp.c_str()));
    }
}

}  // namespace

std::string detectPortMasterDir() {
    for (const auto& c : portMasterCandidates())
        if (pathExists(joinPath(c, "control.txt"))) return c;
    for (const auto& c : portMasterCandidates())
        if (isDirectory(c)) return c;
    return "";
}

std::string libraryPathOf(const void* address) {
    // 逐行解析 /proc/self/maps 找包含该地址的映射文件：不引入 libdl 依赖，二进制仍只依赖 SDL2 + glibc
    if (!address) return "";
    const uintptr_t a = reinterpret_cast<uintptr_t>(address);
    FILE* f = fopen("/proc/self/maps", "r");
    if (!f) return "";
    char line[PATH_MAX + 128];
    std::string result;
    while (fgets(line, sizeof(line), f)) {
        char* sp = strchr(line, ' ');
        char* dash = strchr(line, '-');
        if (!sp || !dash || dash > sp) continue;
        uintptr_t lo = strtoull(line, nullptr, 16), hi = strtoull(dash + 1, nullptr, 16);
        if (a < lo || a >= hi) continue;
        char* path = strchr(sp, '/');
        if (path) {
            result = path;
            size_t nl = result.find('\n');
            if (nl != std::string::npos) result.resize(nl);
            trim(result);
        }
        break;
    }
    fclose(f);
    return trim(result);
}

void reportLoadedLibrary(Report& report, const char* label, const std::string& path) {
    report.info(kLibs, "图形 / 音频运行库", strprintf("实际加载的 %s", label),
                path.empty() ? "(在 /proc/self/maps 中未找到对应映射)" : path);
}

void reportMappedGraphicLibraries(Report& report) {
    std::string mapped;
    for (const auto& p : mappedGraphicLibraries()) mapped += (mapped.empty() ? "\n  " : ",\n  ") + p;
    report.info(kLibs, "图形 / 音频运行库", "已映射的图形库 (当前进程)", mapped.empty() ? "(none)" : mapped);
}

std::vector<std::string> mappedGraphicLibraries() {
    // 进程当前映射着的图形相关库（去重）。入口点地址可能落在分发层（Mesa 的 libGLdispatch）里，
    // 这份列表说明驱动本身是哪几个文件：PowerVR -> libGLESv2 + libpvr* / libsrv_um；Mali -> libmali*
    std::vector<std::string> out;
    FILE* f = fopen("/proc/self/maps", "r");
    if (!f) return out;
    char line[PATH_MAX + 128];
    while (fgets(line, sizeof(line), f)) {
        char* sp = strchr(line, ' ');
        char* path = sp ? strchr(sp, '/') : nullptr;
        if (!path) continue;
        std::string p = path;
        size_t nl = p.find('\n');
        if (nl != std::string::npos) p.resize(nl);
        p = trim(p);
        std::string base = lower(baseName(p));
        static const char* prefixes[] = {"libegl", "libgles", "libgldispatch", "libglapi", "libgl.", "libgbm", "libdrm",
                                         "libpvr", "libsrv_um", "libmali", "libump", "libsdl2"};
        bool match = false;
        for (const char* pre : prefixes)
            if (startsWith(base, pre)) match = true;
        if (match && std::find(out.begin(), out.end(), p) == out.end()) out.push_back(p);
    }
    fclose(f);
    return out;
}

void runPlatformProbe(Report& report, const std::string& outDir) {
    report.sections.push_back(InfoSection{kSys, "系统与内核", {}});
    report.sections.push_back(InfoSection{kAbi, "ABI 与运行库", {}});
    report.sections.push_back(InfoSection{kCpu, "CPU / 频率 / 温度", {}});
    report.sections.push_back(InfoSection{kMem, "内存 / 存储", {}});
    report.sections.push_back(InfoSection{kDisplay, "显示栈", {}});
    report.sections.push_back(InfoSection{kEnv, "环境变量", {}});
    report.sections.push_back(InfoSection{kPm, "PortMaster", {}});
    report.sections.push_back(InfoSection{kLibs, "图形 / 音频运行库", {}});
    report.sections.push_back(InfoSection{kInput, "输入设备", {}});
    report.sections.push_back(InfoSection{kAlsa, "ALSA / 音频设备", {}});
    report.sections.push_back(InfoSection{kPower, "电源", {}});

    probeSystem(report);
    probeAbi(report);
    probeCpu(report);
    thermalSnapshotImpl(report, "(探测开始时)");
    probeMemory(report, outDir);
    bool writable = dirIsWritable(outDir);
    report.add("platform", "outdir_writable", "输出目录可写", writable ? Status::Pass : Status::Fail, outDir);
    probeDisplay(report);
    probeEnv(report);
    std::string pmDir, archLibDir;
    probePortMaster(report, pmDir, archLibDir);
    probeLibs(report, pmDir);
    probeInput(report);
    probeAudio(report);
    probePower(report);
    report.note(strprintf("探针版本 %s，开始于 %s", kProbeVersion, utcDateTime().c_str()));
}

void thermalSnapshot(Report& report, const std::string& keySuffix) { thermalSnapshotImpl(report, keySuffix); }

}  // namespace probe
