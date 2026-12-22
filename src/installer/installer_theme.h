#pragma once
// Единый графический движок оформления для автономного установщика (ReliverSetup.exe)
// и деинсталлятора (unins000.exe) в строгом минималистичном стиле «Obsidian Studio».
// Работает поверх чистого Win32 + GDI+ + DWM без каких-либо внешних DLL.

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <objidl.h>
#include <gdiplus.h>
#include <dwmapi.h>

#include <algorithm>
#include <cmath>
#include <string>

#pragma comment(lib, "gdiplus.lib")
#pragma comment(lib, "dwmapi.lib")

namespace reliver::setup_ui {

inline void enablePerMonitorDpiAwareness() {
    if (HMODULE hUser = GetModuleHandleW(L"user32.dll")) {
        using PFN_SetDpiCtx = BOOL(WINAPI*)(DPI_AWARENESS_CONTEXT);
        if (auto fn = reinterpret_cast<PFN_SetDpiCtx>(GetProcAddress(hUser, "SetProcessDpiAwarenessContext"))) {
            fn(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        }
    }
}

inline float queryWindowScale(HWND hwnd) {
    if (HMODULE hUser = GetModuleHandleW(L"user32.dll")) {
        using PFN_GetDpi = UINT(WINAPI*)(HWND);
        if (auto fn = reinterpret_cast<PFN_GetDpi>(GetProcAddress(hUser, "GetDpiForWindow"))) {
            const UINT dpi = hwnd ? fn(hwnd) : 96;
            if (dpi >= 72) return static_cast<float>(dpi) / 96.0f;
        }
    }
    HDC screen = GetDC(nullptr);
    const int dpiX = screen ? GetDeviceCaps(screen, LOGPIXELSX) : 96;
    if (screen) ReleaseDC(nullptr, screen);
    return (dpiX >= 72) ? (static_cast<float>(dpiX) / 96.0f) : 1.0f;
}

inline void applyObsidianDwmFrame(HWND hwnd) {
    if (!hwnd) return;
    BOOL dark = TRUE;
    DwmSetWindowAttribute(hwnd, 20 /*DWMWA_USE_IMMERSIVE_DARK_MODE*/, &dark, sizeof(dark));
    int cornerPref = 2 /*DWMWCP_ROUND*/;
    DwmSetWindowAttribute(hwnd, 33 /*DWMWA_WINDOW_CORNER_PREFERENCE*/, &cornerPref, sizeof(cornerPref));
    COLORREF borderCol = RGB(36, 40, 48);
    DwmSetWindowAttribute(hwnd, 34 /*DWMWA_BORDER_COLOR*/, &borderCol, sizeof(borderCol));
}

inline void addRoundedRect(Gdiplus::GraphicsPath& path, Gdiplus::RectF r, float rad) {
    const float d = std::min({rad * 2.0f, r.Width, r.Height});
    if (d <= 0.5f) {
        path.AddRectangle(r);
        return;
    }
    path.AddArc(r.X, r.Y, d, d, 180.0f, 90.0f);
    path.AddArc(r.GetRight() - d, r.Y, d, d, 270.0f, 90.0f);
    path.AddArc(r.GetRight() - d, r.GetBottom() - d, d, d, 0.0f, 90.0f);
    path.AddArc(r.X, r.GetBottom() - d, d, d, 90.0f, 90.0f);
    path.CloseFigure();
}

inline void fillRoundRect(Gdiplus::Graphics& g, Gdiplus::RectF r, float rad, Gdiplus::Color fill,
                          Gdiplus::Color border = Gdiplus::Color(0, 0, 0, 0), float borderW = 1.0f) {
    Gdiplus::GraphicsPath p;
    addRoundedRect(p, r, rad);
    if (fill.GetAlpha() > 0) {
        Gdiplus::SolidBrush br(fill);
        g.FillPath(&br, &p);
    }
    if (border.GetAlpha() > 0 && borderW > 0.0f) {
        Gdiplus::Pen pen(border, borderW);
        g.DrawPath(&pen, &p);
    }
}

// Векторный студийный логотип Reliver («Obsidian Studio») в любом разрешении
inline void drawObsidianLogo(Gdiplus::Graphics& g, float x, float y, float s) {
    const float pad = s * 0.055f;
    const Gdiplus::RectF box(x + pad, y + pad, s - 2.0f * pad, s - 2.0f * pad);
    const float rad = s * 0.235f;

    Gdiplus::GraphicsPath body;
    addRoundedRect(body, box, rad);

    Gdiplus::LinearGradientBrush bg(
        Gdiplus::PointF(x, box.Y),
        Gdiplus::PointF(x, box.GetBottom()),
        Gdiplus::Color(255, 35, 39, 48),
        Gdiplus::Color(255, 10, 12, 16));
    g.FillPath(&bg, &body);

    Gdiplus::LinearGradientBrush rimBr(
        Gdiplus::PointF(x, box.Y),
        Gdiplus::PointF(x, box.GetBottom()),
        Gdiplus::Color(76, 255, 255, 255),
        Gdiplus::Color(18, 255, 255, 255));
    Gdiplus::Pen rimPen(&rimBr, std::max(1.0f, s * 0.025f));
    g.DrawPath(&rimPen, &body);

    if (s >= 28.0f) {
        const float wellR = s * 0.345f;
        const Gdiplus::RectF well(x + s * 0.5f - wellR, y + s * 0.5f - wellR, wellR * 2.0f, wellR * 2.0f);
        Gdiplus::SolidBrush wellBr(Gdiplus::Color(130, 9, 10, 14));
        g.FillEllipse(&wellBr, well);
        Gdiplus::Pen wellPen(Gdiplus::Color(18, 255, 255, 255), 1.0f);
        g.DrawEllipse(&wellPen, well);
    }

    const float arcR = s * 0.245f;
    const float strokeW = std::max(1.6f, s * 0.086f);
    const Gdiplus::RectF arcRc(x + s * 0.5f - arcR, y + s * 0.5f - arcR, arcR * 2.0f, arcR * 2.0f);
    Gdiplus::LinearGradientBrush arcGrad(
        Gdiplus::PointF(x, y + s * 0.2f),
        Gdiplus::PointF(x, y + s * 0.8f),
        Gdiplus::Color(255, 247, 248, 250),
        Gdiplus::Color(255, 198, 205, 216));
    Gdiplus::Pen arcPen(&arcGrad, strokeW);
    arcPen.SetStartCap(Gdiplus::LineCapRound);
    arcPen.SetEndCap(Gdiplus::LineCapFlat);
    g.DrawArc(&arcPen, arcRc, 48.0f, 260.0f);

    const float radAng = -52.0f * 3.14159265f / 180.0f;
    const float tipCx = x + s * 0.5f + arcR * std::cos(radAng);
    const float tipCy = y + s * 0.5f + arcR * std::sin(radAng);
    const float tx = -std::sin(radAng);
    const float ty = std::cos(radAng);
    const float nx = std::cos(radAng);
    const float ny = std::sin(radAng);
    const float aw = std::max(2.2f, s * 0.128f);

    Gdiplus::PointF tri[3] = {
        {tipCx + tx * aw * 0.92f, tipCy + ty * aw * 0.92f},
        {tipCx - tx * aw * 0.10f + nx * aw * 0.72f, tipCy - ty * aw * 0.10f + ny * aw * 0.72f},
        {tipCx - tx * aw * 0.10f - nx * aw * 0.72f, tipCy - ty * aw * 0.10f - ny * aw * 0.72f},
    };
    Gdiplus::SolidBrush arrBr(Gdiplus::Color(255, 245, 247, 250));
    g.FillPolygon(&arrBr, tri, 3);

    const float dotR = std::max(1.5f, s * 0.088f);
    Gdiplus::SolidBrush dotBr(Gdiplus::Color(255, 239, 68, 68));
    g.FillEllipse(&dotBr, x + s * 0.5f - dotR, y + s * 0.5f - dotR, dotR * 2.0f, dotR * 2.0f);
}

inline void drawToggleSwitch(Gdiplus::Graphics& g, float x, float y, float scale, bool checked, bool hovered, bool enabled = true) {
    const float w = 40.0f * scale;
    const float h = 22.0f * scale;
    const Gdiplus::RectF r(x, y, w, h);
    const BYTE alpha = enabled ? 255 : 120;

    if (checked) {
        const Gdiplus::Color fill = hovered ? Gdiplus::Color(alpha, 75, 142, 252) : Gdiplus::Color(alpha, 59, 130, 246);
        fillRoundRect(g, r, h * 0.5f, fill);
    } else {
        const Gdiplus::Color fill = hovered ? Gdiplus::Color(alpha, 44, 49, 60) : Gdiplus::Color(alpha, 34, 38, 47);
        fillRoundRect(g, r, h * 0.5f, fill, Gdiplus::Color(enabled ? 28 : 14, 255, 255, 255), 1.0f * scale);
    }

    const float knobD = h - 6.0f * scale;
    const float knobX = checked ? (x + w - knobD - 3.0f * scale) : (x + 3.0f * scale);
    const float knobY = y + 3.0f * scale;

    Gdiplus::SolidBrush sh(Gdiplus::Color(enabled ? 65 : 25, 0, 0, 0));
    g.FillEllipse(&sh, knobX, knobY + 0.8f * scale, knobD, knobD);

    const BYTE c = checked ? 252 : 196;
    const BYTE b = static_cast<BYTE>(std::min<int>(255, static_cast<int>(c) + 4));
    Gdiplus::SolidBrush kb(Gdiplus::Color(alpha, c, c, b));
    g.FillEllipse(&kb, knobX, knobY, knobD, knobD);
}

inline void drawButton(Gdiplus::Graphics& g, Gdiplus::RectF r, float scale, const wchar_t* text,
                       int variant, bool hovered, bool pressed, bool enabled = true) {
    // variant: 0 = Secondary (ActionPill), 1 = Primary (#EDEDEF light), 2 = Danger (#DC2626 crimson)
    Gdiplus::Color bg, border, fg;
    if (!enabled) {
        bg = Gdiplus::Color(150, 24, 27, 34);
        border = Gdiplus::Color(16, 255, 255, 255);
        fg = Gdiplus::Color(110, 156, 163, 175);
    } else if (variant == 1) {
        bg = pressed ? Gdiplus::Color(255, 212, 215, 221)
           : hovered ? Gdiplus::Color(255, 255, 255, 255)
                     : Gdiplus::Color(255, 237, 237, 239);
        border = Gdiplus::Color(255, 255, 255, 255);
        fg = Gdiplus::Color(255, 11, 12, 15);
    } else if (variant == 2) {
        bg = pressed ? Gdiplus::Color(255, 185, 28, 28)
           : hovered ? Gdiplus::Color(255, 239, 68, 68)
                     : Gdiplus::Color(255, 220, 38, 38);
        border = Gdiplus::Color(200, 248, 113, 113);
        fg = Gdiplus::Color(255, 255, 255, 255);
    } else {
        bg = pressed ? Gdiplus::Color(255, 20, 23, 30)
           : hovered ? Gdiplus::Color(255, 34, 38, 48)
                     : Gdiplus::Color(255, 24, 27, 34);
        border = hovered ? Gdiplus::Color(44, 255, 255, 255) : Gdiplus::Color(22, 255, 255, 255);
        fg = hovered ? Gdiplus::Color(255, 243, 244, 246) : Gdiplus::Color(255, 213, 217, 226);
    }

    fillRoundRect(g, r, 8.0f * scale, bg, border, 1.0f * scale);

    Gdiplus::FontFamily fam(L"Segoe UI");
    Gdiplus::Font font(&fam, 12.5f * scale, (variant == 0) ? Gdiplus::FontStyleRegular : Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
    Gdiplus::SolidBrush txtBr(fg);
    Gdiplus::StringFormat sf;
    sf.SetAlignment(Gdiplus::StringAlignmentCenter);
    sf.SetLineAlignment(Gdiplus::StringAlignmentCenter);
    g.DrawString(text, -1, &font, r, &sf, &txtBr);
}

inline void drawTopBar(Gdiplus::Graphics& g, int clientW, float scale, const wchar_t* caption,
                       int hoverWinBtn /* 0=none, 1=min, 2=close */) {
    const float barH = 44.0f * scale;
    drawObsidianLogo(g, 16.0f * scale, 12.0f * scale, 20.0f * scale);

    Gdiplus::FontFamily fam(L"Segoe UI");
    Gdiplus::Font capFont(&fam, 13.0f * scale, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
    Gdiplus::SolidBrush capBr(Gdiplus::Color(255, 236, 238, 242));
    Gdiplus::StringFormat sf;
    sf.SetAlignment(Gdiplus::StringAlignmentNear);
    sf.SetLineAlignment(Gdiplus::StringAlignmentCenter);
    g.DrawString(caption, -1, &capFont, Gdiplus::RectF(44.0f * scale, 0.0f, 300.0f * scale, barH), &sf, &capBr);

    // Кнопки управления окном (Свернуть / Закрыть)
    const float btnW = 34.0f * scale;
    const float btnH = 28.0f * scale;
    const float btnY = 8.0f * scale;
    const Gdiplus::RectF minRc(clientW - 78.0f * scale, btnY, btnW, btnH);
    const Gdiplus::RectF clsRc(clientW - 42.0f * scale, btnY, btnW, btnH);

    if (hoverWinBtn == 1) {
        fillRoundRect(g, minRc, 6.0f * scale, Gdiplus::Color(24, 255, 255, 255));
    } else if (hoverWinBtn == 2) {
        fillRoundRect(g, clsRc, 6.0f * scale, Gdiplus::Color(255, 220, 38, 38));
    }

    Gdiplus::Pen minPen(Gdiplus::Color(255, 165, 173, 186), 1.4f * scale);
    minPen.SetStartCap(Gdiplus::LineCapRound);
    minPen.SetEndCap(Gdiplus::LineCapRound);
    g.DrawLine(&minPen, minRc.X + 12.0f * scale, minRc.Y + btnH * 0.5f,
               minRc.GetRight() - 12.0f * scale, minRc.Y + btnH * 0.5f);

    Gdiplus::Pen clsPen((hoverWinBtn == 2) ? Gdiplus::Color(255, 255, 255, 255) : Gdiplus::Color(255, 165, 173, 186),
                        1.4f * scale);
    clsPen.SetStartCap(Gdiplus::LineCapRound);
    clsPen.SetEndCap(Gdiplus::LineCapRound);
    const float cx = clsRc.X + btnW * 0.5f;
    const float cy = clsRc.Y + btnH * 0.5f;
    const float d = 4.2f * scale;
    g.DrawLine(&clsPen, cx - d, cy - d, cx + d, cy + d);
    g.DrawLine(&clsPen, cx + d, cy - d, cx - d, cy + d);

    // Нижняя тонкая разделительная линия шапки
    Gdiplus::Pen divPen(Gdiplus::Color(16, 255, 255, 255), 1.0f);
    g.DrawLine(&divPen, 0.0f, barH, static_cast<float>(clientW), barH);
}

// ---------- Состояние и отрисовка главного экрана установщика (540 x 436 логических px) ----------
struct InstallerViewState {
    std::wstring pathText = L"C:\\Program Files\\Reliver";
    bool drawPathTextInline = false;  // true при сохранении PNG-снимка без дочернего HWND EDIT
    bool pathFocused = false;
    bool chkDesktop = true;
    bool chkStartMenu = true;
    bool chkLaunch = true;
    int progressPct = 0;
    std::wstring statusText = L"Готов к установке";
    bool busy = false;
    bool installedOk = false;
    bool hasError = false;
    int hoverId = 0;    // 1=min, 2=close, 3=browse, 4=desk, 5=menu, 6=launch, 7=cancel, 8=install
    int pressedId = 0;
};

struct InstallerLayout {
    Gdiplus::RectF minBtn, closeBtn;
    Gdiplus::RectF pathBox, browseBtn;
    Gdiplus::RectF rowDesktop, rowStartMenu, rowLaunch;
    Gdiplus::RectF cancelBtn, installBtn;

    static InstallerLayout compute(int w, int h, float s) {
        InstallerLayout L{};
        L.minBtn = {w - 78.0f * s, 8.0f * s, 34.0f * s, 28.0f * s};
        L.closeBtn = {w - 42.0f * s, 8.0f * s, 34.0f * s, 28.0f * s};

        const float cardX = 24.0f * s;
        const float innerX = cardX + 18.0f * s;
        const float innerW = (w - 48.0f * s) - 36.0f * s;

        const float browseW = 92.0f * s;
        L.pathBox = {innerX, 152.0f * s, innerW - browseW - 8.0f * s, 34.0f * s};
        L.browseBtn = {L.pathBox.GetRight() + 8.0f * s, 152.0f * s, browseW, 34.0f * s};

        L.rowDesktop = {innerX, 200.0f * s, innerW, 36.0f * s};
        L.rowStartMenu = {innerX, 240.0f * s, innerW, 36.0f * s};
        L.rowLaunch = {innerX, 280.0f * s, innerW, 36.0f * s};

        const float footY = h - 54.0f * s;
        L.installBtn = {w - 24.0f * s - 154.0f * s, footY, 154.0f * s, 36.0f * s};
        L.cancelBtn = {L.installBtn.X - 10.0f * s - 96.0f * s, footY, 96.0f * s, 36.0f * s};
        return L;
    }
};

inline void paintInstallerSurface(Gdiplus::Graphics& g, int w, int h, float s, const InstallerViewState& st) {
    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    g.SetTextRenderingHint(Gdiplus::TextRenderingHintClearTypeGridFit);

    // 1. Базовое обсидиановое полотно + тонкая рамка 1px
    Gdiplus::SolidBrush rootBr(Gdiplus::Color(255, 11, 13, 16));
    g.FillRectangle(&rootBr, 0, 0, w, h);

    drawTopBar(g, w, s, L"Reliver Setup", (st.hoverId == 1 || st.hoverId == 2) ? st.hoverId : 0);

    Gdiplus::FontFamily fam(L"Segoe UI");
    Gdiplus::Font titleFont(&fam, 19.0f * s, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
    Gdiplus::Font subFont(&fam, 12.0f * s, Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
    Gdiplus::Font capFont(&fam, 11.5f * s, Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
    Gdiplus::Font rowFont(&fam, 12.5f * s, Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);

    Gdiplus::SolidBrush whiteBr(Gdiplus::Color(255, 243, 244, 246));
    Gdiplus::SolidBrush bodyBr(Gdiplus::Color(255, 220, 224, 232));
    Gdiplus::SolidBrush mutedBr(Gdiplus::Color(255, 133, 141, 155));

    // 2. Секция заголовка
    drawObsidianLogo(g, 24.0f * s, 60.0f * s, 42.0f * s);

    Gdiplus::StringFormat sfNear;
    sfNear.SetAlignment(Gdiplus::StringAlignmentNear);
    sfNear.SetLineAlignment(Gdiplus::StringAlignmentCenter);
    sfNear.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);
    sfNear.SetTrimming(Gdiplus::StringTrimmingEllipsisCharacter);

    g.DrawString(L"Установка Reliver", -1, &titleFont,
                 Gdiplus::RectF(78.0f * s, 58.0f * s, w - 100.0f * s, 25.0f * s), &sfNear, &whiteBr);
    g.DrawString(L"Мгновенный повтор, запись экрана и многоканальный звук", -1, &subFont,
                 Gdiplus::RectF(78.0f * s, 83.0f * s, w - 100.0f * s, 20.0f * s), &sfNear, &mutedBr);

    // 3. Основная матовая карточка настроек установки
    const InstallerLayout L = InstallerLayout::compute(w, h, s);
    const Gdiplus::RectF cardRc(24.0f * s, 118.0f * s, w - 48.0f * s, 208.0f * s);
    fillRoundRect(g, cardRc, 12.0f * s, Gdiplus::Color(255, 19, 21, 26), Gdiplus::Color(20, 255, 255, 255), 1.0f * s);

    g.DrawString(L"Папка установки", -1, &capFont,
                 Gdiplus::RectF(L.pathBox.X, 129.0f * s, 240.0f * s, 18.0f * s), &sfNear, &mutedBr);

    const Gdiplus::Color pathBorder = st.pathFocused ? Gdiplus::Color(220, 75, 139, 245) : Gdiplus::Color(24, 255, 255, 255);
    fillRoundRect(g, L.pathBox, 8.0f * s, Gdiplus::Color(255, 13, 15, 19), pathBorder, 1.0f * s);
    if (st.drawPathTextInline) {
        g.DrawString(st.pathText.c_str(), -1, &rowFont,
                     Gdiplus::RectF(L.pathBox.X + 10.0f * s, L.pathBox.Y, L.pathBox.Width - 20.0f * s, L.pathBox.Height),
                     &sfNear, &bodyBr);
    }

    drawButton(g, L.browseBtn, s, L"Обзор...", 0, st.hoverId == 3, st.pressedId == 3, !st.busy && !st.installedOk);

    auto drawHairline = [&](float yPos) {
        Gdiplus::Pen hp(Gdiplus::Color(16, 255, 255, 255), 1.0f);
        g.DrawLine(&hp, L.rowDesktop.X, yPos, L.rowDesktop.GetRight(), yPos);
    };

    drawHairline(196.0f * s);

    auto drawOptRow = [&](const Gdiplus::RectF& rc, const wchar_t* label, bool checked, int id) {
        g.DrawString(label, -1, &rowFont, Gdiplus::RectF(rc.X, rc.Y, rc.Width - 52.0f * s, rc.Height), &sfNear, &bodyBr);
        drawToggleSwitch(g, rc.GetRight() - 40.0f * s, rc.Y + (rc.Height - 22.0f * s) * 0.5f,
                         s, checked, st.hoverId == id, (id == 6) ? !st.busy : (!st.busy && !st.installedOk));
    };

    drawOptRow(L.rowDesktop, L"Создать ярлык на Рабочем столе", st.chkDesktop, 4);
    drawHairline(238.0f * s);
    drawOptRow(L.rowStartMenu, L"Добавить ярлык в меню «Пуск»", st.chkStartMenu, 5);
    drawHairline(278.0f * s);
    drawOptRow(L.rowLaunch, L"Запустить Reliver после завершения", st.chkLaunch, 6);

    // 4. Линейный индикатор прогресса и строка статуса
    const float statY = 338.0f * s;
    const Gdiplus::Color statCol = st.hasError     ? Gdiplus::Color(255, 248, 113, 113)
                                 : st.installedOk  ? Gdiplus::Color(255, 52, 211, 153)
                                                   : Gdiplus::Color(255, 142, 150, 164);
    Gdiplus::SolidBrush statBr(statCol);
    g.DrawString(st.statusText.c_str(), -1, &subFont,
                 Gdiplus::RectF(26.0f * s, statY, w - 98.0f * s, 18.0f * s), &sfNear, &statBr);

    if (st.busy || st.installedOk || st.progressPct > 0) {
        Gdiplus::StringFormat sfFar;
        sfFar.SetAlignment(Gdiplus::StringAlignmentFar);
        sfFar.SetLineAlignment(Gdiplus::StringAlignmentCenter);
        const std::wstring pctStr = std::to_wstring(std::clamp(st.progressPct, 0, 100)) + L"%";
        g.DrawString(pctStr.c_str(), -1, &subFont,
                     Gdiplus::RectF(w - 72.0f * s, statY, 48.0f * s, 18.0f * s), &sfFar, &whiteBr);
    }

    const Gdiplus::RectF trackRc(24.0f * s, 362.0f * s, w - 48.0f * s, 4.0f * s);
    fillRoundRect(g, trackRc, 2.0f * s, Gdiplus::Color(22, 255, 255, 255));
    if (st.progressPct > 0) {
        const float fillW = std::max(4.0f * s, trackRc.Width * (std::clamp(st.progressPct, 0, 100) / 100.0f));
        const Gdiplus::Color barCol = st.hasError ? Gdiplus::Color(255, 239, 68, 68) : Gdiplus::Color(255, 229, 231, 235);
        fillRoundRect(g, Gdiplus::RectF(trackRc.X, trackRc.Y, fillW, trackRc.Height), 2.0f * s, barCol);
    }

    // 5. Нижние кнопки действий
    drawButton(g, L.cancelBtn, s, st.installedOk ? L"Закрыть" : L"Отмена",
               0, st.hoverId == 7, st.pressedId == 7, !st.busy);
    drawButton(g, L.installBtn, s, st.installedOk ? L"Завершить" : L"Установить",
               1, st.hoverId == 8, st.pressedId == 8, !st.busy);

    // Внешний тонкий контур окна 1px
    Gdiplus::Pen framePen(Gdiplus::Color(28, 255, 255, 255), 1.0f);
    g.DrawRectangle(&framePen, 0, 0, w - 1, h - 1);
}

// ---------- Состояние и отрисовка деинсталлятора (520 x 332 логических px) ----------
struct UninstallerViewState {
    std::wstring installDirText;
    bool chkRemoveSettings = false;
    int progressPct = 0;
    std::wstring statusText = L"Готов к удалению";
    bool busy = false;
    bool uninstalledOk = false;
    int hoverId = 0;    // 1=min, 2=close, 3=chkSettings, 4=cancel, 5=uninstall
    int pressedId = 0;
};

struct UninstallerLayout {
    Gdiplus::RectF minBtn, closeBtn;
    Gdiplus::RectF rowSettings;
    Gdiplus::RectF cancelBtn, uninstallBtn;

    static UninstallerLayout compute(int w, int h, float s) {
        UninstallerLayout L{};
        L.minBtn = {w - 78.0f * s, 8.0f * s, 34.0f * s, 28.0f * s};
        L.closeBtn = {w - 42.0f * s, 8.0f * s, 34.0f * s, 28.0f * s};

        const float innerX = 42.0f * s;
        const float innerW = w - 84.0f * s;
        L.rowSettings = {innerX, 174.0f * s, innerW, 40.0f * s};

        const float footY = h - 54.0f * s;
        L.uninstallBtn = {w - 24.0f * s - 148.0f * s, footY, 148.0f * s, 36.0f * s};
        L.cancelBtn = {L.uninstallBtn.X - 10.0f * s - 96.0f * s, footY, 96.0f * s, 36.0f * s};
        return L;
    }
};

inline void paintUninstallerSurface(Gdiplus::Graphics& g, int w, int h, float s, const UninstallerViewState& st) {
    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    g.SetTextRenderingHint(Gdiplus::TextRenderingHintClearTypeGridFit);

    Gdiplus::SolidBrush rootBr(Gdiplus::Color(255, 11, 13, 16));
    g.FillRectangle(&rootBr, 0, 0, w, h);

    drawTopBar(g, w, s, L"Удаление Reliver", (st.hoverId == 1 || st.hoverId == 2) ? st.hoverId : 0);

    Gdiplus::FontFamily fam(L"Segoe UI");
    Gdiplus::Font titleFont(&fam, 18.5f * s, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
    Gdiplus::Font subFont(&fam, 12.0f * s, Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
    Gdiplus::Font rowFont(&fam, 12.5f * s, Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);

    Gdiplus::SolidBrush whiteBr(Gdiplus::Color(255, 243, 244, 246));
    Gdiplus::SolidBrush bodyBr(Gdiplus::Color(255, 220, 224, 232));
    Gdiplus::SolidBrush mutedBr(Gdiplus::Color(255, 133, 141, 155));

    drawObsidianLogo(g, 24.0f * s, 60.0f * s, 40.0f * s);

    Gdiplus::StringFormat sfNear;
    sfNear.SetAlignment(Gdiplus::StringAlignmentNear);
    sfNear.SetLineAlignment(Gdiplus::StringAlignmentCenter);
    sfNear.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);
    sfNear.SetTrimming(Gdiplus::StringTrimmingEllipsisCharacter);

    g.DrawString(L"Удалить Reliver с компьютера?", -1, &titleFont,
                 Gdiplus::RectF(76.0f * s, 58.0f * s, w - 100.0f * s, 24.0f * s), &sfNear, &whiteBr);
    g.DrawString(L"Сохранённые видеозаписи и скриншоты останутся нетронутыми.", -1, &subFont,
                 Gdiplus::RectF(76.0f * s, 82.0f * s, w - 100.0f * s, 20.0f * s), &sfNear, &mutedBr);

    const UninstallerLayout L = UninstallerLayout::compute(w, h, s);
    const Gdiplus::RectF cardRc(24.0f * s, 118.0f * s, w - 48.0f * s, 102.0f * s);
    fillRoundRect(g, cardRc, 12.0f * s, Gdiplus::Color(255, 19, 21, 26), Gdiplus::Color(20, 255, 255, 255), 1.0f * s);

    g.DrawString(L"Папка программы", -1, &subFont,
                 Gdiplus::RectF(L.rowSettings.X, 130.0f * s, 140.0f * s, 28.0f * s), &sfNear, &mutedBr);

    Gdiplus::StringFormat sfFar;
    sfFar.SetAlignment(Gdiplus::StringAlignmentFar);
    sfFar.SetLineAlignment(Gdiplus::StringAlignmentCenter);
    sfFar.SetTrimming(Gdiplus::StringTrimmingEllipsisPath);
    g.DrawString(st.installDirText.c_str(), -1, &subFont,
                 Gdiplus::RectF(L.rowSettings.X + 130.0f * s, 130.0f * s, L.rowSettings.Width - 130.0f * s, 28.0f * s),
                 &sfFar, &bodyBr);

    Gdiplus::Pen hp(Gdiplus::Color(16, 255, 255, 255), 1.0f);
    g.DrawLine(&hp, L.rowSettings.X, 168.0f * s, L.rowSettings.GetRight(), 168.0f * s);

    g.DrawString(L"Удалить также сохранённые настройки профиля", -1, &rowFont,
                 Gdiplus::RectF(L.rowSettings.X, L.rowSettings.Y, L.rowSettings.Width - 52.0f * s, L.rowSettings.Height),
                 &sfNear, &bodyBr);
    drawToggleSwitch(g, L.rowSettings.GetRight() - 40.0f * s,
                     L.rowSettings.Y + (L.rowSettings.Height - 22.0f * s) * 0.5f,
                     s, st.chkRemoveSettings, st.hoverId == 3, !st.busy && !st.uninstalledOk);

    // Прогресс и статус
    const float statY = 236.0f * s;
    Gdiplus::SolidBrush statBr(st.uninstalledOk ? Gdiplus::Color(255, 52, 211, 153) : Gdiplus::Color(255, 142, 150, 164));
    g.DrawString(st.statusText.c_str(), -1, &subFont,
                 Gdiplus::RectF(26.0f * s, statY, w - 98.0f * s, 18.0f * s), &sfNear, &statBr);

    if (st.busy || st.uninstalledOk || st.progressPct > 0) {
        const std::wstring pctStr = std::to_wstring(std::clamp(st.progressPct, 0, 100)) + L"%";
        g.DrawString(pctStr.c_str(), -1, &subFont,
                     Gdiplus::RectF(w - 72.0f * s, statY, 48.0f * s, 18.0f * s), &sfFar, &whiteBr);
    }

    const Gdiplus::RectF trackRc(24.0f * s, 260.0f * s, w - 48.0f * s, 4.0f * s);
    fillRoundRect(g, trackRc, 2.0f * s, Gdiplus::Color(22, 255, 255, 255));
    if (st.progressPct > 0) {
        const float fillW = std::max(4.0f * s, trackRc.Width * (std::clamp(st.progressPct, 0, 100) / 100.0f));
        fillRoundRect(g, Gdiplus::RectF(trackRc.X, trackRc.Y, fillW, trackRc.Height), 2.0f * s,
                      Gdiplus::Color(255, 229, 231, 235));
    }

    drawButton(g, L.cancelBtn, s, L"Отмена", 0, st.hoverId == 4, st.pressedId == 4, !st.busy && !st.uninstalledOk);
    drawButton(g, L.uninstallBtn, s, st.uninstalledOk ? L"Готово" : L"Удалить",
               st.uninstalledOk ? 1 : 2, st.hoverId == 5, st.pressedId == 5, !st.busy);

    Gdiplus::Pen framePen(Gdiplus::Color(28, 255, 255, 255), 1.0f);
    g.DrawRectangle(&framePen, 0, 0, w - 1, h - 1);
}

inline bool ptInRectF(const Gdiplus::RectF& r, int px, int py) {
    return px >= r.X && px <= r.GetRight() && py >= r.Y && py <= r.GetBottom();
}

}  // namespace reliver::setup_ui
