#pragma once
// Захват звука через WASAPI:
// 1. Системный звук (OutputLoopback — всё устройство или с исключением процесса чата через Process Loopback).
// 2. Микрофон (InputCapture — с поддержкой сведения в Моно для XLR-карт Focusrite и фильтра «Пропускной уровень шума» как в OBS).
// 3. Отдельное окно / приложение (deviceId = "app:Discord.exe" и т.п. через Windows 10/11 Process Loopback).
// Все источники приводятся через libswresample к единому формату: 48000 Гц, стерео, float (interleaved).

#include <atomic>
#include <cstdint>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace reliver {

enum class AudioDeviceType {
    OutputLoopback,  // Системный звук / динамики / приложение ("app:Discord.exe")
    InputCapture     // Микрофон / линейный вход
};

struct AudioDeviceInfo {
    std::string id;    // "default", "none", ID устройства WASAPI или "app:ИмяПроцесса.exe"
    std::string name;  // понятное имя (UTF-8)
    AudioDeviceType type = AudioDeviceType::OutputLoopback;
    bool isDefault = false;
};

class WasapiCapture {
public:
    static constexpr int kSampleRate = 48000;
    static constexpr int kChannels = 2;

    WasapiCapture() = default;
    ~WasapiCapture();
    WasapiCapture(const WasapiCapture&) = delete;
    WasapiCapture& operator=(const WasapiCapture&) = delete;

    static std::vector<AudioDeviceInfo> listDevices(AudioDeviceType type);

    // Список окон/приложений для пооконного захвата звука (Discord.exe, браузеры, игры и т.д.).
    static std::vector<AudioDeviceInfo> listApplicationTargets();

    // Находит корневой PID дерева процессов по имени .exe (например, "Discord.exe"), либо 0 если не запущен.
    static uint32_t findRootProcessIdByName(const std::string& exeName);

    // Для канала системного звука: исключить звук указанного процесса (например, "Discord.exe"),
    // чтобы звук Discord писался только в свою дорожку и не двоился в общем миксе.
    void setExcludeProcess(const std::string& exeName);
    std::string excludeProcess() const;

    // deviceId = "" или "default" — устройство по умолчанию, либо "app:Discord.exe" — захват отдельного приложения.
    bool start(AudioDeviceType type, const std::string& deviceId = "default", std::string* error = nullptr);
    void stop();

    bool isRunning() const { return running_.load(); }
    const std::string& deviceName() const { return deviceName_; }

    void setVolume(float linear) { volume_.store(linear); }  // 1.0f = 0 dB
    float volume() const { return volume_.load(); }

    void setMuted(bool muted) { muted_.store(muted); }
    bool isMuted() const { return muted_.load(); }

    // Сведение в моно: берёт сумму L+R (удобно для одноканальных XLR-карт вроде Focusrite, где микрофон в левом канале).
    void setMono(bool mono) { mono_.store(mono); }
    bool isMono() const { return mono_.load(); }

    // Фильтр «Пропускной уровень шума» (Noise Gate как в OBS Studio):
    // - closeDb: Нижний порог (Порог закрытия, дБ, по умолчанию -32 dB)
    // - openDb:  Верхний порог (Порог открытия, дБ, по умолчанию -26 dB)
    // - attackMs:  Время атаки (мс, по умолчанию 25 мс)
    // - holdMs:    Время удержания (мс, по умолчанию 200 мс)
    // - releaseMs: Время затухания (мс, по умолчанию 150 мс)
    void setNoiseGate(bool enabled, float closeDb, float openDb,
                      int attackMs = 25, int holdMs = 200, int releaseMs = 150) {
        gateEnabled_.store(enabled);
        gateCloseDb_.store(closeDb);
        gateOpenDb_.store(openDb);
        gateAttackMs_.store(attackMs);
        gateHoldMs_.store(holdMs);
        gateReleaseMs_.store(releaseMs);
    }

    // Обратная совместимость для одиночного порога
    void setNoiseGateDb(float thresholdDb) {
        const bool en = thresholdDb > -59.0f;
        gateEnabled_.store(en);
        if (en) {
            gateOpenDb_.store(thresholdDb);
            gateCloseDb_.store(thresholdDb - 6.0f);
        }
    }
    float noiseGateDb() const { return gateEnabled_.load() ? gateOpenDb_.load() : -60.0f; }

    // Фильтр защиты от клиппинга (мягкий стерео-связанный пиковый лимитер + soft-clipper):
    // - ceilingDb: потолок уровня (-12.0 .. -0.5 дБ, по умолчанию -1.5 дБ)
    // - releaseMs: время восстановления (20 .. 300 мс, по умолчанию 60 мс)
    void setClipGuard(bool enabled, float ceilingDb = -1.5f, int releaseMs = 60) {
        clipGuardEnabled_.store(enabled);
        clipGuardCeilingDb_.store(ceilingDb);
        clipGuardReleaseMs_.store(releaseMs);
    }
    bool isClipGuardEnabled() const { return clipGuardEnabled_.load(); }
    // Текущее подавление перегруза лимитером в дБ (0.0 = без подавления, < 0.0 = активно сдерживает пики)
    float limiterGrDb() const { return limiterGrDb_.load(); }

    // Текущий пиковый уровень сигнала в дБ (-60.0 .. 0.0) ПОСЛЕ применения всех фильтров (гейта, громкости, лимитера).
    float peakDb() const { return peakDb_.load(); }

    // Обработка блока сэмплов DSP-цепочкой (громкость -> моно -> Noise Gate -> Защита от клиппинга).
    void processAudioBlock(float* interleaved, size_t numFrames);

    // Прямой захват с ASIO-драйвера (минуя микшер и обработку Windows).
    // deviceId формата "asio:<Имя драйвера>|<каналы>", где каналы: "1", "2" или "12" (стерео 1+2).
    static std::vector<AudioDeviceInfo> listAsioInputs();
    static bool isAsioDeviceId(const std::string& id) { return id.rfind("asio:", 0) == 0; }

    // Прямой ядерный захват WDM-KS (Kernel Streaming, ksuser.dll) для обычных USB-микрофонов без ASIO-драйверов:
    // обращается напрямую к WDM-фильтру драйвера (usbaudio.sys / portcls.sys) в обход WASAPI и системной обработки.
    // deviceId формата "wdmks:<EndpointId>" или "wdmks:default".
    static std::vector<AudioDeviceInfo> listWdmKsInputs();
    static bool isWdmKsDeviceId(const std::string& id) { return id.rfind("wdmks:", 0) == 0; }

    // Человекочитаемый статус источника (для ASIO / WDM-KS / RAW: частота, буфер, режим обхода или текст ошибки).
    std::string statusText() const {
        std::lock_guard lock(statusMutex_);
        return statusText_;
    }

    // Сброс накопленных сэмплов в очереди (вызывается в момент старта таймера записи для точной синхронизации с видео).
    void flushFifo();

    // Читает ровно `frames` стерео-сэмплов (frames * 2 float'ов) в `outInterleaved`.
    void readFrames(int frames, std::vector<float>& outInterleaved);

private:
    void captureThreadFunc();
    void asioThreadFunc();   // реализован в asio_capture.cpp
    void wdmksThreadFunc();  // реализован в wdmks_capture.cpp (прямой WDM-KS в обход WASAPI)
    bool runRawEndpointCaptureLoop(const std::string& endpointId, const std::string& statusPrefix);
    void pushToFifo(const float* interleaved, size_t sampleCount);
    void setStatus(const std::string& s) {
        std::lock_guard lock(statusMutex_);
        statusText_ = s;
    }

    mutable std::mutex statusMutex_;
    std::string statusText_;

    AudioDeviceType type_ = AudioDeviceType::OutputLoopback;
    std::string deviceId_;
    std::string deviceName_;
    mutable std::mutex excludeMutex_;
    std::string excludeProcess_;

    std::atomic<bool> running_{false};
    std::atomic<bool> initDone_{false};
    bool initOk_ = false;
    std::string initError_;
    std::thread thread_;

    std::atomic<float> volume_{1.0f};
    std::atomic<bool> muted_{false};
    std::atomic<bool> mono_{false};

    // Атомарные параметры фильтра «Пропускной уровень шума» (как в OBS)
    std::atomic<bool> gateEnabled_{false};
    std::atomic<float> gateCloseDb_{-32.0f};
    std::atomic<float> gateOpenDb_{-26.0f};
    std::atomic<int> gateAttackMs_{25};
    std::atomic<int> gateHoldMs_{200};
    std::atomic<int> gateReleaseMs_{150};

    // Внутреннее состояние огибающей гейта (используется в потоке захвата)
    float gateEnv_ = 0.0f;
    float gateGain_ = 1.0f;
    bool gateIsOpen_ = false;
    int gateHoldSamplesLeft_ = 0;

    // Атомарные параметры и состояние фильтра защиты от клиппинга (Anti-Clipping Limiter)
    std::atomic<bool> clipGuardEnabled_{false};
    std::atomic<float> clipGuardCeilingDb_{-1.5f};
    std::atomic<int> clipGuardReleaseMs_{60};
    float limiterGain_ = 1.0f;
    std::atomic<float> limiterGrDb_{0.0f};

    std::atomic<float> peakDb_{-60.0f};

    mutable std::mutex fifoMutex_;
    std::deque<float> fifo_;  // interleaved L, R, L, R...
    // Держим максимум ~60 мс (меньше 3 AAC-фреймов), чтобы звук никогда не отставал от видео.
    static constexpr size_t kMaxFifoSamples = (kSampleRate * kChannels * 6) / 100;
};

}  // namespace reliver
