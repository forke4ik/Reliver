#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <QApplication>
#include <QStringList>
#include <memory>

#include "ui/main_window.h"

int main(int argc, char* argv[]) {
    // Защита от запуска нескольких копий Reliver одновременно (Single Instance Lock)
    const UINT showExistingMsg = RegisterWindowMessageW(L"Reliver_ActivateExistingInstance_v1");
    HANDLE instanceMutex = CreateMutexW(nullptr, TRUE, L"Local\\Reliver_SingleInstance_Mutex_v1");
    if (instanceMutex && GetLastError() == ERROR_ALREADY_EXISTS) {
        AllowSetForegroundWindow(ASFW_ANY);
        PostMessageW(HWND_BROADCAST, showExistingMsg, 0, 0);
        CloseHandle(instanceMutex);
        return 0;
    }

    QApplication app(argc, argv);
    app.setApplicationName("Reliver");
    app.setApplicationDisplayName("Reliver");
    app.setQuitOnLastWindowClosed(false);
    // Запрещаем Windows Restart Manager автоматически перезапускать Reliver после перезагрузки ОС,
    // чтобы управление автозапуском работало строго через настройку «Запускать вместе с Windows».
    UnregisterApplicationRestart();

    const bool argMin = app.arguments().contains("--minimized") || app.arguments().contains("-minimized");

    auto win = std::make_unique<reliver::MainWindow>();

    // Служебный режим: сохранить PNG-снимки интерфейса и выйти (для проверки оформления)
    const QString snapDir = qEnvironmentVariable("RELIVER_UI_SNAPSHOT");
    if (!snapDir.isEmpty()) {
        win->saveUiSnapshots(snapDir);
        win.reset();
        if (instanceMutex) {
            ReleaseMutex(instanceMutex);
            CloseHandle(instanceMutex);
        }
        return 0;
    }
    if (!argMin && !win->shouldStartMinimized()) {
        win->show();
        win->raise();
        win->activateWindow();
    }
    const int ret = app.exec();
    win.reset();

    if (instanceMutex) {
        ReleaseMutex(instanceMutex);
        CloseHandle(instanceMutex);
    }
    return ret;
}
