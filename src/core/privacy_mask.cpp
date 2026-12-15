#include "core/privacy_mask.h"

#include <dwmapi.h>

#include <algorithm>
#include <cwctype>
#include <unordered_map>

namespace reliver {

namespace {

constexpr int kMinW = 120;
constexpr int kMaxW = 720;
constexpr int kMinH = 28;
constexpr int kMaxH = 320;
constexpr int kPadPx = 10;  // запас на тень и анимацию появления окна

std::wstring toLowerW(std::wstring s) {
    for (wchar_t& c : s) c = static_cast<wchar_t>(std::towlower(c));
    return s;
}

struct EnumCtx {
    PrivacyMask* self;
    std::vector<std::pair<HWND, RECT>>* candidates;
};

BOOL CALLBACK enumProc(HWND hwnd, LPARAM lp) {
    auto* ctx = reinterpret_cast<EnumCtx*>(lp);
    if (!IsWindowVisible(hwnd)) return TRUE;

    // Дешёвые фильтры первыми: уведомления Telegram — безрамочные tool-окна поверх всех окон
    const LONG_PTR ex = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
    if (!(ex & (WS_EX_TOOLWINDOW | WS_EX_TOPMOST))) return TRUE;

    RECT rc{};
    if (!GetWindowRect(hwnd, &rc)) return TRUE;
    const int w = rc.right - rc.left;
    const int h = rc.bottom - rc.top;
    if (w < kMinW || w > kMaxW || h < kMinH || h > kMaxH) return TRUE;

    INT cloaked = 0;
    if (SUCCEEDED(DwmGetWindowAttribute(hwnd, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked != 0) {
        return TRUE;
    }
    ctx->candidates->emplace_back(hwnd, rc);
    return TRUE;
}

}  // namespace

bool PrivacyMask::isTelegramFamilyExe(const std::wstring& exe) {
    return exe == L"telegram.exe" || exe == L"ayugram.exe" || exe == L"kotatogram.exe" || exe == L"64gram.exe" ||
           exe == L"unigram.exe" || exe == L"telegramdesktop.exe" || exe == L"materialgram.exe" ||
           exe == L"nekogram.exe" || exe == L"swiftgram.exe";
}

PrivacyMask::PrivacyMask(ProcessPredicate predicate, int pollIntervalMs)
    : predicate_(predicate ? std::move(predicate) : ProcessPredicate(&PrivacyMask::isTelegramFamilyExe)),
      pollMs_(std::clamp(pollIntervalMs, 2, 200)) {
    thread_ = std::thread(&PrivacyMask::threadFunc, this);
}

PrivacyMask::~PrivacyMask() {
    stop_.store(true);
    if (thread_.joinable()) thread_.join();
}

std::vector<RECT> PrivacyMask::activeRects() const {
    std::lock_guard lock(mutex_);
    return rects_;
}

bool PrivacyMask::processMatches(DWORD pid) {
    if (pid == 0) return false;
    HANDLE proc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!proc) return false;
    wchar_t path[MAX_PATH] = {};
    DWORD len = MAX_PATH;
    bool match = false;
    if (QueryFullProcessImageNameW(proc, 0, path, &len)) {
        std::wstring full(path, len);
        const size_t slash = full.find_last_of(L"\\/");
        const std::wstring exe = toLowerW(slash == std::wstring::npos ? full : full.substr(slash + 1));
        match = predicate_(exe);
    }
    CloseHandle(proc);
    return match;
}

void PrivacyMask::threadFunc() {
    // Нужны физические пиксели, чтобы прямоугольники совпадали с координатами DXGI на HiDPI-экранах
    SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    std::unordered_map<DWORD, bool> pidCache;
    ULONGLONG cacheResetTick = GetTickCount64();

    std::vector<std::pair<HWND, RECT>> candidates;
    while (!stop_.load()) {
        candidates.clear();
        EnumCtx ctx{this, &candidates};
        EnumWindows(&enumProc, reinterpret_cast<LPARAM>(&ctx));

        const ULONGLONG now = GetTickCount64();
        if (now - cacheResetTick > 30'000) {  // PID могут переиспользоваться
            pidCache.clear();
            cacheResetTick = now;
        }

        std::vector<RECT> found;
        for (const auto& [hwnd, rc] : candidates) {
            DWORD pid = 0;
            GetWindowThreadProcessId(hwnd, &pid);
            auto it = pidCache.find(pid);
            if (it == pidCache.end()) it = pidCache.emplace(pid, processMatches(pid)).first;
            if (!it->second) continue;

            RECT padded{rc.left - kPadPx, rc.top - kPadPx, rc.right + kPadPx, rc.bottom + kPadPx};
            found.push_back(padded);
        }

        {
            std::lock_guard lock(mutex_);
            rects_ = std::move(found);
        }
        Sleep(static_cast<DWORD>(pollMs_));
    }
}

}  // namespace reliver
