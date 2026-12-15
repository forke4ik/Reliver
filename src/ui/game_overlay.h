#pragma once
// Полноэкранный игровой оверлей Reliver по нажатию Alt+Z (в стиле NVIDIA App / AMD Adrenalin)
// и независимое перетаскиваемое/закрепляемое окно счётчика FPS (FpsHudWindow).
// Возможности:
// - 3 вкладки внутри левой стеклянной панели: «Панель» (модульные виджеты), «Настройки» (быстрые настройки),
//   «Виджеты» (включение/выключение каждого виджета + закрепление и сброс позиции FPS);
// - Перетаскиваемый счётчик кадров (FPS, 1% Low, Frametime мс и живой график), который можно закрепить
//   поверх игр даже при закрытом оверлее (режим click-through WS_EX_TRANSPARENT, клики проходят в игру);
// - Полное исключение из захвата видео и скриншотов через SetWindowDisplayAffinity(WDA_EXCLUDEFROMCAPTURE);
// - Закрытие по Alt+Z, Esc или клику по затемнённой области вне виджетов с возвратом фокуса в игру.

#include <QComboBox>
#include <QFrame>
#include <QLabel>
#include <QPoint>
#include <QProgressBar>
#include <QPushButton>
#include <QSlider>
#include <QStackedWidget>
#include <QTimer>
#include <QVariantAnimation>
#include <QVBoxLayout>
#include <QWidget>
#include <vector>

#include "core/dxgi_capture.h"
#include "core/game_detector.h"
#include "core/game_fps_monitor.h"
#include "core/recorder_engine.h"
#include "core/settings.h"
#include "ui/widgets.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace reliver {

// Независимое плавающее окно счётчика FPS:
// - при открытом оверлее Alt+Z: перетаскивается мышью в любую точку экрана и имеет кнопку «Закрепить»;
// - при закрытом оверлее (если закреплено): остаётся поверх игры в режиме click-through (клики проходят сквозь).
class FpsHudWindow : public QWidget {
    Q_OBJECT
public:
    explicit FpsHudWindow(QWidget* parent = nullptr);

    void setInteractiveMode(bool interactive);
    void setPinnedState(bool pinned);
    void setGameBadge(const QString& gameName);
    void updateFps(const GameFpsSnapshot& snap, const EngineTelemetry& t);
    void applySavedPosition(int savedX, int savedY, const QRect& fallbackScreenGeom);
    void setOwnerOverlay(void* ownerHwnd);
    void raiseAboveOverlay();
    void hideHud();

signals:
    void pinToggled(bool pinned);
    void positionChanged(int x, int y);
    void escapePressed();

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;

private:
    void applyNativeFlags();

    QFrame* card_ = nullptr;
    QLabel* dragGripLbl_ = nullptr;
    QPushButton* pinBtn_ = nullptr;
    QLabel* gameBadge_ = nullptr;
    QLabel* bigValueLbl_ = nullptr;
    QLabel* low1Lbl_ = nullptr;
    QLabel* frametimeLbl_ = nullptr;
    QLabel* monitorHzLbl_ = nullptr;
    FpsSparklineWidget* graph_ = nullptr;
    QLabel* footerLbl_ = nullptr;
    QLabel* dragHintLbl_ = nullptr;

    bool interactive_ = true;
    bool pinned_ = false;
    bool dragging_ = false;
    bool nativeCaptureExcluded_ = false;
    int lastColState_ = -1;
    QPoint dragOffset_;
};

class GameOverlay : public QWidget {
    Q_OBJECT
public:
    explicit GameOverlay(QWidget* parent = nullptr);
    ~GameOverlay() override;

    void openOverlay(bool instant = false);
    void closeOverlay(bool instant = false);
    void toggleOverlay();
    bool isOverlayOpen() const { return isOpen_; }
    bool isFpsHudVisible() const { return fpsHud_ && fpsHud_->isVisible(); }
    FpsHudWindow* fpsHudWindow() const { return fpsHud_; }

    // Переключение активной вкладки (0 = Панель, 1 = Настройки, 2 = Виджеты)
    void switchTab(int index);

    // Окно игры, которое было активно до открытия Alt+Z (нужно для определения папки игры)
    void* previousGameHwnd() const { return prevForegroundHwnd_; }

    // Синхронизация состояния оверлея из настроек и телеметрии движка
    void syncFromSettings(const AppSettings& settings,
                          const std::vector<MonitorInfo>& monitors,
                          const std::vector<WindowTargetInfo>& windows);
    void updateTelemetry(const EngineTelemetry& t, const AppSettings& settings);
    void refreshRecentFiles(const QString& outputDir);
    void showInlineFeedback(const QString& message, bool isError = false);

signals:
    void replayToggled(bool enabled);
    void saveReplayRequested();
    void recordToggled();
    void screenshotRequested();
    void videoSourceSelected(const QString& sourceKey);
    void refreshWindowsRequested();
    void privacyTelegramToggled(bool enabled);
    void audioMuteToggled(int channel, bool muted);
    void audioVolumeChanged(int channel, int percent);
    void openMainWindowRequested();
    void openOutputFolderRequested();
    void openFileRequested(const QString& filePath);

    // Функциональные настройки, виджеты и позиция закрепляемого счётчика FPS
    void replayDurationChanged(int seconds);
    void videoEncoderQuickApply(int fps, const QString& codec, int bitrateMbps);
    void sortByGameFolderToggled(bool enabled);
    void micClipGuardChanged(bool enabled, float ceilingDb);
    void micNoiseGateChanged(bool enabled, float openDb);
    void micMonoToggled(bool enabled);
    void multiTrackAudioToggled(bool enabled);
    void soundNotificationsToggled(bool enabled);
    void overlayNotificationsToggled(bool enabled);
    void widgetVisibilityChanged(const QString& widgetKey, bool visible);
    void fpsPinnedToggled(bool pinned);
    void fpsPositionChanged(int x, int y);
    void fpsPositionResetRequested();

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;

private:
    void buildUi();
    QWidget* buildTabDashboard(QWidget* parent);
    QWidget* buildTabQuickSettings(QWidget* parent);
    QWidget* buildTabWidgetsConfig(QWidget* parent);
    void applyWidgetVisibility(const AppSettings& s);
    void syncFpsHudState(const AppSettings* s = nullptr);
    void layoutFloatingWidgets();
    void applyNativeOverlayFlags();
    void activateOverGame();
    void restorePreviousForeground();
    QScreen* resolveTargetScreen() const;

    struct QuickAudioRow {
        QPushButton* muteBtn = nullptr;
        QSlider* volumeSlider = nullptr;
        QLabel* volLabel = nullptr;
        AudioMeterBar* meter = nullptr;
    };

    // Монитор частоты кадров окна игры (работает пока открыт оверлей ИЛИ закреплён счётчик FPS)
    GameFpsMonitor fpsMonitor_;
    DetectedGameInfo detectedGame_;
    HWND trackedFpsHwnd_ = nullptr;
    int fgPollCounter_ = 0;

    // Независимое плавающее/закрепляемое окно счётчика FPS
    FpsHudWindow* fpsHud_ = nullptr;

    // Анимация выезда/скрытия
    QVariantAnimation* slideAnim_ = nullptr;
    double animProgress_ = 0.0;
    bool isOpen_ = false;
    bool winStylesApplied_ = false;
    HWND prevForegroundHwnd_ = nullptr;

    // Основные плавающие контейнеры внутри полноэкранного полотна
    QFrame* panel_ = nullptr;
    QFrame* hudPill_ = nullptr;

    // Вкладки внутри левой панели (0 = Панель, 1 = Настройки, 2 = Виджеты)
    QPushButton* tabBtns_[3] = {};
    QStackedWidget* tabStack_ = nullptr;

    // Верхний HUD-индикатор (сверху по центру на затемнённом фоне)
    QLabel* hudStatusDot_ = nullptr;
    QLabel* hudStatusLabel_ = nullptr;
    QLabel* hudStreamLabel_ = nullptr;
    QLabel* hudPerfLabel_ = nullptr;
    QLabel* hudHintLabel_ = nullptr;

    // Внутренний баннер обратной связи
    QLabel* feedbackBanner_ = nullptr;
    QTimer* feedbackHideTimer_ = nullptr;

    // --- Вкладка 0: Модульные виджеты панели ---
    QFrame* replayCard_ = nullptr;
    ToggleSwitch* replaySwitch_ = nullptr;
    QLabel* replayStateLbl_ = nullptr;
    QLabel* bufferTimeLbl_ = nullptr;
    QLabel* bufferMetaLbl_ = nullptr;
    QProgressBar* bufferBar_ = nullptr;
    QPushButton* saveReplayBtn_ = nullptr;

    QWidget* actionsRowWidget_ = nullptr;
    QPushButton* recordTileBtn_ = nullptr;
    QPushButton* screenshotTileBtn_ = nullptr;

    QFrame* sourceCard_ = nullptr;
    QComboBox* sourceCombo_ = nullptr;
    ToggleSwitch* privacyTelegramSwitch_ = nullptr;
    QLabel* gameFolderBadgeLbl_ = nullptr;

    QFrame* mixerCard_ = nullptr;
    QuickAudioRow audioRows_[3];

    QFrame* audioFxCard_ = nullptr;
    ToggleSwitch* fxClipGuardSwitch_ = nullptr;
    QLabel* fxClipGrBadge_ = nullptr;
    QWidget* fxClipSlRowWidget_ = nullptr;
    QSlider* fxClipCeilingSlider_ = nullptr;
    QLabel* fxClipCeilingVal_ = nullptr;
    ToggleSwitch* fxNoiseGateSwitch_ = nullptr;
    QWidget* fxGateSlRowWidget_ = nullptr;
    QSlider* fxGateOpenSlider_ = nullptr;
    QLabel* fxGateOpenVal_ = nullptr;

    QFrame* statsCard_ = nullptr;
    QLabel* statEncVal_ = nullptr;
    QLabel* statDropVal_ = nullptr;
    QLabel* statLatVal_ = nullptr;
    QLabel* statMemVal_ = nullptr;

    QFrame* recentCard_ = nullptr;
    QVBoxLayout* recentFilesLay_ = nullptr;
    QLabel* footerHintLbl_ = nullptr;

    // --- Вкладка 1: Быстрые настройки ---
    QPushButton* qsReplayDurBtns_[7] = {};  // 30с, 1м, 2м, 3м, 5м, 10м, 15м
    QPushButton* qsFpsBtns_[3] = {};        // 30, 60, 120
    QPushButton* qsCodecBtns_[3] = {};      // H264, HEVC, AV1
    QSlider* qsBitrateSlider_ = nullptr;
    QLabel* qsBitrateValLbl_ = nullptr;
    ToggleSwitch* qsSortByGameSwitch_ = nullptr;
    QLabel* qsSortPreviewLbl_ = nullptr;
    ToggleSwitch* qsClipGuardSwitch_ = nullptr;
    ToggleSwitch* qsNoiseGateSwitch_ = nullptr;
    ToggleSwitch* qsMicMonoSwitch_ = nullptr;
    ToggleSwitch* qsMultiTrackSwitch_ = nullptr;
    ToggleSwitch* qsPrivacyTgSwitch_ = nullptr;
    ToggleSwitch* qsSoundNotifySwitch_ = nullptr;
    ToggleSwitch* qsOsdNotifySwitch_ = nullptr;

    // --- Вкладка 2: Настройка отображения виджетов ---
    ToggleSwitch* widFpsSwitch_ = nullptr;
    ToggleSwitch* widFpsPinSwitch_ = nullptr;
    ToggleSwitch* widHudSwitch_ = nullptr;
    ToggleSwitch* widReplaySwitch_ = nullptr;
    ToggleSwitch* widActionsSwitch_ = nullptr;
    ToggleSwitch* widSourceSwitch_ = nullptr;
    ToggleSwitch* widMixerSwitch_ = nullptr;
    ToggleSwitch* widAudioFxSwitch_ = nullptr;
    ToggleSwitch* widStatsSwitch_ = nullptr;
    ToggleSwitch* widRecentSwitch_ = nullptr;

    // Кэш горячих клавиш, позиции FPS и состояния видимости плавающих виджетов
    bool showHudWidget_ = true;
    bool showFpsWidget_ = true;
    bool fpsPinned_ = false;
    int savedFpsX_ = -1;
    int savedFpsY_ = -1;
    QString hkSaveReplay_ = "Alt+F10";
    QString hkToggleRecord_ = "Alt+F9";
    QString hkScreenshot_ = "Alt+F1";
    QString hkToggleOverlay_ = "Alt+Z";
    int lastHudState_ = -1;
    int lastGrBadgeState_ = -1;
};

}  // namespace reliver
