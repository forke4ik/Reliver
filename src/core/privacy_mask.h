#pragma once
// Приватность записи: отслеживание всплывающих окон-уведомлений мессенджеров (Telegram Desktop и форков),
// чтобы DxgiCapture мог закрасить их область в захватываемом кадре (в записи / повторе / скриншоте их не видно,
// хотя на самом экране пользователь их по-прежнему видит).
//
// Фоновый поток опрашивает окна верхнего уровня (EnumWindows) каждые ~10 мс и публикует список
// экранных прямоугольников (в координатах виртуального рабочего стола, физические пиксели).

#include <atomic>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace reliver {

class PrivacyMask {
public:
    // Предикат принимает имя exe-файла процесса в нижнем регистре (например, L"telegram.exe").
    using ProcessPredicate = std::function<bool(const std::wstring& exeNameLower)>;

    // По умолчанию отслеживаются Telegram Desktop и его популярные форки.
    explicit PrivacyMask(ProcessPredicate predicate = nullptr, int pollIntervalMs = 10);
    ~PrivacyMask();
    PrivacyMask(const PrivacyMask&) = delete;
    PrivacyMask& operator=(const PrivacyMask&) = delete;

    // Прямоугольники всплывающих окон-уведомлений, видимых прямо сейчас (координаты рабочего стола).
    std::vector<RECT> activeRects() const;

    static bool isTelegramFamilyExe(const std::wstring& exeNameLower);

private:
    void threadFunc();
    bool processMatches(DWORD pid);

    ProcessPredicate predicate_;
    int pollMs_;

    mutable std::mutex mutex_;
    std::vector<RECT> rects_;

    std::atomic<bool> stop_{false};
    std::thread thread_;
};

}  // namespace reliver
