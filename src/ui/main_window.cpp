#include "ui/main_window.h"
#include "ui/i18n.h"
#include "ui/icons.h"
#include "ui/onboarding_wizard.h"
#include "ui/theme.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <dwmapi.h>

#include <QAbstractItemView>
#include <QApplication>
#include <QCloseEvent>
#include <QCursor>
#include <QDesktopServices>
#include <QDir>
#include <QEvent>
#include <QEventLoop>
#include <QFileDialog>
#include <QFileInfo>
#include <QFrame>
#include <QGridLayout>
#include <QMenu>
#include <QResizeEvent>
#include <QScrollArea>
#include <QStyle>
#include <QUrl>
#include <QWindow>

#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "user32.lib")

namespace reliver {

namespace {

// Шаги слайдера буфера повтора
constexpr int kReplayStepsSec[8] = {30, 45, 60, 120, 180, 300, 600, 900};
const char* kReplayStepLabels[8] = {"30с", "45с", "1м", "2м", "3м", "5м", "10м", "15м"};

int secondsToStepIndex(int sec) {
    int best = 0;
    int bestDiff = 100000;
    for (int i = 0; i < 8; ++i) {
        int d = std::abs(kReplayStepsSec[i] - sec);
        if (d < bestDiff) {
            bestDiff = d;
            best = i;
        }
    }
    return best;
}

QFrame* makeCard(QWidget* parent = nullptr) {
    auto* f = new QFrame(parent);
    f->setObjectName("Card");
    return f;
}

QLabel* makeSectionTitle(const QString& text, QWidget* parent = nullptr) {
    auto* l = new QLabel(text, parent);
    l->setObjectName("CardTitle");
    return l;
}

// Оборачивает страницу в прозрачный QScrollArea (ScrollBarAsNeeded):
// при стандартном и увеличенном размере окна полос прокрутки нет, а при сильном сжатии окна ничего не обрезается.
QScrollArea* wrapPageResponsive(QWidget* page, QWidget* parent) {
    page->setObjectName("MainPageBody");
    auto* scroll = new QScrollArea(parent);
    scroll->setObjectName("MainPageScroll");
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    scroll->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    scroll->viewport()->setObjectName("MainPageScrollViewport");
    scroll->viewport()->setAutoFillBackground(false);
    page->setAutoFillBackground(false);
    scroll->setWidget(page);
    return scroll;
}

// Аккуратный уголок растягивания окна в правом нижнем углу безрамочного окна
class CornerResizeGrip : public QWidget {
public:
    explicit CornerResizeGrip(QWidget* parent = nullptr) : QWidget(parent) {
        setFixedSize(16, 16);
        setCursor(Qt::SizeFDiagCursor);
        setToolTip("Потяните, чтобы изменить размер окна");
        setAttribute(Qt::WA_TranslucentBackground, true);
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(156, 163, 175, 95));
        const QPointF pts[6] = {
            {12, 4},
            {8, 8},  {12, 8},
            {4, 12}, {8, 12}, {12, 12},
        };
        for (const QPointF& pt : pts) {
            p.drawEllipse(pt, 1.0, 1.0);
        }
    }

    void mousePressEvent(QMouseEvent* event) override {
        if (event->button() == Qt::LeftButton) {
            if (QWidget* win = window()) {
                if (QWindow* wh = win->windowHandle()) {
                    wh->startSystemResize(Qt::BottomEdge | Qt::RightEdge);
                    event->accept();
                    return;
                }
            }
        }
        QWidget::mousePressEvent(event);
    }
};

struct ACCENT_POLICY {
    int AccentState;
    int AccentFlags;
    DWORD GradientColor;
    int AnimationId;
};
struct WINDOWCOMPOSITIONATTRIBDATA {
    int Attrib;
    PVOID pvData;
    SIZE_T cbData;
};
using PFN_SetWindowCompositionAttribute = BOOL(WINAPI*)(HWND, WINDOWCOMPOSITIONATTRIBDATA*);

void setWindowAcrylic(HWND hwnd, bool enable, int intensity) {
    if (!hwnd) return;
    BOOL dark = TRUE;
    DwmSetWindowAttribute(hwnd, 20 /*DWMWA_USE_IMMERSIVE_DARK_MODE*/, &dark, sizeof(dark));

    int cornerPref = 2; // Windows 11 rounded corners
    DwmSetWindowAttribute(hwnd, 33 /*DWMWA_WINDOW_CORNER_PREFERENCE*/, &cornerPref, sizeof(cornerPref));

    int backdropNone = 1 /*DWMSBT_NONE*/;
    DwmSetWindowAttribute(hwnd, 38 /*DWMWA_SYSTEMBACKDROP_TYPE*/, &backdropNone, sizeof(backdropNone));

    if (HMODULE hUser = GetModuleHandleW(L"user32.dll")) {
        if (auto fn = reinterpret_cast<PFN_SetWindowCompositionAttribute>(
                GetProcAddress(hUser, "SetWindowCompositionAttribute"))) {
            const int clamped = std::clamp(intensity, 0, 150);
            const DWORD alpha = static_cast<DWORD>(std::clamp(205 - clamped * 200 / 150, 4, 205));
            ACCENT_POLICY policy{};
            policy.AccentState = (enable && clamped > 0) ? 4 /*ACCENT_ENABLE_ACRYLICBLURBEHIND*/ : 0;
            policy.AccentFlags = 2;
            policy.GradientColor = (alpha << 24) | 0x100E0C;  // ABGR нейтральный графит
            WINDOWCOMPOSITIONATTRIBDATA data{19 /*WCA_ACCENT_POLICY*/, &policy, sizeof(policy)};
            fn(hwnd, &data);
        }
    }
}

const char* kAppStyleSheet = kThemeStyleSheet;

// Иконки кнопок окна (Свернуть / Развернуть / Закрыть)
QIcon makeWinCtrlIcon(int kind, const QColor& col = QColor(195, 210, 230)) {
    QPixmap pm(28, 28);
    pm.setDevicePixelRatio(2.0);
    pm.fill(Qt::transparent);

    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing, true);
    QPen pen(col, 1.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
    p.setPen(pen);
    p.setBrush(Qt::NoBrush);

    if (kind == 0) {
        p.drawLine(QPointF(2.5, 7.0), QPointF(11.5, 7.0));
    } else if (kind == 1) {
        p.drawRoundedRect(QRectF(2.5, 2.5, 9.0, 9.0), 1.5, 1.5);
    } else if (kind == 2) {
        p.drawRoundedRect(QRectF(2.0, 4.0, 7.5, 7.5), 1.2, 1.2);
        QPainterPath backRect;
        backRect.moveTo(4.5, 4.0);
        backRect.lineTo(4.5, 2.2);
        backRect.lineTo(11.8, 2.2);
        backRect.lineTo(11.8, 9.5);
        backRect.lineTo(9.5, 9.5);
        p.drawPath(backRect);
    } else {
        p.drawLine(QPointF(3.0, 3.0), QPointF(11.0, 11.0));
        p.drawLine(QPointF(11.0, 3.0), QPointF(3.0, 11.0));
    }
    return QIcon(pm);
}

}  // namespace

void MainWindow::applyBackdropBlur() {
    const int intensity = std::clamp(settings_.blurIntensity, 0, 150);
    const bool en = settings_.micaBlur && (intensity > 0);
    const int rootAlpha = en ? std::clamp(232 - intensity * 214 / 150, 14, 232) : 255;
    const int sideAlpha = en ? std::clamp(238 - intensity * 212 / 150, 20, 238) : 255;
    const int cardAlpha = en ? std::clamp(234 - intensity * 190 / 150, 42, 234) : 255;
    const int subAlpha  = en ? std::clamp(238 - intensity * 185 / 150, 50, 238) : 255;

    const QString dynBg = QString(R"(
QWidget#CentralRoot {
    background-color: rgba(11, 13, 16, %1);
    border: 1px solid rgba(255, 255, 255, 24);
    border-radius: 12px;
    color: #ECEEF2;
    font-family: "Segoe UI Variable Text", "Segoe UI", sans-serif;
    font-size: 13px;
}
QFrame#Sidebar {
    background-color: rgba(8, 9, 12, %2);
    border: none;
    border-right: 1px solid rgba(255, 255, 255, 16);
    border-top-left-radius: 11px;
    border-bottom-left-radius: 11px;
}
QFrame#TopBar {
    background-color: rgba(11, 13, 16, %2);
    border: none;
    border-bottom: 1px solid rgba(255, 255, 255, 14);
    border-top-right-radius: 11px;
}
QFrame#Card {
    background-color: rgba(19, 21, 26, %3);
    border: 1px solid rgba(255, 255, 255, 18);
    border-radius: 12px;
}
QFrame#SubCard {
    background-color: rgba(13, 15, 19, %4);
    border: 1px solid rgba(255, 255, 255, 15);
    border-radius: 8px;
}
)").arg(rootAlpha).arg(sideAlpha).arg(cardAlpha).arg(subAlpha);

    setStyleSheet(dynBg + kAppStyleSheet);
    setWindowAcrylic(reinterpret_cast<HWND>(winId()), en, intensity);
}

MainWindow::MainWindow(QWidget* parent) : QMainWindow(parent) {
    setWindowTitle("Reliver");
    setWindowIcon(makeReliverAppIcon());
    setWindowFlags(Qt::Window | Qt::FramelessWindowHint);
    setAttribute(Qt::WA_TranslucentBackground, true);
    setMinimumSize(980, 640);
    resize(1180, 750);

    overlay_ = new OverlayNotification();
    gameOverlay_ = new GameOverlay();

    connect(gameOverlay_, &GameOverlay::replayToggled, this, &MainWindow::toggleReplayBuffer);
    connect(gameOverlay_, &GameOverlay::saveReplayRequested, this, &MainWindow::triggerSaveReplay);
    connect(gameOverlay_, &GameOverlay::recordToggled, this, &MainWindow::toggleRecording);
    connect(gameOverlay_, &GameOverlay::screenshotRequested, this, &MainWindow::triggerScreenshot);
    connect(gameOverlay_, &GameOverlay::refreshWindowsRequested, this, [this] {
        populateDevices();
        syncUiFromSettings();
        syncGameOverlay();
    });
    connect(gameOverlay_, &GameOverlay::videoSourceSelected, this, [this](const QString& key) {
        const int oldMon = settings_.monitorIndex;
        if (key.startsWith("win:")) {
            settings_.captureTarget = key.mid(4).toStdString();
        } else if (key.startsWith("mon:")) {
            settings_.captureTarget.clear();
            settings_.monitorIndex = key.mid(4).toInt();
        }
        syncUiFromSettings();
        saveSettingsFile();
        if (oldMon != settings_.monitorIndex && engine_.isReplayActive()) {
            applyAllSettings();
        } else {
            engine_.updateLiveSettings(settings_);
        }
    });
    connect(gameOverlay_, &GameOverlay::privacyTelegramToggled, this, [this](bool on) {
        settings_.hideTelegramNotifications = on;
        syncUiFromSettings();
        engine_.updateLiveSettings(settings_);
        saveSettingsFile();
    });
    connect(gameOverlay_, &GameOverlay::audioMuteToggled, this, [this](int channel, bool muted) {
        AudioChannelConfig* ch = (channel == 0)   ? &settings_.sysAudio
                                 : (channel == 1) ? &settings_.micAudio
                                                  : &settings_.chatAudio;
        ch->muted = muted;
        syncUiFromSettings();
        engine_.updateLiveSettings(settings_);
        saveSettingsFile();
    });
    connect(gameOverlay_, &GameOverlay::audioVolumeChanged, this, [this](int channel, int percent) {
        AudioChannelConfig* ch = (channel == 0)   ? &settings_.sysAudio
                                 : (channel == 1) ? &settings_.micAudio
                                                  : &settings_.chatAudio;
        ch->volume = std::clamp(percent, 0, 150) / 100.0f;
        if (channel >= 0 && channel < 3) {
            if (mixer_[channel].volumeSlider) {
                mixer_[channel].volumeSlider->blockSignals(true);
                mixer_[channel].volumeSlider->setValue(percent);
                mixer_[channel].volumeSlider->blockSignals(false);
            }
            if (mixer_[channel].volLabel) {
                mixer_[channel].volLabel->setText(QString("%1%").arg(percent));
            }
        }
        engine_.updateLiveSettings(settings_);
        saveSettingsFile();
    });
    connect(gameOverlay_, &GameOverlay::openMainWindowRequested, this, [this] {
        show();
        showNormal();
        raise();
        activateWindow();
    });
    connect(gameOverlay_, &GameOverlay::openOutputFolderRequested, this, [this] {
        QDesktopServices::openUrl(QUrl::fromLocalFile(QString::fromStdString(settings_.outputDir)));
    });
    connect(gameOverlay_, &GameOverlay::openFileRequested, this, [](const QString& filePath) {
        QDesktopServices::openUrl(QUrl::fromLocalFile(filePath));
    });
    connect(gameOverlay_, &GameOverlay::replayDurationChanged, this, [this](int seconds) {
        settings_.replaySeconds = std::clamp(seconds, 15, 900);
        syncUiFromSettings();
        engine_.updateLiveSettings(settings_);
        saveSettingsFile();
        if (gameOverlay_ && gameOverlay_->isVisible()) {
            gameOverlay_->showInlineFeedback(
                QString("✓ Длина мгновенного повтора: %1 сек").arg(settings_.replaySeconds));
        }
    });
    connect(gameOverlay_, &GameOverlay::videoEncoderQuickApply, this,
            [this](int fps, const QString& codec, int bitrateMbps) {
                const bool changed = (settings_.fps != fps) ||
                                     (settings_.codec != codec.toStdString()) ||
                                     (settings_.bitrateMbps != bitrateMbps);
                settings_.fps = std::clamp(fps, 30, 120);
                settings_.codec = codec.toStdString();
                settings_.bitrateMbps = std::clamp(bitrateMbps, 10, 120);
                syncUiFromSettings();
                saveSettingsFile();
                if (changed && engine_.isReplayActive()) {
                    std::string err;
                    if (!engine_.startReplay(settings_, &err)) {
                        if (gameOverlay_ && gameOverlay_->isVisible()) {
                            gameOverlay_->showInlineFeedback("✕ " + QString::fromStdString(err), true);
                        }
                        return;
                    }
                } else {
                    engine_.updateLiveSettings(settings_);
                }
                if (gameOverlay_ && gameOverlay_->isVisible()) {
                    syncGameOverlay();
                    gameOverlay_->showInlineFeedback(
                        QString("✓ Применено: %1 FPS • %2 • %3 Mbps")
                            .arg(settings_.fps)
                            .arg(codec.toUpper())
                            .arg(settings_.bitrateMbps));
                }
            });
    connect(gameOverlay_, &GameOverlay::sortByGameFolderToggled, this, [this](bool on) {
        settings_.sortByGameFolder = on;
        syncUiFromSettings();
        engine_.updateLiveSettings(settings_);
        saveSettingsFile();
        if (gameOverlay_ && gameOverlay_->isVisible()) {
            syncGameOverlay();
            gameOverlay_->showInlineFeedback(
                on ? "✓ Сортировка по папкам игр и «unknown» включена"
                   : "○ Сортировка по папкам игр выключена");
        }
    });
    connect(gameOverlay_, &GameOverlay::micClipGuardChanged, this, [this](bool on, float ceilingDb) {
        settings_.micAudio.clipGuardEnabled = on;
        settings_.micAudio.clipGuardCeilingDb = std::clamp(ceilingDb, -12.0f, -0.1f);
        syncUiFromSettings();
        engine_.updateLiveSettings(settings_);
        saveSettingsFile();
        if (gameOverlay_ && gameOverlay_->isVisible()) syncGameOverlay();
    });
    connect(gameOverlay_, &GameOverlay::micNoiseGateChanged, this, [this](bool on, float openDb) {
        settings_.micAudio.noiseGateEnabled = on;
        settings_.micAudio.noiseGateOpenDb = std::clamp(openDb, -70.0f, 0.0f);
        if (settings_.micAudio.noiseGateCloseDb > settings_.micAudio.noiseGateOpenDb) {
            settings_.micAudio.noiseGateCloseDb =
                std::clamp(settings_.micAudio.noiseGateOpenDb - 4.0f, -70.0f, 0.0f);
        }
        syncUiFromSettings();
        engine_.updateLiveSettings(settings_);
        saveSettingsFile();
        if (gameOverlay_ && gameOverlay_->isVisible()) syncGameOverlay();
    });
    connect(gameOverlay_, &GameOverlay::micMonoToggled, this, [this](bool on) {
        settings_.micAudio.mono = on;
        syncUiFromSettings();
        engine_.updateLiveSettings(settings_);
        saveSettingsFile();
    });
    connect(gameOverlay_, &GameOverlay::multiTrackAudioToggled, this, [this](bool on) {
        settings_.multiTrackAudio = on;
        syncUiFromSettings();
        engine_.updateLiveSettings(settings_);
        saveSettingsFile();
    });
    connect(gameOverlay_, &GameOverlay::soundNotificationsToggled, this, [this](bool on) {
        settings_.soundNotifications = on;
        syncUiFromSettings();
        saveSettingsFile();
    });
    connect(gameOverlay_, &GameOverlay::overlayNotificationsToggled, this, [this](bool on) {
        settings_.overlayNotifications = on;
        syncUiFromSettings();
        saveSettingsFile();
    });
    connect(gameOverlay_, &GameOverlay::widgetVisibilityChanged, this, [this](const QString& key, bool visible) {
        if (key == "fps") settings_.ovWidgetFps = visible;
        else if (key == "hud") settings_.ovWidgetHud = visible;
        else if (key == "replay") settings_.ovWidgetReplay = visible;
        else if (key == "actions") settings_.ovWidgetActions = visible;
        else if (key == "source") settings_.ovWidgetSource = visible;
        else if (key == "mixer") settings_.ovWidgetMixer = visible;
        else if (key == "audioFx") settings_.ovWidgetAudioFx = visible;
        else if (key == "stats") settings_.ovWidgetStats = visible;
        else if (key == "recent") settings_.ovWidgetRecent = visible;
        saveSettingsFile();
        if (gameOverlay_) syncGameOverlay();
    });
    connect(gameOverlay_, &GameOverlay::fpsPinnedToggled, this, [this](bool pinned) {
        settings_.ovFpsPinned = pinned;
        saveSettingsFile();
    });
    connect(gameOverlay_, &GameOverlay::fpsPositionChanged, this, [this](int x, int y) {
        settings_.ovFpsPosX = x;
        settings_.ovFpsPosY = y;
        saveSettingsFile();
    });
    connect(gameOverlay_, &GameOverlay::fpsPositionResetRequested, this, [this] {
        settings_.ovFpsPosX = -1;
        settings_.ovFpsPosY = -1;
        saveSettingsFile();
    });

    const QString userProfile = qEnvironmentVariable("USERPROFILE");
    settings_.outputDir =
        QDir::toNativeSeparators(QDir(userProfile.isEmpty() ? "." : userProfile).filePath("Videos/reliver"))
            .toStdString();
    loadSettingsFile();

    // При самом первом запуске (когда конфиг ещё не создавался) показываем окно быстрой настройки
    if (!settings_.onboardingCompleted && qEnvironmentVariable("RELIVER_UI_SNAPSHOT").isEmpty()) {
        OnboardingWizard wiz(settings_, nullptr);
        wiz.exec();
        i18n::setLanguage(settings_.language);
        saveSettingsFile();
        // Применяем автозапуск Windows, если пользователь включил его в мастере
        if (settings_.autostartWithWindows) {
            HKEY hRun = nullptr;
            if (RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run", 0, nullptr, 0,
                                KEY_SET_VALUE, nullptr, &hRun, nullptr) == ERROR_SUCCESS) {
                const QString exePath = QDir::toNativeSeparators(QCoreApplication::applicationFilePath());
                const QString cmd = settings_.startMinimized ? QString("\"%1\" --minimized").arg(exePath)
                                                             : QString("\"%1\"").arg(exePath);
                const std::wstring wcmd = cmd.toStdWString();
                RegSetValueExW(hRun, L"Reliver", 0, REG_SZ, reinterpret_cast<const BYTE*>(wcmd.c_str()),
                               static_cast<DWORD>((wcmd.size() + 1) * sizeof(wchar_t)));
                RegCloseKey(hRun);
            }
        }
    }

    // Восстанавливаем сохранённый размер главного окна (в пределах текущего экрана)
    if (QScreen* scr = QGuiApplication::primaryScreen()) {
        const QRect avail = scr->availableGeometry();
        const int w = std::clamp(settings_.windowWidth, minimumWidth(), std::max(minimumWidth(), avail.width() - 24));
        const int h = std::clamp(settings_.windowHeight, minimumHeight(), std::max(minimumHeight(), avail.height() - 24));
        resize(w, h);
    }

    auto* root = new QWidget(this);
    root->setObjectName("CentralRoot");
    setCentralWidget(root);

    auto* rootLayout = new QHBoxLayout(root);
    rootLayout->setContentsMargins(0, 0, 0, 0);
    rootLayout->setSpacing(0);

    rootLayout->addWidget(buildSidebar());

    auto* rightCol = new QWidget(root);
    auto* rightLayout = new QVBoxLayout(rightCol);
    rightLayout->setContentsMargins(0, 0, 0, 0);
    rightLayout->setSpacing(0);

    rightLayout->addWidget(buildTopBar());

    statusBanner_ = new QLabel(rightCol);
    statusBanner_->setVisible(false);
    statusBanner_->setStyleSheet(
        "background-color: #161920; color: #E5E7EB; padding: 6px 20px; "
        "border-bottom: 1px solid rgba(255,255,255,20); font-size: 12px; font-weight: 500;");
    rightLayout->addWidget(statusBanner_);

    toastHideTimer_ = new QTimer(this);
    toastHideTimer_->setSingleShot(true);
    connect(toastHideTimer_, &QTimer::timeout, this, [this] {
        if (statusBanner_) statusBanner_->setVisible(false);
    });

    pages_ = new QStackedWidget(rightCol);
    pages_->addWidget(wrapPageResponsive(buildPageHome(), pages_));
    pages_->addWidget(wrapPageResponsive(buildPageCapture(), pages_));
    pages_->addWidget(wrapPageResponsive(buildPageQuality(), pages_));
    pages_->addWidget(wrapPageResponsive(buildPageSettings(), pages_));
    rightLayout->addWidget(pages_, 1);

    rootLayout->addWidget(rightCol, 1);

    resizeGrip_ = new CornerResizeGrip(root);
    resizeGrip_->move(width() - resizeGrip_->width() - 4, height() - resizeGrip_->height() - 4);
    resizeGrip_->raise();

    // Системный трей
    trayIcon_ = new QSystemTrayIcon(makeReliverAppIcon(), this);
    trayIcon_->setToolTip("Reliver — Мгновенный повтор");
    auto* trayMenu = new QMenu(this);
    trayMenu->addAction("Открыть Reliver", this, [this] {
        show();
        showNormal();
        raise();
        activateWindow();
    });
    trayMenu->addAction("Открыть оверлей (Alt+Z)", this, &MainWindow::toggleGameOverlay);
    trayMenu->addAction("Сохранить повтор", this, &MainWindow::triggerSaveReplay);
    trayMenu->addSeparator();
    trayMenu->addAction("Выход", this, [this] {
        quitting_ = true;
        qApp->quit();
    });
    trayIcon_->setContextMenu(trayMenu);
    connect(trayIcon_, &QSystemTrayIcon::activated, this, [this](QSystemTrayIcon::ActivationReason r) {
        if (r == QSystemTrayIcon::Trigger || r == QSystemTrayIcon::DoubleClick) {
            show();
            showNormal();
            raise();
            activateWindow();
        }
    });
    if (QSystemTrayIcon::isSystemTrayAvailable()) {
        trayIcon_->show();
    }

    populateDevices();
    syncUiFromSettings();
    engine_.updateLiveSettings(settings_);
    refreshGallery();
    syncGameOverlay();  // если счётчик FPS был закреплён на экране — сразу восстановим его на сохранённой позиции

    // Применяем выбранную локализацию ко всему дереву виджетов, меню трея и оверлею
    i18n::translateWidgetTree(this);
    if (gameOverlay_) i18n::translateWidgetTree(gameOverlay_);
    if (trayIcon_) {
        trayIcon_->setToolTip(i18n::tr("Reliver — Мгновенный повтор"));
        if (QMenu* tm = trayIcon_->contextMenu()) {
            i18n::translateWidgetTree(tm);
        }
    }

    qApp->installEventFilter(this);
    qApp->installNativeEventFilter(this);
    registerGlobalHotkeys();

    applyBackdropBlur();

    telemetryTimer_ = new QTimer(this);
    connect(telemetryTimer_, &QTimer::timeout, this, &MainWindow::onTelemetryTick);
    telemetryTimer_->start(100);

    previewTimer_ = new QTimer(this);
    connect(previewTimer_, &QTimer::timeout, this, &MainWindow::onPreviewTick);
    previewTimer_->start(120);

    backgroundWatchdogTimer_ = new QTimer(this);
    connect(backgroundWatchdogTimer_, &QTimer::timeout, this, &MainWindow::onBackgroundWatchdog);
    backgroundWatchdogTimer_->start(1000);

    switchPage(0);

    // Автоматический старт буфера мгновенного повтора при запуске
    // (если при автозапуске Windows видеодрайвер/экран ещё инициализируется, фоновый сторож автоматически повторит старт)
    wantReplayActive_ = true;
    QTimer::singleShot(300, this, [this] {
        if (!wantReplayActive_) return;
        std::string err;
        if (engine_.startReplay(settings_, &err)) {
            if (replayToggle_) {
                replayToggle_->blockSignals(true);
                replayToggle_->setChecked(true);
                replayToggle_->blockSignals(false);
            }
            if (!firstRunAutoSummary_.empty()) {
                showStatusToast(QString::fromStdString(firstRunAutoSummary_));
                firstRunAutoSummary_.clear();
            }
        }
    });
}

void MainWindow::saveUiSnapshots(const QString& dir) {
    QDir().mkpath(dir);
    const bool oldBlur = settings_.micaBlur;
    settings_.micaBlur = false;  // непрозрачный фон, чтобы снимки не зависели от обоев рабочего стола
    applyBackdropBlur();
    show();

    auto wait = [](int ms) {
        QEventLoop loop;
        QTimer::singleShot(ms, &loop, &QEventLoop::quit);
        loop.exec();
    };
    wait(1200);
    for (int i = 0; i < pages_->count(); ++i) {
        switchPage(i);
        wait(500);
        grab().save(QDir(dir).filePath(QString("page_%1.png").arg(i)));
    }
    // Проверяем выпадающий список устройств микрофона: компактный (основные) и раскрытый («Показать больше»)
    switchPage(1);
    if (mixer_[1].deviceCombo) {
        mixerExpanded_[1] = false;
        rebuildMixerCombo(1);
        if (auto* v = mixer_[1].deviceCombo->view()) {
            mixer_[1].deviceCombo->showPopup();
            wait(120);
            if (QWidget* pop = v->window()) pop->grab().save(QDir(dir).filePath("mic_dropdown_collapsed.png"));
            mixer_[1].deviceCombo->hidePopup();
        }
        mixerExpanded_[1] = true;
        rebuildMixerCombo(1);
        if (auto* v = mixer_[1].deviceCombo->view()) {
            mixer_[1].deviceCombo->showPopup();
            wait(120);
            if (QWidget* pop = v->window()) pop->grab().save(QDir(dir).filePath("mic_dropdown_expanded.png"));
            mixer_[1].deviceCombo->hidePopup();
        }
        mixerExpanded_[1] = false;
        rebuildMixerCombo(1);
    }
    // Проверяем корректное масштабирование главного окна при растягивании (1460x860) и сжатии (980x640)
    const QSize origSz = size();
    switchPage(1);
    resize(1460, 860);
    wait(250);
    grab().save(QDir(dir).filePath("page_1_stretched.png"));
    resize(980, 640);
    wait(250);
    grab().save(QDir(dir).filePath("page_1_compact.png"));
    resize(origSz);
    switchPage(0);

    if (gameOverlay_) {
        syncGameOverlay();
        gameOverlay_->openOverlay(true);
        gameOverlay_->switchTab(0);
        wait(400);
        auto saveOverlayWithFps = [&](const QString& fileName) {
            QPixmap pm = gameOverlay_->grab();
            if (auto* hud = gameOverlay_->fpsHudWindow(); hud && hud->isVisible()) {
                QPainter p(&pm);
                const QPoint rel = hud->pos() - gameOverlay_->pos();
                p.drawPixmap(rel, hud->grab());
            }
            pm.save(QDir(dir).filePath(fileName));
        };
        saveOverlayWithFps("overlay.png");
        gameOverlay_->switchTab(1);
        wait(250);
        saveOverlayWithFps("overlay_settings.png");
        gameOverlay_->switchTab(2);
        wait(250);
        saveOverlayWithFps("overlay_widgets.png");
        gameOverlay_->switchTab(0);

        // Также проверяем закреплённый счётчик FPS после закрытия оверлея
        const bool oldPinned = settings_.ovFpsPinned;
        settings_.ovFpsPinned = true;
        syncGameOverlay();
        gameOverlay_->closeOverlay(true);
        wait(250);
        if (auto* hud = gameOverlay_->fpsHudWindow(); hud && hud->isVisible()) {
            hud->grab().save(QDir(dir).filePath("fps_hud_pinned.png"));
        }
        settings_.ovFpsPinned = oldPinned;
        syncGameOverlay();
    }
    settings_.micaBlur = oldBlur;
    applyBackdropBlur();
}

MainWindow::~MainWindow() {
    unregisterGlobalHotkeys();
    qApp->removeEventFilter(this);
    qApp->removeNativeEventFilter(this);
    saveSettingsFile();
    delete gameOverlay_;
    delete overlay_;
}

Qt::Edges MainWindow::hitTestResizeEdges(const QPoint& lp) const {
    if (isCustomMaximized_) return {};
    constexpr int kBorder = 8;
    Qt::Edges edges;
    if (lp.x() >= 0 && lp.x() <= kBorder) edges |= Qt::LeftEdge;
    else if (lp.x() >= width() - kBorder && lp.x() <= width()) edges |= Qt::RightEdge;
    if (lp.y() >= 0 && lp.y() <= kBorder) edges |= Qt::TopEdge;
    else if (lp.y() >= height() - kBorder && lp.y() <= height()) edges |= Qt::BottomEdge;
    return edges;
}

bool MainWindow::eventFilter(QObject* watched, QEvent* event) {
    if (watched && watched->isWidgetType()) {
        auto* w = static_cast<QWidget*>(watched);
        if (w->window() == this && !isCustomMaximized_) {
            const QEvent::Type t = event->type();
            if (t == QEvent::MouseMove || t == QEvent::HoverMove) {
                if (QApplication::mouseButtons() == Qt::NoButton) {
                    const Qt::Edges edges = hitTestResizeEdges(mapFromGlobal(QCursor::pos()));
                    if (edges != Qt::Edges()) {
                        Qt::CursorShape shape = Qt::ArrowCursor;
                        if ((edges == (Qt::TopEdge | Qt::LeftEdge)) || (edges == (Qt::BottomEdge | Qt::RightEdge))) {
                            shape = Qt::SizeFDiagCursor;
                        } else if ((edges == (Qt::TopEdge | Qt::RightEdge)) ||
                                   (edges == (Qt::BottomEdge | Qt::LeftEdge))) {
                            shape = Qt::SizeBDiagCursor;
                        } else if (edges & (Qt::LeftEdge | Qt::RightEdge)) {
                            shape = Qt::SizeHorCursor;
                        } else if (edges & (Qt::TopEdge | Qt::BottomEdge)) {
                            shape = Qt::SizeVerCursor;
                        }
                        if (cursor().shape() != shape || !resizeCursorActive_) {
                            setCursor(shape);
                            resizeCursorActive_ = true;
                        }
                    } else if (resizeCursorActive_) {
                        unsetCursor();
                        resizeCursorActive_ = false;
                    }
                }
            } else if (t == QEvent::MouseButtonPress) {
                auto* me = static_cast<QMouseEvent*>(event);
                if (me->button() == Qt::LeftButton) {
                    const Qt::Edges edges = hitTestResizeEdges(mapFromGlobal(me->globalPosition().toPoint()));
                    if (edges != Qt::Edges()) {
                        if (QWindow* wh = windowHandle()) {
                            wh->startSystemResize(edges);
                            return true;
                        }
                    }
                }
            } else if (t == QEvent::Leave && watched == this && resizeCursorActive_) {
                unsetCursor();
                resizeCursorActive_ = false;
            }
        }
    }
    return QMainWindow::eventFilter(watched, event);
}

void MainWindow::resizeEvent(QResizeEvent* event) {
    QMainWindow::resizeEvent(event);
    if (resizeGrip_) {
        resizeGrip_->setVisible(!isCustomMaximized_);
        resizeGrip_->move(width() - resizeGrip_->width() - 4, height() - resizeGrip_->height() - 4);
        resizeGrip_->raise();
    }
    if (!isCustomMaximized_ && width() >= minimumWidth() && height() >= minimumHeight()) {
        settings_.windowWidth = width();
        settings_.windowHeight = height();
    }
}

void MainWindow::mousePressEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton && !isCustomMaximized_) {
        const QPoint lp = event->position().toPoint();
        const Qt::Edges edges = hitTestResizeEdges(lp);
        if (edges != Qt::Edges()) {
            if (QWindow* wh = windowHandle()) {
                wh->startSystemResize(edges);
                event->accept();
                return;
            }
        }
        if (lp.y() < 64) {
            if (QWindow* wh = windowHandle()) wh->startSystemMove();
        }
    }
    QMainWindow::mousePressEvent(event);
}

void MainWindow::mouseDoubleClickEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton && event->position().y() < 64) {
        toggleMaximizeWindow();
    }
    QMainWindow::mouseDoubleClickEvent(event);
}

void MainWindow::toggleMaximizeWindow() {
    if (!isCustomMaximized_) {
        normalGeom_ = geometry();
        QScreen* scr = screen() ? screen() : QGuiApplication::primaryScreen();
        if (scr) {
            setGeometry(scr->availableGeometry());
        }
        isCustomMaximized_ = true;
    } else {
        if (normalGeom_.isValid() && normalGeom_.width() >= minimumWidth()) {
            setGeometry(normalGeom_);
        } else {
            resize(1180, 750);
        }
        isCustomMaximized_ = false;
    }
    if (resizeGrip_) {
        resizeGrip_->setVisible(!isCustomMaximized_);
    }
    if (isCustomMaximized_ && resizeCursorActive_) {
        unsetCursor();
        resizeCursorActive_ = false;
    }
    if (maxWinBtn_) {
        maxWinBtn_->setIcon(makeWinCtrlIcon(isCustomMaximized_ ? 2 : 1));
        maxWinBtn_->setToolTip(isCustomMaximized_ ? "Восстановить размер окна" : "Развернуть на весь экран");
    }
}

QWidget* MainWindow::buildSidebar() {
    auto* side = new QFrame(this);
    side->setObjectName("Sidebar");
    side->setFixedWidth(204);

    auto* lay = new QVBoxLayout(side);
    lay->setContentsMargins(12, 16, 12, 14);
    lay->setSpacing(4);

    // Строгий минималистичный логотип
    auto* brandRow = new QHBoxLayout();
    brandRow->setContentsMargins(4, 0, 4, 0);
    brandRow->setSpacing(9);
    auto* iconLbl = new QLabel(side);
    iconLbl->setPixmap(makeReliverLogoPixmap(22));
    brandRow->addWidget(iconLbl);

    auto* logo = new QLabel("Reliver", side);
    logo->setStyleSheet("font-size: 16px; font-weight: 600; color: #F3F4F6; letter-spacing: 0.1px;");
    brandRow->addWidget(logo);
    brandRow->addStretch();
    lay->addLayout(brandRow);
    lay->addSpacing(18);

    const char* titles[4] = {
        "  Обзор",
        "  Захват и звук",
        "  Кодирование",
        "  Настройки",
    };

    for (int i = 0; i < 4; ++i) {
        auto* btn = new QPushButton(titles[i], side);
        btn->setObjectName("NavBtn");
        btn->setIcon(makeSidebarNavIcon(i, QColor(138, 146, 160)));
        btn->setIconSize(QSize(17, 17));
        btn->setCursor(Qt::PointingHandCursor);
        connect(btn, &QPushButton::clicked, this, [this, i] { switchPage(i); });
        navButtons_.push_back(btn);
        lay->addWidget(btn);
    }

    lay->addStretch();

    auto* div = new QFrame(side);
    div->setObjectName("Divider");
    lay->addWidget(div);
    lay->addSpacing(6);

    // Спокойная нижняя строка быстрого вызова игрового оверлея вместо громоздкой памятки
    auto* ovRow = new QHBoxLayout();
    ovRow->setContentsMargins(2, 0, 2, 0);
    ovRow->setSpacing(6);
    auto* ovBtn = new QPushButton("  Оверлей", side);
    ovBtn->setObjectName("GhostLinkBtn");
    ovBtn->setIcon(makeUiIcon(UiIcon::Hud, 14, QColor(138, 146, 160)));
    ovBtn->setIconSize(QSize(14, 14));
    ovBtn->setCursor(Qt::PointingHandCursor);
    connect(ovBtn, &QPushButton::clicked, this, &MainWindow::toggleGameOverlay);
    ovRow->addWidget(ovBtn);
    ovRow->addStretch();

    sidebarHintLabel_ = new QLabel("Alt+Z", side);
    sidebarHintLabel_->setObjectName("Badge");
    ovRow->addWidget(sidebarHintLabel_);
    lay->addLayout(ovRow);

    return side;
}

QWidget* MainWindow::buildTopBar() {
    auto* bar = new QFrame(this);
    bar->setObjectName("TopBar");
    bar->setFixedHeight(48);

    auto* lay = new QHBoxLayout(bar);
    lay->setContentsMargins(22, 0, 12, 0);
    lay->setSpacing(10);

    pageTitleLabel_ = new QLabel("Обзор", bar);
    pageTitleLabel_->setObjectName("PageHeader");
    pageSubLabel_ = nullptr;
    lay->addWidget(pageTitleLabel_);

    lay->addStretch();

    // Лаконичный индикатор состояния без кричащих рамок
    statusPill_ = new QLabel("● Буфер активен", bar);
    statusPill_->setStyleSheet(
        "background-color: #14161C; border: 1px solid rgba(255,255,255,18); border-radius: 6px; "
        "color: #B6BDC9; font-weight: 500; font-size: 12px; padding: 4px 10px;");
    lay->addWidget(statusPill_);

    lay->addSpacing(6);

    auto makeWinBtn = [&](int iconKind, bool isClose, const QString& tip) {
        auto* b = new QPushButton(bar);
        b->setIcon(makeWinCtrlIcon(iconKind, QColor(165, 173, 186)));
        b->setIconSize(QSize(13, 13));
        b->setToolTip(tip);
        b->setFixedSize(34, 28);
        b->setCursor(Qt::PointingHandCursor);
        b->setStyleSheet(isClose
                             ? "QPushButton { background: transparent; border: none; border-radius: 6px; }"
                               "QPushButton:hover { background-color: #DC2626; }"
                             : "QPushButton { background: transparent; border: none; border-radius: 6px; }"
                               "QPushButton:hover { background-color: rgba(255,255,255,20); }");
        return b;
    };

    auto* minBtn = makeWinBtn(0, false, "Свернуть");
    connect(minBtn, &QPushButton::clicked, this, &QWidget::showMinimized);
    lay->addWidget(minBtn);

    maxWinBtn_ = makeWinBtn(1, false, "Развернуть на весь экран");
    connect(maxWinBtn_, &QPushButton::clicked, this, &MainWindow::toggleMaximizeWindow);
    lay->addWidget(maxWinBtn_);

    auto* closeBtn = makeWinBtn(3, true, "Закрыть");
    connect(closeBtn, &QPushButton::clicked, this, &QWidget::close);
    lay->addWidget(closeBtn);

    return bar;
}

QWidget* MainWindow::buildPageHome() {
    auto* page = new QWidget(this);
    auto* mainLay = new QVBoxLayout(page);
    mainLay->setContentsMargins(22, 18, 22, 18);
    mainLay->setSpacing(14);

    // --- Верхняя студийная зона: Предпросмотр (слева) + Чистая панель управления (справа) ---
    auto* stageRow = new QHBoxLayout();
    stageRow->setSpacing(14);

    // 1. Сцена предпросмотра с тихой строкой телеметрии внизу
    auto* prevCard = makeCard(page);
    auto* prevLay = new QVBoxLayout(prevCard);
    prevLay->setContentsMargins(16, 14, 16, 12);
    prevLay->setSpacing(10);

    auto* prevHeader = new QHBoxLayout();
    prevHeader->addWidget(makeSectionTitle("Предпросмотр", prevCard));
    prevHeader->addStretch();
    auto* openCapBtn = new QPushButton("  Источник захвата", prevCard);
    openCapBtn->setObjectName("GhostLinkBtn");
    openCapBtn->setIcon(makeUiIcon(UiIcon::Monitor, 14, QColor(142, 150, 164)));
    openCapBtn->setIconSize(QSize(14, 14));
    openCapBtn->setCursor(Qt::PointingHandCursor);
    connect(openCapBtn, &QPushButton::clicked, this, [this] { switchPage(1); });
    prevHeader->addWidget(openCapBtn);
    prevLay->addLayout(prevHeader);

    previewCanvas_ = new QLabel("Ожидание видеопотока...", prevCard);
    previewCanvas_->setAlignment(Qt::AlignCenter);
    previewCanvas_->setMinimumSize(320, 180);
    previewCanvas_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Expanding);
    previewCanvas_->setStyleSheet(
        "background-color: #07080B; border: 1px solid rgba(255,255,255,16); border-radius: 9px; "
        "color: #5E6675; font-size: 12px;");
    prevLay->addWidget(previewCanvas_, 1);

    // Компактная строка телеметрии вместо отдельной громоздкой карточки из 4 блоков
    auto* telemRow = new QHBoxLayout();
    telemRow->setSpacing(8);

    auto makeQuietStat = [&](const QString& defVal) {
        auto* l = new QLabel(defVal, prevCard);
        l->setStyleSheet("color: #7E8694; font-size: 11px;");
        return l;
    };
    auto makeDotSep = [&] {
        auto* d = new QLabel("·", prevCard);
        d->setStyleSheet("color: #454C59; font-size: 12px;");
        return d;
    };

    statCaptureInfoLabel_ = makeQuietStat("—");
    statLatencyLabel_ = makeQuietStat("—");
    statDroppedLabel_ = makeQuietStat("Пропуски 0%");
    statBitrateSizeLabel_ = makeQuietStat("ОЗУ 0 МБ");
    statStabilityLabel_ = nullptr;

    telemRow->addWidget(statCaptureInfoLabel_);
    telemRow->addWidget(makeDotSep());
    telemRow->addWidget(statLatencyLabel_);
    telemRow->addWidget(makeDotSep());
    telemRow->addWidget(statDroppedLabel_);
    telemRow->addStretch();
    telemRow->addWidget(statBitrateSizeLabel_);
    prevLay->addLayout(telemRow);

    stageRow->addWidget(prevCard, 63);

    // 2. Правая колонка управления: Мгновенный повтор + Запись и кадр
    auto* ctrlCard = makeCard(page);
    ctrlCard->setMinimumWidth(286);
    ctrlCard->setMaximumWidth(370);
    auto* ctrlLay = new QVBoxLayout(ctrlCard);
    ctrlLay->setContentsMargins(18, 16, 18, 16);
    ctrlLay->setSpacing(12);

    // Подблок А: Мгновенный повтор
    auto* repHead = new QHBoxLayout();
    repHead->addWidget(makeSectionTitle("Мгновенный повтор", ctrlCard));
    repHead->addStretch();
    replayToggle_ = new ToggleSwitch(false, ctrlCard);
    connect(replayToggle_, &ToggleSwitch::toggled, this, &MainWindow::toggleReplayBuffer);
    repHead->addWidget(replayToggle_);
    ctrlLay->addLayout(repHead);

    homeGauge_ = new CircularBufferGauge(ctrlCard);
    ctrlLay->addWidget(homeGauge_);

    auto* durMetaRow = new QHBoxLayout();
    auto* durTitle = new QLabel("Длина повтора", ctrlCard);
    durTitle->setObjectName("MutedText");
    durMetaRow->addWidget(durTitle);
    durMetaRow->addStretch();
    homeBufferDurValLabel_ = new QLabel("2м", ctrlCard);
    homeBufferDurValLabel_->setObjectName("ValueText");
    durMetaRow->addWidget(homeBufferDurValLabel_);
    ctrlLay->addLayout(durMetaRow);

    homeBufferSlider_ = new QSlider(Qt::Horizontal, ctrlCard);
    homeBufferSlider_->setRange(0, 7);
    homeBufferSlider_->setValue(3);
    connect(homeBufferSlider_, &QSlider::valueChanged, this, [this](int idx) {
        idx = std::clamp(idx, 0, 7);
        settings_.replaySeconds = kReplayStepsSec[idx];
        if (homeBufferDurValLabel_) homeBufferDurValLabel_->setText(kReplayStepLabels[idx]);
        engine_.updateLiveSettings(settings_);
        saveSettingsFile();
        updateBufferEstimate();
        onTelemetryTick();
    });
    ctrlLay->addWidget(homeBufferSlider_);

    ctrlLay->addSpacing(2);

    homeSaveReplayBtn_ = new QPushButton("  Сохранить повтор", ctrlCard);
    homeSaveReplayBtn_->setObjectName("PrimaryBtn");
    homeSaveReplayBtn_->setIcon(makeUiIcon(UiIcon::Replay, 15, QColor(11, 12, 15)));
    homeSaveReplayBtn_->setIconSize(QSize(15, 15));
    homeSaveReplayBtn_->setCursor(Qt::PointingHandCursor);
    homeSaveReplayBtn_->setMinimumHeight(38);
    connect(homeSaveReplayBtn_, &QPushButton::clicked, this, &MainWindow::triggerSaveReplay);
    ctrlLay->addWidget(homeSaveReplayBtn_);

    ctrlLay->addStretch();

    auto* ctrlDiv = new QFrame(ctrlCard);
    ctrlDiv->setObjectName("Divider");
    ctrlLay->addWidget(ctrlDiv);

    // Подблок Б: Обычная запись и скриншот
    auto* recHead = new QHBoxLayout();
    recStateLabel_ = new QLabel("Запись и скриншот", ctrlCard);
    recStateLabel_->setStyleSheet("color: #9CA3AF; font-size: 12px; font-weight: 500;");
    recHead->addWidget(recStateLabel_);
    recHead->addStretch();
    recTimerLabel_ = new QLabel("00:00:00", ctrlCard);
    recTimerLabel_->setStyleSheet("font-size: 13px; font-weight: 600; color: #7E8694;");
    recHead->addWidget(recTimerLabel_);
    ctrlLay->addLayout(recHead);

    auto* actBtnsRow = new QHBoxLayout();
    actBtnsRow->setSpacing(8);

    recordBtn_ = new QPushButton("  Запись", ctrlCard);
    recordBtn_->setObjectName("RecordBtn");
    recordBtn_->setIcon(makeUiIcon(UiIcon::Record, 14, QColor(239, 68, 68)));
    recordBtn_->setIconSize(QSize(14, 14));
    recordBtn_->setCursor(Qt::PointingHandCursor);
    recordBtn_->setMinimumHeight(36);
    connect(recordBtn_, &QPushButton::clicked, this, &MainWindow::toggleRecording);
    actBtnsRow->addWidget(recordBtn_, 1);

    screenshotBtn_ = new QPushButton("  Скриншот", ctrlCard);
    screenshotBtn_->setObjectName("ActionPill");
    screenshotBtn_->setIcon(makeUiIcon(UiIcon::Camera, 14, QColor(175, 182, 194)));
    screenshotBtn_->setIconSize(QSize(14, 14));
    screenshotBtn_->setCursor(Qt::PointingHandCursor);
    screenshotBtn_->setMinimumHeight(36);
    connect(screenshotBtn_, &QPushButton::clicked, this, &MainWindow::triggerScreenshot);
    actBtnsRow->addWidget(screenshotBtn_, 1);

    ctrlLay->addLayout(actBtnsRow);

    stageRow->addWidget(ctrlCard, 37);
    mainLay->addLayout(stageRow, 1);

    // --- Нижняя лента последних файлов ---
    auto* galCard = makeCard(page);
    galCard->setFixedHeight(98);
    auto* galOuter = new QVBoxLayout(galCard);
    galOuter->setContentsMargins(16, 10, 16, 10);
    galOuter->setSpacing(8);

    auto* galHeader = new QHBoxLayout();
    galHeader->addWidget(makeSectionTitle("Последние записи", galCard));
    galHeader->addStretch();

    auto* openFolderBtn = new QPushButton("  Открыть папку", galCard);
    openFolderBtn->setObjectName("GhostLinkBtn");
    openFolderBtn->setIcon(makeUiIcon(UiIcon::FolderOpen, 14, QColor(142, 150, 164)));
    openFolderBtn->setIconSize(QSize(14, 14));
    openFolderBtn->setCursor(Qt::PointingHandCursor);
    connect(openFolderBtn, &QPushButton::clicked, this, [this] {
        QDesktopServices::openUrl(QUrl::fromLocalFile(QString::fromStdString(settings_.outputDir)));
    });
    galHeader->addWidget(openFolderBtn);
    galOuter->addLayout(galHeader);

    auto* galHost = new QWidget(galCard);
    galleryLayout_ = new QHBoxLayout(galHost);
    galleryLayout_->setContentsMargins(0, 0, 0, 0);
    galleryLayout_->setSpacing(8);
    galOuter->addWidget(galHost, 1);

    mainLay->addWidget(galCard);

    return page;
}

QWidget* MainWindow::buildPageCapture() {
    auto* page = new QWidget(this);
    auto* mainLay = new QVBoxLayout(page);
    mainLay->setContentsMargins(22, 18, 22, 18);
    mainLay->setSpacing(14);

    // --- 1. Компактная карточка источника видео и приватности ---
    auto* vCard = makeCard(page);
    auto* vOuter = new QVBoxLayout(vCard);
    vOuter->setContentsMargins(18, 13, 18, 13);
    vOuter->setSpacing(10);

    auto* vLay = new QHBoxLayout();
    vLay->setSpacing(12);
    auto* vTitle = makeSectionTitle("Источник экрана или игры", vCard);
    vLay->addWidget(vTitle);
    vLay->addSpacing(8);

    videoSourceCombo_ = new QComboBox(vCard);
    videoSourceCombo_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    videoSourceCombo_->setMinimumContentsLength(18);
    connect(videoSourceCombo_, &QComboBox::currentIndexChanged, this, [this](int) {
        onVideoSourceChanged();
    });
    vLay->addWidget(videoSourceCombo_, 1);

    auto* refreshBtn = new QPushButton(vCard);
    refreshBtn->setObjectName("TrackBtn");
    refreshBtn->setIcon(makeUiIcon(UiIcon::Refresh, 14, QColor(165, 173, 186)));
    refreshBtn->setIconSize(QSize(14, 14));
    refreshBtn->setFixedSize(30, 30);
    refreshBtn->setCursor(Qt::PointingHandCursor);
    refreshBtn->setToolTip("Обновить список открытых окон и мониторов");
    connect(refreshBtn, &QPushButton::clicked, this, [this] {
        populateDevices();
        syncUiFromSettings();
        showStatusToast("Список окон и экранов обновлён");
    });
    vLay->addWidget(refreshBtn);
    vOuter->addLayout(vLay);

    auto* privLine = new QFrame(vCard);
    privLine->setObjectName("Divider");
    vOuter->addWidget(privLine);

    auto* privRow = new QHBoxLayout();
    privRow->setSpacing(10);
    auto* privTextCol = new QVBoxLayout();
    privTextCol->setSpacing(2);
    auto* privTitle = new QLabel("Скрывать уведомления Telegram на записи", vCard);
    privTitle->setStyleSheet("font-size: 12px; color: #DCE0E8;");
    privTextCol->addWidget(privTitle);
    auto* privHint = new QLabel("Закрашиваются только в видео, на экране остаются видимыми", vCard);
    privHint->setObjectName("MutedText");
    privHint->setStyleSheet("font-size: 11px; color: #6E7685;");
    privHint->setWordWrap(true);
    privTextCol->addWidget(privHint);
    privRow->addLayout(privTextCol, 1);

    privacyTelegramToggle_ = new ToggleSwitch(false, vCard);
    privRow->addWidget(privacyTelegramToggle_);
    vOuter->addLayout(privRow);

    connect(privacyTelegramToggle_, &ToggleSwitch::toggled, this, [this](bool on) {
        settings_.hideTelegramNotifications = on;
        engine_.updateLiveSettings(settings_);
        saveSettingsFile();
        showStatusToast(on ? "Уведомления Telegram скрыты на записи" : "Скрытие уведомлений Telegram отключено");
    });
    mainLay->addWidget(vCard);

    // --- 2. Две чистые колонки: Аудиоканалы (слева) + Обработка голоса (справа) ---
    auto* bodyCols = new QHBoxLayout();
    bodyCols->setSpacing(14);

    // Левая карточка: Аудиоканалы
    auto* aCard = makeCard(page);
    auto* aLay = new QVBoxLayout(aCard);
    aLay->setContentsMargins(18, 14, 18, 14);
    aLay->setSpacing(9);

    auto* aHead = new QHBoxLayout();
    aHead->setSpacing(8);
    aHead->addWidget(makeSectionTitle("Аудиоканалы", aCard));
    aHead->addStretch();

    auto* mtHeadLbl = new QLabel("Дорожки MP4", aCard);
    mtHeadLbl->setObjectName("MutedText");
    mtHeadLbl->setStyleSheet("font-size: 11px; color: #858D9B;");
    mtHeadLbl->setToolTip("Сохранять раздельные аудиодорожки (1–4) внутри файла MP4 для монтажа");
    aHead->addWidget(mtHeadLbl);

    audioMultiTrackToggle_ = new ToggleSwitch(true, aCard);
    audioMultiTrackToggle_->setToolTip("Включить или выключить многодорожечную запись MP4 (дорожки 1–4)");
    aHead->addWidget(audioMultiTrackToggle_);
    aLay->addLayout(aHead);

    auto getChannelPtr = [this](int c) -> AudioChannelConfig* {
        switch (c) {
            case 0: return &settings_.sysAudio;
            case 1: return &settings_.micAudio;
            case 2: return &settings_.chatAudio;
            default: return &settings_.customAudio;
        }
    };

    auto refreshTrackChipStyles = [this] {
        const bool multi = settings_.multiTrackAudio;
        for (int c = 0; c < 4; ++c) {
            for (int t = 1; t < 4; ++t) {
                if (QPushButton* tb = mixer_[c].trackBtns[t]) {
                    const bool dim = !multi;
                    if (tb->property("dimmed").toBool() != dim) {
                        tb->setProperty("dimmed", dim);
                        tb->style()->unpolish(tb);
                        tb->style()->polish(tb);
                    }
                }
            }
        }
    };

    const char* chNames[4] = {
        "Система / Игра",
        "Микрофон",
        "Discord / Связь",
        "Доп. источник",
    };
    const UiIcon chIcons[4] = {
        UiIcon::Speaker,
        UiIcon::Mic,
        UiIcon::Chat,
        UiIcon::Music,
    };

    for (int c = 0; c < 4; ++c) {
        auto* rowBox = new QFrame(aCard);
        rowBox->setObjectName("SubCard");
        auto* rLay = new QVBoxLayout(rowBox);
        rLay->setContentsMargins(12, 8, 12, 8);
        rLay->setSpacing(6);

        auto* topRow = new QHBoxLayout();
        topRow->setSpacing(8);

        auto* nameHost = new QWidget(rowBox);
        nameHost->setFixedWidth(122);
        nameHost->setStyleSheet("background: transparent; border: none;");
        auto* nameLay = new QHBoxLayout(nameHost);
        nameLay->setContentsMargins(0, 0, 0, 0);
        nameLay->setSpacing(7);
        nameLay->addWidget(makeIconLabel(chIcons[c], 14, QColor(142, 150, 164), nameHost));
        auto* nameLbl = new QLabel(chNames[c], nameHost);
        nameLbl->setStyleSheet("font-weight: 500; font-size: 12px; color: #E5E7EB; background: transparent; border: none;");
        nameLay->addWidget(nameLbl, 1);
        topRow->addWidget(nameHost);

        mixer_[c].deviceCombo = new QComboBox(rowBox);
        mixer_[c].deviceCombo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        mixer_[c].deviceCombo->setMinimumContentsLength(10);
        mixer_[c].deviceCombo->setMinimumWidth(90);
        mixer_[c].deviceCombo->setIconSize(QSize(14, 14));
        topRow->addWidget(mixer_[c].deviceCombo, 1);

        mixer_[c].muteBtn = new QPushButton(rowBox);
        mixer_[c].muteBtn->setObjectName("TrackBtn");
        mixer_[c].muteBtn->setCheckable(true);
        mixer_[c].muteBtn->setCursor(Qt::PointingHandCursor);
        mixer_[c].muteBtn->setIcon(makeUiIcon(UiIcon::Speaker, 13, QColor(165, 173, 186)));
        mixer_[c].muteBtn->setIconSize(QSize(13, 13));
        topRow->addWidget(mixer_[c].muteBtn);

        mixer_[c].volumeSlider = new QSlider(Qt::Horizontal, rowBox);
        mixer_[c].volumeSlider->setRange(0, 150);
        mixer_[c].volumeSlider->setValue(100);
        mixer_[c].volumeSlider->setFixedWidth(86);
        topRow->addWidget(mixer_[c].volumeSlider);

        mixer_[c].volLabel = new QLabel("100%", rowBox);
        mixer_[c].volLabel->setObjectName("MutedText");
        mixer_[c].volLabel->setFixedWidth(36);
        mixer_[c].volLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        topRow->addWidget(mixer_[c].volLabel);

        rLay->addLayout(topRow);

        auto* meterTrackRow = new QHBoxLayout();
        meterTrackRow->setContentsMargins(0, 0, 0, 0);
        meterTrackRow->setSpacing(10);

        mixer_[c].meter = new AudioMeterBar(rowBox);
        meterTrackRow->addWidget(mixer_[c].meter, 1, Qt::AlignVCenter);

        auto* trkLbl = new QLabel("Дор.", rowBox);
        trkLbl->setStyleSheet("font-size: 10px; color: #646C7B; background: transparent; border: none;");
        trkLbl->setToolTip("На какие аудиодорожки MP4 (1–4) записывать этот канал");
        meterTrackRow->addWidget(trkLbl, 0, Qt::AlignVCenter);

        auto* segBox = new QFrame(rowBox);
        segBox->setObjectName("TrackSegmentBox");
        auto* segLay = new QHBoxLayout(segBox);
        segLay->setContentsMargins(2, 2, 2, 2);
        segLay->setSpacing(2);

        for (int t = 0; t < 4; ++t) {
            auto* tb = new QPushButton(QString::number(t + 1), segBox);
            tb->setObjectName("TrackChip");
            tb->setCheckable(true);
            tb->setCursor(Qt::PointingHandCursor);
            tb->setToolTip(t == 0 ? "Дорожка 1 (основной микс)" : QString("Дорожка %1 (раздельная в MP4)").arg(t + 1));
            mixer_[c].trackBtns[t] = tb;
            segLay->addWidget(tb);

            connect(tb, &QPushButton::toggled, this, [this, c, getChannelPtr, refreshTrackChipStyles] {
                uint8_t mask = 0;
                for (int k = 0; k < 4; ++k) {
                    if (mixer_[c].trackBtns[k]->isChecked()) mask |= static_cast<uint8_t>(1u << k);
                }
                getChannelPtr(c)->trackMask = mask;
                if ((mask & 0x0E) != 0 && !settings_.multiTrackAudio) {
                    settings_.multiTrackAudio = true;
                    if (audioMultiTrackToggle_) {
                        audioMultiTrackToggle_->blockSignals(true);
                        audioMultiTrackToggle_->setChecked(true);
                        audioMultiTrackToggle_->blockSignals(false);
                    }
                    refreshTrackChipStyles();
                }
                engine_.updateLiveSettings(settings_);
                saveSettingsFile();
            });
        }
        meterTrackRow->addWidget(segBox, 0, Qt::AlignVCenter);
        rLay->addLayout(meterTrackRow);

        mixer_[c].statusLabel = new QLabel(rowBox);
        mixer_[c].statusLabel->setWordWrap(true);
        mixer_[c].statusLabel->setStyleSheet("color: #7E8694; font-size: 11px;");
        mixer_[c].statusLabel->setVisible(false);
        rLay->addWidget(mixer_[c].statusLabel);

        if (c == 3) {
            audioCustomMonoCheck_ = new QCheckBox("Сводить доп. источник в моно (L+R)", rowBox);
            audioCustomMonoCheck_->setStyleSheet("font-size: 11px; color: #8A92A0;");
            audioCustomMonoCheck_->setVisible(false);
            rLay->addWidget(audioCustomMonoCheck_);
        }

        aLay->addWidget(rowBox);

        connect(mixer_[c].deviceCombo, &QComboBox::currentIndexChanged, this, [this, c, getChannelPtr] {
            QComboBox* cb = mixer_[c].deviceCombo;
            if (!cb) return;
            const QString sel = cb->currentData().toString();
            if (sel == "__toggle_more__" || sel == "__toggle_less__") {
                mixerExpanded_[c] = (sel == "__toggle_more__");
                rebuildMixerCombo(c);
                QTimer::singleShot(0, cb, [cb] { cb->showPopup(); });
                return;
            }
            if (sel.startsWith("__sep__")) {
                rebuildMixerCombo(c);
                return;
            }
            getChannelPtr(c)->deviceId = sel.toStdString();
            if (c == 3 && audioCustomMonoCheck_) {
                audioCustomMonoCheck_->setVisible(!sel.isEmpty() && sel != "none");
            }
            engine_.updateLiveSettings(settings_);
            saveSettingsFile();
        });
        connect(mixer_[c].volumeSlider, &QSlider::valueChanged, this, [this, c, getChannelPtr](int val) {
            getChannelPtr(c)->volume = val / 100.0f;
            mixer_[c].volLabel->setText(QString("%1%").arg(val));
            engine_.updateLiveSettings(settings_);
            saveSettingsFile();
        });
        connect(mixer_[c].muteBtn, &QPushButton::toggled, this, [this, c, getChannelPtr](bool muted) {
            getChannelPtr(c)->muted = muted;
            mixer_[c].muteBtn->setIcon(makeUiIcon(
                muted ? UiIcon::SpeakerMuted : UiIcon::Speaker,
                13,
                muted ? QColor(239, 68, 68) : QColor(165, 173, 186)));
            engine_.updateLiveSettings(settings_);
            saveSettingsFile();
        });
    }

    audioTrackDrawer_ = nullptr;
    audioMicMonoCheck_ = nullptr;
    aLay->addStretch();

    connect(audioMultiTrackToggle_, &ToggleSwitch::toggled, this, [this, refreshTrackChipStyles](bool on) {
        settings_.multiTrackAudio = on;
        refreshTrackChipStyles();
        engine_.updateLiveSettings(settings_);
        saveSettingsFile();
        showStatusToast(on ? "Раздельные аудиодорожки MP4 (1–4) включены" : "Все каналы записываются в 1 общую дорожку");
    });
    if (audioCustomMonoCheck_) {
        connect(audioCustomMonoCheck_, &QCheckBox::toggled, this, [this](bool on) {
            settings_.customAudio.mono = on;
            engine_.updateLiveSettings(settings_);
            saveSettingsFile();
        });
    }

    bodyCols->addWidget(aCard, 60);

    // Правая карточка: Обработка голоса (лаконичные строки, ползунки раскрываются только при включении)
    auto* gCard = makeCard(page);
    auto* gLay = new QVBoxLayout(gCard);
    gLay->setContentsMargins(18, 14, 18, 14);
    gLay->setSpacing(12);

    gLay->addWidget(makeSectionTitle("Обработка микрофона", gCard));

    // 1. Моно-режим микрофона
    auto* monoRow = new QHBoxLayout();
    auto* monoCol = new QVBoxLayout();
    monoCol->setSpacing(2);
    auto* monoTitle = new QLabel("Моно-режим (L+R)", gCard);
    monoTitle->setStyleSheet("font-size: 12px; font-weight: 500; color: #ECEEF2;");
    monoCol->addWidget(monoTitle);
    auto* monoSub = new QLabel("Для карт с одним XLR-входом (Focusrite и др.)", gCard);
    monoSub->setObjectName("MutedText");
    monoSub->setStyleSheet("font-size: 11px;");
    monoCol->addWidget(monoSub);
    monoRow->addLayout(monoCol, 1);
    audioMicMonoToggle_ = new ToggleSwitch(true, gCard);
    connect(audioMicMonoToggle_, &ToggleSwitch::toggled, this, [this](bool on) {
        settings_.micAudio.mono = on;
        engine_.updateLiveSettings(settings_);
        saveSettingsFile();
    });
    monoRow->addWidget(audioMicMonoToggle_);
    gLay->addLayout(monoRow);

    auto* d1 = new QFrame(gCard);
    d1->setObjectName("Divider");
    gLay->addWidget(d1);

    // 2. Защита от клиппинга
    auto* clipHead = new QHBoxLayout();
    clipHead->setSpacing(8);
    auto* clipCol = new QVBoxLayout();
    clipCol->setSpacing(2);
    auto* clipTitle = new QLabel("Защита от клиппинга", gCard);
    clipTitle->setStyleSheet("font-size: 12px; font-weight: 500; color: #ECEEF2;");
    clipCol->addWidget(clipTitle);
    auto* clipSub = new QLabel("Мягкий лимитер против перегруза на крике", gCard);
    clipSub->setObjectName("MutedText");
    clipSub->setStyleSheet("font-size: 11px;");
    clipCol->addWidget(clipSub);
    clipHead->addLayout(clipCol, 1);

    audioClipGrLiveLabel_ = new QLabel("0.0 dB", gCard);
    audioClipGrLiveLabel_->setObjectName("Badge");
    clipHead->addWidget(audioClipGrLiveLabel_);

    audioClipGuardCheck_ = new ToggleSwitch(true, gCard);
    clipHead->addWidget(audioClipGuardCheck_);
    gLay->addLayout(clipHead);

    clipCeilingRowWidget_ = new QWidget(gCard);
    auto* clipRow = new QHBoxLayout(clipCeilingRowWidget_);
    clipRow->setContentsMargins(0, 0, 0, 0);
    clipRow->setSpacing(10);
    auto* clipCeilLbl = new QLabel("Потолок", clipCeilingRowWidget_);
    clipCeilLbl->setObjectName("MutedText");
    clipRow->addWidget(clipCeilLbl);

    audioClipCeilingSlider_ = new QSlider(Qt::Horizontal, clipCeilingRowWidget_);
    audioClipCeilingSlider_->setRange(-120, -1);
    audioClipCeilingSlider_->setValue(-15);
    clipRow->addWidget(audioClipCeilingSlider_, 1);

    audioClipCeilingValLabel_ = new QLabel("-1.5 dB", clipCeilingRowWidget_);
    audioClipCeilingValLabel_->setObjectName("ValueText");
    audioClipCeilingValLabel_->setFixedWidth(48);
    audioClipCeilingValLabel_->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    clipRow->addWidget(audioClipCeilingValLabel_);
    gLay->addWidget(clipCeilingRowWidget_);

    auto applyClipGuardLive = [this] {
        const bool enabled = audioClipGuardCheck_->isChecked();
        if (clipCeilingRowWidget_) clipCeilingRowWidget_->setVisible(enabled);
        const float ceilDb = audioClipCeilingSlider_->value() / 10.0f;
        audioClipCeilingValLabel_->setText(QString("%1 dB").arg(ceilDb, 0, 'f', 1));
        settings_.micAudio.clipGuardEnabled = enabled;
        settings_.micAudio.clipGuardCeilingDb = ceilDb;
        engine_.updateLiveSettings(settings_);
        saveSettingsFile();
        if (gameOverlay_ && gameOverlay_->isVisible()) syncGameOverlay();
    };
    connect(audioClipGuardCheck_, &ToggleSwitch::toggled, this, applyClipGuardLive);
    connect(audioClipCeilingSlider_, &QSlider::valueChanged, this, applyClipGuardLive);

    auto* d2 = new QFrame(gCard);
    d2->setObjectName("Divider");
    gLay->addWidget(d2);

    // 3. Подавление шума (Noise Gate) — все ползунки скрыты, пока фильтр выключен
    auto* gHead = new QHBoxLayout();
    auto* ngCol = new QVBoxLayout();
    ngCol->setSpacing(2);
    auto* ngTitle = new QLabel("Подавление фонового шума", gCard);
    ngTitle->setStyleSheet("font-size: 12px; font-weight: 500; color: #ECEEF2;");
    ngCol->addWidget(ngTitle);
    auto* ngSub = new QLabel("Отсекает тихий шум комнаты и клавиатуры в паузах", gCard);
    ngSub->setObjectName("MutedText");
    ngSub->setStyleSheet("font-size: 11px;");
    ngCol->addWidget(ngSub);
    gHead->addLayout(ngCol, 1);

    audioGateCheck_ = new ToggleSwitch(false, gCard);
    gHead->addWidget(audioGateCheck_);
    gLay->addLayout(gHead);

    gateParamsHost_ = new QWidget(gCard);
    gateParamsHost_->setVisible(false);
    auto* gpLay = new QVBoxLayout(gateParamsHost_);
    gpLay->setContentsMargins(0, 2, 0, 0);
    gpLay->setSpacing(8);

    auto* openHeader = new QHBoxLayout();
    auto* openLbl = new QLabel("Порог срабатывания", gateParamsHost_);
    openLbl->setObjectName("MutedText");
    openHeader->addWidget(openLbl);
    openHeader->addStretch();
    audioGateLiveDbLabel_ = new QLabel("-60 dB", gateParamsHost_);
    audioGateLiveDbLabel_->setStyleSheet("color: #7E8694; font-size: 11px;");
    openHeader->addWidget(audioGateLiveDbLabel_);
    openHeader->addSpacing(8);
    audioGateValLabel_ = new QLabel("-26 dB", gateParamsHost_);
    audioGateValLabel_->setObjectName("ValueText");
    openHeader->addWidget(audioGateValLabel_);
    gpLay->addLayout(openHeader);

    audioGateSlider_ = new QSlider(Qt::Horizontal, gateParamsHost_);
    audioGateSlider_->setRange(-70, 0);
    audioGateSlider_->setValue(-26);
    gpLay->addWidget(audioGateSlider_);

    auto* advBtnRow = new QHBoxLayout();
    auto* advGateBtn = new QPushButton("Точная настройка огибающей", gateParamsHost_);
    advGateBtn->setObjectName("GhostLinkBtn");
    advGateBtn->setCheckable(true);
    advGateBtn->setCursor(Qt::PointingHandCursor);
    advBtnRow->addWidget(advGateBtn);
    advBtnRow->addStretch();
    gpLay->addLayout(advBtnRow);

    gateAdvancedHost_ = new QFrame(gateParamsHost_);
    gateAdvancedHost_->setObjectName("SubCard");
    gateAdvancedHost_->setVisible(false);
    auto* advLay = new QVBoxLayout(gateAdvancedHost_);
    advLay->setContentsMargins(10, 8, 10, 8);
    advLay->setSpacing(6);

    auto addAdvSlider = [&](const QString& label, QSlider*& slOut, QLabel*& valOut,
                            int minV, int maxV, int defV, const QString& unit) {
        auto* r = new QHBoxLayout();
        auto* lbl = new QLabel(label, gateAdvancedHost_);
        lbl->setObjectName("MutedText");
        lbl->setStyleSheet("font-size: 11px;");
        r->addWidget(lbl);
        r->addStretch();
        valOut = new QLabel(QString("%1 %2").arg(defV).arg(unit), gateAdvancedHost_);
        valOut->setObjectName("ValueText");
        valOut->setStyleSheet("font-size: 11px;");
        r->addWidget(valOut);
        advLay->addLayout(r);

        slOut = new QSlider(Qt::Horizontal, gateAdvancedHost_);
        slOut->setRange(minV, maxV);
        slOut->setValue(defV);
        advLay->addWidget(slOut);
    };

    addAdvSlider("Порог закрытия", audioGateCloseSlider_, audioGateCloseValLabel_, -70, 0, -32, "dB");
    addAdvSlider("Атака", audioGateAttackSlider_, audioGateAttackValLabel_, 1, 300, 25, "мс");
    addAdvSlider("Удержание", audioGateHoldSlider_, audioGateHoldValLabel_, 10, 1000, 200, "мс");
    addAdvSlider("Затухание", audioGateReleaseSlider_, audioGateReleaseValLabel_, 10, 1000, 150, "мс");
    gpLay->addWidget(gateAdvancedHost_);

    connect(advGateBtn, &QPushButton::toggled, this, [this](bool on) {
        if (gateAdvancedHost_) gateAdvancedHost_->setVisible(on);
    });

    gLay->addWidget(gateParamsHost_);
    gLay->addStretch();

    auto applyGateLive = [this] {
        const bool gateOn = audioGateCheck_->isChecked();
        if (gateParamsHost_) gateParamsHost_->setVisible(gateOn);

        int closeV = audioGateCloseSlider_->value();
        int openV = audioGateSlider_->value();
        if (closeV > openV) {
            closeV = openV;
            audioGateCloseSlider_->blockSignals(true);
            audioGateCloseSlider_->setValue(closeV);
            audioGateCloseSlider_->blockSignals(false);
        }
        audioGateCloseValLabel_->setText(QString("%1 dB").arg(closeV));
        audioGateValLabel_->setText(QString("%1 dB").arg(openV));
        audioGateAttackValLabel_->setText(QString("%1 мс").arg(audioGateAttackSlider_->value()));
        audioGateHoldValLabel_->setText(QString("%1 мс").arg(audioGateHoldSlider_->value()));
        audioGateReleaseValLabel_->setText(QString("%1 мс").arg(audioGateReleaseSlider_->value()));

        settings_.micAudio.noiseGateEnabled = gateOn;
        settings_.micAudio.noiseGateCloseDb = static_cast<float>(closeV);
        settings_.micAudio.noiseGateOpenDb = static_cast<float>(openV);
        settings_.micAudio.noiseGateAttackMs = audioGateAttackSlider_->value();
        settings_.micAudio.noiseGateHoldMs = audioGateHoldSlider_->value();
        settings_.micAudio.noiseGateReleaseMs = audioGateReleaseSlider_->value();

        if (mixer_[1].meter) {
            mixer_[1].meter->setGateThresholds(settings_.micAudio.noiseGateEnabled,
                                               settings_.micAudio.noiseGateCloseDb,
                                               settings_.micAudio.noiseGateOpenDb);
        }
        engine_.updateLiveSettings(settings_);
        saveSettingsFile();
    };

    connect(audioGateCheck_, &ToggleSwitch::toggled, this, applyGateLive);
    connect(audioGateCloseSlider_, &QSlider::valueChanged, this, applyGateLive);
    connect(audioGateSlider_, &QSlider::valueChanged, this, applyGateLive);
    connect(audioGateAttackSlider_, &QSlider::valueChanged, this, applyGateLive);
    connect(audioGateHoldSlider_, &QSlider::valueChanged, this, applyGateLive);
    connect(audioGateReleaseSlider_, &QSlider::valueChanged, this, applyGateLive);

    bodyCols->addWidget(gCard, 40);
    mainLay->addLayout(bodyCols, 1);

    return page;
}

}  // namespace reliver
