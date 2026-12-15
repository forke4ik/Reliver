// Прямой захват звука через ASIO (Steinberg Audio Stream Input/Output).
//
// Работает напрямую с COM-объектом ASIO-драйвера звуковой карты (например, "Focusrite USB ASIO"),
// полностью минуя аудиостек Windows (микшер, APO-эффекты, AGC, ресемплинг WASAPI).
// SDK Steinberg не требуется: ниже описан стабильный бинарный интерфейс IASIO (ABI), который
// драйверы экспортируют через COM (HKLM\SOFTWARE\ASIO\<Имя>\CLSID).
//
// Поток данных:
//   драйвер --bufferSwitch()--> конвертация Int32/Int24/Float -> float --> rawRing (частота драйвера)
//   рабочий поток --> libswresample -> 48 кГц стерео --> processAudioBlock (громкость/гейт/лимитер) --> FIFO

#include "core/wasapi_capture.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <objbase.h>

extern "C" {
#include <libavutil/channel_layout.h>
#include <libavutil/samplefmt.h>
#include <libswresample/swresample.h>
}

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <vector>

namespace reliver {

namespace {

// ---------------- Бинарный интерфейс ASIO 2.x ----------------
using ASIOBool = long;
using ASIOError = long;
using ASIOSampleRate = double;
using ASIOSampleType = long;

constexpr ASIOError ASE_OK = 0;
constexpr ASIOError ASE_SUCCESS = 0x3f4847a0;

struct ASIOSamples { unsigned long hi, lo; };
struct ASIOTimeStamp { unsigned long hi, lo; };

struct ASIOClockSource {
    long index;
    long associatedChannel;
    long associatedGroup;
    ASIOBool isCurrentSource;
    char name[32];
};

struct ASIOChannelInfo {
    long channel;
    ASIOBool isInput;
    ASIOBool isActive;
    long channelGroup;
    ASIOSampleType type;
    char name[32];
};

struct ASIOBufferInfo {
    ASIOBool isInput;
    long channelNum;
    void* buffers[2];
};

struct ASIOTime;  // не используем содержимое — только пробрасываем указатель обратно

struct ASIOCallbacks {
    void (*bufferSwitch)(long doubleBufferIndex, ASIOBool directProcess);
    void (*sampleRateDidChange)(ASIOSampleRate sRate);
    long (*asioMessage)(long selector, long value, void* message, double* opt);
    ASIOTime* (*bufferSwitchTimeInfo)(ASIOTime* params, long doubleBufferIndex, ASIOBool directProcess);
};

struct IASIO : public IUnknown {
    virtual ASIOBool init(void* sysHandle) = 0;
    virtual void getDriverName(char* name) = 0;
    virtual long getDriverVersion() = 0;
    virtual void getErrorMessage(char* string) = 0;
    virtual ASIOError start() = 0;
    virtual ASIOError stop() = 0;
    virtual ASIOError getChannels(long* numInputChannels, long* numOutputChannels) = 0;
    virtual ASIOError getLatencies(long* inputLatency, long* outputLatency) = 0;
    virtual ASIOError getBufferSize(long* minSize, long* maxSize, long* preferredSize, long* granularity) = 0;
    virtual ASIOError canSampleRate(ASIOSampleRate sampleRate) = 0;
    virtual ASIOError getSampleRate(ASIOSampleRate* sampleRate) = 0;
    virtual ASIOError setSampleRate(ASIOSampleRate sampleRate) = 0;
    virtual ASIOError getClockSources(ASIOClockSource* clocks, long* numSources) = 0;
    virtual ASIOError setClockSource(long reference) = 0;
    virtual ASIOError getSamplePosition(ASIOSamples* sPos, ASIOTimeStamp* tStamp) = 0;
    virtual ASIOError getChannelInfo(ASIOChannelInfo* info) = 0;
    virtual ASIOError createBuffers(ASIOBufferInfo* bufferInfos, long numChannels, long bufferSize,
                                    ASIOCallbacks* callbacks) = 0;
    virtual ASIOError disposeBuffers() = 0;
    virtual ASIOError controlPanel() = 0;
    virtual ASIOError future(long selector, void* opt) = 0;
    virtual ASIOError outputReady() = 0;
};

// Форматы сэмплов ASIO (little-endian)
enum : long {
    ASIOSTInt16LSB = 16,
    ASIOSTInt24LSB = 17,
    ASIOSTInt32LSB = 18,
    ASIOSTFloat32LSB = 19,
    ASIOSTFloat64LSB = 20,
    ASIOSTInt32LSB16 = 24,
    ASIOSTInt32LSB18 = 25,
    ASIOSTInt32LSB20 = 26,
    ASIOSTInt32LSB24 = 27,
};

// Селекторы asioMessage
enum : long {
    kAsioSelectorSupported = 1,
    kAsioEngineVersion = 2,
    kAsioResetRequest = 3,
    kAsioBufferSizeChange = 4,
    kAsioResyncRequest = 5,
    kAsioLatenciesChanged = 6,
    kAsioSupportsTimeInfo = 7,
};

const char* sampleTypeName(long t) {
    switch (t) {
        case ASIOSTInt16LSB: return "Int16";
        case ASIOSTInt24LSB: return "Int24";
        case ASIOSTInt32LSB: return "Int32";
        case ASIOSTFloat32LSB: return "Float32";
        case ASIOSTFloat64LSB: return "Float64";
        case ASIOSTInt32LSB16: return "Int32(16)";
        case ASIOSTInt32LSB18: return "Int32(18)";
        case ASIOSTInt32LSB20: return "Int32(20)";
        case ASIOSTInt32LSB24: return "Int32(24)";
        default: return "?";
    }
}

bool isSupportedSampleType(long t) {
    switch (t) {
        case ASIOSTInt16LSB: case ASIOSTInt24LSB: case ASIOSTInt32LSB: case ASIOSTFloat32LSB:
        case ASIOSTFloat64LSB: case ASIOSTInt32LSB16: case ASIOSTInt32LSB18: case ASIOSTInt32LSB20:
        case ASIOSTInt32LSB24:
            return true;
        default:
            return false;
    }
}

inline float sampleToFloat(const void* buf, long idx, long type) {
    switch (type) {
        case ASIOSTInt16LSB:
            return static_cast<const int16_t*>(buf)[idx] / 32768.0f;
        case ASIOSTInt24LSB: {
            const uint8_t* p = static_cast<const uint8_t*>(buf) + idx * 3;
            int32_t v = (static_cast<int32_t>(p[0]) | (static_cast<int32_t>(p[1]) << 8) |
                         (static_cast<int32_t>(p[2]) << 16));
            if (v & 0x800000) v |= ~0xFFFFFF;
            return v / 8388608.0f;
        }
        case ASIOSTInt32LSB:
            return static_cast<float>(static_cast<const int32_t*>(buf)[idx] / 2147483648.0);
        case ASIOSTFloat32LSB:
            return static_cast<const float*>(buf)[idx];
        case ASIOSTFloat64LSB:
            return static_cast<float>(static_cast<const double*>(buf)[idx]);
        case ASIOSTInt32LSB16:
            return static_cast<const int32_t*>(buf)[idx] / 32768.0f;
        case ASIOSTInt32LSB18:
            return static_cast<const int32_t*>(buf)[idx] / 131072.0f;
        case ASIOSTInt32LSB20:
            return static_cast<const int32_t*>(buf)[idx] / 524288.0f;
        case ASIOSTInt32LSB24:
            return static_cast<const int32_t*>(buf)[idx] / 8388608.0f;
        default:
            return 0.0f;
    }
}

std::wstring utf8ToWideLocal(const std::string& s) {
    if (s.empty()) return {};
    int len = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
    if (len <= 1) return {};
    std::wstring out(static_cast<size_t>(len - 1), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, out.data(), len);
    return out;
}

std::string wideToUtf8Local(const wchar_t* w) {
    if (!w || !*w) return {};
    int len = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
    if (len <= 1) return {};
    std::string out(static_cast<size_t>(len - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w, -1, out.data(), len, nullptr, nullptr);
    return out;
}

std::vector<std::string> enumerateAsioDrivers() {
    std::vector<std::string> raw;
    HKEY hKey = nullptr;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\ASIO", 0, KEY_READ, &hKey) != ERROR_SUCCESS) return raw;
    wchar_t name[256];
    for (DWORD i = 0;; ++i) {
        DWORD len = 256;
        if (RegEnumKeyExW(hKey, i, name, &len, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS) break;
        raw.push_back(wideToUtf8Local(name));
    }
    RegCloseKey(hKey);

    const bool hasFocusriteUsb =
        std::find(raw.begin(), raw.end(), "Focusrite USB ASIO") != raw.end();

    std::vector<std::string> out;
    // Приоритет для Focusrite USB ASIO (Scarlett Solo / 2i2 / 4i4), а пустой драйвер
    // Focusrite Thunderbolt ASIO (который ставится тем же установщиком, но выдаёт ошибку 0x54f без Thunderbolt-карты) скрываем
    if (hasFocusriteUsb) {
        out.push_back("Focusrite USB ASIO");
    }
    for (const auto& d : raw) {
        if (hasFocusriteUsb && (d == "Focusrite USB ASIO" || d == "Focusrite Thunderbolt ASIO")) continue;
        out.push_back(d);
    }
    return out;
}

bool readAsioClsid(const std::string& driverName, CLSID& outClsid) {
    const std::wstring path = L"SOFTWARE\\ASIO\\" + utf8ToWideLocal(driverName);
    wchar_t buf[128] = {};
    DWORD sz = sizeof(buf);
    if (RegGetValueW(HKEY_LOCAL_MACHINE, path.c_str(), L"CLSID", RRF_RT_REG_SZ, nullptr, buf, &sz) != ERROR_SUCCESS)
        return false;
    return SUCCEEDED(CLSIDFromString(buf, &outClsid));
}

// ---------------- Глобальная сессия (колбэки ASIO не имеют пользовательского контекста) ----------------
struct AsioSession {
    IASIO* asio = nullptr;
    ASIOBufferInfo bufInfos[2] = {};
    long sampleTypes[2] = {};
    int numCh = 0;       // 1 или 2 выбранных входа
    long bufferSize = 0;

    std::mutex rawMutex;
    std::vector<float> raw;  // interleaved стерео float на частоте драйвера
    std::atomic<bool> resetRequested{false};
    std::atomic<uint64_t> callbacks{0};
};

std::atomic<AsioSession*> g_session{nullptr};
std::mutex g_sessionOwnerMutex;  // только один ASIO-драйвер на процесс

void onBufferSwitch(long index, ASIOBool /*directProcess*/) {
    AsioSession* s = g_session.load(std::memory_order_acquire);
    if (!s || index < 0 || index > 1) return;
    const long n = s->bufferSize;
    std::lock_guard lock(s->rawMutex);
    const size_t base = s->raw.size();
    // Защита от разрастания, если рабочий поток не успевает (например, подвис) — держим не более ~0.5 сек
    if (base > 48000) s->raw.clear();
    const size_t start = s->raw.size();
    s->raw.resize(start + static_cast<size_t>(n) * 2);
    float* dst = s->raw.data() + start;
    const void* b0 = s->bufInfos[0].buffers[index];
    const void* b1 = (s->numCh > 1) ? s->bufInfos[1].buffers[index] : nullptr;
    for (long i = 0; i < n; ++i) {
        const float l = b0 ? sampleToFloat(b0, i, s->sampleTypes[0]) : 0.0f;
        const float r = b1 ? sampleToFloat(b1, i, s->sampleTypes[1]) : l;  // моно-вход -> dual mono
        dst[i * 2] = l;
        dst[i * 2 + 1] = r;
    }
    s->callbacks.fetch_add(1, std::memory_order_relaxed);
}

ASIOTime* onBufferSwitchTimeInfo(ASIOTime* params, long index, ASIOBool directProcess) {
    onBufferSwitch(index, directProcess);
    return params;
}

void onSampleRateDidChange(ASIOSampleRate) {
    if (AsioSession* s = g_session.load()) s->resetRequested.store(true);
}

long onAsioMessage(long selector, long value, void*, double*) {
    switch (selector) {
        case kAsioSelectorSupported:
            return (value == kAsioEngineVersion || value == kAsioResetRequest || value == kAsioBufferSizeChange ||
                    value == kAsioResyncRequest || value == kAsioLatenciesChanged)
                       ? 1
                       : 0;
        case kAsioEngineVersion:
            return 2;
        case kAsioResetRequest:
        case kAsioBufferSizeChange:
            if (AsioSession* s = g_session.load()) s->resetRequested.store(true);
            return 1;
        case kAsioResyncRequest:
        case kAsioLatenciesChanged:
            return 1;
        case kAsioSupportsTimeInfo:
            return 0;  // используем простой bufferSwitch
        default:
            return 0;
    }
}

ASIOCallbacks g_callbacks{&onBufferSwitch, &onSampleRateDidChange, &onAsioMessage, &onBufferSwitchTimeInfo};

}  // namespace

std::vector<AudioDeviceInfo> WasapiCapture::listAsioInputs() {
    std::vector<AudioDeviceInfo> out;
    for (const auto& drv : enumerateAsioDrivers()) {
        const std::string base = "asio:" + drv + "|";
        out.push_back({base + "1", "ASIO: " + drv + " — Вход 1 (Input 1)", AudioDeviceType::InputCapture, false});
        out.push_back({base + "2", "ASIO: " + drv + " — Вход 2 (Input 2 / XLR)", AudioDeviceType::InputCapture, false});
        out.push_back({base + "12", "ASIO: " + drv + " — Входы 1+2 (Стерео / Сумма)", AudioDeviceType::InputCapture, false});
    }
    return out;
}

void WasapiCapture::asioThreadFunc() {
    // ASIO-драйверы ожидают однопоточный апартамент (STA), как в DAW
    HRESULT hrCo = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    const bool needUninit = SUCCEEDED(hrCo);

    // Разбор "asio:<driver>|<channels>"
    std::string spec = deviceId_.substr(5);
    std::string driverName = spec;
    std::string chSpec = "1";
    if (const size_t bar = spec.rfind('|'); bar != std::string::npos) {
        driverName = spec.substr(0, bar);
        chSpec = spec.substr(bar + 1);
    }
    // Авто-переключение с Focusrite Thunderbolt ASIO на Focusrite USB ASIO для карт серии Scarlett
    if (driverName == "Focusrite Thunderbolt ASIO") {
        CLSID usbClsid{};
        if (readAsioClsid("Focusrite USB ASIO", usbClsid)) {
            driverName = "Focusrite USB ASIO";
        }
    }
    std::vector<long> wantCh;
    if (chSpec == "2") wantCh = {1};
    else if (chSpec == "12") wantCh = {0, 1};
    else wantCh = {0};

    deviceName_ = "ASIO: " + driverName;
    initOk_ = true;
    initDone_.store(true);

    // Скрытое message-only окно — дескриптор для ASIOInit (нужен некоторым драйверам)
    HWND hwnd = CreateWindowExW(0, L"STATIC", L"ReliverAsioHost", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr,
                                GetModuleHandleW(nullptr), nullptr);

    std::vector<float> chunk;
    std::vector<float> resampled;

    auto sleepPumping = [&](int ms) {
        const ULONGLONG until = GetTickCount64() + static_cast<ULONGLONG>(ms);
        while (running_.load() && GetTickCount64() < until) {
            MSG msg;
            while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
            Sleep(5);
        }
    };

    while (running_.load()) {
        // Только один ASIO-клиент на процесс (колбэки драйвера глобальные)
        std::unique_lock ownerLock(g_sessionOwnerMutex, std::try_to_lock);
        if (!ownerLock.owns_lock()) {
            setStatus("ASIO уже используется другим каналом Reliver");
            peakDb_.store(-60.0f);
            sleepPumping(1000);
            continue;
        }

        CLSID clsid{};
        if (!readAsioClsid(driverName, clsid)) {
            setStatus("Драйвер ASIO не найден в системе: " + driverName);
            peakDb_.store(-60.0f);
            ownerLock.unlock();
            sleepPumping(2000);
            continue;
        }

        IASIO* asio = nullptr;
        if (FAILED(CoCreateInstance(clsid, nullptr, CLSCTX_INPROC_SERVER, clsid, reinterpret_cast<void**>(&asio))) ||
            !asio) {
            setStatus("Не удалось загрузить ASIO-драйвер (устройство отключено?)");
            peakDb_.store(-60.0f);
            ownerLock.unlock();
            sleepPumping(2000);
            continue;
        }

        auto failAndRetry = [&](const std::string& what) {
            char msg[256] = {};
            asio->getErrorMessage(msg);
            setStatus(what + (msg[0] ? (": " + std::string(msg)) : std::string()));
            asio->Release();
            asio = nullptr;
            peakDb_.store(-60.0f);
        };

        if (!asio->init(hwnd)) {
            failAndRetry("Не удалось инициализировать ASIO-драйвер (карта не подключена или занята другой программой)");
            ownerLock.unlock();
            sleepPumping(2000);
            continue;
        }

        long numIn = 0, numOut = 0;
        asio->getChannels(&numIn, &numOut);
        bool chOk = !wantCh.empty();
        for (long c : wantCh) chOk = chOk && (c < numIn);
        if (!chOk) {
            failAndRetry("У драйвера недостаточно входов (" + std::to_string(numIn) + ")");
            ownerLock.unlock();
            sleepPumping(3000);
            continue;
        }

        long minSz = 0, maxSz = 0, prefSz = 0, gran = 0;
        if (asio->getBufferSize(&minSz, &maxSz, &prefSz, &gran) != ASE_OK || prefSz <= 0) {
            prefSz = 256;
        }

        // Не меняем частоту карты, если она уже задана (чтобы не мешать DAW/Windows) — просто ресемплим.
        ASIOSampleRate rate = 0.0;
        if (asio->getSampleRate(&rate) != ASE_OK || rate < 8000.0) {
            if (asio->canSampleRate(48000.0) == ASE_OK) asio->setSampleRate(48000.0);
            asio->getSampleRate(&rate);
        }
        if (rate < 8000.0) rate = 48000.0;

        AsioSession session;
        session.asio = asio;
        session.numCh = static_cast<int>(wantCh.size());
        session.bufferSize = prefSz;

        bool typesOk = true;
        std::string chNames;
        for (int i = 0; i < session.numCh; ++i) {
            ASIOChannelInfo info{};
            info.channel = wantCh[i];
            info.isInput = 1;
            if (asio->getChannelInfo(&info) != ASE_OK || !isSupportedSampleType(info.type)) {
                typesOk = false;
                break;
            }
            session.sampleTypes[i] = info.type;
            session.bufInfos[i].isInput = 1;
            session.bufInfos[i].channelNum = wantCh[i];
            if (!chNames.empty()) chNames += " + ";
            chNames += info.name;
        }
        if (!typesOk) {
            failAndRetry("Неподдерживаемый формат сэмплов ASIO");
            ownerLock.unlock();
            sleepPumping(3000);
            continue;
        }

        g_session.store(&session, std::memory_order_release);
        if (asio->createBuffers(session.bufInfos, session.numCh, prefSz, &g_callbacks) != ASE_OK) {
            g_session.store(nullptr);
            failAndRetry("ASIO createBuffers не удался");
            ownerLock.unlock();
            sleepPumping(2000);
            continue;
        }

        // Ресемплер: частота драйвера -> 48 кГц стерео float
        SwrContext* swr = nullptr;
        AVChannelLayout stereo = AV_CHANNEL_LAYOUT_STEREO;
        if (swr_alloc_set_opts2(&swr, &stereo, AV_SAMPLE_FMT_FLT, kSampleRate, &stereo, AV_SAMPLE_FMT_FLT,
                                static_cast<int>(std::lround(rate)), 0, nullptr) < 0 ||
            !swr || swr_init(swr) < 0) {
            if (swr) swr_free(&swr);
            asio->disposeBuffers();
            g_session.store(nullptr);
            failAndRetry("Не удалось создать ресемплер");
            ownerLock.unlock();
            sleepPumping(2000);
            continue;
        }

        const ASIOError startErr = asio->start();
        if (startErr != ASE_OK && startErr != ASE_SUCCESS) {
            swr_free(&swr);
            asio->disposeBuffers();
            g_session.store(nullptr);
            failAndRetry("ASIO start не удался");
            ownerLock.unlock();
            sleepPumping(2000);
            continue;
        }

        long inLat = 0, outLat = 0;
        asio->getLatencies(&inLat, &outLat);
        const double latMs = rate > 0 ? (inLat * 1000.0 / rate) : 0.0;
        char statusBuf[256];
        std::snprintf(statusBuf, sizeof(statusBuf), "ASIO активен: %s | %.0f Гц | буфер %ld | %s | задержка %.1f мс",
                      chNames.c_str(), rate, prefSz, sampleTypeName(session.sampleTypes[0]), latMs);
        setStatus(statusBuf);

        uint64_t lastCallbacks = 0;
        ULONGLONG lastCallbackTick = GetTickCount64();

        while (running_.load() && !session.resetRequested.load()) {
            MSG msg;
            while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }

            {
                std::lock_guard lock(session.rawMutex);
                chunk.swap(session.raw);
            }

            if (!chunk.empty()) {
                const int inFrames = static_cast<int>(chunk.size() / 2);
                const int maxOut = swr_get_out_samples(swr, inFrames) + 16;
                resampled.resize(static_cast<size_t>(std::max(maxOut, 1)) * kChannels);
                uint8_t* outData[1] = {reinterpret_cast<uint8_t*>(resampled.data())};
                const uint8_t* inData[1] = {reinterpret_cast<const uint8_t*>(chunk.data())};
                const int converted = swr_convert(swr, outData, maxOut, inData, inFrames);
                if (converted > 0) {
                    processAudioBlock(resampled.data(), static_cast<size_t>(converted));
                    pushToFifo(resampled.data(), static_cast<size_t>(converted) * kChannels);
                }
                chunk.clear();
            } else {
                const float prevDb = peakDb_.load();
                if (prevDb > -59.5f) peakDb_.store(std::max(-60.0f, prevDb * 0.85f + (-60.0f) * 0.15f));
            }

            // Сторожевой таймер: если драйвер перестал вызывать bufferSwitch (USB отключён) — переподключаемся
            const uint64_t cb = session.callbacks.load(std::memory_order_relaxed);
            const ULONGLONG now = GetTickCount64();
            if (cb != lastCallbacks) {
                lastCallbacks = cb;
                lastCallbackTick = now;
            } else if (now - lastCallbackTick > 2000) {
                setStatus("ASIO: поток данных остановился — переподключение...");
                break;
            }

            Sleep(4);
        }

        asio->stop();
        asio->disposeBuffers();
        g_session.store(nullptr, std::memory_order_release);
        asio->Release();
        asio = nullptr;
        swr_free(&swr);
        {
            std::lock_guard lock(session.rawMutex);
            session.raw.clear();
        }
        ownerLock.unlock();

        if (running_.load()) {
            peakDb_.store(-60.0f);
            sleepPumping(300);  // короткая пауза перед переподключением (смена частоты/буфера в Focusrite Control)
        }
    }

    if (hwnd) DestroyWindow(hwnd);
    setStatus("");
    if (needUninit) CoUninitialize();
}

}  // namespace reliver
