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

#include <commctrl.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <shlwapi.h>
#include <shellapi.h>
#include <lm.h>
#include <sddl.h>

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "shlwapi.lib")
#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "netapi32.lib")

namespace fs = std::filesystem;
namespace ui = reliver::setup_ui;

namespace {

#pragma pack(push, 1)
struct SfxFooter {
    uint64_t payloadOffset;
    uint64_t payloadSize;
    char magic[16];  // "RELIVER_SFX_V1\0\0"
};
#pragma pack(pop)

constexpr char kSfxMagic[16] = {'R', 'E', 'L', 'I', 'V', 'E', 'R', '_',
                                'S', 'F', 'X', '_', 'V', '1', '\0', '\0'};

constexpr int IDC_PATH_EDIT = 101;
constexpr int kLogicalW = 540;
constexpr int kLogicalH = 436;

HWND g_hwnd = nullptr;
HWND g_pathEdit = nullptr;
HFONT g_fontEdit = nullptr;
HBRUSH g_rootBgBrush = nullptr;
HBRUSH g_editBgBrush = nullptr;
HICON g_appIcon = nullptr;

float g_scale = 1.0f;
bool g_trackingMouse = false;
ui::InstallerViewState g_ui;
std::wstring g_installedExePath;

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

bool createShortcut(const fs::path& shortcutPath,
                    const fs::path& targetExe,
                    const fs::path& workingDir,
                    const fs::path& iconPath,
                    const std::wstring& description) {
    IShellLinkW* psl = nullptr;
    HRESULT hr = CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_IShellLinkW,
                                  reinterpret_cast<void**>(&psl));
    if (FAILED(hr) || !psl) return false;

    psl->SetPath(targetExe.wstring().c_str());
    psl->SetWorkingDirectory(workingDir.wstring().c_str());
    psl->SetDescription(description.c_str());
    if (fs::exists(iconPath)) {
        psl->SetIconLocation(iconPath.wstring().c_str(), 0);
    } else {
        psl->SetIconLocation(targetExe.wstring().c_str(), 0);
    }

    IPersistFile* ppf = nullptr;
    hr = psl->QueryInterface(IID_IPersistFile, reinterpret_cast<void**>(&ppf));
    bool ok = false;
    if (SUCCEEDED(hr) && ppf) {
        std::error_code ec;
        fs::create_directories(shortcutPath.parent_path(), ec);
        hr = ppf->Save(shortcutPath.wstring().c_str(), TRUE);
        ok = SUCCEEDED(hr);
        ppf->Release();
    }
    psl->Release();
    return ok;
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

void registerUninstaller(const fs::path& installDir) {
    HKEY hKey = nullptr;
    if (RegCreateKeyExW(HKEY_LOCAL_MACHINE,
                        L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\Reliver",
                        0, nullptr, 0, KEY_SET_VALUE, nullptr, &hKey, nullptr) != ERROR_SUCCESS) {
        return;
    }
    const std::wstring displayName = L"Reliver";
    const std::wstring publisher = L"Reliver";
    const std::wstring version = L"1.2.0";
    const std::wstring iconPath = (installDir / L"reliver.exe").wstring();
    const std::wstring installLoc = installDir.wstring();
    const std::wstring uninsExe = (installDir / L"unins000.exe").wstring();
    const std::wstring uninstallCmd = L"\"" + uninsExe + L"\"";
    const std::wstring quietUninstallCmd = L"\"" + uninsExe + L"\" --silent";

    auto setStr = [&](const wchar_t* name, const std::wstring& val) {
        RegSetValueExW(hKey, name, 0, REG_SZ, reinterpret_cast<const BYTE*>(val.c_str()),
                       static_cast<DWORD>((val.size() + 1) * sizeof(wchar_t)));
    };
    setStr(L"DisplayName", displayName);
    setStr(L"Publisher", publisher);
    setStr(L"DisplayVersion", version);
    setStr(L"DisplayIcon", iconPath);
    setStr(L"InstallLocation", installLoc);
    setStr(L"UninstallString", uninstallCmd);
    setStr(L"QuietUninstallString", quietUninstallCmd);

    DWORD noModify = 1;
    RegSetValueExW(hKey, L"NoModify", 0, REG_DWORD, reinterpret_cast<const BYTE*>(&noModify), sizeof(DWORD));
    RegSetValueExW(hKey, L"NoRepair", 0, REG_DWORD, reinterpret_cast<const BYTE*>(&noModify), sizeof(DWORD));
    RegCloseKey(hKey);
}

bool extractEmbeddedPayload(const fs::path& exePath, const fs::path& destZipPath, std::wstring& errOut) {
    std::ifstream in(exePath, std::ios::binary | std::ios::ate);
    if (!in) {
        errOut = L"Не удалось открыть исполняемый файл установщика.";
        return false;
    }
    const uint64_t totalSize = static_cast<uint64_t>(in.tellg());
    if (totalSize < sizeof(SfxFooter)) {
        errOut = L"Файл установщика повреждён.";
        return false;
    }

    SfxFooter footer{};
    in.seekg(static_cast<std::streamoff>(totalSize - sizeof(SfxFooter)), std::ios::beg);
    in.read(reinterpret_cast<char*>(&footer), sizeof(SfxFooter));
    if (std::memcmp(footer.magic, kSfxMagic, sizeof(kSfxMagic)) != 0 ||
        footer.payloadSize == 0 ||
        footer.payloadOffset + footer.payloadSize + sizeof(SfxFooter) > totalSize) {
        const fs::path sideZip = exePath.parent_path() / L"ReliverPayload.zip";
        if (fs::exists(sideZip)) {
            std::error_code ec;
            fs::copy_file(sideZip, destZipPath, fs::copy_options::overwrite_existing, ec);
            return !ec;
        }
        errOut = L"Встроенный архив пакета не найден в ReliverSetup.exe.";
        return false;
    }

    in.seekg(static_cast<std::streamoff>(footer.payloadOffset), std::ios::beg);
    std::ofstream out(destZipPath, std::ios::binary | std::ios::trunc);
    if (!out) {
        errOut = L"Не удалось создать временный архив распаковки.";
        return false;
    }

    std::vector<char> chunk(1024 * 1024);
    uint64_t remaining = footer.payloadSize;
    while (remaining > 0) {
        const size_t toRead = static_cast<size_t>(std::min<uint64_t>(remaining, chunk.size()));
        in.read(chunk.data(), static_cast<std::streamsize>(toRead));
        out.write(chunk.data(), static_cast<std::streamsize>(toRead));
        remaining -= toRead;
    }
    return true;
}

bool unpackZipToDirectory(const fs::path& zipPath, const fs::path& installDir, std::wstring& errOut) {
    std::error_code ec;
    fs::create_directories(installDir, ec);
    if (ec) {
        errOut = L"Нет прав записи в папку: " + installDir.wstring() + L" (запустите от имени Администратора).";
        return false;
    }

    std::wstring cmd = L"tar.exe -xf \"" + zipPath.wstring() + L"\" -C \"" + installDir.wstring() + L"\"";
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION pi{};

    std::vector<wchar_t> cmdBuf(cmd.begin(), cmd.end());
    cmdBuf.push_back(L'\0');

    if (!CreateProcessW(nullptr, cmdBuf.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
        errOut = L"Не удалось запустить системный распаковщик Windows (tar.exe).";
        return false;
    }

    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD exitCode = 1;
    GetExitCodeProcess(pi.hProcess, &exitCode);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);

    if (exitCode != 0) {
        errOut = L"Ошибка распаковки файлов (код " + std::to_wstring(exitCode) + L").";
        return false;
    }
    return true;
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

void grantEtwPerformanceLogAccess() {
    PSID groupSid = nullptr;
    if (!ConvertStringSidToSidW(L"S-1-5-32-559", &groupSid) || !groupSid) return;

    wchar_t groupName[256] = {};
    DWORD groupLen = 256;
    wchar_t domainName[256] = {};
    DWORD domainLen = 256;
    SID_NAME_USE use = SidTypeUnknown;
    const bool gotGroup = LookupAccountSidW(nullptr, groupSid, groupName, &groupLen, domainName, &domainLen, &use) != FALSE;
    LocalFree(groupSid);
    if (!gotGroup) return;

    HANDLE hToken = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &hToken)) return;
    DWORD needed = 0;
    GetTokenInformation(hToken, TokenUser, nullptr, 0, &needed);
    std::vector<BYTE> buf(needed);
    if (needed > 0 && GetTokenInformation(hToken, TokenUser, buf.data(), needed, &needed)) {
        auto* tu = reinterpret_cast<TOKEN_USER*>(buf.data());
        LOCALGROUP_MEMBERS_INFO_0 member{};
        member.lgrmi0_sid = tu->User.Sid;
        NetLocalGroupAddMembers(nullptr, groupName, 0, reinterpret_cast<LPBYTE>(&member), 1);
    }
    CloseHandle(hToken);
}

bool performInstallation(const fs::path& installDir, bool makeDesktopLnk, bool makeStartMenuLnk, std::wstring& errOut) {
    setStatus(L"Закрытие запущенных копий Reliver...", 10);
    killRunningReliver();

    wchar_t selfBuf[MAX_PATH]{};
    GetModuleFileNameW(nullptr, selfBuf, MAX_PATH);
    const fs::path selfExe(selfBuf);

    wchar_t tempDirBuf[MAX_PATH]{};
    GetTempPathW(MAX_PATH, tempDirBuf);
    const fs::path tempZip = fs::path(tempDirBuf) / L"reliver_setup_payload.zip";

    setStatus(L"Извлечение установочного пакета...", 25);
    if (!extractEmbeddedPayload(selfExe, tempZip, errOut)) {
        return false;
    }

    setStatus(L"Распаковка файлов в " + installDir.wstring() + L"...", 55);
    if (!unpackZipToDirectory(tempZip, installDir, errOut)) {
        std::error_code ec;
        fs::remove(tempZip, ec);
        return false;
    }

    std::error_code ec;
    fs::remove(tempZip, ec);

    const fs::path targetExe = installDir / L"reliver.exe";
    const fs::path targetIco = installDir / L"reliver.ico";
    if (!fs::exists(targetExe)) {
        errOut = L"Не найден файл reliver.exe после распаковки.";
        return false;
    }

    if (makeDesktopLnk) {
        setStatus(L"Создание ярлыка на Рабочем столе...", 80);
        const fs::path userDesktop = getKnownFolder(FOLDERID_Desktop);
        if (!userDesktop.empty()) {
            createShortcut(userDesktop / L"Reliver.lnk", targetExe, installDir, targetIco,
                           L"Reliver — Мгновенный повтор и запись экрана");
        }
    }

    if (makeStartMenuLnk) {
        setStatus(L"Регистрация ярлыков в меню «Пуск»...", 90);
        const fs::path programsDir = getKnownFolder(FOLDERID_CommonPrograms);
        const fs::path fallbackPrograms = getKnownFolder(FOLDERID_Programs);
        const fs::path menuDir = !programsDir.empty() ? programsDir : fallbackPrograms;
        if (!menuDir.empty()) {
            createShortcut(menuDir / L"Reliver.lnk", targetExe, installDir, targetIco,
                           L"Reliver — Мгновенный повтор и запись экрана");
            const fs::path targetUnins = installDir / L"unins000.exe";
            if (fs::exists(targetUnins)) {
                createShortcut(menuDir / L"Удалить Reliver.lnk", targetUnins, installDir, targetIco,
                               L"Удалить Reliver с компьютера");
            }
        }
    }

    setStatus(L"Регистрация приложения и счётчика FPS...", 95);
    registerUninstaller(installDir);
    grantEtwPerformanceLogAccess();
    {
        HKEY hMui = nullptr;
        if (RegOpenKeyExW(HKEY_CURRENT_USER,
                          L"Software\\Classes\\Local Settings\\Software\\Microsoft\\Windows\\Shell\\MuiCache", 0,
                          KEY_READ | KEY_SET_VALUE, &hMui) == ERROR_SUCCESS) {
            std::vector<std::wstring> del;
            DWORD idx = 0;
            wchar_t nb[512]{};
            while (true) {
                DWORD nlen = 512;
                if (RegEnumValueW(hMui, idx++, nb, &nlen, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS) break;
                std::wstring low(nb, nlen);
                for (wchar_t& c : low) c = static_cast<wchar_t>(towlower(c));
                if (low.find(L"reliver.exe") != std::wstring::npos || low.find(L"reliversetup.exe") != std::wstring::npos) {
                    del.emplace_back(nb, nlen);
                }
            }
            for (const auto& k : del) RegDeleteValueW(hMui, k.c_str());
            RegCloseKey(hMui);
        }
    }
    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);

    g_installedExePath = targetExe.wstring();
    g_ui.installedOk = true;
    setStatus(L"Установка завершена — все компоненты готовы к работе", 100);
    return true;
}

void browseForFolder(HWND owner) {
    IFileDialog* pfd = nullptr;
    if (SUCCEEDED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&pfd))) && pfd) {
        DWORD opts = 0;
        pfd->GetOptions(&opts);
        pfd->SetOptions(opts | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM);
        pfd->SetTitle(L"Выберите папку для установки Reliver");
        if (SUCCEEDED(pfd->Show(owner))) {
            IShellItem* psi = nullptr;
            if (SUCCEEDED(pfd->GetResult(&psi)) && psi) {
                PWSTR path = nullptr;
                if (SUCCEEDED(psi->GetDisplayName(SIGDN_FILESYSPATH, &path)) && path) {
                    fs::path chosen(path);
                    if (chosen.filename() != L"Reliver") {
                        chosen /= L"Reliver";
                    }
                    g_ui.pathText = chosen.wstring();
                    if (g_pathEdit) {
                        SetWindowTextW(g_pathEdit, g_ui.pathText.c_str());
                    }
                    CoTaskMemFree(path);
                }
                psi->Release();
            }
        }
        pfd->Release();
    }
}

void syncEditGeometry(HWND hwnd) {
    if (!g_pathEdit) return;
    RECT rc{};
    GetClientRect(hwnd, &rc);
    const auto L = ui::InstallerLayout::compute(rc.right, rc.bottom, g_scale);

    if (g_fontEdit) DeleteObject(g_fontEdit);
    g_fontEdit = CreateFontW(-static_cast<int>(std::round(13.0f * g_scale)), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                             DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                             DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
    SendMessageW(g_pathEdit, WM_SETFONT, reinterpret_cast<WPARAM>(g_fontEdit), TRUE);

    const int editH = static_cast<int>(std::round(18.0f * g_scale));
    const int editX = static_cast<int>(std::round(L.pathBox.X + 10.0f * g_scale));
    const int editY = static_cast<int>(std::round(L.pathBox.Y + (L.pathBox.Height - editH) * 0.5f));
    const int editW = static_cast<int>(std::round(L.pathBox.Width - 20.0f * g_scale));
    SetWindowPos(g_pathEdit, nullptr, editX, editY, editW, editH, SWP_NOZORDER | SWP_NOACTIVATE);
}

int hitTestControls(HWND hwnd, int px, int py) {
    RECT rc{};
    GetClientRect(hwnd, &rc);
    const auto L = ui::InstallerLayout::compute(rc.right, rc.bottom, g_scale);

    if (ui::ptInRectF(L.minBtn, px, py)) return 1;
    if (!g_ui.busy && ui::ptInRectF(L.closeBtn, px, py)) return 2;

    if (!g_ui.busy && !g_ui.installedOk) {
        if (ui::ptInRectF(L.browseBtn, px, py)) return 3;
        if (ui::ptInRectF(L.rowDesktop, px, py)) return 4;
        if (ui::ptInRectF(L.rowStartMenu, px, py)) return 5;
    }
    if (!g_ui.busy) {
        if (ui::ptInRectF(L.rowLaunch, px, py)) return 6;
        if (ui::ptInRectF(L.cancelBtn, px, py)) return 7;
        if (ui::ptInRectF(L.installBtn, px, py)) return 8;
    }
    return 0;
}

void triggerInstallOrFinish(HWND hwnd) {
    if (g_ui.busy) return;

    if (g_ui.installedOk) {
        if (g_ui.chkLaunch && !g_installedExePath.empty()) {
            ShellExecuteW(nullptr, L"open", g_installedExePath.c_str(), nullptr,
                          fs::path(g_installedExePath).parent_path().wstring().c_str(), SW_SHOWNORMAL);
        }
        DestroyWindow(hwnd);
        return;
    }

    wchar_t pathBuf[MAX_PATH]{};
    if (g_pathEdit) {
        GetWindowTextW(g_pathEdit, pathBuf, MAX_PATH);
    }
    std::wstring chosenPath = pathBuf;
    while (!chosenPath.empty() && (chosenPath.back() == L' ' || chosenPath.back() == L'\t')) {
        chosenPath.pop_back();
    }
    if (chosenPath.empty()) {
        chosenPath = L"C:\\Program Files\\Reliver";
        if (g_pathEdit) SetWindowTextW(g_pathEdit, chosenPath.c_str());
    }
    g_ui.pathText = chosenPath;

    g_ui.busy = true;
    g_ui.hasError = false;
    g_ui.hoverId = 0;
    g_ui.pressedId = 0;
    if (g_pathEdit) EnableWindow(g_pathEdit, FALSE);
    InvalidateRect(hwnd, nullptr, FALSE);

    std::wstring err;
    if (performInstallation(fs::path(g_ui.pathText), g_ui.chkDesktop, g_ui.chkStartMenu, err)) {
        g_ui.busy = false;
        g_ui.installedOk = true;
        InvalidateRect(hwnd, nullptr, FALSE);
    } else {
        g_ui.busy = false;
        g_ui.hasError = true;
        if (g_pathEdit) EnableWindow(g_pathEdit, TRUE);
        setStatus(L"Ошибка: " + err, 0);
        MessageBoxW(hwnd, err.c_str(), L"Ошибка установки Reliver", MB_OK | MB_ICONERROR);
    }
}

LRESULT CALLBACK InstallerWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_CREATE: {
            ui::applyObsidianDwmFrame(hwnd);

            g_pathEdit = CreateWindowExW(0, L"EDIT", g_ui.pathText.c_str(),
                                         WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL,
                                         0, 0, 100, 20, hwnd,
                                         reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_PATH_EDIT)), nullptr, nullptr);
            syncEditGeometry(hwnd);
            return 0;
        }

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
                ui::paintInstallerSurface(g, w, h, g_scale, g_ui);
            }
            Gdiplus::Graphics screenGfx(hdc);
            screenGfx.DrawImage(&backBuf, 0, 0);

            EndPaint(hwnd, &ps);
            return 0;
        }

        case WM_CTLCOLOREDIT:
        case WM_CTLCOLORSTATIC: {
            HDC hdc = reinterpret_cast<HDC>(wParam);
            SetBkColor(hdc, RGB(13, 15, 19));
            SetTextColor(hdc, (g_ui.busy || g_ui.installedOk) ? RGB(145, 153, 168) : RGB(228, 231, 238));
            return reinterpret_cast<LRESULT>(g_editBgBrush);
        }

        case WM_COMMAND: {
            if (LOWORD(wParam) == IDC_PATH_EDIT) {
                const WORD code = HIWORD(wParam);
                if (code == EN_SETFOCUS) {
                    g_ui.pathFocused = true;
                    InvalidateRect(hwnd, nullptr, FALSE);
                } else if (code == EN_KILLFOCUS) {
                    g_ui.pathFocused = false;
                    InvalidateRect(hwnd, nullptr, FALSE);
                }
            }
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

            RECT rc{};
            GetClientRect(hwnd, &rc);
            const auto L = ui::InstallerLayout::compute(rc.right, rc.bottom, g_scale);
            if (!ui::ptInRectF(L.pathBox, px, py)) {
                SetFocus(hwnd);
            } else if (g_pathEdit && !g_ui.busy && !g_ui.installedOk) {
                SetFocus(g_pathEdit);
                return 0;
            }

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
                    case 7:
                        if (!g_ui.busy) DestroyWindow(hwnd);
                        break;
                    case 3: browseForFolder(hwnd); break;
                    case 4: g_ui.chkDesktop = !g_ui.chkDesktop; InvalidateRect(hwnd, nullptr, FALSE); break;
                    case 5: g_ui.chkStartMenu = !g_ui.chkStartMenu; InvalidateRect(hwnd, nullptr, FALSE); break;
                    case 6: g_ui.chkLaunch = !g_ui.chkLaunch; InvalidateRect(hwnd, nullptr, FALSE); break;
                    case 8: triggerInstallOrFinish(hwnd); break;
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
            syncEditGeometry(hwnd);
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

    const std::wstring cmdArgs = lpCmdLine ? lpCmdLine : L"";
    if (cmdArgs.find(L"--silent") != std::wstring::npos) {
        std::wstring err;
        const bool ok = performInstallation(L"C:\\Program Files\\Reliver", true, true, err);
        CoUninitialize();
        return ok ? 0 : 1;
    }

    Gdiplus::GdiplusStartupInput gdiStartupInput;
    ULONG_PTR gdiToken = 0;
    Gdiplus::GdiplusStartup(&gdiToken, &gdiStartupInput, nullptr);

    g_rootBgBrush = CreateSolidBrush(RGB(11, 13, 16));
    g_editBgBrush = CreateSolidBrush(RGB(13, 15, 19));

    g_appIcon = static_cast<HICON>(LoadImageW(hInstance, MAKEINTRESOURCEW(101), IMAGE_ICON, 48, 48, LR_DEFAULTCOLOR));
    if (!g_appIcon) {
        g_appIcon = LoadIconW(hInstance, L"IDI_ICON1");
    }

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = InstallerWndProc;
    wc.hInstance = hInstance;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hIcon = g_appIcon;
    wc.hIconSm = g_appIcon;
    wc.hbrBackground = g_rootBgBrush;
    wc.lpszClassName = L"ReliverSetupObsidianWindow";
    RegisterClassExW(&wc);

    g_scale = ui::queryWindowScale(nullptr);
    const int winW = static_cast<int>(std::round(kLogicalW * g_scale));
    const int winH = static_cast<int>(std::round(kLogicalH * g_scale));
    const int scrW = GetSystemMetrics(SM_CXSCREEN);
    const int scrH = GetSystemMetrics(SM_CYSCREEN);

    g_hwnd = CreateWindowExW(0, wc.lpszClassName, L"Установка Reliver",
                             WS_POPUP | WS_MINIMIZEBOX | WS_SYSMENU | WS_CLIPCHILDREN,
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
                triggerInstallOrFinish(g_hwnd);
                continue;
            }
        }
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    if (g_fontEdit) DeleteObject(g_fontEdit);
    if (g_rootBgBrush) DeleteObject(g_rootBgBrush);
    if (g_editBgBrush) DeleteObject(g_editBgBrush);
    Gdiplus::GdiplusShutdown(gdiToken);
    CoUninitialize();
    return 0;
}
