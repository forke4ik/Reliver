// Консольный прототип Reliver: захват экрана + звука WASAPI -> AMF + AAC -> буфер повтора -> mp4.
//   reliver_cli [--seconds 30] [--fps 60] [--bitrate 20000] [--monitor N]
//               [--codec h264|hevc|av1] [--backend auto|amf|nvenc] [--out DIR]
//               [--sys-audio ID|none] [--mic ID|none] [--multitrack]
//               [--auto-save SEC] [--save-last SEC] [--list]
// Alt+F10 — сохранить повтор, Esc — выход. --auto-save: сохранить через SEC секунд и выйти.

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "core/audio_encoder.h"
#include "core/dxgi_capture.h"
#include "core/mp4_writer.h"
#include "core/replay_buffer.h"
#include "core/video_encoder.h"
#include "core/wasapi_capture.h"

using namespace reliver;
using Clock = std::chrono::steady_clock;

static bool keyDown(int vk) { return (GetAsyncKeyState(vk) & 0x8000) != 0; }

static std::string timestampName() {
    SYSTEMTIME t;
    GetLocalTime(&t);
    char buf[64];
    std::snprintf(buf, sizeof buf, "%04d-%02d-%02d %02d-%02d-%02d.mp4", t.wYear, t.wMonth, t.wDay,
                  t.wHour, t.wMinute, t.wSecond);
    return buf;
}

int main(int argc, char** argv) {
    SetConsoleOutputCP(CP_UTF8);
    int bufferSec = 30, fps = 60, bitrate = 20000, monitor = -1, autoSave = 0, saveLast = 0;
    bool synthetic = false, multitrack = false;
    int capW = 1920, capH = 1080;
    std::string codec = "h264", backend = "auto";
    std::string sysAudioId = "default", micId = "default";
    const char* profile = getenv("USERPROFILE");
    std::filesystem::path outDir = std::filesystem::path(profile ? profile : ".") / "Videos" / "reliver";

    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        auto next = [&] { return i + 1 < argc ? argv[++i] : ""; };
        if (a == "--seconds") bufferSec = atoi(next());
        else if (a == "--fps") fps = atoi(next());
        else if (a == "--bitrate") bitrate = atoi(next());
        else if (a == "--monitor") monitor = atoi(next());
        else if (a == "--codec") codec = next();
        else if (a == "--backend") backend = next();
        else if (a == "--out") outDir = next();
        else if (a == "--sys-audio") sysAudioId = next();
        else if (a == "--mic") micId = next();
        else if (a == "--multitrack") multitrack = true;
        else if (a == "--auto-save") autoSave = atoi(next());
        else if (a == "--save-last") saveLast = atoi(next());
        else if (a == "--synthetic") synthetic = true;
        else if (a == "--size") std::sscanf(next(), "%dx%d", &capW, &capH);
        else if (a == "--list") {
            std::puts("=== Мониторы ===");
            for (auto& m : DxgiCapture::listMonitors())
                std::printf("  [%d] %s %dx%d\n", m.index, m.adapterName.c_str(), m.width, m.height);
            std::puts("=== Аудиовыходы (Игра / Система, Loopback) ===");
            for (auto& d : WasapiCapture::listDevices(AudioDeviceType::OutputLoopback))
                std::printf("  %s%s (id: %s)\n", d.isDefault ? "* " : "  ", d.name.c_str(), d.id.c_str());
            std::puts("=== Аудиовходы (Микрофоны) ===");
            for (auto& d : WasapiCapture::listDevices(AudioDeviceType::InputCapture))
                std::printf("  %s%s (id: %s)\n", d.isDefault ? "* " : "  ", d.name.c_str(), d.id.c_str());
            return 0;
        }
    }
    std::filesystem::create_directories(outDir);

    DxgiCapture capture;
    if (!synthetic) {
        if (!capture.init(monitor)) {
            std::fprintf(stderr, "Не удалось инициализировать захват экрана\n");
            return 1;
        }
        capW = capture.width();
        capH = capture.height();
        std::printf("Захват видео: %s, %dx%d\n", capture.adapterName().c_str(), capW, capH);
    } else {
        std::printf("Синтетический источник %dx%d (без захвата экрана)\n", capW, capH);
    }

    VideoEncoderConfig cfg;
    cfg.width = capW;
    cfg.height = capH;
    cfg.fps = fps;
    cfg.bitrateKbps = bitrate;
    cfg.codec = codec;
    cfg.backend = backend;
    VideoEncoder encoder;
    std::string err;
    if (!encoder.open(cfg, &err)) {
        std::fprintf(stderr, "Не удалось открыть видеоэнкодер: %s\n", err.c_str());
        return 1;
    }
    std::printf("Видеоэнкодер: %s, %d fps, %d кбит/с, буфер %d с\n", encoder.name().c_str(), fps, bitrate, bufferSec);

    // --- Инициализация захвата звука WASAPI ---
    WasapiCapture sysAudio, micAudio;
    bool hasSysAudio = false, hasMicAudio = false;
    if (sysAudioId != "none") {
        std::string aerr;
        if (sysAudio.start(AudioDeviceType::OutputLoopback, sysAudioId, &aerr)) {
            hasSysAudio = true;
            std::printf("Звук системы: %s\n", sysAudio.deviceName().c_str());
        } else {
            std::printf("Звук системы недоступен (%s), пишем тишину\n", aerr.c_str());
        }
    }
    if (micId != "none") {
        std::string merr;
        if (micAudio.start(AudioDeviceType::InputCapture, micId, &merr)) {
            hasMicAudio = true;
            std::printf("Микрофон: %s\n", micAudio.deviceName().c_str());
        } else {
            std::printf("Микрофон не подключён (%s)\n", merr.c_str());
        }
    }

    // --- Аудиоэнкодеры AAC (Дорожка 1: общий микс; при --multitrack Дорожка 2: система, Дорожка 3: микрофон) ---
    const int numTracks = multitrack ? 3 : 1;
    std::vector<std::unique_ptr<AudioEncoder>> audioEncoders(numTracks);
    std::vector<AudioTrackStream> audioTrackStreams(numTracks);
    const char* trackTitles[3] = {"Track 1 - Mix", "Track 2 - System", "Track 3 - Microphone"};
    for (int t = 0; t < numTracks; ++t) {
        audioEncoders[t] = std::make_unique<AudioEncoder>();
        AudioEncoderConfig acfg;
        acfg.sampleRate = WasapiCapture::kSampleRate;
        acfg.channels = WasapiCapture::kChannels;
        acfg.bitrateKbps = 192;
        acfg.trackIndex = t;
        if (!audioEncoders[t]->open(acfg, &err)) {
            std::fprintf(stderr, "Не удалось открыть AAC-энкодер для дорожки %d: %s\n", t + 1, err.c_str());
            return 1;
        }
        audioTrackStreams[t] = {audioEncoders[t]->parameters(), 1, WasapiCapture::kSampleRate, trackTitles[t]};
    }
    std::printf("Аудиоэнкодер: AAC 48 кГц 192 кбит/с, дорожек: %d\n", numTracks);

    ReplayBuffer buffer(bufferSec * 1'000'000LL);
    auto save = [&](int lastSec) {
        auto snap = buffer.snapshot(lastSec * 1'000'000LL);
        auto path = (outDir / timestampName()).string();
        std::string e;
        if (saveReplayMp4(path, snap, encoder.parameters(), encoder.timebaseNum(), encoder.timebaseDen(),
                          audioTrackStreams, &e)) {
            size_t vCount = 0, aCount = 0;
            for (const auto& p : snap) (p.type == Packet::Type::Video ? ++vCount : ++aCount);
            std::printf("Сохранено: %s (видео: %zu, аудио: %zu пакетов)\n", path.c_str(), vCount, aCount);
        } else {
            std::fprintf(stderr, "Ошибка сохранения: %s\n", e.c_str());
        }
    };

    std::puts("Alt+F10 — сохранить повтор, Esc — выход");
    timeBeginPeriod(1);

    // --- Поток захвата видео ---
    std::mutex frameMutex;
    std::vector<uint8_t> sharedFrame;
    uint64_t sharedSeq = 0;
    std::atomic<bool> running{true};
    std::atomic<uint64_t> capFrames{0};
    std::atomic<int> capMaxGapMs{0};
    std::thread capThread;
    if (!synthetic) {
        capThread = std::thread([&] {
            std::vector<uint8_t> back;
            auto last = Clock::now();
            while (running) {
                auto r = capture.acquire(8, back);
                if (r == DxgiCapture::Result::NewFrame) {
                    const auto t = Clock::now();
                    const int gap = static_cast<int>(
                        std::chrono::duration_cast<std::chrono::milliseconds>(t - last).count());
                    last = t;
                    int prev = capMaxGapMs.load();
                    while (gap > prev && !capMaxGapMs.compare_exchange_weak(prev, gap)) {}
                    {
                        std::lock_guard lock(frameMutex);
                        sharedFrame.swap(back);
                        ++sharedSeq;
                    }
                    ++capFrames;
                } else if (r == DxgiCapture::Result::Error) {
                    Sleep(5);
                }
            }
        });
    }

    const auto start = Clock::now();

    // --- Поток микширования и кодирования аудио (шаг 1024 сэмпла = 21.333 мс) ---
    std::thread audioThread([&] {
        constexpr int kBlock = AudioEncoder::kFrameSamples;
        int64_t samplePts = 0;
        std::vector<float> sysBuf, micBuf, mixBuf(kBlock * 2);
        std::vector<Packet> aPackets;

        while (running) {
            const auto targetTime =
                start + std::chrono::nanoseconds((samplePts + kBlock) * 1'000'000'000LL / WasapiCapture::kSampleRate);
            const auto now = Clock::now();
            if (targetTime > now) std::this_thread::sleep_for(targetTime - now);

            if (hasSysAudio) sysAudio.readFrames(kBlock, sysBuf);
            else sysBuf.assign(kBlock * 2, 0.0f);

            if (hasMicAudio) micAudio.readFrames(kBlock, micBuf);
            else micBuf.assign(kBlock * 2, 0.0f);

            if (synthetic && !hasSysAudio) {
                // В синтетическом режиме генерируем тихий синус 440 Гц, чтобы проверить AAC в автотестах
                for (int i = 0; i < kBlock; ++i) {
                    float v = 0.1f * std::sin(2.0f * 3.14159265f * 440.0f * static_cast<float>(samplePts + i) /
                                              WasapiCapture::kSampleRate);
                    sysBuf[i * 2] = sysBuf[i * 2 + 1] = v;
                }
            }

            for (int i = 0; i < kBlock * 2; ++i)
                mixBuf[i] = std::clamp(sysBuf[i] + micBuf[i], -1.0f, 1.0f);

            aPackets.clear();
            audioEncoders[0]->encodeFrame(mixBuf.data(), samplePts, aPackets);
            if (multitrack) {
                audioEncoders[1]->encodeFrame(sysBuf.data(), samplePts, aPackets);
                audioEncoders[2]->encodeFrame(micBuf.data(), samplePts, aPackets);
            }
            for (auto& p : aPackets) buffer.push(std::move(p));
            samplePts += kBlock;
        }
    });

    // --- Цикл кодирования видео ---
    std::vector<uint8_t> local;
    uint64_t localSeq = ~0ULL;
    std::vector<Packet> packets;
    const auto interval = std::chrono::nanoseconds(1'000'000'000LL / fps);
    int64_t lastPts = -1;
    bool hotkeyHeld = false;
    uint64_t lastStat = 0, lastCapFrames = 0;
    double maxEncMs = 0;
    int64_t skipped = 0, encoded = 0, stale = 0;
    int exitCode = 0;

    for (;;) {
        const auto target = start + interval * (lastPts + 1);
        auto now = Clock::now();
        if (target > now) std::this_thread::sleep_for(target - now);
        now = Clock::now();
        const int64_t pts = (now - start) / interval;
        if (pts <= lastPts) continue;
        if (lastPts >= 0) skipped += pts - lastPts - 1;
        lastPts = pts;

        bool fresh = false;
        if (synthetic) {
            local.resize(static_cast<size_t>(capW) * capH * 4);
            for (int y = 0; y < capH; ++y)
                for (int x = 0; x < capW; ++x) {
                    uint8_t* px = &local[(static_cast<size_t>(y) * capW + x) * 4];
                    px[0] = static_cast<uint8_t>(x + pts * 3);
                    px[1] = static_cast<uint8_t>(y + pts);
                    px[2] = static_cast<uint8_t>((x ^ y) + pts * 2);
                    px[3] = 255;
                }
            fresh = true;
        } else {
            std::lock_guard lock(frameMutex);
            if (sharedSeq != localSeq && !sharedFrame.empty()) {
                local = sharedFrame;
                localSeq = sharedSeq;
                fresh = true;
            }
        }
        if (local.empty()) continue;
        if (!fresh) ++stale;

        packets.clear();
        const auto t0 = Clock::now();
        if (!encoder.encode(local.data(), capW * 4, pts, packets)) {
            std::fprintf(stderr, "Ошибка кодирования\n");
            exitCode = 1;
            break;
        }
        const double encMs = std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
        if (encMs > maxEncMs) maxEncMs = encMs;
        ++encoded;
        for (auto& p : packets) buffer.push(std::move(p));

        const double elapsed = std::chrono::duration<double>(now - start).count();
        if (autoSave > 0 && elapsed >= autoSave) {
            save(saveLast);
            break;
        }
        bool hk = keyDown(VK_MENU) && keyDown(VK_F10);
        if (hk && !hotkeyHeld) save(saveLast);
        hotkeyHeld = hk;
        if (keyDown(VK_ESCAPE)) break;

        if (static_cast<uint64_t>(elapsed) != lastStat && static_cast<uint64_t>(elapsed) % 5 == 0) {
            lastStat = static_cast<uint64_t>(elapsed);
            auto st = buffer.stats();
            const uint64_t cf = capFrames.load();
            std::printf("буфер: %.1f с, %.1f МБ | видео: %.0f к/с, кодер макс. %.1f мс, пропуск %lld | "
                        "звук: система %.1f дБ, микр. %.1f дБ\n",
                        st.durationUsec / 1e6, st.bytes / 1048576.0, (cf - lastCapFrames) / 5.0, maxEncMs,
                        static_cast<long long>(skipped), sysAudio.peakDb(), micAudio.peakDb());
            lastCapFrames = cf;
            maxEncMs = 0;
            skipped = encoded = stale = 0;
        }
    }

    running = false;
    if (audioThread.joinable()) audioThread.join();
    if (capThread.joinable()) capThread.join();
    sysAudio.stop();
    micAudio.stop();
    timeEndPeriod(1);
    return exitCode;
}
