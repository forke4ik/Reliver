#pragma once
// Главное окно Reliver: боковая навигация + 4 страницы:
//   0 Главная      — повтор, запись, предпросмотр, статистика, галерея
//   1 Захват       — источник видео, аудио-микшер, фильтр микрофона
//   2 Кодирование  — кодер, FPS, битрейт, буфер в ОЗУ
//   3 Настройки    — папка, горячие клавиши, уведомления, система, внешний вид

#include <QAbstractNativeEventFilter>
#include <QCheckBox>
#include <QComboBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMainWindow>
#include <QPushButton>
#include <QSlider>
#include <QStackedWidget>
#include <QSystemTrayIcon>
#include <QTimer>
#include <QVBoxLayout>
#include <memory>
#include <vector>

#include "core/recorder_engine.h"
#include "core/settings.h"
#include "ui/game_overlay.h"
#include "ui/overlay_notification.h"
#include "ui/widgets.h"

namespace reliver {

class MainWindow : public QMainWindow, public QAbstractNativeEventFilter {
    Q_OBJECT
public:
    explicit MainWindow(QWidget* parent = nullptr);
    ~MainWindow() override;

    bool shouldStartMinimized() const { return settings_.startMinimized; }
    void switchPage(int index);

    // Служебная функция для проверки оформления: сохраняет PNG-снимки всех страниц (RELIVER_UI_SNAPSHOT=<папка>)
    void saveUiSnapshots(const QString& dir);
    bool nativeEventFilter(const QByteArray& eventType, void* message, qintptr* result) override;

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;
    void closeEvent(QCloseEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;

private slots:
    void onTelemetryTick();
    void onPreviewTick();
    void onBackgroundWatchdog();
    void toggleReplayBuffer(bool enable);
    void triggerSaveReplay();
    void toggleRecording();
    void triggerScreenshot();
    void refreshGallery();
    void applyAllSettings();
    void resetDefaultSettings();

private:
    QWidget* buildSidebar();
    QWidget* buildTopBar();
    QWidget* buildPageHome();
    QWidget* buildPageCapture();
    QWidget* buildPageQuality();
    QWidget* buildPageSettings();

    void toggleMaximizeWindow();
    Qt::Edges hitTestResizeEdges(const QPoint& localPos) const;
    void populateDevices();
    void rebuildMixerCombo(int channel);
    void syncUiFromSettings();
    void collectSettingsFromUi();
    void registerGlobalHotkeys();
    void unregisterGlobalHotkeys();
    void loadSettingsFile();
    void saveSettingsFile() const;
    void applyBackdropBlur();
    void browseOutputDirectory();
    void onHotkeysEdited();
    void refreshActionLabels();
    void updateBufferEstimate();
    void onVideoSourceChanged();
    void toggleGameOverlay();
    void syncGameOverlay();
    void showStatusToast(const QString& message, bool isError = false);
    void showOverlay(OverlayNotification::Kind kind, const QString& title, const QString& subtitle);

    AppSettings settings_;
    RecorderEngine engine_;

    // Навигация и стек страниц
    std::vector<QPushButton*> navButtons_;
    QStackedWidget* pages_ = nullptr;
    QLabel* statusBanner_ = nullptr;
    QTimer* toastHideTimer_ = nullptr;
    QLabel* sidebarHintLabel_ = nullptr;
    QLabel* homeBufferDurValLabel_ = nullptr;

    // Верхний бар
    QLabel* pageTitleLabel_ = nullptr;
    QLabel* pageSubLabel_ = nullptr;
    QLabel* statusPill_ = nullptr;
    QPushButton* maxWinBtn_ = nullptr;
    QWidget* resizeGrip_ = nullptr;
    bool isCustomMaximized_ = false;
    bool resizeCursorActive_ = false;
    QRect normalGeom_;

    // --- Страница 0: Главная ---
    ToggleSwitch* replayToggle_ = nullptr;
    CircularBufferGauge* homeGauge_ = nullptr;
    QSlider* homeBufferSlider_ = nullptr;
    QPushButton* homeSaveReplayBtn_ = nullptr;
    QPushButton* recordBtn_ = nullptr;
    QPushButton* screenshotBtn_ = nullptr;
    QLabel* recTimerLabel_ = nullptr;
    QLabel* recStateLabel_ = nullptr;
    QLabel* previewCanvas_ = nullptr;

    QLabel* statDroppedLabel_ = nullptr;
    QLabel* statLatencyLabel_ = nullptr;
    QLabel* statStabilityLabel_ = nullptr;
    QLabel* statCaptureInfoLabel_ = nullptr;
    QLabel* statBitrateSizeLabel_ = nullptr;
    QHBoxLayout* galleryLayout_ = nullptr;

    // --- Страница 1: Захват (видео + звук) ---
    QComboBox* videoSourceCombo_ = nullptr;
    ToggleSwitch* privacyTelegramToggle_ = nullptr;

    struct MixerRow {
        QComboBox* deviceCombo = nullptr;
        AudioMeterBar* meter = nullptr;
        QSlider* volumeSlider = nullptr;
        QLabel* volLabel = nullptr;
        QPushButton* muteBtn = nullptr;
        QPushButton* trackBtns[4] = {};
        QLabel* statusLabel = nullptr;  // статус ASIO (частота / буфер / ошибка)
    };
    MixerRow mixer_[4];  // 0: Игра/Система, 1: Микрофон, 2: Discord/Связь, 3: Кастомный источник
    bool mixerExpanded_[4] = {false, false, false, false};  // раскрыт ли блок «Показать больше...» в комбобоксе
    std::string firstRunAutoSummary_;                       // сообщение автоподбора настроек при первом запуске

    ToggleSwitch* audioMultiTrackToggle_ = nullptr;
    ToggleSwitch* audioMicMonoToggle_ = nullptr;
    QCheckBox* audioMicMonoCheck_ = nullptr;
    QCheckBox* audioCustomMonoCheck_ = nullptr;
    QWidget* audioTrackDrawer_ = nullptr;
    QWidget* clipCeilingRowWidget_ = nullptr;
    QWidget* gateParamsHost_ = nullptr;
    QWidget* gateAdvancedHost_ = nullptr;
    QWidget* micaBlurRowWidget_ = nullptr;
    ToggleSwitch* audioClipGuardCheck_ = nullptr;
    QSlider* audioClipCeilingSlider_ = nullptr;
    QLabel* audioClipCeilingValLabel_ = nullptr;
    QLabel* audioClipGrLiveLabel_ = nullptr;
    ToggleSwitch* audioGateCheck_ = nullptr;
    QLabel* audioGateLiveDbLabel_ = nullptr;
    QSlider* audioGateCloseSlider_ = nullptr;
    QLabel* audioGateCloseValLabel_ = nullptr;
    QSlider* audioGateSlider_ = nullptr;
    QLabel* audioGateValLabel_ = nullptr;
    QSlider* audioGateAttackSlider_ = nullptr;
    QLabel* audioGateAttackValLabel_ = nullptr;
    QSlider* audioGateHoldSlider_ = nullptr;
    QLabel* audioGateHoldValLabel_ = nullptr;
    QSlider* audioGateReleaseSlider_ = nullptr;
    QLabel* audioGateReleaseValLabel_ = nullptr;
    QPushButton* audioBitrateBtns_[3] = {};  // 128, 192, 320

    // --- Страница 2: Кодирование ---
    QComboBox* qualEncoderCombo_ = nullptr;
    QComboBox* qualBufferLimitCombo_ = nullptr;
    QLabel* qualBufferEstimateLabel_ = nullptr;
    QPushButton* qualFpsBtns_[3] = {};  // 30, 60, 120
    QSlider* qualBitrateSlider_ = nullptr;
    QLabel* qualBitrateValLabel_ = nullptr;
    QComboBox* qualKeyintCombo_ = nullptr;

    // --- Страница 3: Настройки ---
    QLineEdit* genCachePathEdit_ = nullptr;
    ToggleSwitch* genSortByGameToggle_ = nullptr;
    HotkeyCaptureButton* hkSaveReplayBtn_ = nullptr;
    HotkeyCaptureButton* hkToggleReplayBtn_ = nullptr;
    HotkeyCaptureButton* hkToggleRecordBtn_ = nullptr;
    HotkeyCaptureButton* hkScreenshotBtn_ = nullptr;
    HotkeyCaptureButton* hkMuteMicBtn_ = nullptr;
    HotkeyCaptureButton* hkMuteSysBtn_ = nullptr;
    HotkeyCaptureButton* hkToggleOverlayBtn_ = nullptr;
    ToggleSwitch* genAutostartToggle_ = nullptr;
    QComboBox* genLanguageCombo_ = nullptr;
    ToggleSwitch* genMinToTrayToggle_ = nullptr;
    ToggleSwitch* genStartMinToggle_ = nullptr;
    ToggleSwitch* genMicaToggle_ = nullptr;
    QSlider* genBlurSlider_ = nullptr;
    QLabel* genBlurValLabel_ = nullptr;
    ToggleSwitch* genSoundNotifyCheck_ = nullptr;
    ToggleSwitch* genOverlayNotifyCheck_ = nullptr;
    ToggleSwitch* genOverlayEnabledToggle_ = nullptr;

    // Кэш состояний для предотвращения лишних перерисовок и setStyleSheet в таймере
    int lastStabilityState_ = -1;
    int lastRecState_ = -1;

    // Таймеры, системный трей и экранный оверлей (ShadowPlay OSD)
    QTimer* telemetryTimer_ = nullptr;
    QTimer* previewTimer_ = nullptr;
    QTimer* backgroundWatchdogTimer_ = nullptr;
    QSystemTrayIcon* trayIcon_ = nullptr;
    OverlayNotification* overlay_ = nullptr;
    GameOverlay* gameOverlay_ = nullptr;
    bool quitting_ = false;
    bool wantReplayActive_ = true;
    int bootRetryTicks_ = 0;
};

}  // namespace reliver
