// Тест PrivacyMask: создаём собственное безрамочное tool-окно поверх всех окон (как всплывающее
// уведомление Telegram) и проверяем, что маска находит его, а после закрытия — перестаёт видеть.

#include <cstdio>
#include <cwctype>
#include <string>

#include "core/privacy_mask.h"

namespace {

bool overlaps(const RECT& a, const RECT& b) {
    return a.left < b.right && b.left < a.right && a.top < b.bottom && b.top < a.bottom;
}

}  // namespace

int main() {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    // Предикат: «мессенджером» считаем текущий процесс — так тест не зависит от установленного Telegram
    wchar_t self[MAX_PATH] = {};
    GetModuleFileNameW(nullptr, self, MAX_PATH);
    std::wstring selfName = self;
    selfName = selfName.substr(selfName.find_last_of(L"\\/") + 1);
    for (wchar_t& c : selfName) c = static_cast<wchar_t>(towlower(c));

    reliver::PrivacyMask mask([&](const std::wstring& exe) { return exe == selfName; }, 5);

    // Без окон — пусто
    Sleep(100);
    if (!mask.activeRects().empty()) {
        std::printf("FAIL: unexpected rects before window creation\n");
        return 1;
    }

    HWND wnd = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE, L"STATIC", L"toast", WS_POPUP,
                               120, 140, 340, 90, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (!wnd) {
        std::printf("FAIL: cannot create window\n");
        return 1;
    }
    ShowWindow(wnd, SW_SHOWNOACTIVATE);
    Sleep(150);

    RECT actual{};
    GetWindowRect(wnd, &actual);
    bool found = false;
    for (const RECT& r : mask.activeRects()) {
        if (overlaps(r, actual) && r.left <= actual.left && r.top <= actual.top && r.right >= actual.right &&
            r.bottom >= actual.bottom) {
            found = true;
        }
    }
    if (!found) {
        std::printf("FAIL: window not detected (rects=%zu)\n", mask.activeRects().size());
        DestroyWindow(wnd);
        return 1;
    }

    DestroyWindow(wnd);
    Sleep(150);
    if (!mask.activeRects().empty()) {
        std::printf("FAIL: rects still reported after window destroyed\n");
        return 1;
    }

    std::printf("OK\n");
    return 0;
}
