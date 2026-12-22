// Модульные тесты для:
// 1. Определителя игр и сортировки по подпапкам (<outputDir>/<Game> и <outputDir>/unknown, в т.ч. кириллические пути)
// 2. Антиклиппинга (Peak Limiter + Soft-Knee Safety Clipper) на аудио-сигнале микрофона
// 3. Жизненного цикла неинвазивного монитора FPS (GameFpsMonitor)

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <d3d11.h>
#include <dxgi.h>
#include <wrl/client.h>

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cwchar>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "core/game_detector.h"
#include "core/game_fps_monitor.h"
#include "core/hardware_profile.h"
#include "core/logger.h"
#include "core/wasapi_capture.h"
#include "installer/installer_theme.h"

namespace {

bool check(bool cond, const char* msg) {
    if (!cond) {
        std::printf("FAIL: %s\n", msg);
        return false;
    }
    return true;
}

std::wstring utf8ToWide(const std::string& s) {
    if (s.empty()) return {};
    const int len = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    if (len <= 0) return {};
    std::wstring out(static_cast<size_t>(len), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), len);
    return out;
}

std::string wideToUtf8(const std::wstring& w) {
    if (w.empty()) return {};
    const int len = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    if (len <= 0) return {};
    std::string out(static_cast<size_t>(len), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), out.data(), len, nullptr, nullptr);
    return out;
}

bool testGameDetector() {
    if (!check(reliver::sanitizeGameFolderName("Counter-Strike: 2 / Test?*") == "Counter-Strike 2 Test",
               "sanitizeGameFolderName strips forbidden characters")) {
        return false;
    }
    if (!check(reliver::sanitizeGameFolderName("   ...  ") == "unknown",
               "sanitizeGameFolderName maps empty/dots to unknown")) {
        return false;
    }
    if (!check(reliver::isNonGameUtilityExe("chrome.exe") &&
                   reliver::isNonGameUtilityExe("Discord.exe") &&
                   reliver::isNonGameUtilityExe("Telegram.exe") &&
                   reliver::isNonGameUtilityExe("explorer.exe") &&
                   reliver::isNonGameUtilityExe("reliver.exe"),
               "non-game utilities classified correctly")) {
        return false;
    }
    if (!check(!reliver::isNonGameUtilityExe("cs2.exe") && !reliver::isNonGameUtilityExe("dota2.exe"),
               "games are not classified as utilities")) {
        return false;
    }
    if (!check(reliver::classifyGameNameFromMeta("cs2.exe", "", "Counter-Strike 2") == "Counter-Strike 2",
               "cs2.exe maps to Counter-Strike 2")) {
        return false;
    }
    if (!check(reliver::classifyGameNameFromMeta("dota2.exe", "", "Dota 2") == "Dota 2",
               "dota2.exe maps to Dota 2")) {
        return false;
    }
    if (!check(reliver::classifyGameNameFromMeta("javaw.exe", "Java(TM) Platform", "Minecraft 1.21.4") == "Minecraft",
               "javaw.exe + Minecraft title maps to Minecraft")) {
        return false;
    }
    if (!check(reliver::classifyGameNameFromMeta("chrome.exe", "Google Chrome", "YouTube - Google Chrome") == "unknown",
               "browser maps to unknown")) {
        return false;
    }
    if (!check(reliver::classifyGameNameFromMeta("MyCoolRPG-Win64-Shipping.exe", "My Cool RPG", "My Cool RPG") ==
                   "My Cool RPG",
               "custom game uses PE ProductName")) {
        return false;
    }

    // Проверка создания и переиспользования подпапок на реальном кириллическом пути
    std::error_code ec;
    const std::filesystem::path tmpBase =
        std::filesystem::temp_directory_path(ec) / L"Reliver_Тест_Подпапок_Игр";
    std::filesystem::remove_all(tmpBase, ec);
    std::filesystem::create_directories(tmpBase / L"dota-2", ec);

    const std::string baseUtf8 = wideToUtf8(tmpBase.wstring());

    // 1. Существующая папка dota-2 должна переиспользоваться для dota2.exe
    reliver::DetectedGameInfo dotaInfo;
    const std::string dotaOut = reliver::resolveOutputSubdir(baseUtf8, true, "dota2.exe", nullptr, &dotaInfo);
    if (!check(dotaInfo.folderName == "dota-2", "existing dota-2 subfolder is reused for dota2.exe")) {
        std::filesystem::remove_all(tmpBase, ec);
        return false;
    }
    if (!check(std::filesystem::is_directory(utf8ToWide(dotaOut)), "dota-2 output dir exists")) {
        std::filesystem::remove_all(tmpBase, ec);
        return false;
    }

    // 2. Новая игра cs2.exe должна создать подпапку Counter-Strike 2
    reliver::DetectedGameInfo csInfo;
    const std::string csOut = reliver::resolveOutputSubdir(baseUtf8, true, "cs2.exe", nullptr, &csInfo);
    if (!check(csInfo.folderName == "Counter-Strike 2" && std::filesystem::is_directory(utf8ToWide(csOut)),
               "cs2.exe creates Counter-Strike 2 subfolder")) {
        std::filesystem::remove_all(tmpBase, ec);
        return false;
    }

    // 3. Мессенджер/браузер должен уйти в unknown
    reliver::DetectedGameInfo unkInfo;
    const std::string unkOut = reliver::resolveOutputSubdir(baseUtf8, true, "chrome.exe", nullptr, &unkInfo);
    if (!check(unkInfo.folderName == "unknown" && std::filesystem::is_directory(utf8ToWide(unkOut)),
               "chrome.exe routes into unknown subfolder")) {
        std::filesystem::remove_all(tmpBase, ec);
        return false;
    }

    // 4. При отключённой сортировке возвращается корневая папка
    const std::string flatOut = reliver::resolveOutputSubdir(baseUtf8, false, "cs2.exe", nullptr, nullptr);
    if (!check(flatOut == baseUtf8, "sortByGameFolder=false keeps base directory")) {
        std::filesystem::remove_all(tmpBase, ec);
        return false;
    }

    std::filesystem::remove_all(tmpBase, ec);
    return true;
}

bool testAntiClippingLimiter() {
    reliver::WasapiCapture cap;
    cap.setVolume(1.0f);
    cap.setMuted(false);
    cap.setNoiseGate(false, -32.0f, -26.0f, 25, 200, 150);

    // 1. Тест тихого нормального сигнала (-20 dBFS, ~0.1 amplitude) с включённым лимитером (-3 dB):
    // сигнал НЕ должен подавляться.
    cap.setClipGuard(true, -3.0f, 60);
    constexpr size_t kFrames = 2400;  // 50 мс @ 48 кГц
    std::vector<float> quietBuf(kFrames * 2, 0.0f);
    for (size_t i = 0; i < kFrames; ++i) {
        const float s = 0.10f * std::sin(2.0f * 3.14159265f * 440.0f * static_cast<float>(i) / 48000.0f);
        quietBuf[i * 2] = s;
        quietBuf[i * 2 + 1] = s;
    }
    cap.processAudioBlock(quietBuf.data(), kFrames);
    float quietPeak = 0.0f;
    for (float v : quietBuf) {
        if (!check(std::isfinite(v), "quiet buffer sample is finite")) return false;
        quietPeak = std::max(quietPeak, std::fabs(v));
    }
    if (!check(std::fabs(quietPeak - 0.10f) < 0.01f, "quiet voice signal passes transparently without gain loss")) {
        return false;
    }

    // 2. Тест экстремального перегруза (3.0x amplitude = +9.5 dBFS) при потолке -3.0 dB (~0.7079):
    const float ceilLin = std::pow(10.0f, -3.0f / 20.0f);
    std::vector<float> hotBuf(kFrames * 2, 0.0f);
    for (size_t i = 0; i < kFrames; ++i) {
        const float s = 3.0f * std::sin(2.0f * 3.14159265f * 320.0f * static_cast<float>(i) / 48000.0f);
        hotBuf[i * 2] = s;
        hotBuf[i * 2 + 1] = s;
    }
    cap.processAudioBlock(hotBuf.data(), kFrames);

    float hotPeak = 0.0f;
    for (float v : hotBuf) {
        if (!check(std::isfinite(v), "hot buffer sample is finite")) return false;
        hotPeak = std::max(hotPeak, std::fabs(v));
    }
    if (!check(hotPeak <= ceilLin + 0.002f, "clip guard strictly enforces ceiling on +9.5 dBFS signal")) {
        std::printf("  observed hotPeak=%.5f vs ceilLin=%.5f\n", hotPeak, ceilLin);
        return false;
    }
    if (!check(hotPeak >= ceilLin * 0.65f, "clip guard preserves strong usable signal level")) {
        return false;
    }
    if (!check(cap.limiterGrDb() < -3.0f, "clip guard reports active Gain Reduction (GR < -3 dB)")) {
        std::printf("  observed GR=%.2f dB\n", cap.limiterGrDb());
        return false;
    }
    return true;
}

bool testGameFpsMonitor() {
    // 1. Создаём настоящее D3D11-окно со SwapChain и рендерим ~240 FPS без VSync (Present(0, 0)),
    // чтобы доказать, что ETW-монитор измеряет РЕАЛЬНЫЙ неограниченный FPS игры (>120 FPS, не 60 FPS!).
    HWND wnd = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, L"STATIC", L"ReliverFpsTest", WS_POPUP,
                               10, 10, 240, 180, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (!check(wnd != nullptr, "test D3D11 window created")) return false;
    ShowWindow(wnd, SW_SHOWNOACTIVATE);

    DXGI_SWAP_CHAIN_DESC sd{};
    sd.BufferCount = 2;
    sd.BufferDesc.Width = 240;
    sd.BufferDesc.Height = 180;
    sd.BufferDesc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.OutputWindow = wnd;
    sd.SampleDesc.Count = 1;
    sd.Windowed = TRUE;
    sd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;

    Microsoft::WRL::ComPtr<ID3D11Device> dev;
    Microsoft::WRL::ComPtr<ID3D11DeviceContext> ctx;
    Microsoft::WRL::ComPtr<IDXGISwapChain> sc;
    const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0};
    HRESULT hr = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, levels, 2,
                                               D3D11_SDK_VERSION, &sd, &sc, &dev, nullptr, &ctx);
    if (FAILED(hr) || !sc) {
        // Fallback на WARP, если тест запущен в headless-среде без аппаратного GPU
        hr = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, levels, 2,
                                           D3D11_SDK_VERSION, &sd, &sc, &dev, nullptr, &ctx);
    }
    if (!check(SUCCEEDED(hr) && sc != nullptr, "D3D11 device and swapchain created")) {
        DestroyWindow(wnd);
        return false;
    }

    reliver::GameFpsMonitor mon;
    mon.start(wnd);

    // Рендерим ~160 кадров с интервалом ~4.2 мс (~240 FPS) и вызываем sample()
    const auto tStart = std::chrono::steady_clock::now();
    auto nextFrame = tStart;
    reliver::GameFpsSnapshot lastSnap{};
    int rendered = 0;
    while (std::chrono::steady_clock::now() - tStart < std::chrono::milliseconds(850)) {
        sc->Present(0, 0);
        ++rendered;
        if ((rendered % 20) == 0) {
            lastSnap = mon.sample();
        }
        nextFrame += std::chrono::microseconds(4166);  // ~240 FPS
        while (std::chrono::steady_clock::now() < nextFrame) {
            SwitchToThread();
        }
    }
    // Финальный flush + sample
    lastSnap = mon.sample();
    Sleep(40);
    lastSnap = mon.sample();

    mon.stop();
    sc.Reset();
    ctx.Reset();
    dev.Reset();
    DestroyWindow(wnd);

    std::printf("  [ETW FPS Test] rendered=%d, usingEtw=%d, source=%s, fps=%.1f, 1%%Low=%.1f, dt=%.2f ms, hz=%.0f\n",
                rendered,
                lastSnap.usingEtw ? 1 : 0,
                lastSnap.sourceTag.c_str(),
                lastSnap.fps,
                lastSnap.onePercentLow,
                lastSnap.frametimeMs,
                lastSnap.monitorHz);

    if (!check(lastSnap.monitorHz >= 24.0 && lastSnap.monitorHz <= 1000.0, "monitor refresh rate detected")) {
        return false;
    }
    if (!check(lastSnap.history.size() >= 2, "FPS sparkline history accumulates samples")) {
        return false;
    }
    if (lastSnap.usingEtw) {
        if (!check(lastSnap.hasLiveWindowFps && lastSnap.fps > 120.0 && lastSnap.fps < 450.0,
                   "ETW measures real uncapped ~240 FPS (not capped at 60 FPS!)")) {
            return false;
        }
        if (!check(lastSnap.frametimeMs > 1.5 && lastSnap.frametimeMs < 8.5,
                   "ETW frametime accurately matches ~4.2 ms per frame")) {
            return false;
        }
    }
    return true;
}

bool testHardwareProfile() {
    // 1. Игровой ПК 1440p + AMD RX 7800 XT (16 ГБ VRAM, 32 ГБ ОЗУ, аппаратный AV1)
    reliver::HardwareSpecs rx7800{};
    rx7800.gpuVendorId = 0x1002;
    rx7800.gpuName = "AMD Radeon RX 7800 XT";
    rx7800.gpuVramMb = 16384;
    rx7800.monitorWidth = 2560;
    rx7800.monitorHeight = 1440;
    rx7800.monitorHz = 180;
    rx7800.systemRamMb = 32768;
    rx7800.supportsHwAv1 = true;
    rx7800.supportsHwHevc = true;
    rx7800.supportsHwH264 = true;

    reliver::AppSettings s1;
    reliver::computeOptimalSettingsFromSpecs(rx7800, s1);
    if (!check(s1.backend == "amf" && s1.codec == "av1", "RX 7800 XT selects AMF + AV1")) return false;
    if (!check(s1.fps == 60 && s1.bitrateMbps >= 24 && s1.bitrateMbps <= 60, "1440p AV1 picks balanced 60 FPS bitrate")) {
        return false;
    }
    if (!check(s1.maxBufferMb == 4096 && s1.replaySeconds == 180, "32 GB RAM assigns 4096 MB / 180s replay buffer")) {
        return false;
    }

    // 2. 1080p + NVIDIA RTX 3060 (без аппаратного кодирования AV1, есть HEVC)
    reliver::HardwareSpecs rtx3060{};
    rtx3060.gpuVendorId = 0x10DE;
    rtx3060.gpuName = "NVIDIA GeForce RTX 3060";
    rtx3060.gpuVramMb = 12288;
    rtx3060.monitorWidth = 1920;
    rtx3060.monitorHeight = 1080;
    rtx3060.monitorHz = 144;
    rtx3060.systemRamMb = 16384;
    rtx3060.supportsHwAv1 = false;
    rtx3060.supportsHwHevc = true;
    rtx3060.supportsHwH264 = true;

    reliver::AppSettings s2;
    reliver::computeOptimalSettingsFromSpecs(rtx3060, s2);
    if (!check(s2.backend == "nvenc" && s2.codec == "hevc", "RTX 3060 selects NVENC + HEVC")) return false;
    if (!check(s2.fps == 60 && s2.maxBufferMb == 2048, "16 GB RAM assigns 2048 MB replay buffer at 60 FPS")) {
        return false;
    }

    // 3. Слабая встроенная графика (1 ГБ VRAM, 6 ГБ ОЗУ)
    reliver::HardwareSpecs igpu{};
    igpu.gpuVendorId = 0x8086;
    igpu.gpuName = "Intel(R) UHD Graphics 620";
    igpu.gpuVramMb = 1024;
    igpu.monitorWidth = 1920;
    igpu.monitorHeight = 1080;
    igpu.monitorHz = 60;
    igpu.systemRamMb = 6144;
    igpu.supportsHwAv1 = false;
    igpu.supportsHwHevc = false;
    igpu.supportsHwH264 = true;

    reliver::AppSettings s3;
    reliver::computeOptimalSettingsFromSpecs(igpu, s3);
    if (!check(s3.fps == 30 && s3.codec == "h264" && s3.maxBufferMb == 1024,
               "low-VRAM / 6 GB RAM system safely drops to 30 FPS H.264 1024 MB")) {
        return false;
    }

    // 4. Живое автоопределение на текущем компьютере
    reliver::AppSettings live;
    const reliver::HardwareProfileSummary prof = reliver::applyOptimalHardwareSettings(live);
    std::printf("  [Hardware Profile] %s\n", prof.summaryText.c_str());
    if (!check(!prof.summaryText.empty() && live.fps >= 30 && live.bitrateMbps >= 10,
               "live hardware profile probe succeeds")) {
        return false;
    }
    return true;
}

bool testWdmKsCaptureEnumeration() {
    const auto wdmInputs = reliver::WasapiCapture::listWdmKsInputs();
    std::printf("  [WDM-KS] discovered %zu direct USB/WDM kernel streaming mic endpoints\n", wdmInputs.size());
    for (const auto& d : wdmInputs) {
        if (!check(d.id.rfind("wdmks:", 0) == 0 && !d.name.empty(), "wdmks device id and name valid")) {
            return false;
        }
    }

    const auto stdMics = reliver::WasapiCapture::listDevices(reliver::AudioDeviceType::InputCapture);
    if (!stdMics.empty()) {
        reliver::WasapiCapture cap;
        std::string err;
        const bool started = cap.start(reliver::AudioDeviceType::InputCapture, "wdmks:default", &err);
        if (started) {
            Sleep(180);
            std::vector<float> samples;
            cap.readFrames(480, samples);
            const std::string st = cap.statusText();
            cap.stop();
            std::printf("  [WDM-KS/RAW] status='%s', read floats=%zu\n", st.c_str(), samples.size());
            if (!check(samples.size() == 960, "readFrames returns 480 stereo frames cleanly")) {
                return false;
            }
        }
    }
    return true;
}

bool saveGdiBitmapPng(Gdiplus::Bitmap& bmp, const std::filesystem::path& outPath) {
    UINT num = 0;
    UINT bytes = 0;
    Gdiplus::GetImageEncodersSize(&num, &bytes);
    if (bytes == 0) return false;
    std::vector<BYTE> buf(bytes);
    auto* encoders = reinterpret_cast<Gdiplus::ImageCodecInfo*>(buf.data());
    if (Gdiplus::GetImageEncoders(num, bytes, encoders) != Gdiplus::Ok) return false;
    for (UINT i = 0; i < num; ++i) {
        if (std::wcscmp(encoders[i].MimeType, L"image/png") == 0) {
            std::error_code ec;
            std::filesystem::create_directories(outPath.parent_path(), ec);
            return bmp.Save(outPath.wstring().c_str(), &encoders[i].Clsid, nullptr) == Gdiplus::Ok;
        }
    }
    return false;
}

bool testInstallerThemeRender() {
    Gdiplus::GdiplusStartupInput gdiStartup;
    ULONG_PTR token = 0;
    if (!check(Gdiplus::GdiplusStartup(&token, &gdiStartup, nullptr) == Gdiplus::Ok, "GDI+ initialized")) {
        return false;
    }

    const float scale = 1.25f;
    const int instW = static_cast<int>(std::round(540.0f * scale));
    const int instH = static_cast<int>(std::round(436.0f * scale));
    const int uninsW = static_cast<int>(std::round(520.0f * scale));
    const int uninsH = static_cast<int>(std::round(332.0f * scale));

    bool ok = true;
    {
        Gdiplus::Bitmap bmpIdle(instW, instH, PixelFormat32bppPARGB);
        {
            Gdiplus::Graphics g(&bmpIdle);
            reliver::setup_ui::InstallerViewState st{};
            st.drawPathTextInline = true;
            reliver::setup_ui::paintInstallerSurface(g, instW, instH, scale, st);
        }
        Gdiplus::Color centerCol;
        bmpIdle.GetPixel(instW / 2, instH / 2, &centerCol);
        ok = ok && check(centerCol.GetAlpha() == 255, "installer surface renders opaque obsidian canvas");

        Gdiplus::Bitmap bmpDone(instW, instH, PixelFormat32bppPARGB);
        {
            Gdiplus::Graphics g(&bmpDone);
            reliver::setup_ui::InstallerViewState st{};
            st.drawPathTextInline = true;
            st.installedOk = true;
            st.progressPct = 100;
            st.statusText = L"Установка завершена — все компоненты готовы к работе";
            reliver::setup_ui::paintInstallerSurface(g, instW, instH, scale, st);
        }

        Gdiplus::Bitmap bmpUnins(uninsW, uninsH, PixelFormat32bppPARGB);
        {
            Gdiplus::Graphics g(&bmpUnins);
            reliver::setup_ui::UninstallerViewState ust{};
            ust.installDirText = L"C:\\Program Files\\Reliver";
            reliver::setup_ui::paintUninstallerSurface(g, uninsW, uninsH, scale, ust);
        }

        wchar_t snapDirBuf[MAX_PATH]{};
        if (GetEnvironmentVariableW(L"RELIVER_INSTALLER_SNAPSHOT", snapDirBuf, MAX_PATH) > 0) {
            const std::filesystem::path snapDir(snapDirBuf);
            ok = ok && check(saveGdiBitmapPng(bmpIdle, snapDir / L"installer_idle.png"), "saved installer_idle.png");
            ok = ok && check(saveGdiBitmapPng(bmpDone, snapDir / L"installer_done.png"), "saved installer_done.png");
            ok = ok && check(saveGdiBitmapPng(bmpUnins, snapDir / L"uninstaller_idle.png"), "saved uninstaller_idle.png");
        }
    }

    Gdiplus::GdiplusShutdown(token);
    return ok;
}

bool testLoggerRotationAndWrite() {
    std::error_code ec;
    const std::filesystem::path tmpDir = std::filesystem::temp_directory_path(ec) / L"Reliver_Logger_UnitTest";
    std::filesystem::remove_all(tmpDir, ec);

    reliver::Logger::instance().init(tmpDir);
    reliver::logInfo("test", "hello info line");
    reliver::logWarn("test", "sample warning line");
    reliver::logError("test", "sample error line");
    reliver::Logger::instance().flush();

    const std::filesystem::path logFile = tmpDir / L"reliver.log";
    if (!check(std::filesystem::exists(logFile, ec), "reliver.log created in log directory")) {
        std::filesystem::remove_all(tmpDir, ec);
        return false;
    }

    std::string content;
    {
        std::ifstream ifs(logFile, std::ios::binary);
        content.assign((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
    }
    const bool hasEntries = (content.find("[INFO] [test] hello info line") != std::string::npos) &&
                            (content.find("[WARN] [test] sample warning line") != std::string::npos) &&
                            (content.find("[ERROR] [test] sample error line") != std::string::npos);
    if (!check(hasEntries, "reliver.log contains INFO/WARN/ERROR records")) {
        std::filesystem::remove_all(tmpDir, ec);
        return false;
    }

    // Закрываем файл перед очисткой (переинициализируем на дефолтный каталог)
    reliver::Logger::instance().init();
    std::filesystem::remove_all(tmpDir, ec);
    return true;
}

}  // namespace

int main() {
    if (!testGameDetector()) return 1;
    if (!testAntiClippingLimiter()) return 1;
    if (!testGameFpsMonitor()) return 1;
    if (!testHardwareProfile()) return 1;
    if (!testWdmKsCaptureEnumeration()) return 1;
    if (!testInstallerThemeRender()) return 1;
    if (!testLoggerRotationAndWrite()) return 1;
    std::printf("OK\n");
    return 0;
}
