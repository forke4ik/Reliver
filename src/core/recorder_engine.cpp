#include "core/recorder_engine.h"
#include "core/game_detector.h"
#include "core/logger.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>

extern "C" {
#include <libavcodec/codec_par.h>
}

using Clock = std::chrono::steady_clock;

namespace reliver {

namespace {

std::string makeFileName(const char* prefix) {
    SYSTEMTIME t;
    GetLocalTime(&t);
    char buf[96];
    std::snprintf(buf, sizeof buf, "%s_%04d-%02d-%02d_%02d-%02d-%02d.mp4", prefix, t.wYear, t.wMonth, t.wDay,
                  t.wHour, t.wMinute, t.wSecond);
    return buf;
}

std::string joinUtf8Path(const std::string& dir, const std::string& file) {
    if (dir.empty()) return file;
    const char back = dir.back();
    if (back == '\\' || back == '/') return dir + file;
    return dir + "\\" + file;
}

void applyChannelLive(WasapiCapture& cap, const AudioChannelConfig& cfg) {
    cap.setVolume(cfg.volume);
    cap.setMuted(cfg.muted || cfg.trackMask == 0);
    cap.setMono(cfg.mono);
    cap.setNoiseGate(cfg.noiseGateEnabled, cfg.noiseGateCloseDb, cfg.noiseGateOpenDb,
                     cfg.noiseGateAttackMs, cfg.noiseGateHoldMs, cfg.noiseGateReleaseMs);
    cap.setClipGuard(cfg.clipGuardEnabled, cfg.clipGuardCeilingDb, cfg.clipGuardReleaseMs);
}

// Запускает кастомный источник: поддерживает как выходные устройства/приложения ("app:...", ID),
// так и входные микрофоны/линейные входы с префиксом "in:<ID>".
bool startFlexibleAudioSource(WasapiCapture& cap, const std::string& rawId) {
    if (rawId.empty() || rawId == "none") return false;
    if (WasapiCapture::isAsioDeviceId(rawId)) {
        return cap.start(AudioDeviceType::InputCapture, rawId);
    }
    if (rawId.rfind("in:", 0) == 0) {
        return cap.start(AudioDeviceType::InputCapture, rawId.substr(3));
    }
    if (rawId.rfind("out:", 0) == 0) {
        return cap.start(AudioDeviceType::OutputLoopback, rawId.substr(4));
    }
    return cap.start(AudioDeviceType::OutputLoopback, rawId);
}

}  // namespace

RecorderEngine::RecorderEngine() {
    sysAudio_.setExcludeProcess("Discord.exe");
    hasSysAudio_ = sysAudio_.start(AudioDeviceType::OutputLoopback, "default");
    hasMicAudio_ = micAudio_.start(AudioDeviceType::InputCapture, "default");
    hasChatAudio_ = chatAudio_.start(AudioDeviceType::OutputLoopback, "app:Discord.exe");
    hasCustomAudio_ = false;
    micAudio_.setMono(true);
}

RecorderEngine::~RecorderEngine() {
    stopReplay();
    sysAudio_.stop();
    micAudio_.stop();
    chatAudio_.stop();
    customAudio_.stop();
}

void RecorderEngine::updateLiveSettings(const AppSettings& s) {
    {
        std::lock_guard lock(settingsMutex_);
        const bool sysChanged = (settings_.sysAudio.deviceId != s.sysAudio.deviceId);
        const bool micChanged = (settings_.micAudio.deviceId != s.micAudio.deviceId);
        const bool chatChanged = (settings_.chatAudio.deviceId != s.chatAudio.deviceId);
        const bool customChanged = (settings_.customAudio.deviceId != s.customAudio.deviceId);
        settings_ = s;
        dxgi_.setTargetWindow(s.captureTarget);
        dxgi_.setHideTelegramNotifications(s.hideTelegramNotifications);

        // Если для чата или кастомного канала выбрано приложение ("app:..."), исключаем его из системного звука
        if (s.chatAudio.deviceId.rfind("app:", 0) == 0) {
            sysAudio_.setExcludeProcess(s.chatAudio.deviceId.substr(4));
        } else if (s.customAudio.deviceId.rfind("app:", 0) == 0) {
            sysAudio_.setExcludeProcess(s.customAudio.deviceId.substr(4));
        } else {
            sysAudio_.setExcludeProcess("Discord.exe");
        }

        if (sysChanged) {
            sysAudio_.stop();
            hasSysAudio_ = startFlexibleAudioSource(sysAudio_, s.sysAudio.deviceId);
        }
        if (micChanged) {
            micAudio_.stop();
            hasMicAudio_ = (s.micAudio.deviceId != "none") &&
                           micAudio_.start(AudioDeviceType::InputCapture, s.micAudio.deviceId);
        }
        if (chatChanged) {
            chatAudio_.stop();
            hasChatAudio_ = startFlexibleAudioSource(chatAudio_, s.chatAudio.deviceId);
        }
        if (customChanged) {
            customAudio_.stop();
            hasCustomAudio_ = startFlexibleAudioSource(customAudio_, s.customAudio.deviceId);
        }
    }

    applyChannelLive(sysAudio_, s.sysAudio);
    applyChannelLive(micAudio_, s.micAudio);
    applyChannelLive(chatAudio_, s.chatAudio);
    applyChannelLive(customAudio_, s.customAudio);

    replayBuffer_.setLimits(static_cast<int64_t>(s.replaySeconds) * 1'000'000LL,
                            static_cast<int64_t>(s.maxBufferMb) * 1024LL * 1024LL);
}

bool RecorderEngine::consumeAutoSwitchedToFullscreen() {
    if (!running_.load()) {
        dxgi_.checkWindowInactivityTimeout();
    }
    if (!dxgi_.consumeAutoSwitchedToFullscreen()) {
        return false;
    }
    std::lock_guard lock(settingsMutex_);
    settings_.captureTarget.clear();
    return true;
}

bool RecorderEngine::startReplay(const AppSettings& settings, std::string* error) {
    stopReplay();
    updateLiveSettings(settings);

    {
        std::lock_guard lock(d3dMutex_);
        if (!dxgi_.init(settings.monitorIndex, settings.captureTarget)) {
            logError("engine", "DXGI monitor capture init failed (monitor=" + std::to_string(settings.monitorIndex) + ")");
            if (error) *error = "Не удалось инициализировать DXGI захват монитора";
            return false;
        }
        capWidth_ = dxgi_.width();
        capHeight_ = dxgi_.height();

        VideoEncoderConfig vcfg;
        vcfg.width = capWidth_;
        vcfg.height = capHeight_;
        vcfg.fps = settings.fps;
        vcfg.bitrateKbps = settings.bitrateMbps * 1000;
        vcfg.keyframeIntervalSec = settings.keyframeIntervalSec;
        vcfg.codec = settings.codec;
        vcfg.backend = settings.backend;
        vcfg.d3d11Device = dxgi_.device();
        vcfg.d3d11Context = dxgi_.context();

        std::string verr;
        if (!videoEncoder_.open(vcfg, &verr)) {
            logError("engine", "VideoEncoder::open failed: " + verr);
            if (error) *error = "Не удалось открыть видеокодировщик: " + verr;
            return false;
        }
        logInfo("engine", "Replay started: " + videoEncoder_.name() + " " + std::to_string(capWidth_) + "x" +
                              std::to_string(capHeight_) + "@" + std::to_string(settings.fps) + "fps " +
                              std::to_string(settings.bitrateMbps) + "Mbps");
    }

    const int numTracks = 4;
    audioEncoders_.clear();
    audioTrackStreams_.clear();
    const char* titles[4] = {"Track 1 - Game/System", "Track 2 - Microphone", "Track 3 - Discord/Chat",
                             "Track 4 - Extra"};
    for (int t = 0; t < numTracks; ++t) {
        auto enc = std::make_unique<AudioEncoder>();
        AudioEncoderConfig acfg;
        acfg.sampleRate = WasapiCapture::kSampleRate;
        acfg.channels = WasapiCapture::kChannels;
        acfg.bitrateKbps = settings.audioBitrateKbps;
        acfg.trackIndex = t;
        std::string aerr;
        if (!enc->open(acfg, &aerr)) {
            logError("engine", "AudioEncoder::open failed (track " + std::to_string(t + 1) + "): " + aerr);
            if (error) *error = "Не удалось открыть аудиокодировщик AAC: " + aerr;
            return false;
        }
        audioTrackStreams_.push_back({enc->parameters(), 1, WasapiCapture::kSampleRate, titles[t]});
        audioEncoders_.push_back(std::move(enc));
    }

    replayBuffer_.clear();
    replayBuffer_.setLimits(static_cast<int64_t>(settings.replaySeconds) * 1'000'000LL,
                            static_cast<int64_t>(settings.maxBufferMb) * 1024LL * 1024LL);

    capFramesCount_.store(0);
    encodedFramesCount_.store(0);
    droppedFramesCount_.store(0);
    captureFps_.store(0.0);
    avgEncodeMs_.store(0.0);

    timeBeginPeriod(1);
    sysAudio_.flushFifo();
    micAudio_.flushFifo();
    chatAudio_.flushFifo();
    customAudio_.flushFifo();
    startTime_ = Clock::now();
    running_.store(true);

    audioThread_ = std::thread(&RecorderEngine::audioLoop, this);
    encThread_ = std::thread(&RecorderEngine::encodeLoop, this);
    return true;
}

void RecorderEngine::stopReplay() {
    if (!running_.exchange(false)) return;
    recording_.store(false);
    if (audioThread_.joinable()) audioThread_.join();
    if (encThread_.joinable()) encThread_.join();
    {
        std::lock_guard lock(d3dMutex_);
        videoEncoder_.close();
        dxgi_.shutdown();
    }
    audioEncoders_.clear();
    timeEndPeriod(1);
}

bool RecorderEngine::saveReplay(int lastSeconds, std::string& outFilePath, std::string* error,
                                void* preferredGameHwnd) {
    if (!running_.load()) {
        if (error) *error = "Буфер повтора не активен";
        return false;
    }

    std::string outDir;
    std::string capTarget;
    bool sortByGame = true;
    int sec = lastSeconds;
    uint8_t activeTracksMask = 0;
    {
        std::lock_guard lock(settingsMutex_);
        outDir = settings_.outputDir;
        capTarget = settings_.captureTarget;
        sortByGame = settings_.sortByGameFolder;
        if (sec <= 0) sec = settings_.replaySeconds;
        auto addCh = [&](const AudioChannelConfig& ch) {
            if (!ch.deviceId.empty() && ch.deviceId != "none" && !ch.muted) {
                activeTracksMask |= ch.trackMask;
            }
        };
        addCh(settings_.sysAudio);
        addCh(settings_.micAudio);
        addCh(settings_.chatAudio);
        addCh(settings_.customAudio);
        if (!settings_.multiTrackAudio) {
            activeTracksMask &= 0x01;
        }
    }
    if (outDir.empty()) {
        const char* p = getenv("USERPROFILE");
        outDir = (std::filesystem::path(p ? p : ".") / "Videos" / "reliver").string();
    }
    const std::string targetDir = resolveOutputSubdir(outDir, sortByGame, capTarget, preferredGameHwnd);

    const int64_t windowUsec = static_cast<int64_t>(sec) * 1'000'000LL;
    auto snap = replayBuffer_.snapshot(windowUsec);
    if (snap.empty()) {
        // Если кодер только что запустился или восстановился и ещё не выдал первый ключевой кадр,
        // принудительно запрашиваем IDR-кадр и ждём до 600 мс вместо ложной ошибки «Буфер ещё пуст»
        videoEncoder_.forceNextKeyframe();
        for (int attempt = 0; attempt < 24 && running_.load() && snap.empty(); ++attempt) {
            std::this_thread::sleep_for(std::chrono::milliseconds(25));
            snap = replayBuffer_.snapshot(windowUsec);
        }
    }
    if (snap.empty()) {
        if (error) *error = "Буфер повтора ещё пуст (подождите пару секунд)";
        return false;
    }

    auto filteredTracks = audioTrackStreams_;
    for (size_t t = 0; t < filteredTracks.size(); ++t) {
        if ((activeTracksMask & static_cast<uint8_t>(1u << t)) == 0) {
            filteredTracks[t].params = nullptr;
        }
    }

    AVCodecParameters* vParCopy = avcodec_parameters_alloc();
    int vTbNum = 1, vTbDen = 60;
    {
        std::lock_guard lock(d3dMutex_);
        if (!videoEncoder_.parameters() || !vParCopy ||
            avcodec_parameters_copy(vParCopy, videoEncoder_.parameters()) < 0) {
            if (vParCopy) avcodec_parameters_free(&vParCopy);
            if (error) *error = "Видеокодировщик ещё инициализируется";
            return false;
        }
        vTbNum = videoEncoder_.timebaseNum();
        vTbDen = videoEncoder_.timebaseDen();
    }

    outFilePath = joinUtf8Path(targetDir, makeFileName("Replay"));
    const bool ok = saveReplayMp4(outFilePath, snap, vParCopy, vTbNum, vTbDen, filteredTracks, error);
    avcodec_parameters_free(&vParCopy);
    if (ok) {
        logInfo("engine", "Saved replay MP4: " + outFilePath);
        // Сбрасываем буфер повтора и запрашиваем ключевой кадр, чтобы таймер начинался с 00:00
        // и следующий повтор не записывал повторно уже сохранённый фрагмент
        replayBuffer_.clear();
        videoEncoder_.forceNextKeyframe();
    }
    return ok;
}

bool RecorderEngine::startRecording() {
    if (!running_.load()) return false;
    std::lock_guard lock(recMutex_);
    recPackets_.clear();
    recStartUsec_ = std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - startTime_).count();
    recording_.store(true);
    videoEncoder_.forceNextKeyframe();
    return true;
}

bool RecorderEngine::stopRecording(std::string& outFilePath, std::string* error, void* preferredGameHwnd) {
    if (!recording_.exchange(false)) {
        if (error) *error = "Запись не велась";
        return false;
    }

    std::vector<Packet> pkts;
    {
        std::lock_guard lock(recMutex_);
        pkts.swap(recPackets_);
    }

    size_t startIdx = 0;
    while (startIdx < pkts.size() && !(pkts[startIdx].type == Packet::Type::Video && pkts[startIdx].keyframe))
        ++startIdx;
    if (startIdx >= pkts.size()) {
        if (error) *error = "Слишком короткая запись (нет ключевого кадра)";
        return false;
    }
    const int64_t vStart = pkts[startIdx].dtsUsec;
    std::vector<Packet> trimmed;
    for (size_t i = startIdx; i < pkts.size(); ++i)
        if (pkts[i].dtsUsec >= vStart) trimmed.push_back(std::move(pkts[i]));
    std::stable_sort(trimmed.begin(), trimmed.end(),
                     [](const Packet& a, const Packet& b) { return a.dtsUsec < b.dtsUsec; });

    std::string outDir;
    std::string capTarget;
    bool sortByGame = true;
    uint8_t activeTracksMask = 0;
    {
        std::lock_guard lock(settingsMutex_);
        outDir = settings_.outputDir;
        capTarget = settings_.captureTarget;
        sortByGame = settings_.sortByGameFolder;
        auto addCh = [&](const AudioChannelConfig& ch) {
            if (!ch.deviceId.empty() && ch.deviceId != "none" && !ch.muted) {
                activeTracksMask |= ch.trackMask;
            }
        };
        addCh(settings_.sysAudio);
        addCh(settings_.micAudio);
        addCh(settings_.chatAudio);
        addCh(settings_.customAudio);
        if (!settings_.multiTrackAudio) {
            activeTracksMask &= 0x01;
        }
    }
    if (outDir.empty()) {
        const char* p = getenv("USERPROFILE");
        outDir = (std::filesystem::path(p ? p : ".") / "Videos" / "reliver").string();
    }
    const std::string targetDir = resolveOutputSubdir(outDir, sortByGame, capTarget, preferredGameHwnd);

    auto filteredTracks = audioTrackStreams_;
    for (size_t t = 0; t < filteredTracks.size(); ++t) {
        if ((activeTracksMask & static_cast<uint8_t>(1u << t)) == 0) {
            filteredTracks[t].params = nullptr;
        }
    }

    AVCodecParameters* vParCopy = avcodec_parameters_alloc();
    int vTbNum = 1, vTbDen = 60;
    {
        std::lock_guard lock(d3dMutex_);
        if (!videoEncoder_.parameters() || !vParCopy ||
            avcodec_parameters_copy(vParCopy, videoEncoder_.parameters()) < 0) {
            if (vParCopy) avcodec_parameters_free(&vParCopy);
            if (error) *error = "Видеокодировщик недоступен";
            return false;
        }
        vTbNum = videoEncoder_.timebaseNum();
        vTbDen = videoEncoder_.timebaseDen();
    }

    outFilePath = joinUtf8Path(targetDir, makeFileName("Record"));
    const bool ok = saveReplayMp4(outFilePath, trimmed, vParCopy, vTbNum, vTbDen, filteredTracks, error);
    avcodec_parameters_free(&vParCopy);
    if (ok) {
        // Сбрасываем буфер и таймер после успешной записи, чтобы не записывать одно и то же
        replayBuffer_.clear();
        videoEncoder_.forceNextKeyframe();
    }
    return ok;
}

bool RecorderEngine::getLatestFrame(std::vector<uint8_t>& bgra, int& width, int& height) {
    std::lock_guard lock(d3dMutex_);
    if (capWidth_ <= 0 || capHeight_ <= 0 || !dxgi_.hasGpuFrame()) return false;
    if (!dxgi_.readbackBgra(bgra)) return false;
    width = capWidth_;
    height = capHeight_;
    return true;
}

EngineTelemetry RecorderEngine::telemetry() const {
    EngineTelemetry t;
    t.replayActive = running_.load();
    t.recordingActive = recording_.load();
    t.width = capWidth_;
    t.height = capHeight_;
    {
        std::lock_guard lock(settingsMutex_);
        t.targetFps = settings_.fps;
    }
    t.captureFps = captureFps_.load();
    t.avgEncodeMs = avgEncodeMs_.load();
    t.encodedFrames = encodedFramesCount_.load();
    t.droppedFrames = droppedFramesCount_.load();

    auto st = replayBuffer_.stats();
    t.bufferDurationSec = st.durationUsec / 1e6;
    t.bufferSizeMb = st.bytes / (1024.0 * 1024.0);

    if (t.recordingActive) {
        const int64_t nowUsec =
            std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - startTime_).count();
        t.recordingDurationSec = std::max(0.0, (nowUsec - recStartUsec_) / 1e6);
    }

    t.encoderName = videoEncoder_.name();
    t.adapterName = dxgi_.adapterName();
    t.sysPeakDb = sysAudio_.peakDb();
    t.micPeakDb = micAudio_.peakDb();
    t.chatPeakDb = chatAudio_.peakDb();
    t.customPeakDb = customAudio_.peakDb();
    t.micLimiterGrDb = micAudio_.limiterGrDb();
    return t;
}

void RecorderEngine::audioLoop() {
    try {
        constexpr int kBlock = AudioEncoder::kFrameSamples;
        int64_t samplePts = 0;
        std::vector<float> sysBuf, micBuf, chatBuf, customBuf;
        std::vector<float> trackBuf(kBlock * 2);
        std::vector<Packet> aPackets;

        while (running_.load()) {
            const auto targetTime = startTime_ + std::chrono::nanoseconds(
                                                     (samplePts + kBlock) * 1'000'000'000LL / WasapiCapture::kSampleRate);
            const auto now = Clock::now();
            if (targetTime > now) std::this_thread::sleep_for(targetTime - now);

            if (hasSysAudio_) sysAudio_.readFrames(kBlock, sysBuf);
            else sysBuf.assign(kBlock * 2, 0.0f);

            if (hasMicAudio_) micAudio_.readFrames(kBlock, micBuf);
            else micBuf.assign(kBlock * 2, 0.0f);

            if (hasChatAudio_) chatAudio_.readFrames(kBlock, chatBuf);
            else chatBuf.assign(kBlock * 2, 0.0f);

            if (hasCustomAudio_) customAudio_.readFrames(kBlock, customBuf);
            else customBuf.assign(kBlock * 2, 0.0f);

            uint8_t sysMask = 0, micMask = 0, chatMask = 0, customMask = 0;
            uint8_t globalMask = 0x0F;
            bool mixClipGuard = false;
            {
                std::lock_guard lock(settingsMutex_);
                globalMask = settings_.multiTrackAudio ? 0x0F : 0x01;
                mixClipGuard = settings_.micAudio.clipGuardEnabled || settings_.sysAudio.clipGuardEnabled;
                if (!settings_.sysAudio.deviceId.empty() && settings_.sysAudio.deviceId != "none" && !settings_.sysAudio.muted)
                    sysMask = settings_.sysAudio.trackMask & globalMask;
                if (!settings_.micAudio.deviceId.empty() && settings_.micAudio.deviceId != "none" && !settings_.micAudio.muted)
                    micMask = settings_.micAudio.trackMask & globalMask;
                if (!settings_.chatAudio.deviceId.empty() && settings_.chatAudio.deviceId != "none" && !settings_.chatAudio.muted)
                    chatMask = settings_.chatAudio.trackMask & globalMask;
                if (!settings_.customAudio.deviceId.empty() && settings_.customAudio.deviceId != "none" && !settings_.customAudio.muted)
                    customMask = settings_.customAudio.trackMask & globalMask;
            }

            aPackets.clear();
            for (size_t t = 0; t < audioEncoders_.size(); ++t) {
                const uint8_t bit = static_cast<uint8_t>(1u << t);
                const bool addSys = hasSysAudio_ && ((sysMask & bit) != 0);
                const bool addMic = hasMicAudio_ && ((micMask & bit) != 0);
                const bool addChat = hasChatAudio_ && ((chatMask & bit) != 0);
                const bool addCustom = hasCustomAudio_ && ((customMask & bit) != 0);

                if (!addSys && !addMic && !addChat && !addCustom) {
                    continue;
                }

                const int activeSources = (addSys ? 1 : 0) + (addMic ? 1 : 0) + (addChat ? 1 : 0) + (addCustom ? 1 : 0);
                for (int i = 0; i < kBlock * 2; ++i) {
                    float s = 0.0f;
                    if (addSys) s += sysBuf[i];
                    if (addMic) s += micBuf[i];
                    if (addChat) s += chatBuf[i];
                    if (addCustom) s += customBuf[i];
                    if (mixClipGuard && activeSources > 1) {
                        // Мягкий антиклиппинг на суммирующей шине (порог -0.5 дБ),
                        // чтобы сумма игры + Discord + голоса не хрипела на пиках
                        constexpr float kKnee = 0.85f;
                        constexpr float kCeil = 0.944f;
                        const float ax = std::fabs(s);
                        if (ax > kKnee) {
                            const float shaped = kKnee + (kCeil - kKnee) * std::tanh((ax - kKnee) / (kCeil - kKnee));
                            s = (s < 0.0f) ? -shaped : shaped;
                        }
                    } else {
                        s = std::clamp(s, -1.0f, 1.0f);
                    }
                    trackBuf[i] = s;
                }
                audioEncoders_[t]->encodeFrame(trackBuf.data(), samplePts, aPackets);
            }

            for (auto& p : aPackets) {
                if (recording_.load()) {
                    std::lock_guard lock(recMutex_);
                    recPackets_.push_back(p);
                }
                replayBuffer_.push(std::move(p));
            }
            samplePts += kBlock;
        }
    } catch (...) {
    }
}

void RecorderEngine::encodeLoop() {
    try {
        int fps = 60;
        {
            std::lock_guard lock(settingsMutex_);
            fps = std::max(1, settings_.fps);
        }
        const auto interval = std::chrono::nanoseconds(1'000'000'000LL / fps);
        int64_t lastPts = -1;
        std::vector<uint8_t> fallbackBgra;
        std::vector<Packet> vPackets;
        double emaEncMs = 0.0;
        auto fpsTimer = Clock::now();
        uint64_t framesSinceTimer = 0;
        int consecutiveEncodeFailures = 0;
        int hwZeroCopyFailures = 0;

        while (running_.load()) {
            const auto target = startTime_ + interval * (lastPts + 1);
            auto now = Clock::now();
            if (target > now) std::this_thread::sleep_for(target - now);
            now = Clock::now();

            const int64_t pts = (now - startTime_) / interval;
            if (pts <= lastPts) continue;
            if (lastPts >= 0 && pts - lastPts > 1)
                droppedFramesCount_.fetch_add(static_cast<uint64_t>(pts - lastPts - 1));
            lastPts = pts;

            vPackets.clear();
            const auto t0 = Clock::now();
            bool encodeOk = false;
            bool hasFrame = false;
            bool needReinitDxgi = false;

            {
                std::lock_guard lock(d3dMutex_);
                const unsigned timeoutMs = dxgi_.hasGpuFrame() ? 0 : 35;
                const auto capRes = dxgi_.acquireGpu(timeoutMs);
                if (capRes == DxgiCapture::Result::NewFrame) {
                    ++capFramesCount_;
                    ++framesSinceTimer;
                } else if (capRes == DxgiCapture::Result::Error || dxgi_.isDeviceLost()) {
                    needReinitDxgi = true;
                }
                hasFrame = dxgi_.hasGpuFrame();
                if (hasFrame && !needReinitDxgi && videoEncoder_.isOpen()) {
                    if (videoEncoder_.isHardwareTextureMode()) {
                        encodeOk = videoEncoder_.encodeTexture(dxgi_.context(), dxgi_.gpuTexture(), pts, vPackets);
                        if (!encodeOk && !dxgi_.isDeviceLost()) {
                            ++hwZeroCopyFailures;
                        }
                    } else {
                        if (dxgi_.readbackBgra(fallbackBgra)) {
                            encodeOk = videoEncoder_.encode(fallbackBgra.data(), capWidth_ * 4, pts, vPackets);
                        } else {
                            encodeOk = false;
                        }
                    }
                }
            }

            const double dtFps = std::chrono::duration<double>(now - fpsTimer).count();
            if (dtFps >= 1.0) {
                captureFps_.store(framesSinceTimer / dtFps);
                framesSinceTimer = 0;
                fpsTimer = now;
            }

            if (!encodeOk || needReinitDxgi || !videoEncoder_.isOpen() || !hasFrame) {
                ++consecutiveEncodeFailures;
                if (consecutiveEncodeFailures == 1 || consecutiveEncodeFailures == 5) {
                    logWarn("engine", "Capture/encoder recovery triggered (failures=" +
                                          std::to_string(consecutiveEncodeFailures) +
                                          ", reinitDxgi=" + std::to_string(needReinitDxgi ? 1 : 0) + ")");
                }
                // При сбросе видеокарты, переключении разрешения игры или ошибке кодера —
                // СНАЧАЛА закрываем кодер (чтобы освободить ссылки AMF/NVENC на старый D3D11Device),
                // и только затем пересоздаём DXGI и открываем кодер заново!
                std::lock_guard lock(d3dMutex_);
                videoEncoder_.close();

                AppSettings s;
                {
                    std::lock_guard slock(settingsMutex_);
                    s = settings_;
                }

                if (needReinitDxgi || dxgi_.isDeviceLost() || consecutiveEncodeFailures >= 3 || !dxgi_.hasGpuFrame()) {
                    if (!dxgi_.init(s.monitorIndex, s.captureTarget)) {
                        std::this_thread::sleep_for(std::chrono::milliseconds(100));
                        continue;
                    }
                    dxgi_.setHideTelegramNotifications(s.hideTelegramNotifications);
                    capWidth_ = dxgi_.width();
                    capHeight_ = dxgi_.height();
                }

                VideoEncoderConfig vcfg;
                vcfg.width = capWidth_;
                vcfg.height = capHeight_;
                vcfg.fps = s.fps;
                vcfg.bitrateKbps = s.bitrateMbps * 1000;
                vcfg.keyframeIntervalSec = s.keyframeIntervalSec;
                vcfg.codec = s.codec;
                vcfg.backend = s.backend;
                vcfg.allowZeroCopy = (hwZeroCopyFailures < 2);
                vcfg.d3d11Device = dxgi_.device();
                vcfg.d3d11Context = dxgi_.context();

                if (videoEncoder_.open(vcfg, nullptr)) {
                    videoEncoder_.forceNextKeyframe();
                } else {
                    std::this_thread::sleep_for(std::chrono::milliseconds(50));
                }
                continue;
            }

            consecutiveEncodeFailures = 0;

            const double encMs = std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
            emaEncMs = (emaEncMs == 0.0) ? encMs : (emaEncMs * 0.9 + encMs * 0.1);
            avgEncodeMs_.store(emaEncMs);
            ++encodedFramesCount_;

            for (auto& p : vPackets) {
                if (recording_.load()) {
                    std::lock_guard lock(recMutex_);
                    recPackets_.push_back(p);
                }
                replayBuffer_.push(std::move(p));
            }
        }
    } catch (...) {
    }
}

}  // namespace reliver
