#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <QApplication>
#include <QStringList>
#include <memory>

#include "core/logger.h"
#include "ui/main_window.h"
#include "ui/onboarding_wizard.h"

namespace {

constexpr int kRestartUiExitCode = 7777;

void clearStaleMuiCacheEntries() {
    HKEY hKey = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER,
                      L"Software\\Classes\\Local Settings\\Software\\Microsoft\\Windows\\Shell\\MuiCache", 0,
                      KEY_READ | KEY_SET_VALUE, &hKey) != ERROR_SUCCESS) {
        return;
    }
    std::vector<std::wstring> toDelete;
    DWORD idx = 0;
    wchar_t nameBuf[512]{};
    BYTE dataBuf[1024]{};
    while (true) {
        DWORD nameLen = 512;
        DWORD dataLen = sizeof(dataBuf);
        DWORD type = 0;
        if (RegEnumValueW(hKey, idx++, nameBuf, &nameLen, nullptr, &type, dataBuf, &dataLen) != ERROR_SUCCESS) break;
        std::wstring lowName(nameBuf, nameLen);
        for (wchar_t& c : lowName) c = static_cast<wchar_t>(towlower(c));
        if (lowName.find(L"reliver.exe.friendlyappname") != std::wstring::npos ||
            lowName.find(L"reliversetup.exe.friendlyappname") != std::wstring::npos) {
            if (type == REG_SZ && dataLen >= sizeof(wchar_t)) {
                const std::wstring val(reinterpret_cast<const wchar_t*>(dataBuf), (dataLen / sizeof(wchar_t)) - 1);
                if (val != L"Reliver") {
                    toDelete.emplace_back(nameBuf, nameLen);
                }
            }
        }
    }
    for (const auto& name : toDelete) {
        RegDeleteValueW(hKey, name.c_str());
    }
    RegCloseKey(hKey);
}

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
    clearStaleMuiCacheEntries();
    reliver::logInfo("app", "Reliver starting");

    // Служебный режим: экспорт PNG-снимков мастера быстрой настройки (без конфликта с запущенной копией)
    const QString onboardingSnapDir = qEnvironmentVariable("RELIVER_ONBOARDING_SNAPSHOT");
    if (!onboardingSnapDir.isEmpty()) {
        QApplication app(argc, argv);
        reliver::AppSettings demo;
        demo.outputDir = "C:\\Users\\User\\Videos\\reliver";
        reliver::i18n::setLanguage("ru");
        reliver::OnboardingWizard wiz(demo);
        wiz.saveStepSnapshots(onboardingSnapDir);
        return 0;
    }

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
