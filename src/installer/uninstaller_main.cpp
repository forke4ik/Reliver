#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "installer_theme.h"

#include <shlobj.h>
#include <shlwapi.h>
#include <shellapi.h>

#include <filesystem>
#include <string>
#include <vector>

#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "shlwapi.lib")
#pragma comment(lib, "advapi32.lib")

namespace fs = std::filesystem;
namespace ui = reliver::setup_ui;

namespace {

constexpr int kLogicalW = 520;
constexpr int kLogicalH = 332;

HWND g_hwnd = nullptr;
HBRUSH g_rootBgBrush = nullptr;
HICON g_appIcon = nullptr;

float g_scale = 1.0f;
bool g_trackingMouse = false;
ui::UninstallerViewState g_ui;

fs::path g_installDir;
fs::path g_selfExe;

void setStatus(const std::wstring& text, int progressPct = -1) {
    g_ui.statusText = text;
    if (progressPct >= 0) {
        g_ui.progressPct = progressPct;
    }
    if (g_hwnd) {
        InvalidateRect(g_hwnd, nullptr, FALSE);
        UpdateWindow(g_hwnd);
        MSG msg{};
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
}

fs::path getKnownFolder(const KNOWNFOLDERID& rfid) {
    PWSTR rawPath = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(rfid, 0, nullptr, &rawPath)) && rawPath) {
        fs::path p(rawPath);
        CoTaskMemFree(rawPath);
        return p;
    }
    return {};
}

void killRunningReliver() {
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION pi{};
    wchar_t cmd[] = L"taskkill.exe /F /IM reliver.exe";
    if (CreateProcessW(nullptr, cmd, nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
        WaitForSingleObject(pi.hProcess, 3000);
        CloseHandle(pi.hProcess);
        CloseHandle(pi.hThread);
    }
}

void removeAutostartAndUninstallRegistry() {
    auto deleteRunValue = [](HKEY root, const wchar_t* subkey) {
        HKEY hKey = nullptr;
        if (RegOpenKeyExW(root, subkey, 0, KEY_SET_VALUE, &hKey) == ERROR_SUCCESS) {
            RegDeleteValueW(hKey, L"Reliver");
            RegCloseKey(hKey);
        }
    };
    deleteRunValue(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run");
    deleteRunValue(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\StartupApproved\\Run");
    deleteRunValue(HKEY_LOCAL_MACHINE, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run");
    deleteRunValue(HKEY_LOCAL_MACHINE, L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\StartupApproved\\Run");

    std::error_code ec;
    const fs::path userStartup = getKnownFolder(FOLDERID_Startup);
    if (!userStartup.empty()) fs::remove(userStartup / L"Reliver.lnk", ec);
    const fs::path commonStartup = getKnownFolder(FOLDERID_CommonStartup);
    if (!commonStartup.empty()) fs::remove(commonStartup / L"Reliver.lnk", ec);

    RegDeleteKeyW(HKEY_LOCAL_MACHINE, L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\Reliver");
    RegDeleteKeyW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\Reliver");
}

void removeShortcuts() {
    std::error_code ec;
    const fs::path userDesktop = getKnownFolder(FOLDERID_Desktop);
    if (!userDesktop.empty()) fs::remove(userDesktop / L"Reliver.lnk", ec);

    const fs::path pubDesktop = getKnownFolder(FOLDERID_PublicDesktop);
    if (!pubDesktop.empty()) fs::remove(pubDesktop / L"Reliver.lnk", ec);

    const fs::path commonPrograms = getKnownFolder(FOLDERID_CommonPrograms);
    if (!commonPrograms.empty()) {
        fs::remove(commonPrograms / L"Reliver.lnk", ec);
        fs::remove(commonPrograms / L"Удалить Reliver.lnk", ec);
    }

    const fs::path userPrograms = getKnownFolder(FOLDERID_Programs);
    if (!userPrograms.empty()) {
        fs::remove(userPrograms / L"Reliver.lnk", ec);
        fs::remove(userPrograms / L"Удалить Reliver.lnk", ec);
    }
}

void performUninstall(bool removeUserSettings) {
    setStatus(L"Остановка запущенных процессов Reliver...", 15);
    killRunningReliver();
    Sleep(250);

    setStatus(L"Удаление ярлыков Рабочего стола и меню «Пуск»...", 35);
    removeShortcuts();

    setStatus(L"Очистка записей реестра и автозапуска...", 55);
    removeAutostartAndUninstallRegistry();

    if (removeUserSettings) {
        setStatus(L"Удаление сохранённых настроек профиля...", 70);
        const fs::path localAppData = getKnownFolder(FOLDERID_LocalAppData);
        if (!localAppData.empty()) {
            std::error_code ec;
            fs::remove_all(localAppData / L"Reliver", ec);
        }
    }

    setStatus(L"Удаление файлов из " + g_installDir.wstring() + L"...", 85);
    std::error_code ec;
    if (fs::exists(g_installDir, ec)) {
        for (const auto& entry : fs::directory_iterator(g_installDir, ec)) {
            if (fs::equivalent(entry.path(), g_selfExe, ec)) continue;
            fs::remove_all(entry.path(), ec);
        }
    }

    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
    g_ui.uninstalledOk = true;
    setStatus(L"Reliver успешно удалён с компьютера", 100);
}

void scheduleSelfDeleteOnExit() {
    if (!g_ui.uninstalledOk || g_installDir.empty()) return;

    std::wstring cmd = L"cmd.exe /c ping 127.0.0.1 -n 2 > nul & del /f /q \"" + g_selfExe.wstring() +
                       L"\" & rmdir /s /q \"" + g_installDir.wstring() + L"\"";
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION pi{};

    std::vector<wchar_t> cmdBuf(cmd.begin(), cmd.end());
    cmdBuf.push_back(L'\0');

    wchar_t tempDir[MAX_PATH]{};
    GetTempPathW(MAX_PATH, tempDir);

    if (CreateProcessW(nullptr, cmdBuf.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, tempDir, &si, &pi)) {
        CloseHandle(pi.hProcess);
        CloseHandle(pi.hThread);
    }
}

int hitTestControls(HWND hwnd, int px, int py) {
    RECT rc{};
    GetClientRect(hwnd, &rc);
    const auto L = ui::UninstallerLayout::compute(rc.right, rc.bottom, g_scale);

    if (ui::ptInRectF(L.minBtn, px, py)) return 1;
    if (!g_ui.busy && ui::ptInRectF(L.closeBtn, px, py)) return 2;

    if (!g_ui.busy && !g_ui.uninstalledOk) {
        if (ui::ptInRectF(L.rowSettings, px, py)) return 3;
        if (ui::ptInRectF(L.cancelBtn, px, py)) return 4;
    }
    if (!g_ui.busy && ui::ptInRectF(L.uninstallBtn, px, py)) return 5;
    return 0;
}

void triggerUninstallOrFinish(HWND hwnd) {
    if (g_ui.busy) return;
    if (g_ui.uninstalledOk) {
        DestroyWindow(hwnd);
        return;
    }

    g_ui.busy = true;
    g_ui.hoverId = 0;
    g_ui.pressedId = 0;
    InvalidateRect(hwnd, nullptr, FALSE);

    performUninstall(g_ui.chkRemoveSettings);
    g_ui.busy = false;
    InvalidateRect(hwnd, nullptr, FALSE);
}

LRESULT CALLBACK UninstallerWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_CREATE:
            ui::applyObsidianDwmFrame(hwnd);
            return 0;

        case WM_ERASEBKGND:
            return 1;

        case WM_PAINT: {
            PAINTSTRUCT ps{};
            HDC hdc = BeginPaint(hwnd, &ps);
            RECT rc{};
            GetClientRect(hwnd, &rc);
            const int w = std::max<int>(1, rc.right - rc.left);
            const int h = std::max<int>(1, rc.bottom - rc.top);

            Gdiplus::Bitmap backBuf(w, h, PixelFormat32bppPARGB);
            {
                Gdiplus::Graphics g(&backBuf);
                ui::paintUninstallerSurface(g, w, h, g_scale, g_ui);
            }
            Gdiplus::Graphics screenGfx(hdc);
            screenGfx.DrawImage(&backBuf, 0, 0);

            EndPaint(hwnd, &ps);
            return 0;
        }

        case WM_SETCURSOR: {
            if (LOWORD(lParam) == HTCLIENT && g_ui.hoverId != 0) {
                SetCursor(LoadCursor(nullptr, IDC_HAND));
                return TRUE;
            }
            break;
        }

        case WM_MOUSEMOVE: {
            if (!g_trackingMouse) {
                TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, hwnd, 0};
                TrackMouseEvent(&tme);
                g_trackingMouse = true;
            }
            const int px = static_cast<short>(LOWORD(lParam));
            const int py = static_cast<short>(HIWORD(lParam));
            const int hit = hitTestControls(hwnd, px, py);
            if (hit != g_ui.hoverId) {
                g_ui.hoverId = hit;
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }

        case WM_MOUSELEAVE: {
            g_trackingMouse = false;
            if (g_ui.hoverId != 0) {
                g_ui.hoverId = 0;
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }

        case WM_LBUTTONDOWN: {
            const int px = static_cast<short>(LOWORD(lParam));
            const int py = static_cast<short>(HIWORD(lParam));
            const int hit = hitTestControls(hwnd, px, py);

            if (hit == 0 && py < static_cast<int>(std::round(44.0f * g_scale))) {
                ReleaseCapture();
                SendMessageW(hwnd, WM_NCLBUTTONDOWN, HTCAPTION, 0);
                return 0;
            }

            if (hit != 0) {
                g_ui.pressedId = hit;
                SetCapture(hwnd);
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }

        case WM_LBUTTONUP: {
            const int px = static_cast<short>(LOWORD(lParam));
            const int py = static_cast<short>(HIWORD(lParam));
            const int hit = hitTestControls(hwnd, px, py);
            const int pressed = g_ui.pressedId;
            g_ui.pressedId = 0;
            if (GetCapture() == hwnd) {
                ReleaseCapture();
            }
            InvalidateRect(hwnd, nullptr, FALSE);

            if (pressed != 0 && pressed == hit) {
                switch (hit) {
                    case 1: ShowWindow(hwnd, SW_MINIMIZE); break;
                    case 2:
                    case 4:
                        if (!g_ui.busy) DestroyWindow(hwnd);
                        break;
                    case 3:
                        g_ui.chkRemoveSettings = !g_ui.chkRemoveSettings;
                        InvalidateRect(hwnd, nullptr, FALSE);
                        break;
                    case 5:
                        triggerUninstallOrFinish(hwnd);
                        break;
                }
            }
            return 0;
        }

        case WM_DPICHANGED: {
            g_scale = static_cast<float>(HIWORD(wParam)) / 96.0f;
            const auto* suggested = reinterpret_cast<const RECT*>(lParam);
            if (suggested) {
                SetWindowPos(hwnd, nullptr, suggested->left, suggested->top,
                             suggested->right - suggested->left, suggested->bottom - suggested->top,
                             SWP_NOZORDER | SWP_NOACTIVATE);
            }
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }

        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

}  // namespace

int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE, PWSTR lpCmdLine, int nCmdShow) {
    ui::enablePerMonitorDpiAwareness();
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

    wchar_t selfBuf[MAX_PATH]{};
    GetModuleFileNameW(nullptr, selfBuf, MAX_PATH);
    g_selfExe = fs::path(selfBuf);
    g_installDir = g_selfExe.parent_path();
    g_ui.installDirText = g_installDir.wstring();

    const std::wstring cmdArgs = lpCmdLine ? lpCmdLine : L"";
    if (cmdArgs.find(L"--silent") != std::wstring::npos || cmdArgs.find(L"/S") != std::wstring::npos) {
        performUninstall(false);
        scheduleSelfDeleteOnExit();
        CoUninitialize();
        return 0;
    }

    Gdiplus::GdiplusStartupInput gdiStartupInput;
    ULONG_PTR gdiToken = 0;
    Gdiplus::GdiplusStartup(&gdiToken, &gdiStartupInput, nullptr);

    g_rootBgBrush = CreateSolidBrush(RGB(11, 13, 16));
    g_appIcon = static_cast<HICON>(LoadImageW(hInstance, MAKEINTRESOURCEW(101), IMAGE_ICON, 48, 48, LR_DEFAULTCOLOR));

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = UninstallerWndProc;
    wc.hInstance = hInstance;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hIcon = g_appIcon;
    wc.hIconSm = g_appIcon;
    wc.hbrBackground = g_rootBgBrush;
    wc.lpszClassName = L"ReliverUninstallObsidianWindow";
    RegisterClassExW(&wc);

    g_scale = ui::queryWindowScale(nullptr);
    const int winW = static_cast<int>(std::round(kLogicalW * g_scale));
    const int winH = static_cast<int>(std::round(kLogicalH * g_scale));
    const int scrW = GetSystemMetrics(SM_CXSCREEN);
    const int scrH = GetSystemMetrics(SM_CYSCREEN);

    g_hwnd = CreateWindowExW(0, wc.lpszClassName, L"Удаление Reliver",
                             WS_POPUP | WS_MINIMIZEBOX | WS_SYSMENU,
                             (scrW - winW) / 2, (scrH - winH) / 2, winW, winH,
                             nullptr, nullptr, hInstance, nullptr);

    ShowWindow(g_hwnd, nCmdShow);
    UpdateWindow(g_hwnd);

    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0)) {
        if (msg.message == WM_KEYDOWN && !g_ui.busy) {
            if (msg.wParam == VK_ESCAPE) {
                DestroyWindow(g_hwnd);
                continue;
            }
            if (msg.wParam == VK_RETURN) {
                triggerUninstallOrFinish(g_hwnd);
                continue;
            }
        }
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    if (g_rootBgBrush) DeleteObject(g_rootBgBrush);
    Gdiplus::GdiplusShutdown(gdiToken);

    scheduleSelfDeleteOnExit();
    CoUninitialize();
    return 0;
}
