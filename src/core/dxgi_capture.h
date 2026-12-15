#pragma once
// Захват экрана (DXGI Desktop Duplication) и захват отдельных окон игр/приложений (Windows.Graphics.Capture).
// Основной путь — Zero-Copy на GPU (текстура ID3D11Texture2D остаётся в видеопамяти VRAM
// и напрямую передаётся аппаратному кодеру AMF/NVENC/QSV без чтения в ОЗУ).
// Чтение в CPU-память (readbackBgra) выполняется только по запросу (скриншот или вкладка предпросмотра).

#include <atomic>
#include <chrono>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "core/privacy_mask.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <d3d11.h>
#include <d3d10.h>
#include <dxgi1_2.h>
#include <wrl/client.h>

namespace reliver {

struct MonitorInfo {
    int index = 0;
    std::string adapterName;
    int width = 0;
    int height = 0;
};

struct WindowTargetInfo {
    std::string exeName;      // например "cs2.exe", "Discord.exe"
    std::string windowTitle;  // заголовок окна
    std::string displayName;  // строка для UI: "Counter-Strike 2 (cs2.exe)"
};

class DxgiCapture {
public:
    enum class Result { NewFrame, Timeout, Error };

    DxgiCapture();
    ~DxgiCapture();
    DxgiCapture(const DxgiCapture&) = delete;
    DxgiCapture& operator=(const DxgiCapture&) = delete;

    static std::vector<MonitorInfo> listMonitors();
    static std::vector<WindowTargetInfo> listCaptureWindows();

    // monitorIndex — индекс из listMonitors(); -1 = первый не-виртуальный монитор.
    // targetWindow — "" (весь экран), "__active_game__" (активная игра) или имя .exe процесса окна.
    bool init(int monitorIndex = -1, const std::string& targetWindow = "");
    void shutdown();

    // Переключение между захватом всего экрана и захватом конкретного окна "на лету" без перезапуска кодера.
    void setTargetWindow(const std::string& targetWindow);
    std::string targetWindow() const;

    // Автоматический возврат на «Весь экран», если окно захвата неактивно (закрыто/свёрнуто/не в фокусе) заданное время (по умолчанию 600 с = 10 мин).
    void setWindowInactivityTimeoutSec(int seconds) { windowInactiveTimeoutSec_.store(seconds); }
    bool checkWindowInactivityTimeout();
    bool consumeAutoSwitchedToFullscreen() { return autoSwitchedToFullscreen_.exchange(false); }

    int width() const { return width_; }
    int height() const { return height_; }
    const std::string& adapterName() const { return adapterName_; }

    ID3D11Device* device() const { return device_.Get(); }
    ID3D11DeviceContext* context() const { return context_.Get(); }
    ID3D11Texture2D* gpuTexture() const { return gpuFrame_.Get(); }
    bool hasGpuFrame() const { return hasGpuFrame_ && gpuFrame_ != nullptr; }
    bool isDeviceLost() const { return !device_ || FAILED(device_->GetDeviceRemovedReason()); }

    // Zero-Copy захват в GPU-текстуру gpuFrame_ (без копирования в ОЗУ и без Map()).
    Result acquireGpu(unsigned timeoutMs);

    // Приватность: закрашивать всплывающие уведомления Telegram в захватываемом кадре (режим «Весь экран»).
    // Окна остаются видимыми на самом экране, но не попадают в запись, повтор и скриншоты.
    void setHideTelegramNotifications(bool hide) { hideNotifications_.store(hide); }

    // Копирует последний захваченный кадр из VRAM в CPU-память (только для скриншотов и предпросмотра).
    bool readbackBgra(std::vector<uint8_t>& bgra);

    // Совместимый метод для CLI (acquireGpu + readbackBgra).
    Result acquire(unsigned timeoutMs, std::vector<uint8_t>& bgra);

private:
    bool ensureTextures(int w, int h);
    bool createDuplication();
    Result acquireWindowGpu(const std::string& targetExe);
    bool blitTextureToCanvas(ID3D11Texture2D* srcTex, const RECT* srcCrop = nullptr);
    void clearCanvasBlack();
    void applyPrivacyMask();

    struct WgcState;
    std::unique_ptr<WgcState> wgc_;

    mutable std::mutex targetMutex_;
    std::string targetWindow_;
    std::atomic<int> windowInactiveTimeoutSec_{600};  // 10 минут по умолчанию
    std::atomic<bool> autoSwitchedToFullscreen_{false};
    bool hasInactiveSince_ = false;
    std::chrono::steady_clock::time_point inactiveSince_{};

    Microsoft::WRL::ComPtr<ID3D11Device> device_;
    Microsoft::WRL::ComPtr<ID3D11DeviceContext> context_;
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> gpuFrameRtv_;
    Microsoft::WRL::ComPtr<ID3D11VideoDevice> videoDevice_;
    Microsoft::WRL::ComPtr<ID3D11VideoContext> videoContext_;
    Microsoft::WRL::ComPtr<ID3D11VideoProcessorEnumerator> vpEnum_;
    Microsoft::WRL::ComPtr<ID3D11VideoProcessor> videoProcessor_;
    int vpSrcW_ = 0;
    int vpSrcH_ = 0;

    Microsoft::WRL::ComPtr<IDXGIOutput1> output_;
    Microsoft::WRL::ComPtr<IDXGIOutputDuplication> duplication_;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> gpuFrame_;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> staging_;
    std::string adapterName_;

    // Маскирование уведомлений: последний «чистый» кадр (без окон-уведомлений) для подмены закрываемых областей
    std::atomic<bool> hideNotifications_{false};
    std::unique_ptr<PrivacyMask> privacyMask_;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> cleanFrame_;
    RECT monitorRect_{0, 0, 0, 0};  // координаты монитора на виртуальном рабочем столе

    int width_ = 0;
    int height_ = 0;
    bool hasGpuFrame_ = false;
};

}  // namespace reliver
