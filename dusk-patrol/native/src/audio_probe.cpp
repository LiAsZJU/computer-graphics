// DUSK PATROL — Phase 0 实机探针：音频探测实现
#include "audio_probe.hpp"

#include <SDL2/SDL.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

namespace probe {
namespace {

// 程序化音源：与浏览器版一样用回调合成，不依赖任何音频文件
struct ToneGen {
    double sampleRate = 48000;
    int channels = 2;
    double phase = 0;
    unsigned long long frames = 0;   // 自 cue 开始的帧数
    double cueStart = 0, cueEnd = 0;  // Hz
    double cueDuration = 1.0;
    bool noise = false;
    unsigned rng = 0x1234567u;

    // 统计
    int callbacks = 0;
    unsigned long long bytes = 0;
    double lastCallbackT = 0, maxCallbackGapMs = 0, sumGapMs = 0;
    int gaps = 0;

    void startCue(double a, double b, double dur, bool isNoise) {
        cueStart = a;
        cueEnd = b;
        cueDuration = dur;
        noise = isNoise;
        frames = 0;
        phase = 0;
    }

    void fill(Uint8* stream, int len, double now) {
        std::memset(stream, 0, static_cast<size_t>(len));
        Sint16* out = reinterpret_cast<Sint16*>(stream);
        int n = len / (static_cast<int>(sizeof(Sint16)) * channels);
        callbacks++;
        bytes += static_cast<unsigned long long>(len);
        if (lastCallbackT > 0) {
            double gap = (now - lastCallbackT) * 1000.0;
            maxCallbackGapMs = std::max(maxCallbackGapMs, gap);
            sumGapMs += gap;
            gaps++;
        }
        lastCallbackT = now;
        for (int f = 0; f < n; f++) {
            double t = static_cast<double>(frames) / sampleRate;
            double v = 0;
            if (noise) {
                rng = rng * 1664525u + 1013904223u;
                v = (static_cast<int>((rng >> 8) & 0xFFFF) / 32768.0 - 1.0) * 0.5;
            } else {
                double k = cueDuration > 0 ? std::min(1.0, t / cueDuration) : 1.0;
                double freq = cueStart + (cueEnd - cueStart) * k;
                double env = std::min(1.0, t / 0.01) * std::min(1.0, std::max(0.0, cueDuration - t) / 0.02);
                v = std::sin(2.0 * M_PI * phase) * 0.28 * env;
                phase += freq / sampleRate;
                if (phase >= 1.0) phase -= 1.0;
            }
            frames++;
            Sint16 s = static_cast<Sint16>(std::lround(v * 32767.0));
            for (int c = 0; c < channels; c++) out[f * channels + c] = s;
        }
    }
};

void audioCallback(void* userdata, Uint8* stream, int len) {
    static_cast<ToneGen*>(userdata)->fill(stream, len, nowSeconds());
}

std::string specString(const SDL_AudioSpec& s) {
    const char* fmt = "unknown";
    if (s.format == AUDIO_S16SYS) fmt = "S16";
    else if (s.format == AUDIO_U8) fmt = "U8";
    else if (s.format == AUDIO_S8) fmt = "S8";
    else if (s.format == AUDIO_U16SYS) fmt = "U16";
    else if (s.format == AUDIO_F32SYS) fmt = "F32";
    return strprintf("%d Hz, %s, %d ch, samples=%d", s.freq, fmt, s.channels, s.samples);
}

struct Cue {
    const char* label;
    double a, b, dur;
    bool noise;
};

void drawAudioUi(App& app, const ToneGen& gen, const SDL_AudioSpec& spec, const std::string& deviceName, const Cue& cue,
                 double progress, const char* state) {
    if (!app.hasDisplay) return;
    Ui& ui = app.ui;
    ui.clear(Ui::bg());
    ui.text(8, 4, "AUDIO TEST", Ui::accent());
    ui.hline(0, 14, 320, Ui::dim());
    int row = 2;
    ui.textf(8, row * 8, Ui::dim(), "driver : %s", SDL_GetCurrentAudioDriver() ? SDL_GetCurrentAudioDriver() : "(none)");
    row++;
    ui.text(8, row * 8, ("device : " + deviceName).substr(0, 39), Ui::dim());
    row++;
    ui.text(8, row * 8, ("spec   : " + specString(spec)).substr(0, 39), Ui::dim());
    row += 3;
    ui.fillRect(8, row * 8, 304, 20, Ui::panel());
    ui.text(14, row * 8 + 6, std::string("NOW: ") + cue.label, Ui::accent());
    row += 3;
    ui.fillRect(8, row * 8, 304, 8, Ui::panel());
    ui.fillRect(8, row * 8, static_cast<int>(304 * std::min(1.0, std::max(0.0, progress))), 8, Ui::ok());
    row += 2;
    ui.text(8, row * 8, std::string("state : ") + state, Ui::fg());
    row += 2;
    ui.textf(8, row * 8, Ui::dim(), "callbacks %d  bytes %llu", gen.callbacks, gen.bytes);
    row++;
    ui.textf(8, row * 8, Ui::dim(), "max gap %.1f ms", gen.maxCallbackGapMs);
    ui.text(8, 29 * 8 - 8, "listen: tones, sweeps, noise", Ui::dim());
}

}  // namespace

void runAudioProbe(App& app) {
    Report& r = app.report;
    const char* driver = SDL_GetCurrentAudioDriver();
    r.info("audio", "音频", "SDL_GetCurrentAudioDriver", driver ? driver : "(null)");
    r.add("audio", "audio_driver", "SDL 音频驱动", driver ? Status::Pass : Status::Fail, driver ? driver : SDL_GetError());

    int nDevices = SDL_GetNumAudioDevices(0);
    std::string names;
    for (int i = 0; i < nDevices; i++) {
        const char* nm = SDL_GetAudioDeviceName(i, 0);
        names += std::string(nm ? nm : "?") + " | ";
    }
    r.info("audio", "音频", "输出设备数", strprintf("%d %s", nDevices, trim(names).c_str()));
    int nCapture = SDL_GetNumAudioDevices(1);
    r.info("audio", "音频", "录音设备数", strprintf("%d", nCapture));
    const char* defName = nDevices > 0 ? SDL_GetAudioDeviceName(0, 0) : nullptr;
    std::string deviceName = defName ? defName : "default";

    // ---- 1. 以游戏 likely 使用的参数打开默认设备：48 kHz / S16 / 立体声 / 1024 采样
    ToneGen gen;
    SDL_AudioSpec desired;
    std::memset(&desired, 0, sizeof(desired));
    desired.freq = 48000;
    desired.format = AUDIO_S16SYS;
    desired.channels = 2;
    desired.samples = 1024;
    desired.callback = audioCallback;
    desired.userdata = &gen;
    SDL_AudioSpec obtained;
    SDL_AudioDeviceID dev = SDL_OpenAudioDevice(nullptr, 0, &desired, &obtained,
                                                SDL_AUDIO_ALLOW_FREQUENCY_CHANGE | SDL_AUDIO_ALLOW_SAMPLES_CHANGE |
                                                    SDL_AUDIO_ALLOW_CHANNELS_CHANGE);
    if (dev == 0) {
        r.add("audio", "audio_device_open", "打开默认音频设备", Status::Fail, std::string("SDL_OpenAudioDevice: ") + SDL_GetError());
        return;
    }
    gen.sampleRate = obtained.freq;
    gen.channels = obtained.channels;
    r.info("audio", "音频", "请求参数 (48kHz S16 2ch 1024)", specString(desired));
    r.info("audio", "音频", "实际获得参数", specString(obtained));
    r.add("audio", "audio_device_open", "打开默认音频设备", Status::Pass, specString(obtained));

    static const Cue cues[] = {
        {"tone 440 Hz", 440, 440, 0.6, false},
        {"tone 880 Hz", 880, 880, 0.6, false},
        {"tone 1320 Hz", 1320, 1320, 0.6, false},
        {"sweep 200 -> 2000 Hz", 200, 2000, 1.5, false},
        {"sweep 2000 -> 200 Hz", 2000, 200, 1.5, false},
        {"white noise burst", 0, 0, 0.5, true},
    };
    const int kPauseIndex = 3;  // 在第 4 个 cue 结束后做一次暂停/恢复测试
    SDL_PauseAudioDevice(dev, 0);
    double totalExpectedBytes = 0;
    for (int i = 0; i < static_cast<int>(sizeof(cues) / sizeof(cues[0])) && !app.aborted; i++) {
        const Cue& c = cues[i];
        gen.startCue(c.a, c.b, c.dur, c.noise);
        double t0 = nowSeconds();
        double tEnd = t0 + c.dur + 0.15;
        while (app.frame() && nowSeconds() < tEnd) {
            double p = (nowSeconds() - t0) / c.dur;
            drawAudioUi(app, gen, obtained, deviceName, c, p, "playing");
            app.show();
        }
        totalExpectedBytes += c.dur * obtained.freq * obtained.channels * sizeof(Sint16);
        if (i == kPauseIndex) {
            int cbBefore = gen.callbacks;
            SDL_PauseAudioDevice(dev, 1);
            double tp = nowSeconds();
            while (app.frame() && nowSeconds() < tp + 0.5) {
                drawAudioUi(app, gen, obtained, deviceName, {"PAUSED (callback must stop)", 0, 0, 1, false}, 0, "paused");
                app.show();
            }
            bool stoppedDuringPause = gen.callbacks == cbBefore;
            SDL_PauseAudioDevice(dev, 0);
            r.add("audio", "audio_pause_resume", "暂停 / 恢复", stoppedDuringPause ? Status::Pass : Status::Warn,
                  stoppedDuringPause ? "暂停期间回调停止" : "暂停期间仍有回调");
        }
        if (app.aborted) break;
    }
    SDL_PauseAudioDevice(dev, 1);
    // 恢复后的证明音：如果暂停后还能出声，说明 resume 正常
    if (!app.aborted) {
        gen.startCue(660, 660, 0.4, false);
        int cbBefore = gen.callbacks;
        SDL_PauseAudioDevice(dev, 0);
        double t0 = nowSeconds();
        while (app.frame() && nowSeconds() < t0 + 0.55) {
            drawAudioUi(app, gen, obtained, deviceName, {"tone 660 Hz (after resume)", 660, 660, 0.4, false}, (nowSeconds() - t0) / 0.4, "resumed");
            app.show();
        }
        totalExpectedBytes += 0.4 * obtained.freq * obtained.channels * sizeof(Sint16);
        r.add("audio", "audio_resumed", "恢复后继续播放", gen.callbacks > cbBefore ? Status::Pass : Status::Fail,
              strprintf("resume 前后回调 %d -> %d", cbBefore, gen.callbacks));
    }
    SDL_CloseAudioDevice(dev);

    double delivered = static_cast<double>(gen.bytes);
    double ratio = totalExpectedBytes > 0 ? delivered / totalExpectedBytes : 0;
    double avgGap = gen.gaps > 0 ? gen.sumGapMs / gen.gaps : 0;
    r.info("audio", "音频", "回调统计",
           strprintf("callbacks=%d bytes=%llu (expected ~%.0f, ratio %.2f) avgGap=%.1fms maxGap=%.1fms", gen.callbacks, gen.bytes,
                     totalExpectedBytes, ratio, avgGap, gen.maxCallbackGapMs));
    Status st = (gen.callbacks > 0 && ratio > 0.8 && ratio < 1.25) ? Status::Pass : Status::Fail;
    if (app.aborted) st = Status::Skip;
    r.add("audio", "audio_playback", "程序化音频播放 (回调合成)", st,
          strprintf("%.1f 秒音频经 SDL 回调送出；请在设备上确认听到了音调/扫频/噪声",
                    totalExpectedBytes > 0 ? totalExpectedBytes / (obtained.freq * obtained.channels * 2.0) : 0.0));

    // ---- 2. 其它常见参数组合能否打开（只记录实际获得的格式）
    struct Combo {
        int freq, channels;
        const char* label;
    };
    static const Combo combos[] = {{22050, 1, "22.05 kHz 单声道 (芯片音效)"}, {44100, 2, "44.1 kHz 立体声"}};
    for (const auto& cb : combos) {
        SDL_AudioSpec d, o;
        std::memset(&d, 0, sizeof(d));
        d.freq = cb.freq;
        d.format = AUDIO_S16SYS;
        d.channels = static_cast<Uint8>(cb.channels);
        d.samples = 512;
        SDL_AudioDeviceID id = SDL_OpenAudioDevice(nullptr, 0, &d, &o, SDL_AUDIO_ALLOW_FREQUENCY_CHANGE | SDL_AUDIO_ALLOW_SAMPLES_CHANGE |
                                                                        SDL_AUDIO_ALLOW_CHANNELS_CHANGE);
        if (id) {
            r.info("audio", "音频", std::string("请求 ") + cb.label, specString(o));
            SDL_CloseAudioDevice(id);
        } else {
            r.info("audio", "音频", std::string("请求 ") + cb.label, strprintf("FAILED: %s", SDL_GetError()));
        }
    }
}

}  // namespace probe
