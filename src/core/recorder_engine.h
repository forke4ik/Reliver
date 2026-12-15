#pragma once
// Движок захвата, кодирования, буфера мгновенного повтора и записи для UI Reliver.

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "core/audio_encoder.h"
#include "core/dxgi_capture.h"
#include "core/mp4_writer.h"
#include "core/replay_buffer.h"
#include "core/settings.h"
#include "core/video_encoder.h"
#include "core/wasapi_capture.h"

namespace reliver {

struct EngineTelemetry {
    bool replayActive = false;
    bool recordingActive = false;
    int width = 0;
    int height = 0;
    int targetFps = 60;
    double captureFps = 0.0;
    double avgEncodeMs = 0.0;
    uint64_t encodedFrames = 0;
    uint64_t droppedFrames = 0;
    double bufferDurationSec = 0.0;
    double bufferSizeMb = 0.0;
    double recordingDurationSec = 0.0;
    std::string encoderName;
    std::string adapterName;

    // Пиковые уровни звука в дБ (-60 .. 0) для 4 источников микшера
    float sysPeakDb = -60.0f;
    float micPeakDb = -60.0f;
    float chatPeakDb = -60.0f;
    float customPeakDb = -60.0f;
    float micLimiterGrDb = 0.0f;  // подавление перегруза антиклиппинга микрофона в дБ (<= 0.0)
};

class RecorderEngine {
public:
    RecorderEngine();
    ~RecorderEngine();
    RecorderEngine(const RecorderEngine&) = delete;
    RecorderEngine& operator=(const RecorderEngine&) = delete;

    // Запуск и остановка фонового конвейера (захват + буфер повтора)
    bool startReplay(const AppSettings& settings, std::string* error = nullptr);
    void stopReplay();
    bool isReplayActive() const { return running_.load(); }

    // Сохранить буфер повтора в MP4 (возвращает путь к файлу при успехе)
    bool saveReplay(int lastSeconds, std::string& outFilePath, std::string* error = nullptr,
                    void* preferredGameHwnd = nullptr);

    // Обычная запись (параллельно с буфером повтора использует те же закодированные пакеты)
    bool startRecording();
    bool stopRecording(std::string& outFilePath, std::string* error = nullptr,
                       void* preferredGameHwnd = nullptr);
    bool isRecording() const { return recording_.load(); }

    // Обновление параметров микшера и лимитов буфера на лету без перезапуска кодировщика
    void updateLiveSettings(const AppSettings& settings);

    // Возвращает true один раз, если окно захвата было неактивно 10 минут и захват автоматически переключился на «Весь экран»
    bool consumeAutoSwitchedToFullscreen();

    // Снятие последнего кадра (BGRA) для живого предпросмотра или скриншота (Zero-Copy readback по запросу)
    bool getLatestFrame(std::vector<uint8_t>& bgra, int& width, int& height);

    EngineTelemetry telemetry() const;

    // Статус аудиоисточника: 0 = Игра/Система, 1 = Микрофон, 2 = Discord/Связь, 3 = Кастомный
    std::string audioSourceStatus(int channel) const {
        switch (channel) {
            case 0: return sysAudio_.statusText();
            case 1: return micAudio_.statusText();
            case 2: return chatAudio_.statusText();
            default: return customAudio_.statusText();
        }
    }

private:
    void audioLoop();
    void encodeLoop();

    AppSettings settings_;
    mutable std::mutex settingsMutex_;

    mutable std::mutex d3dMutex_;
    DxgiCapture dxgi_;
    WasapiCapture sysAudio_;
    WasapiCapture micAudio_;
    WasapiCapture chatAudio_;
    WasapiCapture customAudio_;
    bool hasSysAudio_ = false;
    bool hasMicAudio_ = false;
    bool hasChatAudio_ = false;
    bool hasCustomAudio_ = false;

    VideoEncoder videoEncoder_;
    std::vector<std::unique_ptr<AudioEncoder>> audioEncoders_;
    std::vector<AudioTrackStream> audioTrackStreams_;
    ReplayBuffer replayBuffer_;

    // Пакеты для обычной записи (Начать / Остановить запись)
    mutable std::mutex recMutex_;
    std::vector<Packet> recPackets_;
    std::atomic<bool> recording_{false};
    int64_t recStartUsec_ = 0;

    int capWidth_ = 0;
    int capHeight_ = 0;

    std::atomic<bool> running_{false};
    std::thread audioThread_;
    std::thread encThread_;

    std::chrono::steady_clock::time_point startTime_;
    std::atomic<uint64_t> capFramesCount_{0};
    std::atomic<uint64_t> encodedFramesCount_{0};
    std::atomic<uint64_t> droppedFramesCount_{0};
    std::atomic<double> captureFps_{0.0};
    std::atomic<double> avgEncodeMs_{0.0};
};

}  // namespace reliver
