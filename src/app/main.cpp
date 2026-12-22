#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <QApplication>
#include <QStringList>
#include <memory>

#include "core/logger.h"
#include "ui/main_window.h"

namespace {

constexpr int kRestartUiExitCode = 7777;

void qtLogHandler(QtMsgType type, const QMessageLogContext&, const QString& msg) {
    const std::string s = msg.toStdString();
    switch (type) {
        case QtWarningMsg:
            reliver::logWarn("qt", s);
            break;
        case QtCriticalMsg:
        case QtFatalMsg:
            reliver::logError("qt", s);
            break;
        default:
            break;
    }
}

}  // namespace

int main(int argc, char* argv[]) {
    reliver::Logger::instance().init();
    reliver::Logger::installCrashHandler();
    reliver::logInfo("app", "Reliver starting");

    // Защита от запуска нескольких копий Reliver одновременно (Single Instance Lock)
    const UINT showExistingMsg = RegisterWindowMessageW(L"Reliver_ActivateExistingInstance_v1");
    HANDLE instanceMutex = CreateMutexW(nullptr, TRUE, L"Local\\Reliver_SingleInstance_Mutex_v1");
    if (instanceMutex && GetLastError() == ERROR_ALREADY_EXISTS) {
        AllowSetForegroundWindow(ASFW_ANY);
        PostMessageW(HWND_BROADCAST, showExistingMsg, 0, 0);
        CloseHandle(instanceMutex);
        return 0;
    }

    qInstallMessageHandler(qtLogHandler);

    QApplication app(argc, argv);
    app.setApplicationName("Reliver");
    app.setApplicationDisplayName("Reliver");
    app.setQuitOnLastWindowClosed(false);
    // Запрещаем Windows Restart Manager автоматически перезапускать Reliver после перезагрузки ОС,
    // чтобы управление автозапуском работало строго через настройку «Запускать вместе с Windows».
    UnregisterApplicationRestart();

    const bool argMin = app.arguments().contains("--minimized") || app.arguments().contains("-minimized");
    const QString snapDir = qEnvironmentVariable("RELIVER_UI_SNAPSHOT");

    int ret = 0;
    bool restartingUi = false;
    do {
        auto win = std::make_unique<reliver::MainWindow>();

        // Служебный режим: сохранить PNG-снимки интерфейса и выйти (для проверки оформления)
        if (!snapDir.isEmpty()) {
            win->saveUiSnapshots(snapDir);
            win.reset();
            ret = 0;
            break;
        }

        if (restartingUi) {
            win->switchPage(3);  // после смены языка остаёмся на вкладке «Настройки»
            win->show();
            win->raise();
            win->activateWindow();
        } else if (!argMin && !win->shouldStartMinimized()) {
            win->show();
            win->raise();
            win->activateWindow();
        }

        ret = app.exec();
        win.reset();
        restartingUi = (ret == kRestartUiExitCode);
    } while (restartingUi);

    reliver::logInfo("app", "Reliver exited cleanly (code=" + std::to_string(ret) + ")");
    reliver::Logger::instance().flush();

    if (instanceMutex) {
        ReleaseMutex(instanceMutex);
        CloseHandle(instanceMutex);
    }
    return ret;
}
