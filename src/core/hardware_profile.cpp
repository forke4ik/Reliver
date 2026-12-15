#include "core/hardware_profile.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <d3d11.h>
#include <dxgi1_2.h>
#include <wrl/client.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <string>

#include "core/video_encoder.h"

using Microsoft::WRL::ComPtr;

namespace reliver {

namespace {

std::string wideToUtf8Local(const wchar_t* w) {
    if (!w || !*w) return {};
    const int len = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
    if (len <= 1) return {};
    std::string out(static_cast<size_t>(len - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w, -1, out.data(), len, nullptr, nullptr);
    return out;
}

std::string toLowerAscii(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

bool containsCI(const std::string& hayLower, const char* needleLower) {
    return hayLower.find(needleLower) != std::string::npos;
}

std::string preferredBackendForVendor(uint32_t vendorId) {
    if (vendorId == 0x10DE) return "nvenc";
    if (vendorId == 0x1002) return "amf";
    if (vendorId == 0x8086) return "qsv";
    return "auto";
}

// Определяет, относится ли видеокарта к современному поколению с быстрым аппаратным AV1
// (RTX 4000/5000, Radeon RX 7000/8000/9000, Intel Arc / Core Ultra).
bool isNativeAv1GenerationGpu(uint32_t vendorId, const std::string& gpuName) {
    const std::string low = toLowerAscii(gpuName);
    if (vendorId == 0x10DE) {
        return containsCI(low, "rtx 40") || containsCI(low, "rtx 50") || containsCI(low, "ada");
    }
    if (vendorId == 0x1002) {
        return containsCI(low, "rx 7") || containsCI(low, "rx 8") || containsCI(low, "rx 9") ||
               containsCI(low, "radeon 780m") || containsCI(low, "radeon 880m") || containsCI(low, "radeon 890m");
    }
    if (vendorId == 0x8086) {
        return containsCI(low, "arc ") || containsCI(low, "core ultra");
    }
    return false;
}

bool probeEncoderCodec(ID3D11Device* dev, ID3D11DeviceContext* ctx, const std::string& backend,
                       const std::string& codec) {
    VideoEncoder enc;
    VideoEncoderConfig cfg{};
    cfg.width = 1280;
    cfg.height = 720;
    cfg.fps = 60;
    cfg.bitrateKbps = 12000;
    cfg.keyframeIntervalSec = 2;
    cfg.backend = backend;
    cfg.codec = codec;
    cfg.allowZeroCopy = true;
    cfg.d3d11Device = dev;
    cfg.d3d11Context = ctx;
    if (!enc.open(cfg, nullptr)) {
        return false;
    }
    const std::string openedName = enc.name();
    enc.close();
    // Убеждаемся, что открылся именно аппаратный кодер, а не программный fallback libx264/mpeg4
    return openedName.find("nvenc") != std::string::npos ||
           openedName.find("amf") != std::string::npos ||
           openedName.find("qsv") != std::string::npos ||
           openedName.find("d3d12va") != std::string::npos ||
           openedName.find("mf") != std::string::npos;
}

}  // namespace

void computeOptimalSettingsFromSpecs(const HardwareSpecs& specs, AppSettings& s) {
    // 1. Выбор бэкенда и кодека под поколение видеокарты
    const std::string backend = preferredBackendForVendor(specs.gpuVendorId);
    const bool wantAv1 = specs.supportsHwAv1 && isNativeAv1GenerationGpu(specs.gpuVendorId, specs.gpuName);

    if (wantAv1) {
        s.backend = backend;
        s.codec = "av1";
    } else if (specs.supportsHwHevc && specs.gpuVramMb >= 2048) {
        // На картах GTX 10/16, RTX 20/30, RX 500/5000/6000 HEVC даёт заметно лучшую чёткость на том же битрейте
        s.backend = backend;
        s.codec = "hevc";
    } else if (specs.supportsHwH264) {
        s.backend = backend;
        s.codec = "h264";
    } else {
        s.backend = "auto";
        s.codec = "h264";
    }

    // 2. Частота кадров записи (FPS)
    const int pixels = std::max(1, specs.monitorWidth) * std::max(1, specs.monitorHeight);
    const bool isWeakGpu = (specs.gpuVramMb > 0 && specs.gpuVramMb < 2000) || (specs.systemRamMb < 7500);
    if (isWeakGpu && pixels > 1920 * 1080) {
        s.fps = 30;
    } else if (specs.gpuVramMb > 0 && specs.gpuVramMb < 1200) {
        s.fps = 30;
    } else {
        s.fps = 60;
    }

    // 3. Оптимальный битрейт под разрешение монитора и эффективность кодека (AV1 < HEVC < H.264)
    int baseH264Mbps = 30;
    if (specs.monitorHeight >= 2000 || pixels >= 3600 * 2000) {
        baseH264Mbps = 68;  // 4K UHD
    } else if (specs.monitorHeight >= 1350 || specs.monitorWidth >= 3200) {
        baseH264Mbps = 50;  // 1440p QHD / Ultrawide
    } else if (specs.monitorHeight >= 1000) {
        baseH264Mbps = 32;  // 1080p Full HD
    } else {
        baseH264Mbps = 20;  // 720p / 900p
    }

    double codecFactor = 1.0;
    if (s.codec == "av1") {
        codecFactor = 0.76;  // AV1 сохраняет ту же детализацию на ~24% меньшем битрейте (экономит ОЗУ-буфер и диск)
    } else if (s.codec == "hevc") {
        codecFactor = 0.84;
    }
    if (s.fps == 30) {
        codecFactor *= 0.70;
    }

    int targetMbps = static_cast<int>(std::round(baseH264Mbps * codecFactor));
    if (isWeakGpu) {
        targetMbps = std::min(targetMbps, 24);
    }
    s.bitrateMbps = std::clamp(targetMbps, 12, 100);
    s.keyframeIntervalSec = 2;

    // 4. Лимит буфера повтора в ОЗУ и длина мгновенного повтора под объём RAM ПК
    if (specs.systemRamMb >= 28000) {
        // 32+ ГБ ОЗУ
        s.maxBufferMb = 4096;
        s.replaySeconds = 180;  // 3 минуты
        s.audioBitrateKbps = 320;
    } else if (specs.systemRamMb >= 14000) {
        // 16 ГБ ОЗУ
        s.maxBufferMb = 2048;
        s.replaySeconds = 120;  // 2 минуты
        s.audioBitrateKbps = 192;
    } else {
        // 8–12 ГБ ОЗУ
        s.maxBufferMb = 1024;
        s.replaySeconds = 60;   // 1 минута
        s.audioBitrateKbps = 192;
    }
}

HardwareProfileSummary applyOptimalHardwareSettings(AppSettings& ioSettings) {
    HardwareSpecs specs{};

    // 1. Оперативная память ПК
    MEMORYSTATUSEX mem{};
    mem.dwLength = sizeof(mem);
    if (GlobalMemoryStatusEx(&mem) && mem.ullTotalPhys > 0) {
        specs.systemRamMb = mem.ullTotalPhys / (1024ULL * 1024ULL);
    }

    // 2. Разрешение и частота основного монитора
    DEVMODEW dm{};
    dm.dmSize = sizeof(dm);
    if (EnumDisplaySettingsW(nullptr, ENUM_CURRENT_SETTINGS, &dm)) {
        if (dm.dmPelsWidth > 0 && dm.dmPelsHeight > 0) {
            specs.monitorWidth = static_cast<int>(dm.dmPelsWidth);
            specs.monitorHeight = static_cast<int>(dm.dmPelsHeight);
        }
        if (dm.dmDisplayFrequency >= 24) {
            specs.monitorHz = static_cast<int>(dm.dmDisplayFrequency);
        }
    }

    // 3. Выбор основной дискретной/активной видеокарты через DXGI
    ComPtr<IDXGIFactory1> factory;
    ComPtr<IDXGIAdapter1> bestAdapter;
    DXGI_ADAPTER_DESC1 bestDesc{};
    bool foundPrimaryDisplayAdapter = false;

    if (SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))) && factory) {
        for (UINT i = 0;; ++i) {
            ComPtr<IDXGIAdapter1> ad;
            if (factory->EnumAdapters1(i, &ad) == DXGI_ERROR_NOT_FOUND) break;
            DXGI_ADAPTER_DESC1 d{};
            if (FAILED(ad->GetDesc1(&d))) continue;
            if (d.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) continue;

            // Проверяем, подключён ли к этой видеокарте активный рабочий стол монитора
            bool hasDesktopOutput = false;
            ComPtr<IDXGIOutput> out0;
            if (SUCCEEDED(ad->EnumOutputs(0, &out0)) && out0) {
                DXGI_OUTPUT_DESC od{};
                if (SUCCEEDED(out0->GetDesc(&od)) && od.AttachedToDesktop) {
                    hasDesktopOutput = true;
                    const int ow = od.DesktopCoordinates.right - od.DesktopCoordinates.left;
                    const int oh = od.DesktopCoordinates.bottom - od.DesktopCoordinates.top;
                    if (ow > 0 && oh > 0 && !foundPrimaryDisplayAdapter) {
                        specs.monitorWidth = ow;
                        specs.monitorHeight = oh;
                    }
                }
            }

            // Предпочитаем адаптер с подключённым монитором и наибольшим объёмом VRAM
            const bool better = !bestAdapter ||
                                (hasDesktopOutput && !foundPrimaryDisplayAdapter) ||
                                (hasDesktopOutput == foundPrimaryDisplayAdapter &&
                                 d.DedicatedVideoMemory > bestDesc.DedicatedVideoMemory);
            if (better) {
                bestAdapter = ad;
                bestDesc = d;
                if (hasDesktopOutput) foundPrimaryDisplayAdapter = true;
            }
        }
    }

    if (bestAdapter) {
        specs.gpuVendorId = bestDesc.VendorId;
        specs.gpuName = wideToUtf8Local(bestDesc.Description);
        specs.gpuVramMb = static_cast<uint64_t>(bestDesc.DedicatedVideoMemory / (1024ULL * 1024ULL));

        // 4. Реальная проверка аппаратных кодеров на выбранном адаптере D3D11
        ComPtr<ID3D11Device> dev;
        ComPtr<ID3D11DeviceContext> ctx;
        const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0};
        if (SUCCEEDED(D3D11CreateDevice(bestAdapter.Get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr,
                                        D3D11_CREATE_DEVICE_BGRA_SUPPORT, levels, 2,
                                        D3D11_SDK_VERSION, &dev, nullptr, &ctx)) &&
            dev && ctx) {
            const std::string backend = preferredBackendForVendor(specs.gpuVendorId);
            if (isNativeAv1GenerationGpu(specs.gpuVendorId, specs.gpuName)) {
                specs.supportsHwAv1 = probeEncoderCodec(dev.Get(), ctx.Get(), backend, "av1");
            }
            specs.supportsHwHevc = probeEncoderCodec(dev.Get(), ctx.Get(), backend, "hevc");
            specs.supportsHwH264 = probeEncoderCodec(dev.Get(), ctx.Get(), backend, "h264");
        }
    }

    computeOptimalSettingsFromSpecs(specs, ioSettings);

    std::string codecUpper = ioSettings.codec;
    for (char& c : codecUpper) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    std::string backendUpper = ioSettings.backend;
    for (char& c : backendUpper) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));

    char summaryBuf[320] = {};
    std::snprintf(summaryBuf, sizeof(summaryBuf),
                  "Автоподбор под %s (%dx%d): %s %s • %d FPS • %d Mbps • Буфер %d сек",
                  specs.gpuName.empty() ? "GPU" : specs.gpuName.c_str(),
                  specs.monitorWidth,
                  specs.monitorHeight,
                  backendUpper.c_str(),
                  codecUpper.c_str(),
                  ioSettings.fps,
                  ioSettings.bitrateMbps,
                  ioSettings.replaySeconds);

    HardwareProfileSummary result;
    result.specs = std::move(specs);
    result.summaryText = summaryBuf;
    return result;
}

}  // namespace reliver
