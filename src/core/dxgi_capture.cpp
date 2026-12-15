#include "core/dxgi_capture.h"

#include <dwmapi.h>
#include <psapi.h>
#include <tlhelp32.h>
#include <windows.graphics.capture.interop.h>
#include <windows.graphics.directx.direct3d11.interop.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Graphics.Capture.h>
#include <winrt/Windows.Graphics.DirectX.Direct3D11.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>

using Microsoft::WRL::ComPtr;

namespace reliver {

namespace {

std::string wideToUtf8(const wchar_t* w) {
    if (!w || !*w) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
    if (n <= 1) return {};
    std::string s(n - 1, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w, -1, s.data(), n, nullptr, nullptr);
    return s;
}

std::string toLowerAscii(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

bool iequals(const std::string& a, const std::string& b) {
    return toLowerAscii(a) == toLowerAscii(b);
}

bool isVirtualAdapter(const DXGI_ADAPTER_DESC1& d) {
    if (d.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) return true;
    const std::string n = wideToUtf8(d.Description);
    return n.find("Parsec") != std::string::npos || n.find("Virtual") != std::string::npos ||
           n.find("Basic Render") != std::string::npos;
}

struct Found {
    ComPtr<IDXGIAdapter1> adapter;
    ComPtr<IDXGIOutput> output;
    DXGI_ADAPTER_DESC1 desc{};
    int w = 0, h = 0;
};

std::vector<Found> enumerate() {
    std::vector<Found> out;
    ComPtr<IDXGIFactory1> factory;
    if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory)))) return out;
    for (UINT a = 0;; ++a) {
        ComPtr<IDXGIAdapter1> adapter;
        if (factory->EnumAdapters1(a, &adapter) == DXGI_ERROR_NOT_FOUND) break;
        for (UINT o = 0;; ++o) {
            ComPtr<IDXGIOutput> output;
            if (adapter->EnumOutputs(o, &output) == DXGI_ERROR_NOT_FOUND) break;
            DXGI_OUTPUT_DESC od{};
            output->GetDesc(&od);
            if (!od.AttachedToDesktop) continue;
            Found f;
            f.adapter = adapter;
            f.output = output;
            adapter->GetDesc1(&f.desc);
            f.w = od.DesktopCoordinates.right - od.DesktopCoordinates.left;
            f.h = od.DesktopCoordinates.bottom - od.DesktopCoordinates.top;
            out.push_back(std::move(f));
        }
    }
    return out;
}

std::string getWindowProcessExeName(HWND hwnd) {
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid == 0 || pid == GetCurrentProcessId()) return {};

    HANDLE hProc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!hProc) return {};
    wchar_t pathBuf[MAX_PATH] = {};
    DWORD pathLen = MAX_PATH;
    std::string exeName;
    if (QueryFullProcessImageNameW(hProc, 0, pathBuf, &pathLen)) {
        exeName = wideToUtf8(std::filesystem::path(pathBuf).filename().c_str());
    }
    CloseHandle(hProc);
    return exeName;
}

bool isValidCaptureWindow(HWND hwnd) {
    if (!hwnd || !IsWindow(hwnd) || !IsWindowVisible(hwnd) || IsIconic(hwnd)) return false;
    const LONG_PTR exStyle = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
    if (exStyle & WS_EX_TOOLWINDOW) return false;

    INT cloaked = 0;
    if (SUCCEEDED(DwmGetWindowAttribute(hwnd, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked != 0) {
        return false;
    }

    RECT rc{};
    if (!GetClientRect(hwnd, &rc)) return false;
    if ((rc.right - rc.left) < 120 || (rc.bottom - rc.top) < 90) return false;
    return true;
}

bool isSystemShellExe(const std::string& exe) {
    return iequals(exe, "explorer.exe") || iequals(exe, "SearchHost.exe") ||
           iequals(exe, "ShellExperienceHost.exe") || iequals(exe, "StartMenuExperienceHost.exe") ||
           iequals(exe, "TextInputHost.exe") || iequals(exe, "ApplicationFrameHost.exe") ||
           iequals(exe, "SystemSettings.exe") || iequals(exe, "LockApp.exe") ||
           iequals(exe, "reliver.exe") || iequals(exe, "ReliverSetup.exe");
}

HWND findTargetWindow(const std::string& targetExe) {
    if (targetExe.empty()) return nullptr;

    if (targetExe == "__active_game__") {
        HWND fg = GetForegroundWindow();
        if (isValidCaptureWindow(fg)) {
            const std::string exe = getWindowProcessExeName(fg);
            if (!exe.empty() && !isSystemShellExe(exe)) {
                return fg;
            }
        }
        return nullptr;
    }

    struct SearchCtx {
        std::string targetExe;
        HWND bestHwnd = nullptr;
        int bestArea = 0;
    } ctx{targetExe, nullptr, 0};

    EnumWindows(
        [](HWND hwnd, LPARAM lParam) -> BOOL {
            auto* c = reinterpret_cast<SearchCtx*>(lParam);
            if (!isValidCaptureWindow(hwnd)) return TRUE;
            const std::string exe = getWindowProcessExeName(hwnd);
            if (!iequals(exe, c->targetExe)) return TRUE;

            RECT rc{};
            GetClientRect(hwnd, &rc);
            const int area = (rc.right - rc.left) * (rc.bottom - rc.top);
            if (area > c->bestArea) {
                c->bestArea = area;
                c->bestHwnd = hwnd;
            }
            return TRUE;
        },
        reinterpret_cast<LPARAM>(&ctx));

    return ctx.bestHwnd;
}

// Вычисляет область чистой клиентской зоны окна (GetClientRect) внутри текстуры Windows.Graphics.Capture,
// отсекая белые/серые системные рамки Win32/DWM и заголовок окна.
RECT computeWindowClientCrop(HWND hwnd, int texW, int texH, const RECT& monitorRect) {
    RECT crop{0, 0, texW, texH};
    if (!hwnd || texW <= 0 || texH <= 0) return crop;

    // На Windows 11 просим DWM не рисовать цветную/белую рамку вокруг захватываемого окна
    constexpr DWORD kDwmAttrBorderColor = 34;  // DWMWA_BORDER_COLOR
    constexpr COLORREF kDwmColorNone = 0xFFFFFFFEu;
    DwmSetWindowAttribute(hwnd, kDwmAttrBorderColor, &kDwmColorNone, sizeof(kDwmColorNone));

    RECT frameRect{};
    if (FAILED(DwmGetWindowAttribute(hwnd, DWMWA_EXTENDED_FRAME_BOUNDS, &frameRect, sizeof(frameRect)))) {
        GetWindowRect(hwnd, &frameRect);
    }
    RECT winRect{};
    GetWindowRect(hwnd, &winRect);

    RECT clientRect{};
    POINT clientTL{0, 0};
    if (GetClientRect(hwnd, &clientRect) && ClientToScreen(hwnd, &clientTL)) {
        const int cw = clientRect.right - clientRect.left;
        const int ch = clientRect.bottom - clientRect.top;
        const int fw = frameRect.right - frameRect.left;
        const int fh = frameRect.bottom - frameRect.top;
        const int ww = winRect.right - winRect.left;
        const int wh = winRect.bottom - winRect.top;

        if (cw > 0 && ch > 0 && cw <= texW && ch <= texH) {
            int baseX = frameRect.left;
            int baseY = frameRect.top;
            if (std::abs(texW - fw) <= 2 && std::abs(texH - fh) <= 2) {
                baseX = frameRect.left;
                baseY = frameRect.top;
            } else if (std::abs(texW - ww) <= 2 && std::abs(texH - wh) <= 2) {
                baseX = winRect.left;
                baseY = winRect.top;
            }
            int ox = clientTL.x - baseX;
            int oy = clientTL.y - baseY;
            // Если WGC-текстура включает симметричную рамку окна поверх DWMWA_EXTENDED_FRAME_BOUNDS
            // (например, 2566x1446 вокруг клиентской области 2560x1440 с 3-пиксельной белой рамкой по краям)
            if (ox <= 0 && oy <= 0 && (texW > cw || texH > ch) &&
                (texW - cw) <= 32 && (texH - ch) <= 64) {
                ox = (texW - cw) / 2;
                oy = (texH - ch) / 2;
            }
            ox = std::clamp(ox, 0, texW - cw);
            oy = std::clamp(oy, 0, texH - ch);
            crop = RECT{ox, oy, ox + cw, oy + ch};
        }
    }

    // Если окно в безрамочном режиме слегка выступает за пределы монитора (например, (-3,-3)..(2563,1443)),
    // обрезаем выступающую за экран рамку до размера монитора
    const int monW = monitorRect.right - monitorRect.left;
    const int monH = monitorRect.bottom - monitorRect.top;
    int curW = crop.right - crop.left;
    int curH = crop.bottom - crop.top;
    if (monW > 0 && monH > 0 && curW >= monW && curH >= monH &&
        (curW > monW || curH > monH) && (curW - monW) <= 32 && (curH - monH) <= 32) {
        const int trimX = (curW - monW) / 2;
        const int trimY = (curH - monH) / 2;
        crop.left += trimX;
        crop.top += trimY;
        crop.right = crop.left + monW;
        crop.bottom = crop.top + monH;
        curW = monW;
        curH = monH;
    }

    // Для окон на базе WinUI 3 / GDK (например, Minecraft.Windows.exe), которые переопределяют WM_NCCALCSIZE,
    // GetClientRect возвращает полный размер окна вместе с 1..8-пиксельной белой рамкой вокруг зоны 16:9
    // (например, 2555x1440 вокруг 2549x1434 или 2566x1446 вокруг 2560x1440).
    // Для любой зоны 16:9 с симметричной рамкой b пикс с 4 сторон выполняется: 16*H - 9*W = 14*b.
    if (curW == texW && curH == texH) {
        const int diff = 16 * curH - 9 * curW;
        if (diff > 0) {
            const int b = static_cast<int>(std::lround(static_cast<double>(diff) / 14.0));
            if (b >= 1 && b <= 8 && curW > 2 * b && curH > 2 * b) {
                const int innerW = curW - 2 * b;
                const int innerH = curH - 2 * b;
                if (std::abs(16 * innerH - 9 * innerW) <= 18) {
                    crop.left += b;
                    crop.top += b;
                    crop.right -= b;
                    crop.bottom -= b;
                }
            }
        }
    }
    return crop;
}

// Если при захвате всего экрана (Desktop Duplication) активная полноэкранная/безрамочная игра
// (например, GDK Minecraft.Windows.exe) имеет тонкую неклиентскую белую рамку по краям монитора (1..8 пикс),
// возвращает обрезку строго по клиентской области игры.
bool computeForegroundBorderlessCrop(const RECT& monitorRect, RECT& outCrop) {
    const int monW = monitorRect.right - monitorRect.left;
    const int monH = monitorRect.bottom - monitorRect.top;
    if (monW <= 0 || monH <= 0) return false;

    HWND fg = GetForegroundWindow();
    if (!isValidCaptureWindow(fg)) return false;
    const std::string exe = getWindowProcessExeName(fg);
    if (exe.empty() || isSystemShellExe(exe)) return false;

    RECT winRect{};
    RECT clientRect{};
    POINT clientTL{0, 0};
    if (!GetWindowRect(fg, &winRect) || !GetClientRect(fg, &clientRect) || !ClientToScreen(fg, &clientTL)) {
        return false;
    }

    // Проверяем, что окно покрывает монитор практически целиком (без обычного заголовка 32px)
    const int cLeft = clientTL.x - monitorRect.left;
    const int cTop = clientTL.y - monitorRect.top;
    const int cRight = cLeft + (clientRect.right - clientRect.left);
    const int cBottom = cTop + (clientRect.bottom - clientRect.top);

    const int insetL = cLeft;
    const int insetT = cTop;
    const int insetR = monW - cRight;
    const int insetB = monH - cBottom;

    // Если клиентская область отступает от краёв экрана на 1..8 пикс (тонкая белая рамка окна по краям экрана)
    if (insetL >= 0 && insetT >= 0 && insetR >= 0 && insetB >= 0 &&
        insetL <= 8 && insetT <= 8 && insetR <= 8 && insetB <= 8 &&
        (insetL > 0 || insetT > 0 || insetR > 0 || insetB > 0)) {
        constexpr DWORD kDwmAttrBorderColor = 34;  // DWMWA_BORDER_COLOR
        constexpr COLORREF kDwmColorNone = 0xFFFFFFFEu;
        DwmSetWindowAttribute(fg, kDwmAttrBorderColor, &kDwmColorNone, sizeof(kDwmColorNone));
        outCrop = RECT{cLeft, cTop, cRight, cBottom};
        return true;
    }
    return false;
}

}  // namespace

struct DxgiCapture::WgcState {
    HWND currentHwnd = nullptr;
    HWND lastActiveGameHwnd = nullptr;
    int lastItemW = 0;
    int lastItemH = 0;
    winrt::Windows::Graphics::DirectX::Direct3D11::IDirect3DDevice winrtDevice{nullptr};
    winrt::Windows::Graphics::Capture::GraphicsCaptureItem item{nullptr};
    winrt::Windows::Graphics::Capture::Direct3D11CaptureFramePool framePool{nullptr};
    winrt::Windows::Graphics::Capture::GraphicsCaptureSession session{nullptr};

    void stopSession() {
        try {
            if (session) session.Close();
        } catch (...) {}
        try {
            if (framePool) framePool.Close();
        } catch (...) {}
        session = nullptr;
        framePool = nullptr;
        item = nullptr;
        currentHwnd = nullptr;
        lastItemW = 0;
        lastItemH = 0;
    }

    ~WgcState() {
        stopSession();
        winrtDevice = nullptr;
    }
};

DxgiCapture::DxgiCapture() : wgc_(std::make_unique<WgcState>()) {}

DxgiCapture::~DxgiCapture() {
    shutdown();
}

void DxgiCapture::shutdown() {
    if (wgc_) {
        wgc_->stopSession();
        wgc_->lastActiveGameHwnd = nullptr;
        wgc_->winrtDevice = nullptr;
    }
    duplication_.Reset();
    output_.Reset();
    privacyMask_.reset();
    cleanFrame_.Reset();
    gpuFrameRtv_.Reset();
    gpuFrame_.Reset();
    staging_.Reset();
    vpEnum_.Reset();
    videoProcessor_.Reset();
    vpSrcW_ = 0;
    vpSrcH_ = 0;
    videoContext_.Reset();
    videoDevice_.Reset();
    if (context_) {
        context_->ClearState();
        context_->Flush();
    }
    context_.Reset();
    device_.Reset();
    width_ = 0;
    height_ = 0;
    hasGpuFrame_ = false;
}

std::vector<MonitorInfo> DxgiCapture::listMonitors() {
    std::vector<MonitorInfo> list;
    int i = 0;
    for (const auto& f : enumerate())
        list.push_back({i++, wideToUtf8(f.desc.Description), f.w, f.h});
    return list;
}

std::vector<WindowTargetInfo> DxgiCapture::listCaptureWindows() {
    std::vector<WindowTargetInfo> out;
    EnumWindows(
        [](HWND hwnd, LPARAM lParam) -> BOOL {
            if (!isValidCaptureWindow(hwnd)) return TRUE;
            wchar_t titleBuf[256] = {};
            if (GetWindowTextW(hwnd, titleBuf, 255) <= 0) return TRUE;
            const std::string exe = getWindowProcessExeName(hwnd);
            if (exe.empty() || isSystemShellExe(exe)) return TRUE;

            auto* list = reinterpret_cast<std::vector<WindowTargetInfo>*>(lParam);
            for (const auto& existing : *list) {
                if (iequals(existing.exeName, exe)) return TRUE;
            }

            std::string title = wideToUtf8(titleBuf);
            if (title.size() > 48) title = title.substr(0, 45) + "...";

            WindowTargetInfo info;
            info.exeName = exe;
            info.windowTitle = title;
            info.displayName = "Окно: " + title + " (" + exe + ")";
            list->push_back(std::move(info));
            return TRUE;
        },
        reinterpret_cast<LPARAM>(&out));
    return out;
}

void DxgiCapture::setTargetWindow(const std::string& targetWindow) {
    std::lock_guard lock(targetMutex_);
    if (targetWindow_ != targetWindow) {
        targetWindow_ = targetWindow;
        hasInactiveSince_ = false;
        autoSwitchedToFullscreen_.store(false);
        if (wgc_) {
            wgc_->stopSession();
            wgc_->lastActiveGameHwnd = nullptr;
        }
    }
}

std::string DxgiCapture::targetWindow() const {
    std::lock_guard lock(targetMutex_);
    return targetWindow_;
}

bool DxgiCapture::checkWindowInactivityTimeout() {
    std::string target;
    {
        std::lock_guard lock(targetMutex_);
        target = targetWindow_;
        if (target.empty()) {
            hasInactiveSince_ = false;
            return false;
        }
    }

    bool activeNow = false;
    HWND fg = GetForegroundWindow();
    if (isValidCaptureWindow(fg)) {
        const std::string fgExe = getWindowProcessExeName(fg);
        if (target == "__active_game__") {
            activeNow = (!fgExe.empty() && !isSystemShellExe(fgExe));
        } else {
            activeNow = iequals(fgExe, target);
        }
    }

    std::lock_guard lock(targetMutex_);
    if (targetWindow_.empty() || targetWindow_ != target) {
        return false;
    }
    if (activeNow) {
        hasInactiveSince_ = false;
        return false;
    }

    const auto now = std::chrono::steady_clock::now();
    if (!hasInactiveSince_) {
        inactiveSince_ = now;
        hasInactiveSince_ = true;
        return false;
    }

    const int timeoutSec = std::max(1, windowInactiveTimeoutSec_.load());
    if (now - inactiveSince_ >= std::chrono::seconds(timeoutSec)) {
        targetWindow_.clear();
        hasInactiveSince_ = false;
        autoSwitchedToFullscreen_.store(true);
        return true;
    }
    return false;
}

bool DxgiCapture::init(int monitorIndex, const std::string& targetWindow) {
    // Полный сброс старого D3D11Device, текстур и сессий перед созданием нового устройства
    // (предотвращает использование текстур от прежнего D3D11Device и сбой 0xC0000005 в драйвере видеокарты)
    shutdown();
    {
        std::lock_guard lock(targetMutex_);
        targetWindow_ = targetWindow;
        hasInactiveSince_ = false;
    }
    hasGpuFrame_ = false;
    auto found = enumerate();
    if (found.empty()) return false;

    int pick = monitorIndex;
    if (pick < 0) {
        pick = 0;
        for (int i = 0; i < static_cast<int>(found.size()); ++i)
            if (!isVirtualAdapter(found[i].desc)) { pick = i; break; }
    }
    if (pick >= static_cast<int>(found.size())) pick = 0;
    Found& f = found[pick];

    const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0};
    HRESULT hr = D3D11CreateDevice(f.adapter.Get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr,
                                   D3D11_CREATE_DEVICE_BGRA_SUPPORT, levels, 2,
                                   D3D11_SDK_VERSION, &device_, nullptr, &context_);
    if (FAILED(hr)) {
        std::fprintf(stderr, "D3D11CreateDevice: 0x%08lX\n", static_cast<unsigned long>(hr));
        return false;
    }

    // Включаем потокобезопасность D3D11 контекста для совместной работы с AMF/NVENC и Windows.Graphics.Capture
    ComPtr<ID3D10Multithread> mt;
    if (SUCCEEDED(device_.As(&mt)) && mt) {
        mt->SetMultithreadProtected(TRUE);
    }

    device_.As(&videoDevice_);
    context_.As(&videoContext_);

    // Создаём WinRT D3D11 устройство для Windows.Graphics.Capture
    ComPtr<IDXGIDevice> dxgiDevice;
    if (SUCCEEDED(device_.As(&dxgiDevice)) && dxgiDevice) {
        winrt::com_ptr<::IInspectable> inspectable;
        if (SUCCEEDED(CreateDirect3D11DeviceFromDXGIDevice(dxgiDevice.Get(), inspectable.put()))) {
            wgc_->winrtDevice = inspectable.as<winrt::Windows::Graphics::DirectX::Direct3D11::IDirect3DDevice>();
        }
    }

    if (FAILED(f.output.As(&output_))) return false;
    {
        DXGI_OUTPUT_DESC od{};
        if (SUCCEEDED(output_->GetDesc(&od))) monitorRect_ = od.DesktopCoordinates;
    }

    adapterName_ = wideToUtf8(f.desc.Description);
    if (!ensureTextures(f.w, f.h)) return false;

    // Инициализируем Desktop Duplication (даже если временно недоступен из-за UAC, текстуры уже готовы!)
    createDuplication();
    clearCanvasBlack();
    return true;
}

bool DxgiCapture::ensureTextures(int w, int h) {
    if (w <= 0 || h <= 0 || !device_) return false;
    if (gpuFrame_ && staging_ && width_ == w && height_ == h) return true;

    gpuFrame_.Reset();
    gpuFrameRtv_.Reset();
    cleanFrame_.Reset();
    staging_.Reset();
    vpEnum_.Reset();
    videoProcessor_.Reset();

    width_ = w;
    height_ = h;

    // GPU-текстура в VRAM (для Zero-Copy кодирования без участия процессора)
    D3D11_TEXTURE2D_DESC gd{};
    gd.Width = static_cast<UINT>(w);
    gd.Height = static_cast<UINT>(h);
    gd.MipLevels = 1;
    gd.ArraySize = 1;
    gd.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    gd.SampleDesc.Count = 1;
    gd.Usage = D3D11_USAGE_DEFAULT;
    gd.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
    if (FAILED(device_->CreateTexture2D(&gd, nullptr, &gpuFrame_))) return false;

    device_->CreateRenderTargetView(gpuFrame_.Get(), nullptr, &gpuFrameRtv_);

    // Staging-текстура создаётся только для редкого чтения (скриншот или предпросмотр)
    D3D11_TEXTURE2D_DESC td{};
    td.Width = static_cast<UINT>(w);
    td.Height = static_cast<UINT>(h);
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_STAGING;
    td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    return SUCCEEDED(device_->CreateTexture2D(&td, nullptr, &staging_));
}

void DxgiCapture::clearCanvasBlack() {
    if (context_ && gpuFrameRtv_) {
        const float black[4] = {0.0f, 0.0f, 0.0f, 1.0f};
        context_->ClearRenderTargetView(gpuFrameRtv_.Get(), black);
        hasGpuFrame_ = true;
    }
}

bool DxgiCapture::createDuplication() {
    duplication_.Reset();
    if (!device_ || FAILED(device_->GetDeviceRemovedReason())) return false;

    // ВАЖНО: Никогда не сбрасываем gpuFrame_ и не меняем размер холста (width_ x height_),
    // чтобы не нарушать размер буфера аппаратного кодера (AMF/NVENC) при смене разрешения игры.
    if (output_) {
        if (SUCCEEDED(output_->DuplicateOutput(device_.Get(), &duplication_)) && duplication_) {
            return gpuFrame_ != nullptr || ensureTextures(width_, height_);
        }
    }

    // Если после переключения полноэкранной игры / частоты / HDR старый IDXGIOutput1 устарел,
    // заново получаем актуальный IDXGIOutput1 от того же адаптера D3D11Device.
    ComPtr<IDXGIDevice> dxgiDev;
    ComPtr<IDXGIAdapter> adapter;
    if (SUCCEEDED(device_.As(&dxgiDev)) && dxgiDev && SUCCEEDED(dxgiDev->GetAdapter(&adapter)) && adapter) {
        for (UINT o = 0;; ++o) {
            ComPtr<IDXGIOutput> out;
            if (adapter->EnumOutputs(o, &out) == DXGI_ERROR_NOT_FOUND) break;
            DXGI_OUTPUT_DESC od{};
            out->GetDesc(&od);
            if (!od.AttachedToDesktop) continue;
            ComPtr<IDXGIOutput1> out1;
            if (SUCCEEDED(out.As(&out1)) && out1) {
                if (SUCCEEDED(out1->DuplicateOutput(device_.Get(), &duplication_)) && duplication_) {
                    output_ = out1;
                    monitorRect_ = od.DesktopCoordinates;
                    return gpuFrame_ != nullptr || ensureTextures(width_, height_);
                }
            }
        }
    }
    return false;
}

bool DxgiCapture::blitTextureToCanvas(ID3D11Texture2D* srcTex, const RECT* srcCrop) {
    if (!srcTex || !gpuFrame_ || !context_ || !device_) return false;

    D3D11_TEXTURE2D_DESC sd{};
    srcTex->GetDesc(&sd);
    const int sw = static_cast<int>(sd.Width);
    const int sh = static_cast<int>(sd.Height);
    if (sw <= 0 || sh <= 0) return false;

    RECT crop{0, 0, sw, sh};
    if (srcCrop) {
        crop.left = std::clamp<LONG>(srcCrop->left, 0, sw);
        crop.top = std::clamp<LONG>(srcCrop->top, 0, sh);
        crop.right = std::clamp<LONG>(srcCrop->right, crop.left, sw);
        crop.bottom = std::clamp<LONG>(srcCrop->bottom, crop.top, sh);
    }

    int cw = crop.right - crop.left;
    int ch = crop.bottom - crop.top;
    if (cw <= 0 || ch <= 0) return false;

    // Если область захвата чуть больше холста на толщину рамки окна (1..16 пикс с каждой стороны,
    // например 2566x1446 при мониторе 2560x1440), обрезаем выступающую рамку 1:1 без масштабирования
    if (cw >= width_ && ch >= height_ && (cw > width_ || ch > height_) &&
        (cw - width_) <= 32 && (ch - height_) <= 32) {
        const int trimX = (cw - width_) / 2;
        const int trimY = (ch - height_) / 2;
        crop.left += trimX;
        crop.top += trimY;
        crop.right = crop.left + width_;
        crop.bottom = crop.top + height_;
        cw = width_;
        ch = height_;
    } else {
        // Проверяем стандартные разрешения 16:9 с симметричной рамкой окна (например, 1926x1086 = 1920x1080 + 3px рамка)
        constexpr struct {
            int w;
            int h;
        } kStdRes[] = {
            {3840, 2160}, {2560, 1440}, {1920, 1080}, {1600, 900}, {1366, 768}, {1280, 720}
        };
        for (const auto& r : kStdRes) {
            const int dxBorder = cw - r.w;
            const int dyBorder = ch - r.h;
            if (dxBorder >= 2 && dxBorder <= 16 && (dxBorder % 2 == 0) &&
                dyBorder >= 2 && dyBorder <= 16 && (dyBorder % 2 == 0) &&
                dxBorder == dyBorder) {
                const int b = dxBorder / 2;
                crop.left += b;
                crop.top += b;
                crop.right = crop.left + r.w;
                crop.bottom = crop.top + r.h;
                cw = r.w;
                ch = r.h;
                break;
            }
        }
    }

    // Если размер чистой области совпадает с размером холста — прямое копирование 1:1 без ресемплинга
    if (cw == width_ && ch == height_) {
        if (crop.left == 0 && crop.top == 0 && sw == width_ && sh == height_) {
            context_->CopyResource(gpuFrame_.Get(), srcTex);
        } else {
            D3D11_BOX box{
                static_cast<UINT>(crop.left),
                static_cast<UINT>(crop.top),
                0,
                static_cast<UINT>(crop.right),
                static_cast<UINT>(crop.bottom),
                1
            };
            context_->CopySubresourceRegion(gpuFrame_.Get(), 0, 0, 0, 0, srcTex, 0, &box);
        }
        hasGpuFrame_ = true;
        return true;
    }

    // Попытка аппаратного масштабирования на GPU через ID3D11VideoProcessor (с сохранением пропорций окна)
    if (videoDevice_ && videoContext_) {
        if (!videoProcessor_ || vpSrcW_ != sw || vpSrcH_ != sh) {
            vpEnum_.Reset();
            videoProcessor_.Reset();
            D3D11_VIDEO_PROCESSOR_CONTENT_DESC cd{};
            cd.InputFrameFormat = D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE;
            cd.InputWidth = static_cast<UINT>(sw);
            cd.InputHeight = static_cast<UINT>(sh);
            cd.OutputWidth = static_cast<UINT>(width_);
            cd.OutputHeight = static_cast<UINT>(height_);
            cd.Usage = D3D11_VIDEO_USAGE_PLAYBACK_NORMAL;
            if (SUCCEEDED(videoDevice_->CreateVideoProcessorEnumerator(&cd, &vpEnum_)) && vpEnum_) {
                if (SUCCEEDED(videoDevice_->CreateVideoProcessor(vpEnum_.Get(), 0, &videoProcessor_))) {
                    vpSrcW_ = sw;
                    vpSrcH_ = sh;
                }
            }
        }

        if (videoProcessor_ && vpEnum_) {
            D3D11_VIDEO_PROCESSOR_INPUT_VIEW_DESC ivd{};
            ivd.FourCC = 0;
            ivd.ViewDimension = D3D11_VPIV_DIMENSION_TEXTURE2D;
            ivd.Texture2D.MipSlice = 0;
            ComPtr<ID3D11VideoProcessorInputView> inView;

            D3D11_VIDEO_PROCESSOR_OUTPUT_VIEW_DESC ovd{};
            ovd.ViewDimension = D3D11_VPOV_DIMENSION_TEXTURE2D;
            ovd.Texture2D.MipSlice = 0;
            ComPtr<ID3D11VideoProcessorOutputView> outView;

            if (SUCCEEDED(videoDevice_->CreateVideoProcessorInputView(srcTex, vpEnum_.Get(), &ivd, &inView)) &&
                SUCCEEDED(videoDevice_->CreateVideoProcessorOutputView(gpuFrame_.Get(), vpEnum_.Get(), &ovd, &outView))) {
                // Вычисляем вписанный прямоугольник по чистой клиентской области (cw x ch) без рамок окна
                const double scale = std::min(static_cast<double>(width_) / cw, static_cast<double>(height_) / ch);
                int dw = std::clamp(static_cast<int>(std::lround(cw * scale)), 2, width_);
                int dh = std::clamp(static_cast<int>(std::lround(ch * scale)), 2, height_);
                // Если пропорции окна практически равны 16:9 (разница <= 8 пикс), растягиваем на весь холст без микро-полос
                if (std::abs(dw - width_) <= 8) dw = width_;
                if (std::abs(dh - height_) <= 8) dh = height_;
                const int dx = (width_ - dw) / 2;
                const int dy = (height_ - dh) / 2;

                RECT srcRect = crop;
                RECT dstRect{dx, dy, dx + dw, dy + dh};
                videoContext_->VideoProcessorSetStreamSourceRect(videoProcessor_.Get(), 0, TRUE, &srcRect);
                videoContext_->VideoProcessorSetStreamDestRect(videoProcessor_.Get(), 0, TRUE, &dstRect);
                videoContext_->VideoProcessorSetOutputTargetRect(videoProcessor_.Get(), TRUE, &dstRect);

                D3D11_VIDEO_PROCESSOR_STREAM stream{};
                stream.Enable = TRUE;
                stream.pInputSurface = inView.Get();
                if (dw < width_ || dh < height_) {
                    clearCanvasBlack();
                }
                if (SUCCEEDED(videoContext_->VideoProcessorBlt(videoProcessor_.Get(), outView.Get(), 0, 1, &stream))) {
                    hasGpuFrame_ = true;
                    return true;
                }
            }
        }
    }

    // Fallback: центрированное копирование подизображения на чёрном фоне
    clearCanvasBlack();
    const UINT copyW = static_cast<UINT>(std::min(cw, width_));
    const UINT copyH = static_cast<UINT>(std::min(ch, height_));
    const UINT dstX = static_cast<UINT>((width_ - static_cast<int>(copyW)) / 2);
    const UINT dstY = static_cast<UINT>((height_ - static_cast<int>(copyH)) / 2);
    D3D11_BOX box{
        static_cast<UINT>(crop.left),
        static_cast<UINT>(crop.top),
        0,
        static_cast<UINT>(crop.left) + copyW,
        static_cast<UINT>(crop.top) + copyH,
        1
    };
    context_->CopySubresourceRegion(gpuFrame_.Get(), 0, dstX, dstY, 0, srcTex, 0, &box);
    hasGpuFrame_ = true;
    return true;
}

DxgiCapture::Result DxgiCapture::acquireWindowGpu(const std::string& targetExe) {
    if (!wgc_ || !wgc_->winrtDevice) return Result::Timeout;

    HWND hwnd = findTargetWindow(targetExe);
    if (!hwnd && targetExe == "__active_game__" && isValidCaptureWindow(wgc_->lastActiveGameHwnd)) {
        // Если пользователь кратковременно переключился (Alt+Tab) на рабочий стол или в Reliver,
        // продолжаем захватывать последнее активное окно игры!
        hwnd = wgc_->lastActiveGameHwnd;
    }
    if (hwnd && targetExe == "__active_game__") {
        wgc_->lastActiveGameHwnd = hwnd;
    }

    if (!hwnd) {
        if (wgc_->currentHwnd) {
            wgc_->stopSession();
            clearCanvasBlack();
        }
        return Result::Timeout;
    }

    // Если целевое окно изменилось — запускаем новую WGC-сессию для этого HWND
    if (hwnd != wgc_->currentHwnd || !wgc_->framePool || !wgc_->session) {
        wgc_->stopSession();
        try {
            auto interopFactory = winrt::get_activation_factory<
                winrt::Windows::Graphics::Capture::GraphicsCaptureItem,
                IGraphicsCaptureItemInterop>();
            winrt::Windows::Graphics::Capture::GraphicsCaptureItem item{nullptr};
            HRESULT hr = interopFactory->CreateForWindow(
                hwnd,
                winrt::guid_of<ABI::Windows::Graphics::Capture::IGraphicsCaptureItem>(),
                winrt::put_abi(item));
            if (FAILED(hr) || !item) {
                return Result::Timeout;
            }

            const auto size = item.Size();
            if (size.Width <= 0 || size.Height <= 0) {
                return Result::Timeout;
            }

            auto pool = winrt::Windows::Graphics::Capture::Direct3D11CaptureFramePool::CreateFreeThreaded(
                wgc_->winrtDevice,
                winrt::Windows::Graphics::DirectX::DirectXPixelFormat::B8G8R8A8UIntNormalized,
                2,
                size);
            auto session = pool.CreateCaptureSession(item);
            try { session.IsCursorCaptureEnabled(true); } catch (...) {}
            try { session.IsBorderRequired(false); } catch (...) {}
            session.StartCapture();

            wgc_->currentHwnd = hwnd;
            wgc_->lastItemW = size.Width;
            wgc_->lastItemH = size.Height;
            wgc_->item = std::move(item);
            wgc_->framePool = std::move(pool);
            wgc_->session = std::move(session);
        } catch (...) {
            wgc_->stopSession();
            return Result::Timeout;
        }
    }

    try {
        // Забираем самый свежий кадр из пула WGC
        winrt::Windows::Graphics::Capture::Direct3D11CaptureFrame latestFrame{nullptr};
        while (auto f = wgc_->framePool.TryGetNextFrame()) {
            latestFrame = std::move(f);
        }
        if (!latestFrame) {
            return Result::Timeout;
        }

        const auto contentSize = latestFrame.ContentSize();
        if (contentSize.Width > 0 && contentSize.Height > 0 &&
            (contentSize.Width != wgc_->lastItemW || contentSize.Height != wgc_->lastItemH)) {
            wgc_->lastItemW = contentSize.Width;
            wgc_->lastItemH = contentSize.Height;
            wgc_->framePool.Recreate(
                wgc_->winrtDevice,
                winrt::Windows::Graphics::DirectX::DirectXPixelFormat::B8G8R8A8UIntNormalized,
                2,
                contentSize);
        }

        auto access = latestFrame.Surface().as<Windows::Graphics::DirectX::Direct3D11::IDirect3DDxgiInterfaceAccess>();
        ComPtr<ID3D11Texture2D> srcTex;
        if (SUCCEEDED(access->GetInterface(IID_PPV_ARGS(&srcTex))) && srcTex) {
            D3D11_TEXTURE2D_DESC td{};
            srcTex->GetDesc(&td);
            const RECT clientCrop = computeWindowClientCrop(
                hwnd, static_cast<int>(td.Width), static_cast<int>(td.Height), monitorRect_);
            if (blitTextureToCanvas(srcTex.Get(), &clientCrop)) {
                return Result::NewFrame;
            }
        }
    } catch (...) {
        wgc_->stopSession();
    }
    return Result::Timeout;
}

DxgiCapture::Result DxgiCapture::acquireGpu(unsigned timeoutMs) {
    // Если окно захвата неактивно более 10 минут — бесшовно переключаемся на «Весь экран»
    if (checkWindowInactivityTimeout()) {
        if (wgc_) {
            wgc_->stopSession();
            wgc_->lastActiveGameHwnd = nullptr;
        }
    }

    std::string target;
    {
        std::lock_guard lock(targetMutex_);
        target = targetWindow_;
    }

    // Режим захвата конкретного окна или активной игры через Windows.Graphics.Capture
    if (!target.empty()) {
        return acquireWindowGpu(target);
    }

    // Режим захвата всего экрана через DXGI Desktop Duplication
    if (isDeviceLost()) return Result::Error;
    if (!duplication_ && !createDuplication()) {
        return isDeviceLost() ? Result::Error : Result::Timeout;
    }

    DXGI_OUTDUPL_FRAME_INFO info{};
    ComPtr<IDXGIResource> resource;
    HRESULT hr = duplication_->AcquireNextFrame(timeoutMs, &info, &resource);
    if (hr == DXGI_ERROR_WAIT_TIMEOUT) return Result::Timeout;
    if (hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET) {
        duplication_.Reset();
        return Result::Error;
    }
    if (hr == DXGI_ERROR_ACCESS_LOST || hr == DXGI_ERROR_INVALID_CALL) {
        duplication_.Reset();
        return Result::Timeout;
    }
    if (FAILED(hr)) {
        duplication_.Reset();
        return isDeviceLost() ? Result::Error : Result::Timeout;
    }

    // Обновился только курсор, картинка прежняя — пропускаем копирование.
    if (info.LastPresentTime.QuadPart == 0) {
        duplication_->ReleaseFrame();
        return Result::Timeout;
    }

    ComPtr<ID3D11Texture2D> tex;
    if (SUCCEEDED(resource.As(&tex)) && tex && gpuFrame_) {
        RECT fgCrop{};
        const RECT* cropPtr = computeForegroundBorderlessCrop(monitorRect_, fgCrop) ? &fgCrop : nullptr;
        if (blitTextureToCanvas(tex.Get(), cropPtr)) {
            D3D11_TEXTURE2D_DESC sd{};
            tex->GetDesc(&sd);
            // Маскирование при захвате рабочего стола
            if (static_cast<int>(sd.Width) == width_ && static_cast<int>(sd.Height) == height_) applyPrivacyMask();
        }
    }
    duplication_->ReleaseFrame();
    return hasGpuFrame_ ? Result::NewFrame : Result::Timeout;
}

void DxgiCapture::applyPrivacyMask() {
    if (!hideNotifications_.load()) {
        if (privacyMask_) {  // функцию выключили — останавливаем фоновый поток и освобождаем память VRAM
            privacyMask_.reset();
            cleanFrame_.Reset();
        }
        return;
    }
    if (!gpuFrame_ || !context_ || !device_) return;
    if (!privacyMask_) privacyMask_ = std::make_unique<PrivacyMask>();

    if (!cleanFrame_) {
        D3D11_TEXTURE2D_DESC gd{};
        gpuFrame_->GetDesc(&gd);
        gd.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
        gd.MiscFlags = 0;
        if (FAILED(device_->CreateTexture2D(&gd, nullptr, &cleanFrame_))) return;
        // Если уведомление уже висит в первом кадре, подменяем чёрным, а не мусором из VRAM
        ComPtr<ID3D11RenderTargetView> rtv;
        if (SUCCEEDED(device_->CreateRenderTargetView(cleanFrame_.Get(), nullptr, &rtv))) {
            const float black[4] = {0.0f, 0.0f, 0.0f, 1.0f};
            context_->ClearRenderTargetView(rtv.Get(), black);
        }
    }

    std::vector<D3D11_BOX> boxes;
    for (const RECT& r : privacyMask_->activeRects()) {
        const LONG l = std::clamp<LONG>(r.left - monitorRect_.left, 0, width_);
        const LONG t = std::clamp<LONG>(r.top - monitorRect_.top, 0, height_);
        const LONG rt = std::clamp<LONG>(r.right - monitorRect_.left, 0, width_);
        const LONG b = std::clamp<LONG>(r.bottom - monitorRect_.top, 0, height_);
        if (rt <= l || b <= t) continue;
        boxes.push_back(D3D11_BOX{static_cast<UINT>(l), static_cast<UINT>(t), 0, static_cast<UINT>(rt),
                                  static_cast<UINT>(b), 1});
    }

    if (boxes.empty()) {
        // Уведомлений нет — обновляем «чистый» снимок экрана (копия в VRAM, без участия CPU)
        context_->CopyResource(cleanFrame_.Get(), gpuFrame_.Get());
        return;
    }
    for (const D3D11_BOX& box : boxes) {
        context_->CopySubresourceRegion(gpuFrame_.Get(), 0, box.left, box.top, 0, cleanFrame_.Get(), 0, &box);
    }
}

bool DxgiCapture::readbackBgra(std::vector<uint8_t>& bgra) {
    if (!hasGpuFrame_ || !gpuFrame_ || !staging_ || !context_) return false;

    context_->CopyResource(staging_.Get(), gpuFrame_.Get());
    D3D11_MAPPED_SUBRESOURCE m{};
    if (FAILED(context_->Map(staging_.Get(), 0, D3D11_MAP_READ, 0, &m))) return false;

    const size_t rowBytes = static_cast<size_t>(width_) * 4;
    bgra.resize(rowBytes * height_);
    for (int y = 0; y < height_; ++y)
        std::memcpy(bgra.data() + y * rowBytes, static_cast<const uint8_t*>(m.pData) + y * m.RowPitch,
                    rowBytes);
    context_->Unmap(staging_.Get(), 0);
    return true;
}

DxgiCapture::Result DxgiCapture::acquire(unsigned timeoutMs, std::vector<uint8_t>& bgra) {
    Result r = acquireGpu(timeoutMs);
    if (r != Result::NewFrame) return r;
    return readbackBgra(bgra) ? Result::NewFrame : Result::Error;
}

}  // namespace reliver
