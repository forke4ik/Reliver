#include "core/game_detector.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <dwmapi.h>
#include <winver.h>

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <vector>

namespace reliver {

namespace {

std::string wideToUtf8(const wchar_t* w) {
    if (!w || !*w) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
    if (n <= 1) return {};
    std::string out(static_cast<size_t>(n - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w, -1, out.data(), n, nullptr, nullptr);
    return out;
}

std::wstring utf8ToWide(const std::string& s) {
    if (s.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
    if (n <= 1) return {};
    std::wstring out(static_cast<size_t>(n - 1), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, out.data(), n);
    return out;
}

std::string toLowerAscii(std::string s) {
    for (char& c : s) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return s;
}

bool iequals(const std::string& a, const std::string& b) {
    return toLowerAscii(a) == toLowerAscii(b);
}

// Нормализует имя для сопоставления с уже существующими подпапками (например "Dota 2" == "dota-2")
std::string normalizeFolderKey(const std::string& s) {
    std::string key;
    key.reserve(s.size());
    for (unsigned char ch : s) {
        if (ch >= 'A' && ch <= 'Z') {
            key.push_back(static_cast<char>(ch - 'A' + 'a'));
        } else if ((ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch >= 0x80) {
            key.push_back(static_cast<char>(ch));
        }
    }
    return key;
}

std::string trimAscii(std::string s) {
    auto isSpace = [](unsigned char c) { return c <= ' '; };
    while (!s.empty() && isSpace(static_cast<unsigned char>(s.front()))) s.erase(s.begin());
    while (!s.empty() && isSpace(static_cast<unsigned char>(s.back()))) s.pop_back();
    return s;
}

bool isGenericEngineName(const std::string& raw) {
    const std::string lo = toLowerAscii(trimAscii(raw));
    if (lo.empty()) return true;
    static constexpr const char* kGeneric[] = {
        "unrealengine",
        "unreal engine",
        "bootstrappackagedgame",
        "unityplayer",
        "unity",
        "java(tm) platform se binary",
        "openjdk platform binary",
        "godot engine",
        "application",
        "game",
        "client",
        "launcher",
        "microsoft",
        "windows",
    };
    for (const char* g : kGeneric) {
        if (lo == g || lo.find("java(tm)") != std::string::npos || lo.find("openjdk") != std::string::npos) {
            return true;
        }
    }
    return false;
}

std::string lookupKnownGameByExe(const std::string& exeName, const std::string& windowTitle) {
    const std::string lo = toLowerAscii(exeName);
    const std::string titleLo = toLowerAscii(windowTitle);

    if (lo == "javaw.exe" || lo == "java.exe") {
        if (titleLo.find("minecraft") != std::string::npos || titleLo.find("fabric") != std::string::npos ||
            titleLo.find("forge") != std::string::npos || titleLo.find("neoforge") != std::string::npos) {
            return "Minecraft";
        }
        return {};
    }

    struct KnownEntry {
        const char* exe;
        const char* name;
    };
    static constexpr KnownEntry kKnown[] = {
        {"cs2.exe", "Counter-Strike 2"},
        {"csgo.exe", "Counter-Strike"},
        {"dota2.exe", "Dota 2"},
        {"minecraft.windows.exe", "Minecraft"},
        {"valorant-win64-shipping.exe", "VALORANT"},
        {"valorant.exe", "VALORANT"},
        {"tslgame.exe", "PUBG"},
        {"r5apex.exe", "Apex Legends"},
        {"r5apex_dx12.exe", "Apex Legends"},
        {"gta5.exe", "Grand Theft Auto V"},
        {"gta5_enhanced.exe", "Grand Theft Auto V"},
        {"rdr2.exe", "Red Dead Redemption 2"},
        {"cyberpunk2077.exe", "Cyberpunk 2077"},
        {"eldenring.exe", "Elden Ring"},
        {"witcher3.exe", "The Witcher 3"},
        {"rustclient.exe", "Rust"},
        {"escapefromtarkov.exe", "Escape from Tarkov"},
        {"fortniteclient-win64-shipping.exe", "Fortnite"},
        {"league of legends.exe", "League of Legends"},
        {"overwatch.exe", "Overwatch 2"},
        {"project8.exe", "Deadlock"},
        {"deadlock.exe", "Deadlock"},
        {"helldivers2.exe", "Helldivers 2"},
        {"bf2042.exe", "Battlefield 2042"},
        {"bfv.exe", "Battlefield V"},
        {"bf1.exe", "Battlefield 1"},
        {"rainbowSix.exe", "Rainbow Six Siege"},
        {"rainbowsix_vulkan.exe", "Rainbow Six Siege"},
        {"rainbowsix_dx11.exe", "Rainbow Six Siege"},
        {"rainbowsix_dx12.exe", "Rainbow Six Siege"},
        {"cod.exe", "Call of Duty"},
        {"warthunder.exe", "War Thunder"},
        {"aces.exe", "War Thunder"},
        {"worldoftanks.exe", "World of Tanks"},
        {"wotblitz.exe", "World of Tanks Blitz"},
        {"terraria.exe", "Terraria"},
        {"factorio.exe", "Factorio"},
        {"beamng.drive.x64.exe", "BeamNG.drive"},
        {"eurotrucks2.exe", "Euro Truck Simulator 2"},
        {"amtrucks.exe", "American Truck Simulator"},
        {"forzahorizon5.exe", "Forza Horizon 5"},
        {"bg3.exe", "Baldur's Gate 3"},
        {"bg3_dx11.exe", "Baldur's Gate 3"},
        {"palworld-win64-shipping.exe", "Palworld"},
        {"stardew valley.exe", "Stardew Valley"},
        {"destiny2.exe", "Destiny 2"},
        {"warframe.x64.exe", "Warframe"},
        {"pathofexile.exe", "Path of Exile"},
        {"pathofexilesteam.exe", "Path of Exile"},
        {"pathofexile2.exe", "Path of Exile 2"},
        {"dayz_x64.exe", "DayZ"},
        {"arma3_x64.exe", "Arma 3"},
        {"squadgame.exe", "Squad"},
        {"phasmophobia.exe", "Phasmophobia"},
        {"lethal company.exe", "Lethal Company"},
        {"repo.exe", "R.E.P.O."},
        {"content warning.exe", "Content Warning"},
        {"robloxplayerbeta.exe", "Roblox"},
        {"genshinimpact.exe", "Genshin Impact"},
        {"starrail.exe", "Honkai Star Rail"},
        {"zenlesszonezero.exe", "Zenless Zone Zero"},
        {"fc25.exe", "EA SPORTS FC 25"},
        {"fc26.exe", "EA SPORTS FC 26"},
        {"rocketleague.exe", "Rocket League"},
        {"deadbydaylight-win64-shipping.exe", "Dead by Daylight"},
        {"subnautica.exe", "Subnautica"},
        {"valheim.exe", "Valheim"},
        {"theforest.exe", "The Forest"},
        {"sonsoftheforest.exe", "Sons of the Forest"},
        {"stalker2-win64-shipping.exe", "STALKER 2"},
        {"metroexodus.exe", "Metro Exodus"},
        {"doom_eternalx64vk.exe", "DOOM Eternal"},
        {"doometernalx64vk.exe", "DOOM Eternal"},
    };
    for (const auto& entry : kKnown) {
        if (lo == toLowerAscii(entry.exe)) {
            return entry.name;
        }
    }
    return {};
}

std::string queryPeProductOrDesc(const std::wstring& fullPath) {
    if (fullPath.empty()) return {};
    DWORD dummy = 0;
    const DWORD sz = GetFileVersionInfoSizeW(fullPath.c_str(), &dummy);
    if (sz == 0 || sz > 2 * 1024 * 1024) return {};

    std::vector<BYTE> buf(sz);
    if (!GetFileVersionInfoW(fullPath.c_str(), 0, sz, buf.data())) return {};

    struct LangCodePage {
        WORD lang;
        WORD codePage;
    };
    LangCodePage* trans = nullptr;
    UINT transLen = 0;
    std::vector<std::wstring> prefixes;
    if (VerQueryValueW(buf.data(), L"\\VarFileInfo\\Translation", reinterpret_cast<LPVOID*>(&trans), &transLen) &&
        trans && transLen >= sizeof(LangCodePage)) {
        wchar_t p[64];
        swprintf_s(p, L"\\StringFileInfo\\%04x%04x\\", trans[0].lang, trans[0].codePage);
        prefixes.emplace_back(p);
    }
    prefixes.emplace_back(L"\\StringFileInfo\\040904b0\\");
    prefixes.emplace_back(L"\\StringFileInfo\\040904e4\\");

    const wchar_t* keys[] = {L"ProductName", L"FileDescription"};
    for (const auto& pref : prefixes) {
        for (const wchar_t* key : keys) {
            const std::wstring q = pref + key;
            LPVOID val = nullptr;
            UINT valLen = 0;
            if (VerQueryValueW(buf.data(), q.c_str(), &val, &valLen) && val && valLen > 1) {
                std::string s = trimAscii(wideToUtf8(static_cast<const wchar_t*>(val)));
                if (!s.empty() && !isGenericEngineName(s)) {
                    return s;
                }
            }
        }
    }
    return {};
}

bool getProcessPaths(HWND hwnd, std::wstring& outFullPath, std::string& outExeName) {
    outFullPath.clear();
    outExeName.clear();
    if (!hwnd || !IsWindow(hwnd)) return false;

    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid == 0 || pid == GetCurrentProcessId()) return false;

    HANDLE hProc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!hProc) return false;
    wchar_t pathBuf[MAX_PATH * 2] = {};
    DWORD pathLen = static_cast<DWORD>(std::size(pathBuf));
    const bool ok = QueryFullProcessImageNameW(hProc, 0, pathBuf, &pathLen) != FALSE;
    CloseHandle(hProc);
    if (!ok) return false;

    outFullPath = pathBuf;
    outExeName = wideToUtf8(std::filesystem::path(outFullPath).filename().c_str());
    return !outExeName.empty();
}

HWND findWindowByExe(const std::string& targetExe) {
    if (targetExe.empty()) return nullptr;
    struct Ctx {
        std::string targetExe;
        HWND best = nullptr;
        int bestArea = 0;
    } ctx{targetExe, nullptr, 0};

    EnumWindows(
        [](HWND hwnd, LPARAM lParam) -> BOOL {
            auto* c = reinterpret_cast<Ctx*>(lParam);
            if (!IsWindowVisible(hwnd) || IsIconic(hwnd)) return TRUE;
            std::wstring fullPath;
            std::string exe;
            if (!getProcessPaths(hwnd, fullPath, exe)) return TRUE;
            if (!iequals(exe, c->targetExe)) return TRUE;
            RECT rc{};
            if (GetClientRect(hwnd, &rc)) {
                const int area = (rc.right - rc.left) * (rc.bottom - rc.top);
                if (area > c->bestArea) {
                    c->bestArea = area;
                    c->best = hwnd;
                }
            }
            return TRUE;
        },
        reinterpret_cast<LPARAM>(&ctx));
    return ctx.best;
}

// Если в baseOutputDir уже существует подпапка с таким же нормализованным именем (например "dota-2" для "Dota 2"),
// возвращаем существующее имя, чтобы не плодить дубликаты папок.
std::string matchExistingSubfolder(const std::string& baseOutputDir, const std::string& candidate) {
    if (baseOutputDir.empty() || candidate.empty()) return candidate;
    const std::string wantKey = normalizeFolderKey(candidate);
    if (wantKey.empty()) return candidate;

    std::error_code ec;
    const std::filesystem::path basePath(utf8ToWide(baseOutputDir));
    if (!std::filesystem::exists(basePath, ec) || !std::filesystem::is_directory(basePath, ec)) {
        return candidate;
    }

    for (const auto& entry : std::filesystem::directory_iterator(basePath, ec)) {
        if (ec) break;
        if (!entry.is_directory(ec)) continue;
        const std::string existing = wideToUtf8(entry.path().filename().c_str());
        if (iequals(existing, candidate) || normalizeFolderKey(existing) == wantKey) {
            return existing;
        }
    }
    return candidate;
}

}  // namespace

std::string sanitizeGameFolderName(const std::string& raw) {
    std::string out;
    out.reserve(raw.size());
    for (unsigned char ch : raw) {
        if (ch < 0x20) continue;
        switch (ch) {
            case '<':
            case '>':
            case ':':
            case '"':
            case '/':
            case '\\':
            case '|':
            case '?':
            case '*':
                out.push_back(' ');
                break;
            default:
                out.push_back(static_cast<char>(ch));
                break;
        }
    }

    // Схлопываем повторные пробелы и убираем точки/пробелы по краям (ограничение NTFS)
    std::string clean;
    clean.reserve(out.size());
    bool prevSpace = false;
    for (char c : out) {
        if (c == ' ') {
            if (!prevSpace && !clean.empty()) clean.push_back(' ');
            prevSpace = true;
        } else {
            clean.push_back(c);
            prevSpace = false;
        }
    }
    while (!clean.empty() && (clean.back() == ' ' || clean.back() == '.')) clean.pop_back();
    while (!clean.empty() && (clean.front() == ' ' || clean.front() == '.')) clean.erase(clean.begin());

    if (clean.size() > 64) {
        clean.resize(64);
        // Не обрываем многобайтовую UTF-8 последовательность посередине
        while (!clean.empty() && (static_cast<unsigned char>(clean.back()) & 0xC0) == 0x80) {
            clean.pop_back();
        }
        while (!clean.empty() && (clean.back() == ' ' || clean.back() == '.')) clean.pop_back();
    }

    if (clean.empty()) return "unknown";

    // Зарезервированные имена устройств Windows
    const std::string lo = toLowerAscii(clean);
    if (lo == "con" || lo == "prn" || lo == "aux" || lo == "nul") return "unknown";
    return clean;
}

bool isNonGameUtilityExe(const std::string& exeName) {
    if (exeName.empty()) return true;
    const std::string lo = toLowerAscii(exeName);
    static constexpr const char* kUtilities[] = {
        // Системная оболочка и Reliver
        "explorer.exe", "shellexperiencehost.exe", "startmenuexperiencehost.exe",
        "searchhost.exe", "searchapp.exe", "textinputhost.exe", "lockapp.exe",
        "systemsettings.exe", "applicationframehost.exe", "taskmgr.exe",
        "dwm.exe", "reliver.exe", "reliversetup.exe", "msiexec.exe", "mmc.exe",
        // Браузеры
        "chrome.exe", "firefox.exe", "msedge.exe", "opera.exe", "opera_gx.exe",
        "brave.exe", "vivaldi.exe", "yandex.exe", "waterfox.exe", "arc.exe",
        // Мессенджеры и лаунчеры
        "discord.exe", "discordptb.exe", "discordcanary.exe", "telegram.exe",
        "ayubgram.exe", "kotatogram.exe", "ts3client_win64.exe", "teamspeak.exe",
        "steam.exe", "steamwebhelper.exe", "epicgameslauncher.exe", "eadesktop.exe",
        "upc.exe", "battle.net.exe", "riotclientux.exe", "riotclientservices.exe",
        "tlauncher.exe", "prismLauncher.exe", "curseforge.exe", "faceit.exe",
        // Редакторы, терминалы, плееры, утилиты
        "code.exe", "antigravity.exe", "devenv.exe", "idea64.exe", "clion64.exe",
        "windowsterminal.exe", "cmd.exe", "powershell.exe", "pwsh.exe", "conhost.exe",
        "notepad.exe", "notepad++.exe", "sublime_text.exe",
        "vlc.exe", "mpv.exe", "potplayermini64.exe", "wmplayer.exe", "spotify.exe",
        "obs64.exe", "fl64.exe", "resolve.exe", "focusritecontrol2.exe",
        "winrar.exe", "7zfm.exe", "qbittorrent.exe", "regedit.exe",
    };
    for (const char* u : kUtilities) {
        if (lo == toLowerAscii(u)) return true;
    }
    return false;
}

std::string classifyGameNameFromMeta(const std::string& exeName,
                                     const std::string& productDesc,
                                     const std::string& windowTitle) {
    if (exeName.empty() || isNonGameUtilityExe(exeName)) {
        return "unknown";
    }

    // 1. Точный словарь популярных игр
    const std::string known = lookupKnownGameByExe(exeName, windowTitle);
    if (!known.empty()) {
        return sanitizeGameFolderName(known);
    }

    // 2. Описание PE-версии исполняемого файла (ProductName / FileDescription)
    if (!productDesc.empty() && !isGenericEngineName(productDesc)) {
        return sanitizeGameFolderName(productDesc);
    }

    // 3. Чистый заголовок окна (если он не слишком длинный/служебный)
    std::string title = trimAscii(windowTitle);
    if (!title.empty() && !isGenericEngineName(title)) {
        // Отсекаем частые суффиксы версий/DX12 в скобках или через " - "
        const size_t dash = title.find(" - ");
        if (dash != std::string::npos && dash >= 3) {
            title = title.substr(0, dash);
        }
        return sanitizeGameFolderName(title);
    }

    // 4. Имя исполняемого файла без суффиксов движка
    std::string stem = std::filesystem::path(exeName).stem().string();
    const std::string stemLo = toLowerAscii(stem);
    for (const char* suffix : {"-win64-shipping", "-wingdk-shipping", "_win64_shipping", "-shipping", "_x64", "x64"}) {
        const std::string suf(suffix);
        if (stemLo.size() > suf.size() + 2 &&
            stemLo.compare(stemLo.size() - suf.size(), suf.size(), suf) == 0) {
            stem.resize(stem.size() - suf.size());
            break;
        }
    }
    return sanitizeGameFolderName(stem);
}

DetectedGameInfo detectActiveGame(const std::string& captureTarget,
                                  void* preferredHwnd,
                                  const std::string& outputDir) {
    DetectedGameInfo info;

    HWND targetHwnd = nullptr;
    if (!captureTarget.empty() && captureTarget != "__active_game__") {
        targetHwnd = findWindowByExe(captureTarget);
    }

    if (!targetHwnd && preferredHwnd) {
        HWND ph = static_cast<HWND>(preferredHwnd);
        if (IsWindow(ph) && IsWindowVisible(ph) && !IsIconic(ph)) {
            targetHwnd = ph;
        }
    }

    if (!targetHwnd) {
        HWND fg = GetForegroundWindow();
        if (fg && IsWindow(fg) && IsWindowVisible(fg) && !IsIconic(fg)) {
            DWORD pid = 0;
            GetWindowThreadProcessId(fg, &pid);
            if (pid != 0 && pid != GetCurrentProcessId()) {
                targetHwnd = fg;
            }
        }
    }

    std::wstring fullPath;
    std::string exeName;
    if (targetHwnd && getProcessPaths(targetHwnd, fullPath, exeName)) {
        info.exeName = exeName;

        wchar_t titleBuf[256] = {};
        GetWindowTextW(targetHwnd, titleBuf, 255);
        const std::string winTitle = wideToUtf8(titleBuf);
        const std::string peDesc = queryPeProductOrDesc(fullPath);

        const std::string classified = classifyGameNameFromMeta(exeName, peDesc, winTitle);
        if (classified != "unknown") {
            info.isGame = true;
            info.displayName = classified;
            info.folderName = matchExistingSubfolder(outputDir, classified);
            return info;
        }
    } else if (!captureTarget.empty() && captureTarget != "__active_game__") {
        const std::string classified = classifyGameNameFromMeta(captureTarget, {}, {});
        if (classified != "unknown") {
            info.isGame = true;
            info.exeName = captureTarget;
            info.displayName = classified;
            info.folderName = matchExistingSubfolder(outputDir, classified);
            return info;
        }
    }

    info.isGame = false;
    info.displayName = "Рабочий стол";
    info.folderName = matchExistingSubfolder(outputDir, "unknown");
    return info;
}

std::string resolveOutputSubdir(const std::string& baseOutputDir,
                                bool sortByGameFolder,
                                const std::string& captureTarget,
                                void* preferredHwnd,
                                DetectedGameInfo* outInfo) {
    DetectedGameInfo detected = detectActiveGame(captureTarget, preferredHwnd, baseOutputDir);
    if (outInfo) *outInfo = detected;

    std::filesystem::path dirPath(utf8ToWide(baseOutputDir));
    if (sortByGameFolder) {
        dirPath /= std::filesystem::path(utf8ToWide(detected.folderName.empty() ? "unknown" : detected.folderName));
    }

    std::error_code ec;
    std::filesystem::create_directories(dirPath, ec);
    return wideToUtf8(dirPath.c_str());
}

}  // namespace reliver
