#include "core/wasapi_capture.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <tlhelp32.h>
#include <initguid.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <audioclientactivationparams.h>
#include <avrt.h>
#include <functiondiscoverykeys_devpkey.h>
#include <wrl/client.h>
#include <wrl/implements.h>

extern "C" {
#include <libavutil/channel_layout.h>
#include <libavutil/opt.h>
#include <libavutil/samplefmt.h>
#include <libswresample/swresample.h>
}

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <map>
#include <set>

#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "avrt.lib")

using Microsoft::WRL::ComPtr;

namespace reliver {

namespace {

std::string wideToUtf8(const wchar_t* w) {
    if (!w || !*w) return {};
    int len = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
    if (len <= 1) return {};
    std::string out(static_cast<size_t>(len - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w, -1, out.data(), len, nullptr, nullptr);
    return out;
}

std::wstring utf8ToWide(const std::string& s) {
    if (s.empty()) return {};
    int len = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
    if (len <= 1) return {};
    std::wstring out(static_cast<size_t>(len - 1), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, out.data(), len);
    return out;
}

bool iequals(const std::string& a, const std::string& b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        if (std::tolower(static_cast<unsigned char>(a[i])) != std::tolower(static_cast<unsigned char>(b[i])))
            return false;
    }
    return true;
}

std::string getFriendlyName(IMMDevice* dev) {
    ComPtr<IPropertyStore> store;
    if (FAILED(dev->OpenPropertyStore(STGM_READ, &store))) return "Unknown Audio Device";
    PROPVARIANT prop;
    PropVariantInit(&prop);
    std::string name = "Unknown Audio Device";
    if (SUCCEEDED(store->GetValue(PKEY_Device_FriendlyName, &prop)) && prop.vt == VT_LPWSTR && prop.pwszVal)
        name = wideToUtf8(prop.pwszVal);
    PropVariantClear(&prop);
    return name;
}

std::string getDeviceId(IMMDevice* dev) {
    LPWSTR wid = nullptr;
    if (FAILED(dev->GetId(&wid)) || !wid) return {};
    std::string id = wideToUtf8(wid);
    CoTaskMemFree(wid);
    return id;
}

AVSampleFormat waveToAvFormat(const WAVEFORMATEX* wf, bool* outPacked24 = nullptr) {
    if (outPacked24) *outPacked24 = false;
    if (wf->wFormatTag == WAVE_FORMAT_IEEE_FLOAT && wf->wBitsPerSample == 32) return AV_SAMPLE_FMT_FLT;
    if (wf->wFormatTag == WAVE_FORMAT_PCM) {
        if (wf->wBitsPerSample == 16) return AV_SAMPLE_FMT_S16;
        if (wf->wBitsPerSample == 24) {
            if (outPacked24) *outPacked24 = true;
            return AV_SAMPLE_FMT_S32;
        }
        if (wf->wBitsPerSample == 32) return AV_SAMPLE_FMT_S32;
    }
    if (wf->wFormatTag == WAVE_FORMAT_EXTENSIBLE && wf->cbSize >= 22) {
        const auto* ext = reinterpret_cast<const WAVEFORMATEXTENSIBLE*>(wf);
        if (IsEqualGUID(ext->SubFormat, KSDATAFORMAT_SUBTYPE_IEEE_FLOAT) && wf->wBitsPerSample == 32)
            return AV_SAMPLE_FMT_FLT;
        if (IsEqualGUID(ext->SubFormat, KSDATAFORMAT_SUBTYPE_PCM)) {
            if (wf->wBitsPerSample == 16) return AV_SAMPLE_FMT_S16;
            if (wf->wBitsPerSample == 24) {
                if (outPacked24) *outPacked24 = true;
                return AV_SAMPLE_FMT_S32;
            }
            if (wf->wBitsPerSample == 32) return AV_SAMPLE_FMT_S32;
        }
    }
    return AV_SAMPLE_FMT_NONE;
}

void unpackPcm24ToS32(const uint8_t* src24, size_t totalSamples, std::vector<int32_t>& dst32) {
    dst32.resize(totalSamples);
    for (size_t i = 0; i < totalSamples; ++i) {
        const uint32_t b0 = src24[i * 3 + 0];
        const uint32_t b1 = src24[i * 3 + 1];
        const uint32_t b2 = src24[i * 3 + 2];
        dst32[i] = static_cast<int32_t>((b0 << 8) | (b1 << 16) | (b2 << 24));
    }
}

// Обработчик асинхронной активации для ActivateAudioInterfaceAsync (по аналогии с OBS win-wasapi).
using PFN_ActivateAudioInterfaceAsync = HRESULT(STDAPICALLTYPE*)(
    LPCWSTR, REFIID, PROPVARIANT*, IActivateAudioInterfaceCompletionHandler*,
    IActivateAudioInterfaceAsyncOperation**);

class ActivateAudioCompletionHandler
    : public Microsoft::WRL::RuntimeClass<
          Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>,
          Microsoft::WRL::FtmBase,
          IActivateAudioInterfaceCompletionHandler> {
public:
    ActivateAudioCompletionHandler() {
        event_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    }
    ~ActivateAudioCompletionHandler() override {
        if (event_) CloseHandle(event_);
    }

    HRESULT STDMETHODCALLTYPE ActivateCompleted(IActivateAudioInterfaceAsyncOperation* op) override {
        HRESULT hrActivate = E_FAIL;
        HRESULT hr = op->GetActivateResult(&hrActivate, &unknown_);
        result_ = SUCCEEDED(hr) ? hrActivate : hr;
        SetEvent(event_);
        return S_OK;
    }

    HRESULT waitAndGetClient(IAudioClient** outClient) {
        if (!event_) return E_FAIL;
        if (WaitForSingleObject(event_, 3000) != WAIT_OBJECT_0) return E_FAIL;
        if (SUCCEEDED(result_) && unknown_) {
            return unknown_.CopyTo(outClient);
        }
        return FAILED(result_) ? result_ : E_FAIL;
    }

private:
    HANDLE event_ = nullptr;
    HRESULT result_ = E_FAIL;
    ComPtr<IUnknown> unknown_;
};

// Активирует клиент пооконного/попроцессного loopback-захвата (Windows 10 2004+ / Windows 11).
bool activateProcessLoopbackClient(DWORD targetPid, bool includeTree, ComPtr<IAudioClient>& outClient,
                                   WAVEFORMATEXTENSIBLE& outFormat) {
    HMODULE hMmdev = GetModuleHandleW(L"Mmdevapi.dll");
    if (!hMmdev) hMmdev = LoadLibraryW(L"Mmdevapi.dll");
    if (!hMmdev) return false;

    auto fnActivate = reinterpret_cast<PFN_ActivateAudioInterfaceAsync>(
        GetProcAddress(hMmdev, "ActivateAudioInterfaceAsync"));
    if (!fnActivate) return false;

    std::memset(&outFormat, 0, sizeof(outFormat));
    WAVEFORMATEX& wf = outFormat.Format;
    wf.wFormatTag = WAVE_FORMAT_EXTENSIBLE;
    wf.nChannels = WasapiCapture::kChannels;
    wf.nSamplesPerSec = WasapiCapture::kSampleRate;
    wf.wBitsPerSample = 32;
    wf.nBlockAlign = wf.nChannels * (wf.wBitsPerSample / 8);
    wf.nAvgBytesPerSec = wf.nSamplesPerSec * wf.nBlockAlign;
    wf.cbSize = sizeof(WAVEFORMATEXTENSIBLE) - sizeof(WAVEFORMATEX);
    outFormat.Samples.wValidBitsPerSample = 32;
    outFormat.dwChannelMask = SPEAKER_FRONT_LEFT | SPEAKER_FRONT_RIGHT;
    outFormat.SubFormat = KSDATAFORMAT_SUBTYPE_IEEE_FLOAT;

    AUDIOCLIENT_ACTIVATION_PARAMS params{};
    params.ActivationType = AUDIOCLIENT_ACTIVATION_TYPE_PROCESS_LOOPBACK;
    params.ProcessLoopbackParams.TargetProcessId = targetPid;
    params.ProcessLoopbackParams.ProcessLoopbackMode =
        includeTree ? PROCESS_LOOPBACK_MODE_INCLUDE_TARGET_PROCESS_TREE
                    : PROCESS_LOOPBACK_MODE_EXCLUDE_TARGET_PROCESS_TREE;

    PROPVARIANT prop{};
    prop.vt = VT_BLOB;
    prop.blob.cbSize = sizeof(params);
    prop.blob.pBlobData = reinterpret_cast<BYTE*>(&params);

    auto handler = Microsoft::WRL::Make<ActivateAudioCompletionHandler>();
    ComPtr<IActivateAudioInterfaceAsyncOperation> op;
    HRESULT hr = fnActivate(VIRTUAL_AUDIO_DEVICE_PROCESS_LOOPBACK, __uuidof(IAudioClient), &prop,
                            handler.Get(), &op);
    if (FAILED(hr)) return false;

    hr = handler->waitAndGetClient(outClient.GetAddressOf());
    if (FAILED(hr) || !outClient) return false;

    const DWORD flags = AUDCLNT_STREAMFLAGS_EVENTCALLBACK | AUDCLNT_STREAMFLAGS_LOOPBACK;
    hr = outClient->Initialize(AUDCLNT_SHAREMODE_SHARED, flags, 200000, 0, &outFormat.Format, nullptr);
    return SUCCEEDED(hr);
}

}  // namespace

WasapiCapture::~WasapiCapture() { stop(); }

uint32_t WasapiCapture::findRootProcessIdByName(const std::string& exeName) {
    if (exeName.empty()) return 0;

    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return 0;

    struct ProcNode {
        DWORD parentPid = 0;
        std::string exe;
    };
    std::map<DWORD, ProcNode> procs;
    std::vector<DWORD> matchingPids;

    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    if (Process32FirstW(snap, &pe)) {
        do {
            const std::string name = wideToUtf8(pe.szExeFile);
            procs[pe.th32ProcessID] = {pe.th32ParentProcessID, name};
            if (iequals(name, exeName)) {
                matchingPids.push_back(pe.th32ProcessID);
            }
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);

    if (matchingPids.empty()) return 0;

    // Для каждого найденного PID поднимаемся к корневому процессу того же .exe (важно для Discord/Electron/Chrome,
    // где звук воспроизводит дочерний процесс, а захват дерева PROCESS_LOOPBACK_MODE_INCLUDE_TARGET_PROCESS_TREE
    // требует корневой PID родителя).
    std::map<DWORD, int> rootChildrenCount;
    for (DWORD pid : matchingPids) {
        DWORD cur = pid;
        int guard = 0;
        while (guard++ < 32) {
            auto it = procs.find(cur);
            if (it == procs.end()) break;
            DWORD parent = it->second.parentPid;
            auto pit = procs.find(parent);
            if (pit != procs.end() && iequals(pit->second.exe, exeName) && parent != cur) {
                cur = parent;
            } else {
                break;
            }
        }
        rootChildrenCount[cur]++;
    }

    // Выбираем корневой процесс с наибольшим числом дочерних процессов (главный экземпляр приложения)
    DWORD bestPid = matchingPids.front();
    int bestCount = -1;
    for (const auto& [rootPid, cnt] : rootChildrenCount) {
        if (cnt > bestCount) {
            bestCount = cnt;
            bestPid = rootPid;
        }
    }
    return bestPid;
}

std::vector<AudioDeviceInfo> WasapiCapture::listApplicationTargets() {
    std::vector<AudioDeviceInfo> out;
    std::set<std::string> seenLower;

    auto addApp = [&](const std::string& exe, const std::string& label) {
        std::string lower = exe;
        for (char& c : lower) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        if (seenLower.count(lower)) return;
        seenLower.insert(lower);
        out.push_back({"app:" + exe, label, AudioDeviceType::OutputLoopback, false});
    };

    // Всегда добавляем Discord первым пунктом (даже если он сейчас закрыт — подхватится автоматически при запуске)
    const uint32_t discordPid = findRootProcessIdByName("Discord.exe");
    addApp("Discord.exe",
           discordPid ? "Приложение: Discord.exe (активен, отдельно от игры)"
                      : "Приложение: Discord.exe (авто-захват при запуске)");

    // Перечисляем все открытые видимые окна приложений
    struct EnumCtx {
        std::vector<std::pair<std::string, std::string>> items;
    } ctx;

    EnumWindows(
        [](HWND hwnd, LPARAM lParam) -> BOOL {
            if (!IsWindowVisible(hwnd)) return TRUE;
            wchar_t titleBuf[256] = {};
            if (GetWindowTextW(hwnd, titleBuf, 255) <= 0) return TRUE;

            DWORD pid = 0;
            GetWindowThreadProcessId(hwnd, &pid);
            if (!pid || pid == GetCurrentProcessId()) return TRUE;

            HANDLE hProc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
            if (!hProc) return TRUE;
            wchar_t pathBuf[MAX_PATH] = {};
            DWORD sz = MAX_PATH;
            std::string exeName;
            if (QueryFullProcessImageNameW(hProc, 0, pathBuf, &sz)) {
                exeName = wideToUtf8(std::filesystem::path(pathBuf).filename().c_str());
            }
            CloseHandle(hProc);
            if (exeName.empty()) return TRUE;

            // Пропускаем системные оболочки Windows
            if (iequals(exeName, "explorer.exe") || iequals(exeName, "ApplicationFrameHost.exe") ||
                iequals(exeName, "TextInputHost.exe") || iequals(exeName, "SystemSettings.exe") ||
                iequals(exeName, "reliver.exe")) {
                return TRUE;
            }

            std::string title = wideToUtf8(titleBuf);
            if (title.size() > 42) title = title.substr(0, 39) + "...";
            reinterpret_cast<EnumCtx*>(lParam)->items.emplace_back(
                exeName, "Окно: " + exeName + " (" + title + ")");
            return TRUE;
        },
        reinterpret_cast<LPARAM>(&ctx));

    for (const auto& [exe, label] : ctx.items) {
        addApp(exe, label);
    }

    // Популярные голосовые чаты для быстрого выбора
    addApp("Telegram.exe", "Приложение: Telegram.exe (авто-захват)");
    addApp("ts3client_win64.exe", "Приложение: TeamSpeak 3 (авто-захват)");
    return out;
}

void WasapiCapture::setExcludeProcess(const std::string& exeName) {
    std::lock_guard lock(excludeMutex_);
    excludeProcess_ = exeName;
}

std::string WasapiCapture::excludeProcess() const {
    std::lock_guard lock(excludeMutex_);
    return excludeProcess_;
}

std::vector<AudioDeviceInfo> WasapiCapture::listDevices(AudioDeviceType type) {
    std::vector<AudioDeviceInfo> out;
    HRESULT hrCo = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    const bool needUninit = SUCCEEDED(hrCo);

    ComPtr<IMMDeviceEnumerator> enumerator;
    if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                   IID_PPV_ARGS(&enumerator)))) {
        const EDataFlow flow = (type == AudioDeviceType::InputCapture) ? eCapture : eRender;
        std::string defaultId;
        ComPtr<IMMDevice> defDev;
        if (SUCCEEDED(enumerator->GetDefaultAudioEndpoint(flow, eConsole, &defDev)) && defDev)
            defaultId = getDeviceId(defDev.Get());

        ComPtr<IMMDeviceCollection> col;
        if (SUCCEEDED(enumerator->EnumAudioEndpoints(flow, DEVICE_STATE_ACTIVE, &col)) && col) {
            UINT count = 0;
            col->GetCount(&count);
            for (UINT i = 0; i < count; ++i) {
                ComPtr<IMMDevice> dev;
                if (FAILED(col->Item(i, &dev)) || !dev) continue;
                AudioDeviceInfo info;
                info.id = getDeviceId(dev.Get());
                info.name = getFriendlyName(dev.Get());
                info.type = type;
                info.isDefault = (!defaultId.empty() && info.id == defaultId);
                out.push_back(std::move(info));
            }
        }
    }

    if (needUninit) CoUninitialize();
    return out;
}

bool WasapiCapture::start(AudioDeviceType type, const std::string& deviceId, std::string* error) {
    stop();
    type_ = type;
    deviceId_ = deviceId;
    initDone_.store(false);
    initOk_ = false;
    initError_.clear();
    running_.store(true);

    thread_ = std::thread(&WasapiCapture::captureThreadFunc, this);
    while (!initDone_.load()) Sleep(1);

    if (!initOk_) {
        running_.store(false);
        if (thread_.joinable()) thread_.join();
        if (error) *error = initError_;
        return false;
    }
    return true;
}

void WasapiCapture::stop() {
    running_.store(false);
    if (thread_.joinable()) thread_.join();
    setStatus("");
    std::lock_guard lock(fifoMutex_);
    fifo_.clear();
    peakDb_.store(-60.0f);
}

void WasapiCapture::flushFifo() {
    std::lock_guard lock(fifoMutex_);
    fifo_.clear();
}

void WasapiCapture::pushToFifo(const float* interleaved, size_t count) {
    std::lock_guard lock(fifoMutex_);
    if (fifo_.size() + count > kMaxFifoSamples) {
        const size_t drop = std::min(fifo_.size(), (fifo_.size() + count) - kMaxFifoSamples);
        fifo_.erase(fifo_.begin(), fifo_.begin() + static_cast<std::ptrdiff_t>(drop));
    }
    fifo_.insert(fifo_.end(), interleaved, interleaved + count);
}

void WasapiCapture::readFrames(int frames, std::vector<float>& outInterleaved) {
    const size_t needed = static_cast<size_t>(frames) * kChannels;
    outInterleaved.assign(needed, 0.0f);

    std::lock_guard lock(fifoMutex_);
    const size_t avail = std::min(needed, fifo_.size());
    for (size_t i = 0; i < avail; ++i) {
        outInterleaved[i] = fifo_.front();
        fifo_.pop_front();
    }
}

void WasapiCapture::processAudioBlock(float* interleaved, size_t numFrames) {
    if (!interleaved || numFrames == 0) return;

    // Защита от заражения состояния NaN/Inf при сбоях драйвера или ресемплера
    if (!std::isfinite(gateEnv_)) gateEnv_ = 0.0f;
    if (!std::isfinite(gateGain_)) gateGain_ = 1.0f;
    if (!std::isfinite(limiterGain_) || limiterGain_ <= 0.0f || limiterGain_ > 1.0f) limiterGain_ = 1.0f;

    const float vol = muted_.load() ? 0.0f : volume_.load();
    const bool mono = mono_.load();
    const bool gateOn = gateEnabled_.load();
    const bool clipGuardOn = clipGuardEnabled_.load();

    // Параметры фильтра «Пропускной уровень шума» (как в OBS Studio)
    const float openDb = std::clamp(gateOpenDb_.load(), -90.0f, 0.0f);
    const float closeDb = std::clamp(std::min(openDb, gateCloseDb_.load()), -96.0f, openDb);
    const float openLin = std::pow(10.0f, openDb / 20.0f);
    const float closeLin = std::pow(10.0f, closeDb / 20.0f);

    const int attackSamples = std::max(1, (std::max(1, gateAttackMs_.load()) * kSampleRate) / 1000);
    const int holdSamples = std::max(0, (std::max(0, gateHoldMs_.load()) * kSampleRate) / 1000);
    const int releaseSamples = std::max(1, (std::max(1, gateReleaseMs_.load()) * kSampleRate) / 1000);
    const float attackStep = 1.0f / static_cast<float>(attackSamples);
    const float releaseStep = 1.0f / static_cast<float>(releaseSamples);

    // Параметры фильтра защиты от клиппинга (мягкий стерео-связанный пиковый лимитер + soft-knee сатуратор)
    const float ceilingDb = std::clamp(clipGuardCeilingDb_.load(), -18.0f, -0.1f);
    const float ceilingLin = std::pow(10.0f, ceilingDb / 20.0f);
    const float softKneeStart = ceilingLin * 0.90f;
    const float softKneeHeadroom = std::max(1e-4f, ceilingLin - softKneeStart);
    const float limRelSec = std::clamp(clipGuardReleaseMs_.load(), 10, 500) * 0.001f;
    const float limAttackCoeff = std::exp(-1.0f / (0.0005f * static_cast<float>(kSampleRate)));  // ~0.5 мс быстрая атака
    const float limReleaseCoeff = std::exp(-1.0f / (limRelSec * static_cast<float>(kSampleRate)));

    auto softLimitSample = [softKneeStart, softKneeHeadroom, ceilingLin](float x) -> float {
        const float ax = std::fabs(x);
        if (ax <= softKneeStart) return x;
        const float over = (ax - softKneeStart) / softKneeHeadroom;
        const float shaped = softKneeStart + softKneeHeadroom * std::tanh(over);
        const float clamped = std::min(shaped, ceilingLin);
        return (x < 0.0f) ? -clamped : clamped;
    };

    float postFilterPeak = 0.0f;
    float minLimiterGain = 1.0f;

    for (size_t f = 0; f < numFrames; ++f) {
        float l = interleaved[f * 2];
        float r = interleaved[f * 2 + 1];
        if (!std::isfinite(l)) l = 0.0f;
        if (!std::isfinite(r)) r = 0.0f;
        l *= vol;
        r *= vol;

        if (mono) {
            float m = (std::fabs(l) > 1e-4f && std::fabs(r) > 1e-4f) ? 0.5f * (l + r) : (l + r);
            if (!std::isfinite(m)) m = 0.0f;
            l = r = m;
        }

        const float inAbs = std::max(std::fabs(l), std::fabs(r));
        // Быстрый детектор огибающей (мгновенная атака + плавный спад ~15 мс)
        if (inAbs > gateEnv_) {
            gateEnv_ = inAbs;
        } else {
            gateEnv_ = gateEnv_ * 0.9985f + inAbs * 0.0015f;
        }
        if (!std::isfinite(gateEnv_)) gateEnv_ = 0.0f;

        if (gateOn) {
            if (gateEnv_ >= openLin) {
                gateIsOpen_ = true;
                gateHoldSamplesLeft_ = holdSamples;
            } else if (gateEnv_ < closeLin) {
                if (gateHoldSamplesLeft_ > 0) {
                    --gateHoldSamplesLeft_;
                } else {
                    gateIsOpen_ = false;
                }
            }

            if (gateIsOpen_) {
                gateGain_ = std::min(1.0f, gateGain_ + attackStep);
            } else {
                gateGain_ = std::max(0.0f, gateGain_ - releaseStep);
            }
            if (!std::isfinite(gateGain_)) gateGain_ = 0.0f;

            l *= gateGain_;
            r *= gateGain_;
        } else {
            gateIsOpen_ = true;
            gateGain_ = 1.0f;
        }

        // Фильтр защиты от клиппинга: плавно сдерживает перегруз без резкого цифрового хрипа
        if (clipGuardOn) {
            const float curPeak = std::max(std::fabs(l), std::fabs(r));
            const float targetGain = (curPeak > ceilingLin) ? (ceilingLin / curPeak) : 1.0f;
            if (targetGain < limiterGain_) {
                limiterGain_ = targetGain + limAttackCoeff * (limiterGain_ - targetGain);
            } else {
                limiterGain_ = targetGain + limReleaseCoeff * (limiterGain_ - targetGain);
            }
            limiterGain_ = std::clamp(limiterGain_, 0.01f, 1.0f);
            minLimiterGain = std::min(minLimiterGain, limiterGain_);

            l = softLimitSample(l * limiterGain_);
            r = softLimitSample(r * limiterGain_);
        } else {
            limiterGain_ = 1.0f;
            l = std::clamp(l, -1.0f, 1.0f);
            r = std::clamp(r, -1.0f, 1.0f);
        }

        interleaved[f * 2] = l;
        interleaved[f * 2 + 1] = r;

        // Измеряем пик СТРОГО ПОСЛЕ воздействия фильтра гейта и антиклиппинга!
        const float sPeak = std::max(std::fabs(l), std::fabs(r));
        if (std::isfinite(sPeak)) {
            postFilterPeak = std::max(postFilterPeak, sPeak);
        }
    }

    if (clipGuardOn) {
        const float blockGrDb = (minLimiterGain < 0.999f)
                                    ? std::clamp(20.0f * std::log10(minLimiterGain), -30.0f, 0.0f)
                                    : 0.0f;
        const float prevGr = limiterGrDb_.load();
        const float safePrevGr = std::isfinite(prevGr) ? prevGr : 0.0f;
        limiterGrDb_.store(blockGrDb < safePrevGr ? blockGrDb : (safePrevGr * 0.78f + blockGrDb * 0.22f));
    } else {
        limiterGrDb_.store(0.0f);
    }

    float db = -60.0f;
    if (std::isfinite(postFilterPeak) && postFilterPeak > 1e-6f) {
        db = std::clamp(20.0f * std::log10(postFilterPeak), -60.0f, 0.0f);
    }

    if (gateOn && !gateIsOpen_ && gateGain_ < 0.01f) {
        // Когда гейт закрыт, шкала уровня в UI мгновенно показывает подавленный сигнал (-60 dB)
        peakDb_.store(-60.0f);
    } else {
        const float prevDb = peakDb_.load();
        const float safePrev = (std::isfinite(prevDb) && prevDb >= -60.0f && prevDb <= 0.0f) ? prevDb : -60.0f;
        peakDb_.store(db > safePrev ? db : std::max(-60.0f, safePrev * 0.80f + db * 0.20f));
    }
}

void WasapiCapture::captureThreadFunc() {
    // 1. ASIO: захват напрямую с COM-драйвера звуковой карты (Focusrite и т.п.)
    if (isAsioDeviceId(deviceId_)) {
        asioThreadFunc();
        return;
    }
    // 2. WDM-KS (Kernel Streaming): прямой захват с ядерного драйвера USB-микрофона (usbaudio.sys) в обход WASAPI
    if (isWdmKsDeviceId(deviceId_)) {
        wdmksThreadFunc();
        return;
    }

    HRESULT hrCo = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    const bool needUninit = SUCCEEDED(hrCo);
    DWORD mmcssTaskIdx = 0;
    HANDLE hMmcss = (type_ == AudioDeviceType::InputCapture)
                        ? AvSetMmThreadCharacteristicsW(L"Pro Audio", &mmcssTaskIdx)
                        : nullptr;

    auto finishThread = [&]() {
        if (hMmcss) AvRevertMmThreadCharacteristics(hMmcss);
        if (needUninit) CoUninitialize();
    };

    auto failInit = [&](const std::string& msg) {
        initError_ = msg;
        initOk_ = false;
        initDone_.store(true);
        finishThread();
    };

    const bool isAppTarget = (deviceId_.rfind("app:", 0) == 0);
    const std::string targetAppExe = isAppTarget ? deviceId_.substr(4) : std::string{};

    // Режим 1: Захват отдельного приложения (например, "app:Discord.exe").
    // Если приложение ещё не запущено или перезапускается, поток автоматически ждёт его появления.
    if (isAppTarget) {
        deviceName_ = "Приложение: " + targetAppExe;
        initOk_ = true;
        initDone_.store(true);

        std::vector<float> resampled;
        std::vector<uint8_t> silenceBuf;

        while (running_.load()) {
            const uint32_t pid = findRootProcessIdByName(targetAppExe);
            if (pid == 0) {
                peakDb_.store(-60.0f);
                for (int i = 0; i < 10 && running_.load(); ++i) Sleep(100);
                continue;
            }

            ComPtr<IAudioClient> client;
            WAVEFORMATEXTENSIBLE wfext{};
            if (!activateProcessLoopbackClient(pid, true, client, wfext)) {
                for (int i = 0; i < 10 && running_.load(); ++i) Sleep(100);
                continue;
            }

            HANDLE hEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
            if (!hEvent || FAILED(client->SetEventHandle(hEvent))) {
                if (hEvent) CloseHandle(hEvent);
                for (int i = 0; i < 10 && running_.load(); ++i) Sleep(100);
                continue;
            }

            ComPtr<IAudioCaptureClient> capture;
            if (FAILED(client->GetService(IID_PPV_ARGS(&capture))) || !capture || FAILED(client->Start())) {
                CloseHandle(hEvent);
                for (int i = 0; i < 10 && running_.load(); ++i) Sleep(100);
                continue;
            }

            HANDLE hProc = OpenProcess(SYNCHRONIZE, FALSE, pid);

            while (running_.load()) {
                if (hProc && WaitForSingleObject(hProc, 0) == WAIT_OBJECT_0) {
                    // Процесс закрылся — переподключаемся
                    break;
                }

                WaitForSingleObject(hEvent, 20);
                UINT32 packetFrames = 0;
                bool gotAudio = false;
                HRESULT hrNext = capture->GetNextPacketSize(&packetFrames);
                if (FAILED(hrNext)) break;

                while (SUCCEEDED(hrNext) && packetFrames > 0) {
                    BYTE* data = nullptr;
                    UINT32 numFrames = 0;
                    DWORD pktFlags = 0;
                    if (FAILED(capture->GetBuffer(&data, &numFrames, &pktFlags, nullptr, nullptr))) break;

                    gotAudio = true;
                    const size_t count = static_cast<size_t>(numFrames) * kChannels;
                    resampled.resize(count);
                    if ((pktFlags & AUDCLNT_BUFFERFLAGS_SILENT) || !data) {
                        std::fill(resampled.begin(), resampled.end(), 0.0f);
                    } else {
                        std::memcpy(resampled.data(), data, count * sizeof(float));
                    }
                    capture->ReleaseBuffer(numFrames);
                    processAudioBlock(resampled.data(), numFrames);

                    std::lock_guard lock(fifoMutex_);
                    if (fifo_.size() + count > kMaxFifoSamples) {
                        const size_t drop = (fifo_.size() + count) - kMaxFifoSamples;
                        fifo_.erase(fifo_.begin(), fifo_.begin() + static_cast<std::ptrdiff_t>(drop));
                    }
                    fifo_.insert(fifo_.end(), resampled.begin(), resampled.end());

                    hrNext = capture->GetNextPacketSize(&packetFrames);
                    if (FAILED(hrNext)) break;
                }

                if (!gotAudio) {
                    const float prevDb = peakDb_.load();
                    if (prevDb > -59.5f) peakDb_.store(std::max(-60.0f, prevDb * 0.80f + (-60.0f) * 0.20f));
                }
            }

            client->Stop();
            if (hProc) CloseHandle(hProc);
            CloseHandle(hEvent);
        }

        if (needUninit) {
            finishThread();
        } else if (hMmcss) {
            AvRevertMmThreadCharacteristics(hMmcss);
        }
        return;
    }

    // Режим 2: Стандартное аудиоустройство (или системный звук с исключением процесса Discord)
    ComPtr<IMMDeviceEnumerator> enumerator;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                IID_PPV_ARGS(&enumerator)))) {
        return failInit("CoCreateInstance(MMDeviceEnumerator) failed");
    }

    const EDataFlow flow = (type_ == AudioDeviceType::InputCapture) ? eCapture : eRender;

    initOk_ = true;
    initDone_.store(true);

    std::vector<float> resampled;
    std::vector<uint8_t> silenceBuf;

    // Внешний цикл позволяет динамически переподключаться при смене/перезапуске аудиоустройства или Discord
    while (running_.load()) {
        ComPtr<IMMDevice> device;
        if (deviceId_.empty() || deviceId_ == "default") {
            enumerator->GetDefaultAudioEndpoint(flow, eConsole, &device);
        } else {
            std::wstring wid = utf8ToWide(deviceId_);
            if (FAILED(enumerator->GetDevice(wid.c_str(), &device)) || !device) {
                // Если сохранённый ID устройства недоступен (USB микрофон переподключен),
                // используем системное устройство по умолчанию
                enumerator->GetDefaultAudioEndpoint(flow, eConsole, &device);
            }
        }

        if (!device) {
            peakDb_.store(-60.0f);
            for (int i = 0; i < 5 && running_.load(); ++i) Sleep(100);
            continue;
        }

        deviceName_ = getFriendlyName(device.Get());

        const std::string exExe = (type_ == AudioDeviceType::OutputLoopback)
                                      ? excludeProcess()
                                      : std::string{};
        const uint32_t exPid = exExe.empty() ? 0 : findRootProcessIdByName(exExe);

        ComPtr<IAudioClient> client;
        WAVEFORMATEXTENSIBLE procWf{};
        WAVEFORMATEX* devWf = nullptr;
        const WAVEFORMATEX* activeWf = nullptr;

        // Для loopback-захвата держим тихий рендер-клиент на данном устройстве, чтобы таймер WASAPI тикал
        ComPtr<IAudioClient> silentRenderClient;
        if (type_ == AudioDeviceType::OutputLoopback && exPid == 0) {
            if (SUCCEEDED(device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr,
                                           reinterpret_cast<void**>(silentRenderClient.GetAddressOf())))) {
                WAVEFORMATEX* rwf = nullptr;
                if (SUCCEEDED(silentRenderClient->GetMixFormat(&rwf)) && rwf) {
                    if (SUCCEEDED(silentRenderClient->Initialize(AUDCLNT_SHAREMODE_SHARED, 0, 5000000, 0, rwf, nullptr))) {
                        UINT32 bufFrames = 0;
                        ComPtr<IAudioRenderClient> rc;
                        BYTE* buf = nullptr;
                        if (SUCCEEDED(silentRenderClient->GetBufferSize(&bufFrames)) &&
                            SUCCEEDED(silentRenderClient->GetService(IID_PPV_ARGS(&rc))) &&
                            SUCCEEDED(rc->GetBuffer(bufFrames, &buf))) {
                            std::memset(buf, 0, static_cast<size_t>(bufFrames) * rwf->nBlockAlign);
                            rc->ReleaseBuffer(bufFrames, AUDCLNT_BUFFERFLAGS_SILENT);
                            silentRenderClient->Start();
                        }
                    }
                    CoTaskMemFree(rwf);
                }
            }
        }

        bool rawBypassActive = false;
        if (exPid != 0 && activateProcessLoopbackClient(exPid, false, client, procWf)) {
            activeWf = &procWf.Format;
        } else {
            // Для микрофонов (InputCapture) активируем IAudioClient3 / IAudioClient2 с флагом AUDCLNT_STREAMOPTIONS_RAW:
            // это подключает поток напрямую к необработанному буферу драйвера USB-микрофона (usbaudio.sys / WaveRT),
            // обходя все системные APO-эффекты Windows (AGC, Voice Clarity, шумоподавление, эквалайзер и приглушение связи),
            // не требуя ASIO-драйвера и не блокируя микрофон для Discord и игр.
            ComPtr<IAudioClient3> client3;
            ComPtr<IAudioClient2> client2;
            if (type_ == AudioDeviceType::InputCapture &&
                SUCCEEDED(device->Activate(__uuidof(IAudioClient3), CLSCTX_ALL, nullptr,
                                           reinterpret_cast<void**>(client3.GetAddressOf()))) &&
                client3) {
                client = client3;
                client2 = client3;
            } else if (type_ == AudioDeviceType::InputCapture &&
                       SUCCEEDED(device->Activate(__uuidof(IAudioClient2), CLSCTX_ALL, nullptr,
                                                  reinterpret_cast<void**>(client2.GetAddressOf()))) &&
                       client2) {
                client = client2;
            } else if (FAILED(device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr,
                                               reinterpret_cast<void**>(client.GetAddressOf())))) {
                if (silentRenderClient) silentRenderClient->Stop();
                Sleep(100);
                continue;
            }

            if (type_ == AudioDeviceType::InputCapture && client2) {
                AudioClientProperties acProps{};
                acProps.cbSize = sizeof(AudioClientProperties);
                acProps.bIsOffload = FALSE;
                acProps.eCategory = AudioCategory_Other;
                acProps.Options = AUDCLNT_STREAMOPTIONS_RAW;
                if (SUCCEEDED(client2->SetClientProperties(&acProps))) {
                    rawBypassActive = true;
                } else {
                    // Если редкий виртуальный драйвер не поддерживает RAW-пин, всё равно убираем Communications-обработку
                    acProps.Options = AUDCLNT_STREAMOPTIONS_NONE;
                    client2->SetClientProperties(&acProps);
                }
            }

            if (FAILED(client->GetMixFormat(&devWf)) || !devWf) {
                if (silentRenderClient) silentRenderClient->Stop();
                Sleep(100);
                continue;
            }

            bool initializedLowLat = false;
            if (type_ == AudioDeviceType::InputCapture && client3) {
                UINT32 defPeriod = 0, fundPeriod = 0, minPeriod = 0, maxPeriod = 0;
                if (SUCCEEDED(client3->GetSharedModeEnginePeriod(devWf, &defPeriod, &fundPeriod, &minPeriod, &maxPeriod)) &&
                    minPeriod > 0) {
                    if (SUCCEEDED(client3->InitializeSharedAudioStream(
                            AUDCLNT_STREAMFLAGS_EVENTCALLBACK, minPeriod, devWf, nullptr))) {
                        initializedLowLat = true;
                    }
                }
            }
            if (!initializedLowLat) {
                DWORD flags = AUDCLNT_STREAMFLAGS_EVENTCALLBACK;
                if (type_ == AudioDeviceType::OutputLoopback) flags |= AUDCLNT_STREAMFLAGS_LOOPBACK;
                const REFERENCE_TIME bufDur = (type_ == AudioDeviceType::InputCapture) ? 100000 : 200000;
                if (FAILED(client->Initialize(AUDCLNT_SHAREMODE_SHARED, flags, bufDur, 0, devWf, nullptr))) {
                    CoTaskMemFree(devWf);
                    if (silentRenderClient) silentRenderClient->Stop();
                    Sleep(100);
                    continue;
                }
            }
            activeWf = devWf;
        }

        bool isPacked24 = false;
        const AVSampleFormat inFmt = waveToAvFormat(activeWf, &isPacked24);
        const int inRate = static_cast<int>(activeWf->nSamplesPerSec);
        const int inCh = static_cast<int>(activeWf->nChannels);
        const int inBits = static_cast<int>(activeWf->wBitsPerSample);
        const int blockAlign = static_cast<int>(activeWf->nBlockAlign);
        if (devWf) CoTaskMemFree(devWf);

        if (inFmt == AV_SAMPLE_FMT_NONE) {
            if (silentRenderClient) silentRenderClient->Stop();
            Sleep(100);
            continue;
        }

        if (type_ == AudioDeviceType::InputCapture) {
            char statusBuf[192] = {};
            std::snprintf(statusBuf, sizeof(statusBuf),
                          "%s: %d Гц | %d-bit | %d кан.",
                          rawBypassActive ? "RAW-захват (в обход обработки Windows)" : "Прямой поток без эффектов связи",
                          inRate, inBits, inCh);
            setStatus(statusBuf);
        }

        HANDLE hEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        client->SetEventHandle(hEvent);

        ComPtr<IAudioCaptureClient> capture;
        if (FAILED(client->GetService(IID_PPV_ARGS(&capture))) || !capture) {
            CloseHandle(hEvent);
            if (silentRenderClient) silentRenderClient->Stop();
            Sleep(100);
            continue;
        }

        SwrContext* swr = nullptr;
        AVChannelLayout inLayout{};
        AVChannelLayout outLayout = AV_CHANNEL_LAYOUT_STEREO;
        av_channel_layout_default(&inLayout, inCh);
        if (swr_alloc_set_opts2(&swr, &outLayout, AV_SAMPLE_FMT_FLT, kSampleRate, &inLayout, inFmt, inRate, 0, nullptr) < 0 ||
            !swr) {
            av_channel_layout_uninit(&inLayout);
            CloseHandle(hEvent);
            if (silentRenderClient) silentRenderClient->Stop();
            Sleep(100);
            continue;
        }
        // Высокоточный полифазный ресемплер (без мыла стандартного ресемплера Windows на 44.1 кГц USB-микрофонах)
        if (inRate != kSampleRate) {
            av_opt_set_int(swr, "filter_size", 32, 0);
            av_opt_set_int(swr, "phase_shift", 10, 0);
            av_opt_set_double(swr, "cutoff", 0.98, 0);
        }
        if (swr_init(swr) < 0) {
            swr_free(&swr);
            av_channel_layout_uninit(&inLayout);
            CloseHandle(hEvent);
            if (silentRenderClient) silentRenderClient->Stop();
            Sleep(100);
            continue;
        }
        av_channel_layout_uninit(&inLayout);

        if (FAILED(client->Start())) {
            swr_free(&swr);
            CloseHandle(hEvent);
            if (silentRenderClient) silentRenderClient->Stop();
            Sleep(100);
            continue;
        }

        std::vector<int32_t> unpacked24Buf;
        int checkTicks = 0;
        int noDataTicks = 0;
        bool streamError = false;

        while (running_.load() && !streamError) {
            // Каждые ~2 секунды проверяем состояние устройства и изменение исключений
            if (++checkTicks >= 100) {
                checkTicks = 0;
                const std::string curExExe = (type_ == AudioDeviceType::OutputLoopback)
                                                 ? excludeProcess()
                                                 : std::string{};
                const uint32_t curExPid = curExExe.empty() ? 0 : findRootProcessIdByName(curExExe);
                if (curExPid != exPid) {
                    break;  // переинициализируем клиент с новым режимом исключения
                }

                DWORD devState = 0;
                if (FAILED(device->GetState(&devState)) || devState != DEVICE_STATE_ACTIVE) {
                    break;  // устройство отключено или выключено
                }
            }

            WaitForSingleObject(hEvent, 20);
            UINT32 packetFrames = 0;
            bool gotAudio = false;

            HRESULT hrNext = capture->GetNextPacketSize(&packetFrames);
            if (FAILED(hrNext)) {
                // AUDCLNT_E_DEVICE_INVALIDATED или другие ошибки потока
                break;
            }

            while (SUCCEEDED(hrNext) && packetFrames > 0) {
                BYTE* data = nullptr;
                UINT32 numFrames = 0;
                DWORD pktFlags = 0;
                if (FAILED(capture->GetBuffer(&data, &numFrames, &pktFlags, nullptr, nullptr))) {
                    streamError = true;
                    break;
                }

                gotAudio = true;
                noDataTicks = 0;
                const uint8_t* srcPtr = data;
                if ((pktFlags & AUDCLNT_BUFFERFLAGS_SILENT) || !data) {
                    silenceBuf.assign(static_cast<size_t>(numFrames) * blockAlign, 0);
                    srcPtr = silenceBuf.data();
                }
                if (isPacked24) {
                    unpackPcm24ToS32(srcPtr, static_cast<size_t>(numFrames) * static_cast<size_t>(inCh), unpacked24Buf);
                    srcPtr = reinterpret_cast<const uint8_t*>(unpacked24Buf.data());
                }

                const int maxOut = swr_get_out_samples(swr, static_cast<int>(numFrames));
                resampled.resize(static_cast<size_t>(std::max(maxOut, 1)) * kChannels);
                uint8_t* outData[1] = {reinterpret_cast<uint8_t*>(resampled.data())};
                const uint8_t* inData[1] = {srcPtr};
                const int converted = swr_convert(swr, outData, maxOut, inData, static_cast<int>(numFrames));
                capture->ReleaseBuffer(numFrames);

                if (converted > 0) {
                    const size_t framesOut = static_cast<size_t>(converted);
                    const size_t count = framesOut * kChannels;
                    processAudioBlock(resampled.data(), framesOut);

                    std::lock_guard lock(fifoMutex_);
                    if (fifo_.size() + count > kMaxFifoSamples) {
                        const size_t drop = (fifo_.size() + count) - kMaxFifoSamples;
                        fifo_.erase(fifo_.begin(), fifo_.begin() + static_cast<std::ptrdiff_t>(drop));
                    }
                    fifo_.insert(fifo_.end(), resampled.begin(), resampled.begin() + static_cast<std::ptrdiff_t>(count));
                }

                hrNext = capture->GetNextPacketSize(&packetFrames);
                if (FAILED(hrNext)) {
                    streamError = true;
                    break;
                }
            }

            if (!gotAudio) {
                const float prevDb = peakDb_.load();
                if (prevDb > -59.5f) peakDb_.store(std::max(-60.0f, prevDb * 0.80f + (-60.0f) * 0.20f));

                // Если микрофон не отдаёт ни одного пакета более 2.5 секунд (125 тиков по 20 мс),
                // перезапускаем интерфейс захвата (защита от зависания USB-аудиодрайвера)
                if (type_ == AudioDeviceType::InputCapture) {
                    if (++noDataTicks > 125) {
                        noDataTicks = 0;
                        break;
                    }
                }
            }
        }

        client->Stop();
        swr_free(&swr);
        CloseHandle(hEvent);
        if (silentRenderClient) silentRenderClient->Stop();
        Sleep(50);
    }

    finishThread();
}

bool WasapiCapture::runRawEndpointCaptureLoop(const std::string& endpointId, const std::string& statusPrefix) {
    const std::string savedId = deviceId_;
    deviceId_ = endpointId.empty() ? "default" : endpointId;
    setStatus(statusPrefix);
    // Вызывается как прозрачный резерв из wdmksThreadFunc, если одиночный WDM-KS пин USB 1.0 микрофона занят игрой/Discord:
    // переиспользуем RAW-поток с AUDCLNT_STREAMOPTIONS_RAW без срыва записи.
    HRESULT hrCo = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    const bool needUninit = SUCCEEDED(hrCo);

    ComPtr<IMMDeviceEnumerator> enumerator;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&enumerator)))) {
        if (needUninit) CoUninitialize();
        deviceId_ = savedId;
        return false;
    }

    ComPtr<IMMDevice> device;
    if (deviceId_ == "default") {
        enumerator->GetDefaultAudioEndpoint(eCapture, eConsole, &device);
    } else {
        const std::wstring wid = utf8ToWide(deviceId_);
        if (FAILED(enumerator->GetDevice(wid.c_str(), &device)) || !device) {
            enumerator->GetDefaultAudioEndpoint(eCapture, eConsole, &device);
        }
    }
    if (!device) {
        if (needUninit) CoUninitialize();
        deviceId_ = savedId;
        return false;
    }

    ComPtr<IAudioClient2> client2;
    ComPtr<IAudioClient> client;
    if (SUCCEEDED(device->Activate(__uuidof(IAudioClient2), CLSCTX_ALL, nullptr,
                                   reinterpret_cast<void**>(client2.GetAddressOf()))) && client2) {
        AudioClientProperties acProps{};
        acProps.cbSize = sizeof(AudioClientProperties);
        acProps.bIsOffload = FALSE;
        acProps.eCategory = AudioCategory_Other;
        acProps.Options = AUDCLNT_STREAMOPTIONS_RAW;
        if (FAILED(client2->SetClientProperties(&acProps))) {
            acProps.Options = AUDCLNT_STREAMOPTIONS_NONE;
            client2->SetClientProperties(&acProps);
        }
        client = client2;
    } else if (FAILED(device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr,
                                       reinterpret_cast<void**>(client.GetAddressOf())))) {
        if (needUninit) CoUninitialize();
        deviceId_ = savedId;
        return false;
    }

    WAVEFORMATEX* devWf = nullptr;
    if (FAILED(client->GetMixFormat(&devWf)) || !devWf) {
        if (needUninit) CoUninitialize();
        deviceId_ = savedId;
        return false;
    }
    if (FAILED(client->Initialize(AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_EVENTCALLBACK, 100000, 0, devWf, nullptr))) {
        CoTaskMemFree(devWf);
        if (needUninit) CoUninitialize();
        deviceId_ = savedId;
        return false;
    }

    bool isPacked24 = false;
    const AVSampleFormat inFmt = waveToAvFormat(devWf, &isPacked24);
    const int inRate = static_cast<int>(devWf->nSamplesPerSec);
    const int inCh = static_cast<int>(devWf->nChannels);
    const int blockAlign = static_cast<int>(devWf->nBlockAlign);
    CoTaskMemFree(devWf);
    if (inFmt == AV_SAMPLE_FMT_NONE) {
        if (needUninit) CoUninitialize();
        deviceId_ = savedId;
        return false;
    }

    HANDLE hEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    client->SetEventHandle(hEvent);
    ComPtr<IAudioCaptureClient> capture;
    if (FAILED(client->GetService(IID_PPV_ARGS(&capture))) || !capture) {
        CloseHandle(hEvent);
        if (needUninit) CoUninitialize();
        deviceId_ = savedId;
        return false;
    }

    SwrContext* swr = nullptr;
    AVChannelLayout inLayout{};
    AVChannelLayout outLayout = AV_CHANNEL_LAYOUT_STEREO;
    av_channel_layout_default(&inLayout, inCh);
    if (swr_alloc_set_opts2(&swr, &outLayout, AV_SAMPLE_FMT_FLT, kSampleRate, &inLayout, inFmt, inRate, 0, nullptr) < 0 ||
        !swr || swr_init(swr) < 0) {
        if (swr) swr_free(&swr);
        av_channel_layout_uninit(&inLayout);
        CloseHandle(hEvent);
        if (needUninit) CoUninitialize();
        deviceId_ = savedId;
        return false;
    }
    av_channel_layout_uninit(&inLayout);

    if (FAILED(client->Start())) {
        swr_free(&swr);
        CloseHandle(hEvent);
        if (needUninit) CoUninitialize();
        deviceId_ = savedId;
        return false;
    }

    std::vector<float> resampled;
    std::vector<uint8_t> silenceBuf;
    std::vector<int32_t> unpacked24Buf;
    int retryWdmTicks = 0;

    // Раз в ~8 секунд пробуем освободился ли ядерный пин WDM-KS (если пользователь закрыл приложение, державшее микрофон)
    while (running_.load() && ++retryWdmTicks < 400) {
        WaitForSingleObject(hEvent, 20);
        UINT32 packetFrames = 0;
        if (FAILED(capture->GetNextPacketSize(&packetFrames))) break;
        while (packetFrames > 0) {
            BYTE* data = nullptr;
            UINT32 numFrames = 0;
            DWORD pktFlags = 0;
            if (FAILED(capture->GetBuffer(&data, &numFrames, &pktFlags, nullptr, nullptr))) break;
            const uint8_t* srcPtr = data;
            if ((pktFlags & AUDCLNT_BUFFERFLAGS_SILENT) || !data) {
                silenceBuf.assign(static_cast<size_t>(numFrames) * blockAlign, 0);
                srcPtr = silenceBuf.data();
            }
            if (isPacked24) {
                unpackPcm24ToS32(srcPtr, static_cast<size_t>(numFrames) * static_cast<size_t>(inCh), unpacked24Buf);
                srcPtr = reinterpret_cast<const uint8_t*>(unpacked24Buf.data());
            }
            const int maxOut = swr_get_out_samples(swr, static_cast<int>(numFrames));
            resampled.resize(static_cast<size_t>(std::max(maxOut, 1)) * kChannels);
            uint8_t* outData[1] = {reinterpret_cast<uint8_t*>(resampled.data())};
            const uint8_t* inData[1] = {srcPtr};
            const int converted = swr_convert(swr, outData, maxOut, inData, static_cast<int>(numFrames));
            capture->ReleaseBuffer(numFrames);
            if (converted > 0) {
                const size_t framesOut = static_cast<size_t>(converted);
                processAudioBlock(resampled.data(), framesOut);
                pushToFifo(resampled.data(), framesOut * kChannels);
            }
            if (FAILED(capture->GetNextPacketSize(&packetFrames))) break;
        }
    }

    client->Stop();
    swr_free(&swr);
    CloseHandle(hEvent);
    if (needUninit) CoUninitialize();
    deviceId_ = savedId;
    return true;
}

}  // namespace reliver
