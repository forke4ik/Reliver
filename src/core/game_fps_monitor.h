#pragma once
// Монитор реальной частоты кадров (FPS + 1% Low + Frametime) активного окна игры
// на базе системной трассировки Windows ETW (Microsoft-Windows-DXGI, Microsoft-Windows-DxgKrnl,
// Microsoft-Windows-D3D9) — точно по тому же принципу, что Intel PresentMon / NVIDIA FrameView / CapFrameX.
//
// Преимущества:
// - 100% без DLL-инъекций и хуков (полностью безопасно для античитов FACEIT AC, VAC, Vanguard, EAC);
// - Показывает РЕАЛЬНЫЙ неограниченный FPS игры (144, 240, 400+ FPS), НЕ привязанный к 60 FPS записи и VSync;
// - Работает для DX9, DX11, DX12, Vulkan и OpenGL (включая полноэкранный и безрамочный режимы);
// - При отсутствии прав на ETW (если пользователь не в группе Performance Log Users и без прав админа)
//   аккуратно переключается на резервный WGC-режим и явно сообщает об этом.

#include <memory>
#include <string>
#include <vector>

namespace reliver {

struct GameFpsSnapshot {
    double fps = 0.0;               // Реальный FPS игры (средний за последнюю секунду по QPC-меткам Present)
    double onePercentLow = 0.0;     // 1% Low FPS (просадки за последние ~2 сек)
    double frametimeMs = 0.0;       // Время кадра (мс)
    double monitorHz = 60.0;        // Частота обновления монитора (Гц)
    bool hasLiveWindowFps = false;  // true, если получены реальные кадры от процесса игры
    bool usingEtw = false;          // true, если активен точный ETW-захват Present (без ограничения 60 FPS)
    bool etwAccessDenied = false;   // true, если Windows отказала в запуске ETW-сессии (нет прав)
    std::string sourceTag;          // "DXGI" | "DxgKrnl" | "D3D9" | "WGC" | ""
    std::vector<float> history;     // История последних 60 отсчётов FPS для живого графика
};

class GameFpsMonitor {
public:
    GameFpsMonitor();
    ~GameFpsMonitor();
    GameFpsMonitor(const GameFpsMonitor&) = delete;
    GameFpsMonitor& operator=(const GameFpsMonitor&) = delete;

    // Запускает или перенацеливает замер реального FPS на указанное окно (HWND) игры.
    void start(void* targetHwnd);
    void stop();
    bool isRunning() const;

    // Возвращает актуальный срез реального FPS, 1% Low, frametime и обновляет 60-точечный график.
    // НЕ подменяет FPS игры скоростью кодировщика записи!
    GameFpsSnapshot sample();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace reliver
