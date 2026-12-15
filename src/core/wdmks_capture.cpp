// Прямой ядерный захват звука WDM-KS (Windows Driver Model — Kernel Streaming) в обход WASAPI.
//
// Назначение:
// Обычные и бюджетные китайские USB-микрофоны (Fifine, Maono, BM800, USB PnP Sound Device и т.д.)
// работают через стандартный драйвер Windows usbaudio.sys / usbaudio2.sys и НЕ имеют собственных ASIO-драйверов.
// WDM-KS подключается напрямую к пину ядерного фильтра (KsCreatePin в ksuser.dll + IOCTL_KS_READ_STREAM),
// полностью минуя микшер WASAPI, audiodg.exe и любые системные обработки (точно так же, как работает ASIO4ALL).
// Если одиночный пин USB 1.0 микрофона в данный момент уже занят другим приложением (например, Discord),
// поток автоматически и бесшовно переключается на RAW-захват (AUDCLNT_STREAMOPTIONS_RAW), не прерывая запись.

#include "core/wasapi_capture.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <avrt.h>
#include <mmdeviceapi.h>
#include <devicetopology.h>
#include <functiondiscoverykeys_devpkey.h>
#include <mmreg.h>
#include <winioctl.h>
#include <ks.h>
#include <ksmedia.h>
#include <wrl/client.h>

#ifndef WAVE_FORMAT_IEEE_FLOAT
#define WAVE_FORMAT_IEEE_FLOAT 0x0003
#endif

extern "C" {
#include <libavutil/channel_layout.h>
#include <libavutil/opt.h>
#include <libavutil/samplefmt.h>
#include <libswresample/swresample.h>
}

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

using Microsoft::WRL::ComPtr;

namespace reliver {

namespace {

// Локальные копии константных GUID из ks.h / ksmedia.h (без глобального INITGUID, чтобы избежать дублирования символов)
constexpr GUID kKsInterfaceStandard = {0x1A8766A0, 0x62CE, 0x11CF, {0xA5, 0xD6, 0x28, 0xDB, 0x04, 0xC1, 0x00, 0x00}};
constexpr GUID kKsMediumStandard = {0x4747B320, 0x62CE, 0x11CF, {0xA5, 0xD6, 0x28, 0xDB, 0x04, 0xC1, 0x00, 0x00}};
constexpr GUID kKsPropSetPin = {0x8C134960, 0x51AD, 0x11CF, {0x87, 0x8A, 0x94, 0xF8, 0x01, 0xC1, 0x00, 0x00}};
constexpr GUID kKsPropSetConnection = {0x1D58C920, 0xAC9B, 0x11CF, {0xA5, 0xD6, 0x28, 0xDB, 0x04, 0xC1, 0x00, 0x00}};
constexpr GUID kKsDataTypeAudio = {0x73647561, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71}};
constexpr GUID kKsSubTypePcm = {0x00000001, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71}};
constexpr GUID kKsSubTypeFloat = {0x00000003, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71}};
constexpr GUID kKsSpecWaveFormatEx = {0x05589F81, 0xC356, 0x11CE, {0xBF, 0x01, 0x00, 0xAA, 0x00, 0x55, 0x59, 0x5A}};
constexpr GUID kKsWildcard = {0x00000000, 0x0000, 0x0000, {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}};

using PFN_KsCreatePin = DWORD(WINAPI*)(HANDLE FilterHandle, PKSPIN_CONNECT Connect, ACCESS_MASK DesiredAccess,
                                       PHANDLE ConnectionHandle);

bool guidEq(const GUID& a, const GUID& b) {
    return std::memcmp(&a, &b, sizeof(GUID)) == 0;
}

std::string w2u8(const wchar_t* w) {
    if (!w || !*w) return {};
    const int len = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
    if (len <= 1) return {};
    std::string out(static_cast<size_t>(len - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w, -1, out.data(), len, nullptr, nullptr);
    return out;
}

std::wstring u82w(const std::string& s) {
    if (s.empty()) return {};
    const int len = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
    if (len <= 1) return {};
    std::wstring out(static_cast<size_t>(len - 1), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, out.data(), len);
    return out;
}

std::string queryFriendlyName(IMMDevice* dev) {
    ComPtr<IPropertyStore> store;
    if (!dev || FAILED(dev->OpenPropertyStore(STGM_READ, &store))) return "USB Microphone";
    PROPVARIANT prop;
    PropVariantInit(&prop);
    std::string name = "USB Microphone";
    if (SUCCEEDED(store->GetValue(PKEY_Device_FriendlyName, &prop)) && prop.vt == VT_LPWSTR && prop.pwszVal) {
        name = w2u8(prop.pwszVal);
    }
    PropVariantClear(&prop);
    return name;
}

// Находит путь к ядерному WDM-фильтру (например "\\?\usb#vid_...#{...}\global") для аудио-эндпоинта IMMDevice
std::wstring resolveKsFilterPath(IMMDevice* endpoint) {
    if (!endpoint) return {};
    ComPtr<IDeviceTopology> devTopo;
    if (FAILED(endpoint->Activate(__uuidof(IDeviceTopology), CLSCTX_ALL, nullptr,
                                  reinterpret_cast<void**>(devTopo.GetAddressOf()))) ||
        !devTopo) {
        return {};
    }
    ComPtr<IConnector> epConn;
    if (FAILED(devTopo->GetConnector(0, &epConn)) || !epConn) return {};

    ComPtr<IConnector> filterConn;
    if (FAILED(epConn->GetConnectedTo(&filterConn)) || !filterConn) return {};

    ComPtr<IPart> part;
    if (FAILED(filterConn.As(&part)) || !part) return {};

    ComPtr<IDeviceTopology> filterTopo;
    if (FAILED(part->GetTopologyObject(&filterTopo)) || !filterTopo) return {};

    LPWSTR filterId = nullptr;
    if (FAILED(filterTopo->GetDeviceId(&filterId)) || !filterId) return {};

    std::wstring path(filterId);
    CoTaskMemFree(filterId);

    // В DeviceTopology путь иногда начинается с "{2}.\\?\..." — обрезаем префикс до "\\?\"
    const size_t pos = path.find(L"\\\\?\\");
    if (pos != std::wstring::npos && pos > 0) {
        path = path.substr(pos);
    }
    return path;
}

bool ksSynchronousIoctl(HANDLE handle, DWORD ioctl, void* inBuf, DWORD inSize, void* outBuf, DWORD outSize,
                        DWORD* bytesReturned = nullptr) {
    OVERLAPPED ov{};
    ov.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!ov.hEvent) return false;

    DWORD transferred = 0;
    BOOL ok = DeviceIoControl(handle, ioctl, inBuf, inSize, outBuf, outSize, &transferred, &ov);
    if (!ok) {
        if (GetLastError() == ERROR_IO_PENDING) {
            if (WaitForSingleObject(ov.hEvent, 1500) == WAIT_OBJECT_0) {
                ok = GetOverlappedResult(handle, &ov, &transferred, FALSE);
            } else {
                CancelIoEx(handle, &ov);
            }
        }
    }
    CloseHandle(ov.hEvent);
    if (bytesReturned) *bytesReturned = transferred;
    return ok != FALSE;
}

template <typename T>
bool queryPinPropertySimple(HANDLE hFilter, ULONG pinId, ULONG propId, T& outVal) {
    KSP_PIN prop{};
    prop.Property.Set = kKsPropSetPin;
    prop.Property.Id = propId;
    prop.Property.Flags = KSPROPERTY_TYPE_GET;
    prop.PinId = pinId;
    prop.Reserved = 0;
    DWORD ret = 0;
    return ksSynchronousIoctl(hFilter, IOCTL_KS_PROPERTY, &prop, sizeof(prop), &outVal, sizeof(T), &ret) &&
           ret >= sizeof(T);
}

bool setPinState(HANDLE hPin, KSSTATE state) {
    KSPROPERTY prop{};
    prop.Set = kKsPropSetConnection;
    prop.Id = KSPROPERTY_CONNECTION_STATE;
    prop.Flags = KSPROPERTY_TYPE_SET;
    return ksSynchronousIoctl(hPin, IOCTL_KS_PROPERTY, &prop, sizeof(prop), &state, sizeof(state));
}

struct NegotiatedKsFormat {
    int sampleRate = 48000;
    int channels = 1;
    int bitsPerSample = 16;
    bool isFloat = false;
};

bool queryNativeEndpointFormat(IMMDevice* dev, NegotiatedKsFormat& outFmt) {
    if (!dev) return false;
    ComPtr<IPropertyStore> store;
    if (FAILED(dev->OpenPropertyStore(STGM_READ, &store)) || !store) return false;
    PROPVARIANT prop;
    PropVariantInit(&prop);
    bool ok = false;
    if (SUCCEEDED(store->GetValue(PKEY_AudioEngine_DeviceFormat, &prop)) && prop.vt == VT_BLOB &&
        prop.blob.cbSize >= sizeof(WAVEFORMATEX) && prop.blob.pBlobData) {
        const auto* wfx = reinterpret_cast<const WAVEFORMATEX*>(prop.blob.pBlobData);
        if (wfx->nSamplesPerSec >= 8000 && wfx->nChannels >= 1 && wfx->wBitsPerSample >= 16) {
            outFmt.sampleRate = static_cast<int>(wfx->nSamplesPerSec);
            outFmt.channels = static_cast<int>(wfx->nChannels);
            outFmt.bitsPerSample = static_cast<int>(wfx->wBitsPerSample);
            outFmt.isFloat = (wfx->wFormatTag == WAVE_FORMAT_IEEE_FLOAT);
            if (wfx->wFormatTag == WAVE_FORMAT_EXTENSIBLE && prop.blob.cbSize >= sizeof(WAVEFORMATEXTENSIBLE)) {
                const auto* ext = reinterpret_cast<const WAVEFORMATEXTENSIBLE*>(wfx);
                outFmt.isFloat = guidEq(ext->SubFormat, kKsSubTypeFloat);
            }
            ok = true;
        }
    }
    PropVariantClear(&prop);
    return ok;
}

// Пробует открыть пин захвата на WDM-KS фильтре, начиная с нативного аппаратного формата USB-устройства
HANDLE openBestCapturePin(HANDLE hFilter, PFN_KsCreatePin fnCreatePin, const NegotiatedKsFormat* preferredFmt,
                          NegotiatedKsFormat& outFmt, DWORD& lastErrOut) {
    KSPROPERTY countProp{};
    countProp.Set = kKsPropSetPin;
    countProp.Id = KSPROPERTY_PIN_CTYPES;
    countProp.Flags = KSPROPERTY_TYPE_GET;
    ULONG pinCount = 0;
    if (!ksSynchronousIoctl(hFilter, IOCTL_KS_PROPERTY, &countProp, sizeof(countProp), &pinCount, sizeof(pinCount)) ||
        pinCount == 0) {
        lastErrOut = ERROR_NOT_FOUND;
        return nullptr;
    }

    for (ULONG pinId = 0; pinId < pinCount; ++pinId) {
        KSPIN_DATAFLOW flow = static_cast<KSPIN_DATAFLOW>(0);
        KSPIN_COMMUNICATION comm = KSPIN_COMMUNICATION_NONE;
        if (!queryPinPropertySimple(hFilter, pinId, KSPROPERTY_PIN_DATAFLOW, flow)) continue;
        if (!queryPinPropertySimple(hFilter, pinId, KSPROPERTY_PIN_COMMUNICATION, comm)) continue;

        // Для захвата звука пин выдаёт данные наружу из фильтра в хост (KSPIN_DATAFLOW_OUT)
        if (flow != KSPIN_DATAFLOW_OUT) continue;
        if (comm != KSPIN_COMMUNICATION_SINK && comm != KSPIN_COMMUNICATION_BOTH &&
            comm != KSPIN_COMMUNICATION_SOURCE) {
            continue;
        }

        // Читаем поддерживаемые пином диапазоны частот и разрядности (KSPROPERTY_PIN_DATARANGES)
        KSP_PIN drProp{};
        drProp.Property.Set = kKsPropSetPin;
        drProp.Property.Id = KSPROPERTY_PIN_DATARANGES;
        drProp.Property.Flags = KSPROPERTY_TYPE_GET;
        drProp.PinId = pinId;

        DWORD needed = 0;
        ksSynchronousIoctl(hFilter, IOCTL_KS_PROPERTY, &drProp, sizeof(drProp), nullptr, 0, &needed);
        std::vector<NegotiatedKsFormat> candidates;
        if (preferredFmt) {
            candidates.push_back(*preferredFmt);
        }

        if (needed > sizeof(KSMULTIPLE_ITEM) && needed < 65536) {
            std::vector<uint8_t> drBuf(needed, 0);
            if (ksSynchronousIoctl(hFilter, IOCTL_KS_PROPERTY, &drProp, sizeof(drProp), drBuf.data(), needed, &needed)) {
                const auto* mult = reinterpret_cast<const KSMULTIPLE_ITEM*>(drBuf.data());
                const uint8_t* ptr = drBuf.data() + sizeof(KSMULTIPLE_ITEM);
                const uint8_t* end = drBuf.data() + needed;

                for (ULONG i = 0; i < mult->Count && ptr + sizeof(KSDATARANGE) <= end; ++i) {
                    const auto* dr = reinterpret_cast<const KSDATARANGE*>(ptr);
                    if (dr->FormatSize < sizeof(KSDATARANGE) || ptr + dr->FormatSize > end) break;

                    if ((guidEq(dr->MajorFormat, kKsDataTypeAudio) || guidEq(dr->MajorFormat, kKsWildcard)) &&
                        (guidEq(dr->Specifier, kKsSpecWaveFormatEx) || guidEq(dr->Specifier, kKsWildcard)) &&
                        dr->FormatSize >= sizeof(KSDATARANGE_AUDIO)) {
                        const auto* ar = reinterpret_cast<const KSDATARANGE_AUDIO*>(dr);
                        const bool subFloat = guidEq(dr->SubFormat, kKsSubTypeFloat);
                        const bool subPcm = guidEq(dr->SubFormat, kKsSubTypePcm) || guidEq(dr->SubFormat, kKsWildcard);

                        const int rates[] = {48000, 44100, 96000, 32000, 16000};
                        const int chs[] = {1, 2};
                        const int bitsList[] = {24, 32, 16};

                        for (int sr : rates) {
                            if (sr < static_cast<int>(ar->MinimumSampleFrequency) ||
                                sr > static_cast<int>(ar->MaximumSampleFrequency)) {
                                continue;
                            }
                            for (int ch : chs) {
                                if (ch > static_cast<int>(ar->MaximumChannels) || ch < 1) continue;
                                if (subFloat && ar->MinimumBitsPerSample <= 32 && ar->MaximumBitsPerSample >= 32) {
                                    candidates.push_back({sr, ch, 32, true});
                                }
                                if (subPcm) {
                                    for (int b : bitsList) {
                                        if (b >= static_cast<int>(ar->MinimumBitsPerSample) &&
                                            b <= static_cast<int>(ar->MaximumBitsPerSample)) {
                                            candidates.push_back({sr, ch, b, false});
                                        }
                                    }
                                }
                            }
                        }
                    }
                    const size_t step = (dr->FormatSize + 7u) & ~size_t(7u);
                    ptr += step;
                }
            }
        }

        // Стандартный набор на случай, если драйвер вернул пустой или нестандартный DATARANGES
        const NegotiatedKsFormat defaults[] = {
            {48000, 1, 24, false}, {48000, 1, 16, false}, {48000, 2, 24, false}, {48000, 2, 16, false},
            {44100, 1, 16, false}, {44100, 2, 16, false}, {48000, 1, 32, false}, {48000, 2, 32, true},
        };
        for (const auto& d : defaults) candidates.push_back(d);

        for (const auto& cand : candidates) {
            // Пробуем сначала WAVEFORMATEXTENSIBLE, затем компактный PCM WAVEFORMATEX (для простых USB Audio 1.0 чипов)
            for (int extPass = 0; extPass < 2; ++extPass) {
                const bool useExt = (extPass == 0);
                const size_t wfSize = useExt ? sizeof(WAVEFORMATEXTENSIBLE) : sizeof(WAVEFORMATEX);
                const size_t totalSize = sizeof(KSPIN_CONNECT) + sizeof(KSDATAFORMAT) + wfSize;
                std::vector<uint8_t> connBuf(totalSize, 0);

                auto* conn = reinterpret_cast<KSPIN_CONNECT*>(connBuf.data());
                conn->Interface.Set = kKsInterfaceStandard;
                conn->Interface.Id = KSINTERFACE_STANDARD_STREAMING;
                conn->Medium.Set = kKsMediumStandard;
                conn->Medium.Id = KSMEDIUM_STANDARD_DEVIO;
                conn->PinId = pinId;
                conn->PinToHandle = nullptr;
                conn->Priority.PriorityClass = KSPRIORITY_NORMAL;
                conn->Priority.PrioritySubClass = KSPRIORITY_NORMAL;

                auto* ksFmt = reinterpret_cast<KSDATAFORMAT*>(conn + 1);
                ksFmt->FormatSize = static_cast<ULONG>(sizeof(KSDATAFORMAT) + wfSize);
                ksFmt->MajorFormat = kKsDataTypeAudio;
                ksFmt->SubFormat = cand.isFloat ? kKsSubTypeFloat : kKsSubTypePcm;
                ksFmt->Specifier = kKsSpecWaveFormatEx;
                ksFmt->SampleSize = static_cast<ULONG>(cand.channels * (cand.bitsPerSample / 8));

                auto* wfx = reinterpret_cast<WAVEFORMATEX*>(ksFmt + 1);
                wfx->nChannels = static_cast<WORD>(cand.channels);
                wfx->nSamplesPerSec = static_cast<DWORD>(cand.sampleRate);
                wfx->wBitsPerSample = static_cast<WORD>(cand.bitsPerSample);
                wfx->nBlockAlign = static_cast<WORD>(cand.channels * (cand.bitsPerSample / 8));
                wfx->nAvgBytesPerSec = wfx->nSamplesPerSec * wfx->nBlockAlign;

                if (useExt) {
                    auto* wfext = reinterpret_cast<WAVEFORMATEXTENSIBLE*>(wfx);
                    wfx->wFormatTag = WAVE_FORMAT_EXTENSIBLE;
                    wfx->cbSize = sizeof(WAVEFORMATEXTENSIBLE) - sizeof(WAVEFORMATEX);
                    wfext->Samples.wValidBitsPerSample = static_cast<WORD>(cand.bitsPerSample);
                    wfext->dwChannelMask = (cand.channels == 1) ? SPEAKER_FRONT_CENTER
                                                                : (SPEAKER_FRONT_LEFT | SPEAKER_FRONT_RIGHT);
                    wfext->SubFormat = cand.isFloat ? kKsSubTypeFloat : kKsSubTypePcm;
                } else {
                    if (cand.bitsPerSample > 16 && !cand.isFloat) continue;
                    wfx->wFormatTag = cand.isFloat ? WAVE_FORMAT_IEEE_FLOAT : WAVE_FORMAT_PCM;
                    wfx->cbSize = 0;
                }

                HANDLE hPin = nullptr;
                const DWORD err = fnCreatePin(hFilter, conn, GENERIC_READ, &hPin);
                if (err == ERROR_SUCCESS && hPin && hPin != INVALID_HANDLE_VALUE) {
                    outFmt = cand;
                    lastErrOut = ERROR_SUCCESS;
                    return hPin;
                }
                lastErrOut = err;
            }
        }
    }
    return nullptr;
}

void unpackKsPcm24ToS32(const uint8_t* src, size_t samples, std::vector<int32_t>& dst) {
    dst.resize(samples);
    for (size_t i = 0; i < samples; ++i) {
        const uint32_t b0 = src[i * 3 + 0];
        const uint32_t b1 = src[i * 3 + 1];
        const uint32_t b2 = src[i * 3 + 2];
        dst[i] = static_cast<int32_t>((b0 << 8) | (b1 << 16) | (b2 << 24));
    }
}

}  // namespace

std::vector<AudioDeviceInfo> WasapiCapture::listWdmKsInputs() {
    std::vector<AudioDeviceInfo> out;
    const auto mics = listDevices(AudioDeviceType::InputCapture);
    if (!mics.empty()) {
        out.push_back({"wdmks:default",
                       "WDM-KS (в обход WASAPI): Микрофон по умолчанию",
                       AudioDeviceType::InputCapture,
                       false});
    }
    for (const auto& d : mics) {
        out.push_back({"wdmks:" + d.id,
                       "WDM-KS (в обход WASAPI): " + d.name,
                       AudioDeviceType::InputCapture,
                       d.isDefault});
    }
    return out;
}

void WasapiCapture::wdmksThreadFunc() {
    HRESULT hrCo = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    const bool needUninit = SUCCEEDED(hrCo);

    DWORD mmcssIdx = 0;
    HANDLE hMmcss = AvSetMmThreadCharacteristicsW(L"Pro Audio", &mmcssIdx);

    const std::string subId = (deviceId_.size() > 6) ? deviceId_.substr(6) : "default";
    deviceName_ = "WDM-KS Микрофон";
    initOk_ = true;
    initDone_.store(true);

    HMODULE hKsUser = LoadLibraryW(L"ksuser.dll");
    auto fnCreatePin = hKsUser ? reinterpret_cast<PFN_KsCreatePin>(GetProcAddress(hKsUser, "KsCreatePin")) : nullptr;

    while (running_.load()) {
        if (!fnCreatePin) {
            runRawEndpointCaptureLoop(subId, "ksuser.dll недоступна — активен RAW-обход обработки Windows");
            Sleep(200);
            continue;
        }

        ComPtr<IMMDeviceEnumerator> enumerator;
        if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&enumerator)))) {
            Sleep(500);
            continue;
        }

        ComPtr<IMMDevice> ep;
        if (subId.empty() || subId == "default") {
            enumerator->GetDefaultAudioEndpoint(eCapture, eConsole, &ep);
        } else {
            const std::wstring wid = u82w(subId);
            if (FAILED(enumerator->GetDevice(wid.c_str(), &ep)) || !ep) {
                enumerator->GetDefaultAudioEndpoint(eCapture, eConsole, &ep);
            }
        }

        if (!ep) {
            setStatus("Ожидание подключения USB-микрофона...");
            peakDb_.store(-60.0f);
            for (int i = 0; i < 10 && running_.load(); ++i) Sleep(100);
            continue;
        }

        deviceName_ = "WDM-KS: " + queryFriendlyName(ep.Get());
        const std::wstring filterPath = resolveKsFilterPath(ep.Get());
        if (filterPath.empty()) {
            runRawEndpointCaptureLoop(subId, "Виртуальное устройство — активен RAW-обход обработки Windows");
            continue;
        }

        HANDLE hFilter = CreateFileW(filterPath.c_str(), GENERIC_READ | GENERIC_WRITE,
                                     FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                                     FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OVERLAPPED, nullptr);
        if (hFilter == INVALID_HANDLE_VALUE || !hFilter) {
            runRawEndpointCaptureLoop(subId, "Фильтр WDM-KS занят — активен RAW-обход обработки Windows");
            continue;
        }

        NegotiatedKsFormat prefFmt{};
        const bool hasPref = queryNativeEndpointFormat(ep.Get(), prefFmt);
        NegotiatedKsFormat fmt{};
        DWORD pinErr = 0;
        HANDLE hPin = openBestCapturePin(hFilter, fnCreatePin, hasPref ? &prefFmt : nullptr, fmt, pinErr);
        if (!hPin) {
            CloseHandle(hFilter);
            // На бюджетных USB 1.0 микрофонах одиночный пин может быть уже открыт Discord / игрой:
            // бесшовно пишем через RAW-пин без потери звука!
            runRawEndpointCaptureLoop(
                subId,
                "Пин USB-драйвера открыт другой программой (Discord/игра) — активен совместный RAW-обход");
            continue;
        }

        setPinState(hPin, KSSTATE_ACQUIRE);
        setPinState(hPin, KSSTATE_PAUSE);
        if (!setPinState(hPin, KSSTATE_RUN)) {
            setPinState(hPin, KSSTATE_STOP);
            CloseHandle(hPin);
            CloseHandle(hFilter);
            runRawEndpointCaptureLoop(subId, "Переход на RAW-обход обработки Windows");
            continue;
        }

        const AVSampleFormat inAvFmt = fmt.isFloat               ? AV_SAMPLE_FMT_FLT
                                       : (fmt.bitsPerSample == 16) ? AV_SAMPLE_FMT_S16
                                                                   : AV_SAMPLE_FMT_S32;
        const bool isPacked24 = (!fmt.isFloat && fmt.bitsPerSample == 24);
        const int bytesPerFrame = fmt.channels * (fmt.bitsPerSample / 8);
        const int chunkFrames = std::max(64, fmt.sampleRate / 100);  // пакеты по 10 мс
        const DWORD chunkBytes = static_cast<DWORD>(chunkFrames * bytesPerFrame);

        SwrContext* swr = nullptr;
        AVChannelLayout inLayout{};
        AVChannelLayout outLayout = AV_CHANNEL_LAYOUT_STEREO;
        av_channel_layout_default(&inLayout, fmt.channels);
        if (swr_alloc_set_opts2(&swr, &outLayout, AV_SAMPLE_FMT_FLT, kSampleRate, &inLayout, inAvFmt, fmt.sampleRate,
                                0, nullptr) < 0 ||
            !swr) {
            av_channel_layout_uninit(&inLayout);
            setPinState(hPin, KSSTATE_STOP);
            CloseHandle(hPin);
            CloseHandle(hFilter);
            Sleep(200);
            continue;
        }
        if (fmt.sampleRate != kSampleRate) {
            av_opt_set_int(swr, "filter_size", 32, 0);
            av_opt_set_int(swr, "phase_shift", 10, 0);
            av_opt_set_double(swr, "cutoff", 0.98, 0);
        }
        if (swr_init(swr) < 0) {
            swr_free(&swr);
            av_channel_layout_uninit(&inLayout);
            setPinState(hPin, KSSTATE_STOP);
            CloseHandle(hPin);
            CloseHandle(hFilter);
            Sleep(200);
            continue;
        }
        av_channel_layout_uninit(&inLayout);

        char stBuf[200] = {};
        std::snprintf(stBuf, sizeof(stBuf),
                      "WDM-KS прямой захват с драйвера (в обход WASAPI): %d Гц | %d-bit%s | %d кан.",
                      fmt.sampleRate, fmt.bitsPerSample, fmt.isFloat ? " Float" : "", fmt.channels);
        setStatus(stBuf);

        // Очередь из 8 асинхронных ядерных буферов чтения IOCTL_KS_READ_STREAM
        constexpr int kNumPackets = 8;
        struct KsPacket {
            KSSTREAM_HEADER header{};
            OVERLAPPED ov{};
            std::vector<uint8_t> pcm;
            bool pending = false;
        };
        std::vector<KsPacket> pkts(kNumPackets);
        HANDLE events[kNumPackets] = {};

        auto submitPacket = [&](KsPacket& p) -> bool {
            std::memset(&p.header, 0, sizeof(p.header));
            p.header.Size = sizeof(KSSTREAM_HEADER);
            p.header.FrameExtent = chunkBytes;
            p.header.Data = p.pcm.data();
            ResetEvent(p.ov.hEvent);
            DWORD dummy = 0;
            const BOOL ok = DeviceIoControl(hPin, IOCTL_KS_READ_STREAM, nullptr, 0, &p.header, sizeof(p.header),
                                            &dummy, &p.ov);
            p.pending = (ok != FALSE) || (GetLastError() == ERROR_IO_PENDING);
            return p.pending;
        };

        for (int i = 0; i < kNumPackets; ++i) {
            pkts[i].pcm.assign(chunkBytes, 0);
            pkts[i].ov.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
            events[i] = pkts[i].ov.hEvent;
            submitPacket(pkts[i]);
        }

        std::vector<float> resampled;
        std::vector<int32_t> unpacked24;
        int curIdx = 0;
        int stallCount = 0;

        while (running_.load()) {
            KsPacket& pkt = pkts[curIdx];
            if (!pkt.pending) {
                if (!submitPacket(pkt)) break;
            }
            const DWORD wr = WaitForSingleObject(pkt.ov.hEvent, 150);
            if (wr != WAIT_OBJECT_0) {
                if (++stallCount > 20) break;  // драйвер перестал отдавать пакеты >3 сек — переподключаемся
                continue;
            }
            stallCount = 0;
            DWORD bytesDone = 0;
            GetOverlappedResult(hPin, &pkt.ov, &bytesDone, FALSE);
            const DWORD validBytes = pkt.header.DataUsed > 0 ? pkt.header.DataUsed : bytesDone;
            const int gotFrames = (bytesPerFrame > 0) ? static_cast<int>(validBytes / bytesPerFrame) : 0;

            if (gotFrames > 0) {
                const uint8_t* srcPtr = pkt.pcm.data();
                if (isPacked24) {
                    unpackKsPcm24ToS32(srcPtr, static_cast<size_t>(gotFrames * fmt.channels), unpacked24);
                    srcPtr = reinterpret_cast<const uint8_t*>(unpacked24.data());
                }
                const int maxOut = swr_get_out_samples(swr, gotFrames);
                resampled.resize(static_cast<size_t>(std::max(maxOut, 1)) * kChannels);
                uint8_t* outData[1] = {reinterpret_cast<uint8_t*>(resampled.data())};
                const uint8_t* inData[1] = {srcPtr};
                const int converted = swr_convert(swr, outData, maxOut, inData, gotFrames);
                if (converted > 0) {
                    const size_t framesOut = static_cast<size_t>(converted);
                    processAudioBlock(resampled.data(), framesOut);
                    pushToFifo(resampled.data(), framesOut * kChannels);
                }
            }

            submitPacket(pkt);
            curIdx = (curIdx + 1) % kNumPackets;
        }

        setPinState(hPin, KSSTATE_PAUSE);
        setPinState(hPin, KSSTATE_STOP);
        CancelIoEx(hPin, nullptr);
        for (int i = 0; i < kNumPackets; ++i) {
            if (pkts[i].pending) {
                DWORD dummy = 0;
                GetOverlappedResult(hPin, &pkts[i].ov, &dummy, TRUE);
            }
            if (pkts[i].ov.hEvent) CloseHandle(pkts[i].ov.hEvent);
        }
        swr_free(&swr);
        CloseHandle(hPin);
        CloseHandle(hFilter);
        Sleep(100);
    }

    if (hKsUser) FreeLibrary(hKsUser);
    if (hMmcss) AvRevertMmThreadCharacteristics(hMmcss);
    if (needUninit) CoUninitialize();
}

}  // namespace reliver
