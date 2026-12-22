#include "core/game_fps_monitor.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <d3d11.h>
#include <dwmapi.h>
#include <dxgi1_2.h>
#include <evntcons.h>
#include <evntrace.h>
#include <windows.graphics.capture.interop.h>
#include <windows.graphics.directx.direct3d11.interop.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Graphics.Capture.h>
#include <winrt/Windows.Graphics.DirectX.Direct3D11.h>
#include <wrl/client.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <cwctype>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#pragma comment(lib, "advapi32.lib")

using Microsoft::WRL::ComPtr;
using Clock = std::chrono::steady_clock;

namespace reliver {

namespace {

// Официальные GUID системных ETW-провайдеров Windows (те же, что в Intel PresentMon / NVIDIA FrameView)
// Microsoft-Windows-DXGI {CA11C036-0102-4A2D-A6AD-F03CFED5D3C9}
constexpr GUID kDxgiProviderGuid = {
    0xCA11C036, 0x0102, 0x4A2D, {0xA6, 0xAD, 0xF0, 0x3C, 0xFE, 0xD5, 0xD3, 0xC9}};
// Microsoft-Windows-DxgKrnl {802EC45A-1E99-4B83-9920-87C98277BA9D}
constexpr GUID kDxgKrnlProviderGuid = {
    0x802EC45A, 0x1E99, 0x4B83, {0x99, 0x20, 0x87, 0xC9, 0x82, 0x77, 0xBA, 0x9D}};
// Microsoft-Windows-D3D9 {783ACA0A-790E-4D7F-8451-AA850511C6B9}
constexpr GUID kD3d9ProviderGuid = {
    0x783ACA0A, 0x790E, 0x4D7F, {0x84, 0x51, 0xAA, 0x85, 0x05, 0x11, 0xC6, 0xB9}};

constexpr uint64_t kDxgKrnlKeywordPresent = 0x08000000ULL;
constexpr uint32_t kDxgiPresentTestFlag = 0x00000001u;
constexpr size_t kMaxStampsPerStream = 2400;

bool guidEqual(const GUID& a, const GUID& b) {
    return std::memcmp(&a, &b, sizeof(GUID)) == 0;
}

double queryMonitorHzForWindow(HWND hwnd) {
    HMONITOR hMon = hwnd && IsWindow(hwnd)
                        ? MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST)
                        : MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY);
    if (hMon) {
        MONITORINFOEXW mi{};
        mi.cbSize = sizeof(mi);
        if (GetMonitorInfoW(hMon, &mi)) {
            DEVMODEW dm{};
            dm.dmSize = sizeof(dm);
            if (EnumDisplaySettingsW(mi.szDevice, ENUM_CURRENT_SETTINGS, &dm) && dm.dmDisplayFrequency >= 24) {
                return static_cast<double>(dm.dmDisplayFrequency);
            }
        }
    }
    DWM_TIMING_INFO ti{};
    ti.cbSize = sizeof(ti);
    if (SUCCEEDED(DwmGetCompositionTimingInfo(nullptr, &ti)) && ti.rateRefresh.uiDenominator > 0) {
        const double hz = static_cast<double>(ti.rateRefresh.uiNumerator) / ti.rateRefresh.uiDenominator;
        if (hz >= 24.0 && hz <= 1000.0) return hz;
    }
    return 60.0;
}

std::wstring queryExeBaseLower(DWORD pid) {
    if (pid == 0) return {};
    HANDLE hProc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!hProc) return {};
    wchar_t buf[MAX_PATH] = {};
    DWORD sz = MAX_PATH;
    std::wstring out;
    if (QueryFullProcessImageNameW(hProc, 0, buf, &sz) && sz > 0) {
        std::wstring full(buf, sz);
        const size_t pos = full.find_last_of(L"\\/");
        out = (pos == std::wstring::npos) ? full : full.substr(pos + 1);
        for (wchar_t& c : out) c = static_cast<wchar_t>(std::towlower(c));
    }
    CloseHandle(hProc);
    return out;
}

// Для UWP-приложений (Minecraft Bedrock, игры Xbox Game Pass и т.п.) верхнее окно принадлежит
// ApplicationFrameHost.exe, а реальный рендер идёт в дочернем CoreWindow другого процесса.
DWORD resolveRenderPidForWindow(HWND hwnd) {
    if (!hwnd || !IsWindow(hwnd)) return 0;
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid == 0) return 0;

    if (queryExeBaseLower(pid) == L"applicationframehost.exe") {
        struct SearchCtx {
            DWORD hostPid = 0;
            DWORD foundPid = 0;
        } ctx{pid, 0};
        EnumChildWindows(
            hwnd,
            [](HWND child, LPARAM lp) -> BOOL {
                auto* c = reinterpret_cast<SearchCtx*>(lp);
                DWORD cpid = 0;
                GetWindowThreadProcessId(child, &cpid);
                if (cpid != 0 && cpid != c->hostPid) {
                    c->foundPid = cpid;
                    return FALSE;
                }
                return TRUE;
            },
            reinterpret_cast<LPARAM>(&ctx));
        if (ctx.foundPid != 0) return ctx.foundPid;
    }
    return pid;
}

}  // namespace

struct GameFpsMonitor::Impl {
    struct FrameStamp {
        int64_t tsQpc = 0;
        double dtMs = 0.0;
    };

    struct FrameStream {
        int64_t lastQpc = 0;
        bool hasLast = false;
        std::deque<FrameStamp> stamps;

        void pushQpc(int64_t tsQpc, double qpcFreq) {
            if (hasLast && tsQpc > lastQpc && qpcFreq > 0.0) {
                const double dtMs = static_cast<double>(tsQpc - lastQpc) * 1000.0 / qpcFreq;
                if (dtMs >= 0.05 && dtMs <= 2000.0) {
                    stamps.push_back({tsQpc, dtMs});
                    while (stamps.size() > kMaxStampsPerStream) {
                        stamps.pop_front();
                    }
                }
            }
            lastQpc = tsQpc;
            hasLast = true;
        }

        void pruneOld(int64_t nowQpc, double qpcFreq, double maxAgeSec) {
            const int64_t cutoff = nowQpc - static_cast<int64_t>(maxAgeSec * qpcFreq);
            while (!stamps.empty() && stamps.front().tsQpc < cutoff) {
                stamps.pop_front();
            }
        }
    };

    // Общее состояние
    double qpcFreq = 10000000.0;
    std::atomic<bool> running{false};
    std::atomic<DWORD> targetPid{0};
    HWND targetHwnd = nullptr;
    double monitorHz = 60.0;

    // ETW-трассировка Present-событий (основной точный источник реального FPS игры)
    std::wstring etwSessionName;
    TRACEHANDLE etwSessionHandle = 0;
    TRACEHANDLE etwTraceHandle = INVALID_PROCESSTRACE_HANDLE;
    std::atomic<bool> etwActive{false};
    std::atomic<bool> etwStopRequested{false};
    bool etwAccessDenied = false;
    std::thread etwThread;
    int flushCounter = 0;

    // Резервный WGC-захват (используется ТОЛЬКО если Windows отказала в запуске ETW из-за отсутствия прав)
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    winrt::Windows::Graphics::DirectX::Direct3D11::IDirect3DDevice winrtDevice{nullptr};
    winrt::Windows::Graphics::Capture::GraphicsCaptureItem item{nullptr};
    winrt::Windows::Graphics::Capture::Direct3D11CaptureFramePool framePool{nullptr};
    winrt::Windows::Graphics::Capture::GraphicsCaptureSession session{nullptr};
    winrt::event_token frameArrivedToken{};
    bool hasToken = false;

    // Буферы меток по приоритетным источникам (разделены, чтобы исключить двойной подсчёт одного кадра)
    mutable std::mutex dataMutex;
    std::unordered_map<uint64_t, FrameStream> dxgiStreams;  // Priority 1: DX10/DX11/DX12/Vulkan-DXGI (per swapchain)
    FrameStream d3d9Stream;                                 // Priority 2: DirectX 9
    FrameStream dxgkPresentStream;                          // Priority 3: DxgKrnl Event 184 (OpenGL / Native Vulkan)
    FrameStream dxgkHistoryStream;                          // Priority 4: DxgKrnl Event 171 / 215
    FrameStream wgcFallbackStream;                          // Fallback: только при недоступном ETW
    std::deque<float> history;

    Impl() {
        LARGE_INTEGER freq{};
        if (QueryPerformanceFrequency(&freq) && freq.QuadPart > 0) {
            qpcFreq = static_cast<double>(freq.QuadPart);
        }
        etwSessionName = L"ReliverGameFps_" + std::to_wstring(GetCurrentProcessId());
    }

    static int64_t nowQpc() {
        LARGE_INTEGER q{};
        QueryPerformanceCounter(&q);
        return q.QuadPart;
    }

    void clearStreamsLocked() {
        dxgiStreams.clear();
        d3d9Stream = FrameStream{};
        dxgkPresentStream = FrameStream{};
        dxgkHistoryStream = FrameStream{};
        wgcFallbackStream = FrameStream{};
        history.clear();
    }

    static std::vector<uint8_t> makeTracePropertiesBuf(const std::wstring& sessionName) {
        const size_t nameBytes = (sessionName.size() + 2) * sizeof(wchar_t);
        std::vector<uint8_t> buf(sizeof(EVENT_TRACE_PROPERTIES) + nameBytes, 0);
        auto* p = reinterpret_cast<EVENT_TRACE_PROPERTIES*>(buf.data());
        p->Wnode.BufferSize = static_cast<ULONG>(buf.size());
        p->Wnode.Flags = WNODE_FLAG_TRACED_GUID;
        p->Wnode.ClientContext = 1;  // QPC-таймер (микросекундная точность, не зависит от буферизации ETW)
        p->BufferSize = 32;          // 32 КБ буферы для минимальной задержки доставки событий
        p->MinimumBuffers = 2;
        p->MaximumBuffers = 16;
        p->FlushTimer = 1;           // не более 1 сек ожидания ядра
        p->LogFileMode = EVENT_TRACE_REAL_TIME_MODE;
        p->LoggerNameOffset = sizeof(EVENT_TRACE_PROPERTIES);
        return buf;
    }

    static ULONG WINAPI onBufferCallback(PEVENT_TRACE_LOGFILEW logFile) {
        auto* self = static_cast<Impl*>(logFile ? logFile->Context : nullptr);
        if (self && self->etwStopRequested.load(std::memory_order_relaxed)) {
            return FALSE;
        }
        return TRUE;
    }

    static VOID WINAPI onEventRecord(PEVENT_RECORD rec) {
        if (!rec || !rec->UserContext) return;
        auto* self = static_cast<Impl*>(rec->UserContext);
        if (self->etwStopRequested.load(std::memory_order_relaxed)) return;

        const DWORD wantPid = self->targetPid.load(std::memory_order_relaxed);
        if (wantPid == 0 || rec->EventHeader.ProcessId != wantPid) return;

        const GUID& prov = rec->EventHeader.ProviderId;
        const USHORT id = rec->EventHeader.EventDescriptor.Id;
        const UCHAR opcode = rec->EventHeader.EventDescriptor.Opcode;
        const int64_t tsQpc = rec->EventHeader.TimeStamp.QuadPart;

        if (guidEqual(prov, kDxgiProviderGuid)) {
            // Event 42 = Present_Start, Event 55 = PresentMultiplaneOverlay_Start
            if ((id == 42 || id == 55) && opcode == EVENT_TRACE_TYPE_START) {
                uint64_t swapChain = 0;
                uint32_t flags = 0;
                if (rec->UserData && rec->UserDataLength >= 12) {
                    std::memcpy(&swapChain, rec->UserData, sizeof(uint64_t));
                    std::memcpy(&flags, static_cast<const uint8_t*>(rec->UserData) + 8, sizeof(uint32_t));
                    if ((flags & kDxgiPresentTestFlag) != 0) return;  // пропускаем тестовые проверки DXGI_PRESENT_TEST
                } else if (rec->UserData && rec->UserDataLength >= 8) {
                    std::memcpy(&swapChain, rec->UserData, sizeof(uint64_t));
                }
                std::lock_guard lock(self->dataMutex);
                if (self->dxgiStreams.size() < 8 || self->dxgiStreams.count(swapChain) > 0) {
                    self->dxgiStreams[swapChain].pushQpc(tsQpc, self->qpcFreq);
                }
            }
            return;
        }

        if (guidEqual(prov, kD3d9ProviderGuid)) {
            if (id == 1 && opcode == EVENT_TRACE_TYPE_START) {
                std::lock_guard lock(self->dataMutex);
                self->d3d9Stream.pushQpc(tsQpc, self->qpcFreq);
            }
            return;
        }

        if (guidEqual(prov, kDxgKrnlProviderGuid)) {
            if (id == 184) {
                // DxgKrnl Task 107 Present (OpenGL / Native Vulkan / D3D kernel Present)
                std::lock_guard lock(self->dataMutex);
                self->dxgkPresentStream.pushQpc(tsQpc, self->qpcFreq);
            } else if ((id == 171 || id == 215) && opcode == EVENT_TRACE_TYPE_START) {
                // PresentHistory_Start / PresentHistoryDetailed_Start
                std::lock_guard lock(self->dataMutex);
                self->dxgkHistoryStream.pushQpc(tsQpc, self->qpcFreq);
            }
        }
    }

    bool startEtwSession() {
        if (etwActive.load()) return true;

        etwStopRequested.store(false);
        etwAccessDenied = false;

        auto propBuf = makeTracePropertiesBuf(etwSessionName);
        auto* props = reinterpret_cast<EVENT_TRACE_PROPERTIES*>(propBuf.data());

        // Завершаем зависшую сессию с тем же именем, если она осталась от аварийного завершения
        ControlTraceW(0, etwSessionName.c_str(), props, EVENT_TRACE_CONTROL_STOP);

        propBuf = makeTracePropertiesBuf(etwSessionName);
        props = reinterpret_cast<EVENT_TRACE_PROPERTIES*>(propBuf.data());

        ULONG st = StartTraceW(&etwSessionHandle, etwSessionName.c_str(), props);
        if (st == ERROR_ACCESS_DENIED) {
            etwAccessDenied = true;
            etwSessionHandle = 0;
            return false;
        }
        if (st != ERROR_SUCCESS) {
            etwSessionHandle = 0;
            return false;
        }

        // Подключаем 3 лёгких провайдера с узкими масками ключевых слов (только Present-события, <0.1% CPU)
        EnableTraceEx2(etwSessionHandle, &kDxgiProviderGuid, EVENT_CONTROL_CODE_ENABLE_PROVIDER,
                       TRACE_LEVEL_INFORMATION, 0x2ULL, 0, 0, nullptr);
        EnableTraceEx2(etwSessionHandle, &kD3d9ProviderGuid, EVENT_CONTROL_CODE_ENABLE_PROVIDER,
                       TRACE_LEVEL_INFORMATION, 0x2ULL, 0, 0, nullptr);
        EnableTraceEx2(etwSessionHandle, &kDxgKrnlProviderGuid, EVENT_CONTROL_CODE_ENABLE_PROVIDER,
                       TRACE_LEVEL_INFORMATION, kDxgKrnlKeywordPresent, 0, 0, nullptr);

        EVENT_TRACE_LOGFILEW log{};
        log.LoggerName = const_cast<LPWSTR>(etwSessionName.c_str());
        log.ProcessTraceMode =
            PROCESS_TRACE_MODE_REAL_TIME | PROCESS_TRACE_MODE_EVENT_RECORD | PROCESS_TRACE_MODE_RAW_TIMESTAMP;
        log.EventRecordCallback = &Impl::onEventRecord;
        log.BufferCallback = &Impl::onBufferCallback;
        log.Context = this;

        etwTraceHandle = OpenTraceW(&log);
        if (etwTraceHandle == INVALID_PROCESSTRACE_HANDLE) {
            stopEtwSession();
            return false;
        }

        etwActive.store(true);
        const TRACEHANDLE traceHandleCopy = etwTraceHandle;
        etwThread = std::thread([traceHandleCopy] {
            TRACEHANDLE h = traceHandleCopy;
            ProcessTrace(&h, 1, nullptr, nullptr);
        });
        return true;
    }

    void flushEtwSession() {
        if (!etwActive.load() || etwSessionHandle == 0) return;
        auto propBuf = makeTracePropertiesBuf(etwSessionName);
        auto* props = reinterpret_cast<EVENT_TRACE_PROPERTIES*>(propBuf.data());
        ControlTraceW(etwSessionHandle, nullptr, props, EVENT_TRACE_CONTROL_FLUSH);
    }

    void stopEtwSession() {
        etwStopRequested.store(true);
        etwActive.store(false);

        if (etwSessionHandle != 0) {
            auto propBuf = makeTracePropertiesBuf(etwSessionName);
            auto* props = reinterpret_cast<EVENT_TRACE_PROPERTIES*>(propBuf.data());
            ControlTraceW(etwSessionHandle, nullptr, props, EVENT_TRACE_CONTROL_STOP);
            etwSessionHandle = 0;
        }
        if (etwTraceHandle != INVALID_PROCESSTRACE_HANDLE) {
            CloseTrace(etwTraceHandle);
            etwTraceHandle = INVALID_PROCESSTRACE_HANDLE;
        }
        if (etwThread.joinable()) {
            etwThread.join();
        }
    }

    // --- Резервный WGC-путь (только если ETW недоступен из-за отсутствия прав) ---
    bool ensureD3dDevice() {
        if (device && winrtDevice && SUCCEEDED(device->GetDeviceRemovedReason())) return true;
        winrtDevice = nullptr;
        context.Reset();
        device.Reset();

        const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0};
        if (FAILED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr,
                                     D3D11_CREATE_DEVICE_BGRA_SUPPORT, levels, 2,
                                     D3D11_SDK_VERSION, &device, nullptr, &context))) {
            return false;
        }
        ComPtr<IDXGIDevice> dxgiDev;
        if (FAILED(device.As(&dxgiDev)) || !dxgiDev) return false;
        winrt::com_ptr<::IInspectable> inspectable;
        if (FAILED(CreateDirect3D11DeviceFromDXGIDevice(dxgiDev.Get(), inspectable.put()))) return false;
        winrtDevice = inspectable.as<winrt::Windows::Graphics::DirectX::Direct3D11::IDirect3DDevice>();
        return winrtDevice != nullptr;
    }

    void stopWgcFallback() {
        try {
            if (framePool && hasToken) {
                framePool.FrameArrived(frameArrivedToken);
                hasToken = false;
            }
        } catch (...) {}
        try { if (session) session.Close(); } catch (...) {}
        try { if (framePool) framePool.Close(); } catch (...) {}
        session = nullptr;
        framePool = nullptr;
        item = nullptr;
    }

    void startWgcFallback(HWND hwnd) {
        stopWgcFallback();
        if (!hwnd || !IsWindow(hwnd) || !IsWindowVisible(hwnd) || IsIconic(hwnd)) return;
        RECT rc{};
        if (!GetClientRect(hwnd, &rc) || (rc.right - rc.left) < 120 || (rc.bottom - rc.top) < 90) return;
        if (!ensureD3dDevice()) return;

        try {
            auto interopFactory = winrt::get_activation_factory<
                winrt::Windows::Graphics::Capture::GraphicsCaptureItem,
                IGraphicsCaptureItemInterop>();
            winrt::Windows::Graphics::Capture::GraphicsCaptureItem capItem{nullptr};
            if (FAILED(interopFactory->CreateForWindow(
                    hwnd,
                    winrt::guid_of<ABI::Windows::Graphics::Capture::IGraphicsCaptureItem>(),
                    winrt::put_abi(capItem))) ||
                !capItem) {
                return;
            }
            const auto size = capItem.Size();
            if (size.Width <= 0 || size.Height <= 0) return;

            auto pool = winrt::Windows::Graphics::Capture::Direct3D11CaptureFramePool::CreateFreeThreaded(
                winrtDevice,
                winrt::Windows::Graphics::DirectX::DirectXPixelFormat::B8G8R8A8UIntNormalized,
                3,
                size);
            Impl* raw = this;
            frameArrivedToken = pool.FrameArrived(
                [raw](winrt::Windows::Graphics::Capture::Direct3D11CaptureFramePool const& sender,
                      winrt::Windows::Foundation::IInspectable const&) {
                    int cnt = 0;
                    try {
                        while (auto frame = sender.TryGetNextFrame()) {
                            frame.Close();
                            ++cnt;
                        }
                    } catch (...) {}
                    if (cnt <= 0) return;
                    const int64_t ts = nowQpc();
                    std::lock_guard lock(raw->dataMutex);
                    for (int i = 0; i < cnt; ++i) {
                        raw->wgcFallbackStream.pushQpc(ts + i, raw->qpcFreq);
                    }
                });
            hasToken = true;
            auto sess = pool.CreateCaptureSession(capItem);
            try { sess.IsCursorCaptureEnabled(false); } catch (...) {}
            try { sess.IsBorderRequired(false); } catch (...) {}
            sess.StartCapture();
            item = std::move(capItem);
            framePool = std::move(pool);
            session = std::move(sess);
        } catch (...) {
            stopWgcFallback();
        }
    }

    ~Impl() {
        running.store(false);
        stopEtwSession();
        stopWgcFallback();
        winrtDevice = nullptr;
        context.Reset();
        device.Reset();
    }
};

GameFpsMonitor::GameFpsMonitor() : impl_(std::make_unique<Impl>()) {}

GameFpsMonitor::~GameFpsMonitor() {
    stop();
}

void GameFpsMonitor::start(void* targetHwnd) {
    HWND hwnd = static_cast<HWND>(targetHwnd);
    impl_->targetHwnd = hwnd;
    impl_->monitorHz = queryMonitorHzForWindow(hwnd);

    const DWORD newPid = resolveRenderPidForWindow(hwnd);
    const DWORD oldPid = impl_->targetPid.exchange(newPid, std::memory_order_acq_rel);
    if (newPid != oldPid) {
        std::lock_guard lock(impl_->dataMutex);
        impl_->clearStreamsLocked();
    }

    // Если ETW уже запущена — просто мгновенно переключили целевой PID (0 мс задержки, без перезапуска сессии!)
    if (!impl_->etwActive.load()) {
        if (impl_->startEtwSession()) {
            impl_->stopWgcFallback();
        } else {
            // Запасной вариант (если у учётной записи нет прав Performance Log Users / Admin)
            impl_->startWgcFallback(hwnd);
        }
    }
    impl_->running.store(true);
}

void GameFpsMonitor::stop() {
    if (!impl_) return;
    impl_->running.store(false);
    impl_->targetPid.store(0, std::memory_order_relaxed);
    impl_->stopEtwSession();
    impl_->stopWgcFallback();
}

bool GameFpsMonitor::isRunning() const {
    return impl_ && impl_->running.load();
}

GameFpsSnapshot GameFpsMonitor::sample() {
    GameFpsSnapshot snap;
    snap.monitorHz = impl_->monitorHz;
    snap.usingEtw = impl_->etwActive.load();
    snap.etwAccessDenied = impl_->etwAccessDenied;

    // Раз в ~200 мс (каждый 2-й тик) просим ETW сбросить накопленные Present-события в наш поток без задержки
    if (snap.usingEtw && (++impl_->flushCounter >= 2)) {
        impl_->flushCounter = 0;
        impl_->flushEtwSession();
    }

    const int64_t now = Impl::nowQpc();
    const int64_t cutoff1s = now - static_cast<int64_t>(1.0 * impl_->qpcFreq);
    const int64_t cutoff2s = now - static_cast<int64_t>(2.0 * impl_->qpcFreq);

    std::vector<double> recent1sDts;
    std::vector<double> window2sDts;
    std::string chosenTag;

    auto collectFromStream = [&](Impl::FrameStream& st, const char* tag) -> bool {
        st.pruneOld(now, impl_->qpcFreq, 2.3);
        recent1sDts.clear();
        window2sDts.clear();
        for (const auto& s : st.stamps) {
            if (s.tsQpc >= cutoff2s) window2sDts.push_back(s.dtMs);
            if (s.tsQpc >= cutoff1s) recent1sDts.push_back(s.dtMs);
        }
        if (recent1sDts.size() >= 2) {
            chosenTag = tag;
            return true;
        }
        return false;
    };

    {
        std::lock_guard lock(impl_->dataMutex);

        bool gotFrames = false;
        if (snap.usingEtw) {
            // Приоритет 1: DXGI Present (выбираем основной swapchain с наибольшим числом кадров за последнюю секунду)
            Impl::FrameStream* bestDxgi = nullptr;
            size_t bestCount = 0;
            for (auto& [scId, st] : impl_->dxgiStreams) {
                st.pruneOld(now, impl_->qpcFreq, 2.3);
                size_t cnt1s = 0;
                for (const auto& s : st.stamps) {
                    if (s.tsQpc >= cutoff1s) ++cnt1s;
                }
                if (cnt1s > bestCount) {
                    bestCount = cnt1s;
                    bestDxgi = &st;
                }
            }
            if (bestDxgi && bestCount >= 2) {
                gotFrames = collectFromStream(*bestDxgi, "DXGI");
            }
            // Приоритет 2: DirectX 9 Present
            if (!gotFrames) {
                gotFrames = collectFromStream(impl_->d3d9Stream, "D3D9");
            }
            // Приоритет 3: DxgKrnl Event 184 Present (OpenGL / Minecraft / Native Vulkan)
            if (!gotFrames) {
                gotFrames = collectFromStream(impl_->dxgkPresentStream, "DxgKrnl");
            }
            // Приоритет 4: DxgKrnl PresentHistory (171 / 215)
            if (!gotFrames) {
                gotFrames = collectFromStream(impl_->dxgkHistoryStream, "DxgKrnl");
            }
        } else {
            gotFrames = collectFromStream(impl_->wgcFallbackStream, "WGC");
        }

        if (gotFrames && recent1sDts.size() >= 2) {
            double sumMs = 0.0;
            for (double dt : recent1sDts) sumMs += dt;
            const double avgMs = sumMs / static_cast<double>(recent1sDts.size());
            snap.frametimeMs = std::clamp(avgMs, 0.05, 2000.0);
            snap.fps = std::clamp(1000.0 / snap.frametimeMs, 1.0, 9999.0);
            snap.hasLiveWindowFps = true;
            snap.sourceTag = chosenTag;

            if (!window2sDts.empty()) {
                std::sort(window2sDts.begin(), window2sDts.end(), std::greater<double>());
                const size_t topN = std::max<size_t>(1, window2sDts.size() / 100);
                double slowSum = 0.0;
                for (size_t i = 0; i < topN; ++i) slowSum += window2sDts[i];
                const double slowAvgMs = slowSum / static_cast<double>(topN);
                snap.onePercentLow = std::clamp(1000.0 / std::max(0.05, slowAvgMs), 1.0, snap.fps);
            } else {
                snap.onePercentLow = snap.fps;
            }
        }

        impl_->history.push_back(static_cast<float>(snap.fps));
        while (impl_->history.size() > 60) {
            impl_->history.pop_front();
        }
        snap.history.assign(impl_->history.begin(), impl_->history.end());
    }

    return snap;
}

}  // namespace reliver
