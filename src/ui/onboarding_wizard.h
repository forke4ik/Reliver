#pragma once
// Пошаговое окно быстрой настройки при первом запуске Reliver («Obsidian Studio»).
// Шаги: 1. Язык → 2. Автозапуск / Трей / Telegram → 3. Папка записи → 4. Микрофон и дорожки MP4.
// В любой момент можно нажать «Пропустить (базовые)» для немедленного старта с оптимальными настройками.

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <dwmapi.h>

#include <QComboBox>
#include <QDialog>
#include <QDir>
#include <QFileDialog>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPushButton>
#include <QStackedWidget>
#include <QVBoxLayout>

#include <array>
#include <string>
#include <vector>

#include "core/settings.h"
#include "core/wasapi_capture.h"
#include "ui/i18n.h"
#include "ui/icons.h"
#include "ui/theme.h"
#include "ui/widgets.h"

namespace reliver {

class OnboardingWizard : public QDialog {
public:
    explicit OnboardingWizard(AppSettings& settings, QWidget* parent = nullptr)
        : QDialog(parent), settings_(settings) {
        setWindowFlags(Qt::Dialog | Qt::FramelessWindowHint);
        setModal(true);
        setFixedSize(560, 434);
        setStyleSheet(kThemeStyleSheet);
        setObjectName("CentralRoot");

        auto* outer = new QVBoxLayout(this);
        outer->setContentsMargins(0, 0, 0, 0);
        outer->setSpacing(0);

        // --- Верхняя шапка (перетаскиваемая) ---
        auto* topBar = new QFrame(this);
        topBar->setObjectName("WizardTopBar");
        topBar->setFixedHeight(48);
        topBar->setStyleSheet(
            "QFrame#WizardTopBar { background-color: #0D0F13; border-bottom: 1px solid rgba(255,255,255,14); }");
        auto* topLay = new QHBoxLayout(topBar);
        topLay->setContentsMargins(18, 0, 12, 0);
        topLay->setSpacing(10);

        auto* logoLbl = new QLabel(topBar);
        logoLbl->setPixmap(makeReliverLogoPixmap(22));
        logoLbl->setStyleSheet("background: transparent; border: none;");
        topLay->addWidget(logoLbl);

        auto* brandLbl = new QLabel("Reliver", topBar);
        brandLbl->setStyleSheet(
            "font-size: 13px; font-weight: 600; color: #F3F4F6; background: transparent; border: none;");
        topLay->addWidget(brandLbl);

        topSubLbl_ = new QLabel(topBar);
        topSubLbl_->setStyleSheet(
            "font-size: 11px; color: #7E8694; background: transparent; border: none;");
        topLay->addWidget(topSubLbl_);
        topLay->addStretch();

        // Индикатор шагов (4 полоски)
        for (int i = 0; i < 4; ++i) {
            stepDots_[i] = new QFrame(topBar);
            stepDots_[i]->setFixedSize(20, 4);
            topLay->addWidget(stepDots_[i]);
        }
        topLay->addSpacing(10);

        auto* closeBtn = new QPushButton(topBar);
        closeBtn->setObjectName("WinCtrlCloseBtn");
        closeBtn->setFocusPolicy(Qt::NoFocus);
        closeBtn->setIcon(makeUiIcon(UiIcon::Close, 12, QColor(156, 163, 175)));
        closeBtn->setIconSize(QSize(12, 12));
        closeBtn->setFixedSize(30, 26);
        closeBtn->setCursor(Qt::PointingHandCursor);
        connect(closeBtn, &QPushButton::clicked, this, [this] { onSkipDefaults(); });
        topLay->addWidget(closeBtn);

        outer->addWidget(topBar);

        // --- Основное тело ---
        auto* body = new QWidget(this);
        auto* bodyLay = new QVBoxLayout(body);
        bodyLay->setContentsMargins(26, 20, 26, 18);
        bodyLay->setSpacing(14);

        stepTitleLbl_ = new QLabel(body);
        stepTitleLbl_->setStyleSheet("font-size: 19px; font-weight: 600; color: #F3F4F6;");
        bodyLay->addWidget(stepTitleLbl_);

        stepDescLbl_ = new QLabel(body);
        stepDescLbl_->setWordWrap(true);
        stepDescLbl_->setStyleSheet("font-size: 12px; color: #858D9B;");
        bodyLay->addWidget(stepDescLbl_);

        // Карточка содержимого шага
        auto* card = new QFrame(body);
        card->setObjectName("Card");
        auto* cardLay = new QVBoxLayout(card);
        cardLay->setContentsMargins(20, 16, 20, 16);
        cardLay->setSpacing(0);

        stack_ = new QStackedWidget(card);
        stack_->addWidget(buildStepLanguage(stack_));
        stack_->addWidget(buildStepSystem(stack_));
        stack_->addWidget(buildStepFolder(stack_));
        stack_->addWidget(buildStepAudio(stack_));
        cardLay->addWidget(stack_);

        bodyLay->addWidget(card, 1);

        // --- Нижняя панель кнопок ---
        auto* foot = new QHBoxLayout();
        foot->setSpacing(8);

        skipBtn_ = new QPushButton(body);
        skipBtn_->setObjectName("GhostLinkBtn");
        skipBtn_->setCursor(Qt::PointingHandCursor);
        connect(skipBtn_, &QPushButton::clicked, this, [this] { onSkipDefaults(); });
        foot->addWidget(skipBtn_);

        foot->addStretch();

        backBtn_ = new QPushButton(body);
        backBtn_->setObjectName("ActionPill");
        backBtn_->setCursor(Qt::PointingHandCursor);
        backBtn_->setMinimumWidth(88);
        backBtn_->setFixedHeight(34);
        connect(backBtn_, &QPushButton::clicked, this, [this] { setStep(step_ - 1); });
        foot->addWidget(backBtn_);

        nextBtn_ = new QPushButton(body);
        nextBtn_->setObjectName("PrimaryBtn");
        nextBtn_->setCursor(Qt::PointingHandCursor);
        nextBtn_->setMinimumWidth(116);
        nextBtn_->setFixedHeight(34);
        connect(nextBtn_, &QPushButton::clicked, this, [this] {
            if (step_ < 3) {
                setStep(step_ + 1);
            } else {
                applyChosenSettings();
                accept();
            }
        });
        foot->addWidget(nextBtn_);

        bodyLay->addLayout(foot);
        outer->addWidget(body, 1);

        setStep(0);
        retranslateUi();
    }

    bool skippedToDefaults() const { return skipped_; }

    // Служебный экспорт PNG-снимков всех 4 шагов мастера для визуальной проверки
    void saveStepSnapshots(const QString& dir) {
        QDir().mkpath(dir);
        show();
        for (int i = 0; i < 4; ++i) {
            setStep(i);
            repaint();
            grab().save(QDir(dir).filePath(QString("onboarding_step_%1.png").arg(i + 1)));
        }
        hide();
    }

protected:
    void showEvent(QShowEvent* e) override {
        QDialog::showEvent(e);
        HWND hwnd = reinterpret_cast<HWND>(winId());
        if (hwnd) {
            BOOL dark = TRUE;
            DwmSetWindowAttribute(hwnd, 20 /*DWMWA_USE_IMMERSIVE_DARK_MODE*/, &dark, sizeof(dark));
            int corner = 2 /*DWMWCP_ROUND*/;
            DwmSetWindowAttribute(hwnd, 33 /*DWMWA_WINDOW_CORNER_PREFERENCE*/, &corner, sizeof(corner));
            COLORREF borderCol = RGB(36, 40, 48);
            DwmSetWindowAttribute(hwnd, 34 /*DWMWA_BORDER_COLOR*/, &borderCol, sizeof(borderCol));
        }
    }

    void mousePressEvent(QMouseEvent* e) override {
        if (e->button() == Qt::LeftButton && e->position().y() <= 48.0) {
            dragging_ = true;
            dragOffset_ = e->globalPosition().toPoint() - frameGeometry().topLeft();
            e->accept();
            return;
        }
        QDialog::mousePressEvent(e);
    }

    void mouseMoveEvent(QMouseEvent* e) override {
        if (dragging_ && (e->buttons() & Qt::LeftButton)) {
            move(e->globalPosition().toPoint() - dragOffset_);
            e->accept();
            return;
        }
        QDialog::mouseMoveEvent(e);
    }

    void mouseReleaseEvent(QMouseEvent* e) override {
        dragging_ = false;
        QDialog::mouseReleaseEvent(e);
    }

private:
    static QFrame* makeLine(QWidget* parent) {
        auto* f = new QFrame(parent);
        f->setObjectName("Divider");
        return f;
    }

    QWidget* buildStepLanguage(QWidget* parent) {
        auto* w = new QWidget(parent);
        auto* grid = new QGridLayout(w);
        grid->setContentsMargins(0, 2, 0, 2);
        grid->setHorizontalSpacing(10);
        grid->setVerticalSpacing(10);

        for (size_t i = 0; i < i18n::kLanguageOptions.size(); ++i) {
            const auto& opt = i18n::kLanguageOptions[i];
            auto* btn = new QPushButton(QString::fromUtf8(opt.nativeName), w);
            btn->setObjectName("ChoicePill");
            btn->setCheckable(true);
            btn->setCursor(Qt::PointingHandCursor);
            btn->setFixedHeight(36);
            btn->setChecked(settings_.language == opt.code);
            connect(btn, &QPushButton::clicked, this, [this, code = std::string(opt.code), idx = i] {
                settings_.language = code;
                i18n::setLanguage(code);
                for (size_t j = 0; j < langBtns_.size(); ++j) {
                    langBtns_[j]->setChecked(j == idx);
                }
                retranslateUi();
            });
            langBtns_.push_back(btn);
            if (i == 0) {
                grid->addWidget(btn, 0, 0, 1, 2);  // Auto (Windows) на всю ширину сверху
            } else {
                const int r = static_cast<int>((i - 1) / 2) + 1;
                const int c = static_cast<int>((i - 1) % 2);
                grid->addWidget(btn, r, c);
            }
        }
        grid->setRowStretch(5, 1);
        return w;
    }

    QWidget* buildStepSystem(QWidget* parent) {
        auto* w = new QWidget(parent);
        auto* lay = new QVBoxLayout(w);
        lay->setContentsMargins(0, 4, 0, 4);
        lay->setSpacing(14);

        auto addRow = [&](QLabel*& lblOut, ToggleSwitch*& swOut, bool initial, bool withDiv) {
            auto* r = new QHBoxLayout();
            lblOut = new QLabel(w);
            lblOut->setStyleSheet("font-size: 13px; color: #DCE0E8;");
            r->addWidget(lblOut, 1);
            swOut = new ToggleSwitch(initial, w);
            r->addWidget(swOut);
            lay->addLayout(r);
            if (withDiv) lay->addWidget(makeLine(w));
        };

        addRow(lblAutostart_, swAutostart_, settings_.autostartWithWindows, true);
        addRow(lblStartMin_, swStartMin_, settings_.startMinimized, true);
        addRow(lblHideTg_, swHideTg_, settings_.hideTelegramNotifications, false);
        lay->addStretch();
        return w;
    }

    QWidget* buildStepFolder(QWidget* parent) {
        auto* w = new QWidget(parent);
        auto* lay = new QVBoxLayout(w);
        lay->setContentsMargins(0, 6, 0, 4);
        lay->setSpacing(14);

        auto* pathRow = new QHBoxLayout();
        pathRow->setSpacing(8);
        pathEdit_ = new QLineEdit(QString::fromStdString(settings_.outputDir), w);
        pathEdit_->setReadOnly(true);
        pathRow->addWidget(pathEdit_, 1);

        browseBtn_ = new QPushButton(w);
        browseBtn_->setObjectName("ActionPill");
        browseBtn_->setIcon(makeUiIcon(UiIcon::Folder, 14, QColor(175, 182, 194)));
        browseBtn_->setIconSize(QSize(14, 14));
        browseBtn_->setCursor(Qt::PointingHandCursor);
        browseBtn_->setFixedHeight(32);
        connect(browseBtn_, &QPushButton::clicked, this, [this] {
            const QString picked = QFileDialog::getExistingDirectory(
                this, i18n::tr("Папка для записей"), pathEdit_->text());
            if (!picked.isEmpty()) {
                pathEdit_->setText(QDir::toNativeSeparators(picked));
            }
        });
        pathRow->addWidget(browseBtn_);
        lay->addLayout(pathRow);

        lay->addWidget(makeLine(w));

        auto* sortRow = new QHBoxLayout();
        auto* sortCol = new QVBoxLayout();
        sortCol->setSpacing(2);
        lblSortGame_ = new QLabel(w);
        lblSortGame_->setStyleSheet("font-size: 13px; color: #DCE0E8;");
        sortCol->addWidget(lblSortGame_);
        lblSortHint_ = new QLabel(w);
        lblSortHint_->setStyleSheet("font-size: 11px; color: #6E7685;");
        lblSortHint_->setWordWrap(true);
        sortCol->addWidget(lblSortHint_);
        sortRow->addLayout(sortCol, 1);

        swSortGame_ = new ToggleSwitch(settings_.sortByGameFolder, w);
        sortRow->addWidget(swSortGame_);
        lay->addLayout(sortRow);

        lay->addStretch();
        return w;
    }

    QWidget* buildStepAudio(QWidget* parent) {
        auto* w = new QWidget(parent);
        auto* lay = new QVBoxLayout(w);
        lay->setContentsMargins(0, 4, 0, 4);
        lay->setSpacing(12);

        lblMicCap_ = new QLabel(w);
        lblMicCap_->setStyleSheet("font-size: 12px; color: #858D9B;");
        lay->addWidget(lblMicCap_);

        micCombo_ = new QComboBox(w);
        micCombo_->setIconSize(QSize(14, 14));
        populateMicCombo();
        lay->addWidget(micCombo_);

        lay->addWidget(makeLine(w));

        auto* mtRow = new QHBoxLayout();
        auto* mtCol = new QVBoxLayout();
        mtCol->setSpacing(3);
        lblMultiTrack_ = new QLabel(w);
        lblMultiTrack_->setStyleSheet("font-size: 13px; color: #DCE0E8;");
        mtCol->addWidget(lblMultiTrack_);

        lblTracksMap_ = new QLabel(w);
        lblTracksMap_->setStyleSheet("font-size: 11px; color: #6E7685;");
        lblTracksMap_->setWordWrap(true);
        mtCol->addWidget(lblTracksMap_);
        mtRow->addLayout(mtCol, 1);

        swMultiTrack_ = new ToggleSwitch(settings_.multiTrackAudio, w);
        connect(swMultiTrack_, &ToggleSwitch::toggled, this, [this](bool) { updateTracksHint(); });
        mtRow->addWidget(swMultiTrack_);
        lay->addLayout(mtRow);

        lay->addStretch();
        return w;
    }

    void populateMicCombo() {
        if (!micCombo_) return;
        const QString prevData = micCombo_->count() > 0
                                     ? micCombo_->currentData().toString()
                                     : QString::fromStdString(settings_.micAudio.deviceId);
        micCombo_->clear();
        const QIcon icoMic = makeUiIcon(UiIcon::Mic, 14, QColor(165, 173, 186));
        const QIcon icoOff = makeUiIcon(UiIcon::Close, 12, QColor(120, 128, 142));
        const QIcon icoAsio = makeUiIcon(UiIcon::Bolt, 13, QColor(234, 179, 8));

        micCombo_->addItem(icoMic, i18n::tr("По умолчанию — Микрофон (RAW без обработки Windows)"), "default");
        for (const auto& d : WasapiCapture::listDevices(AudioDeviceType::InputCapture)) {
            micCombo_->addItem(icoMic, QString::fromStdString(d.name), QString::fromStdString(d.id));
        }
        for (const auto& d : WasapiCapture::listAsioInputs()) {
            micCombo_->addItem(icoAsio, QString::fromStdString(d.name), QString::fromStdString(d.id));
        }
        micCombo_->addItem(icoOff, i18n::tr("Отключено (Не выбрано)"), "none");

        const int idx = micCombo_->findData(prevData);
        micCombo_->setCurrentIndex(idx >= 0 ? idx : 0);
    }

    void updateTracksHint() {
        if (!lblTracksMap_ || !swMultiTrack_) return;
        lblTracksMap_->setText(swMultiTrack_->isChecked()
                                   ? i18n::tr("1 · Система / Игра   ·   2 · Микрофон   ·   3 · Discord   ·   4 · Доп.")
                                   : i18n::tr("Все каналы записываются в 1 общую дорожку"));
    }

    void setStep(int s) {
        step_ = std::clamp(s, 0, 3);
        if (stack_) stack_->setCurrentIndex(step_);
        if (backBtn_) backBtn_->setVisible(step_ > 0);

        for (int i = 0; i < 4; ++i) {
            if (!stepDots_[i]) continue;
            const char* bg = (i == step_) ? "#EDEDEF" : (i < step_) ? "#4B8BF5" : "rgba(255,255,255,22)";
            stepDots_[i]->setStyleSheet(QString("background-color: %1; border-radius: 2px; border: none;").arg(bg));
        }
        retranslateUi();
    }

    void retranslateUi() {
        if (topSubLbl_) topSubLbl_->setText("·  " + i18n::tr("Быстрая настройка"));
        if (skipBtn_) skipBtn_->setText(i18n::tr("Пропустить (базовые)"));
        if (backBtn_) backBtn_->setText(i18n::tr("Назад"));
        if (nextBtn_) nextBtn_->setText(step_ == 3 ? i18n::tr("Готово") : i18n::tr("Далее"));

        const char* titles[4] = {"Выберите язык", "Запуск и приватность", "Папка для записей", "Звук и дорожки MP4"};
        const char* descs[4] = {
            "Язык интерфейса можно изменить в любой момент в настройках.",
            "Настройте поведение Reliver при включении компьютера и записи экрана.",
            "Укажите, куда сохранять мгновенные повторы, видео и скриншоты.",
            "Выберите основной микрофон и формат аудиодорожек для монтажа.",
        };
        if (stepTitleLbl_) stepTitleLbl_->setText(i18n::tr(titles[step_]));
        if (stepDescLbl_) stepDescLbl_->setText(i18n::tr(descs[step_]));

        if (lblAutostart_) lblAutostart_->setText(i18n::tr("Запускать вместе с Windows"));
        if (lblStartMin_) lblStartMin_->setText(i18n::tr("Запускать свёрнутым в трей"));
        if (lblHideTg_) lblHideTg_->setText(i18n::tr("Скрывать уведомления Telegram на записи"));

        if (browseBtn_) browseBtn_->setText("  " + i18n::tr("Обзор..."));
        if (lblSortGame_) lblSortGame_->setText(i18n::tr("Раскладывать записи по папкам игр"));
        if (lblSortHint_) lblSortHint_->setText(i18n::tr("Автоматически создаёт подпапку с названием игры или «unknown»"));

        if (lblMicCap_) lblMicCap_->setText(i18n::tr("Основной микрофон"));
        if (lblMultiTrack_) lblMultiTrack_->setText(i18n::tr("Записывать на разные дорожки MP4"));
        if (micCombo_ && micCombo_->count() > 0) {
            micCombo_->setItemText(0, i18n::tr("По умолчанию — Микрофон (RAW без обработки Windows)"));
            micCombo_->setItemText(micCombo_->count() - 1, i18n::tr("Отключено (Не выбрано)"));
        }
        updateTracksHint();
    }

    void applyChosenSettings() {
        if (swAutostart_) settings_.autostartWithWindows = swAutostart_->isChecked();
        if (swStartMin_) settings_.startMinimized = swStartMin_->isChecked();
        if (swHideTg_) settings_.hideTelegramNotifications = swHideTg_->isChecked();
        if (pathEdit_ && !pathEdit_->text().isEmpty()) {
            settings_.outputDir = pathEdit_->text().toStdString();
        }
        if (swSortGame_) settings_.sortByGameFolder = swSortGame_->isChecked();
        if (micCombo_) {
            settings_.micAudio.deviceId = micCombo_->currentData().toString().toStdString();
        }
        const bool multi = swMultiTrack_ ? swMultiTrack_->isChecked() : true;
        settings_.multiTrackAudio = multi;
        if (multi) {
            // Базовая раскладка: 1 = Игра/Система, 2 = Микрофон, 3 = Discord, 4 = Доп. источник
            settings_.sysAudio.trackMask = 0x01;
            settings_.micAudio.trackMask = 0x02;
            settings_.chatAudio.trackMask = 0x04;
            settings_.customAudio.trackMask = 0x08;
        } else {
            settings_.sysAudio.trackMask = 0x01;
            settings_.micAudio.trackMask = 0x01;
            settings_.chatAudio.trackMask = 0x01;
            settings_.customAudio.trackMask = 0x01;
        }
        settings_.onboardingCompleted = true;
    }

    void onSkipDefaults() {
        skipped_ = true;
        settings_.multiTrackAudio = true;
        settings_.sysAudio.trackMask = 0x01;
        settings_.micAudio.trackMask = 0x02;
        settings_.chatAudio.trackMask = 0x04;
        settings_.customAudio.trackMask = 0x08;
        settings_.onboardingCompleted = true;
        accept();
    }

    AppSettings& settings_;
    int step_ = 0;
    bool skipped_ = false;
    bool dragging_ = false;
    QPoint dragOffset_;

    QLabel* topSubLbl_ = nullptr;
    QFrame* stepDots_[4] = {};
    QLabel* stepTitleLbl_ = nullptr;
    QLabel* stepDescLbl_ = nullptr;
    QStackedWidget* stack_ = nullptr;
    QPushButton* skipBtn_ = nullptr;
    QPushButton* backBtn_ = nullptr;
    QPushButton* nextBtn_ = nullptr;

    std::vector<QPushButton*> langBtns_;

    QLabel* lblAutostart_ = nullptr;
    ToggleSwitch* swAutostart_ = nullptr;
    QLabel* lblStartMin_ = nullptr;
    ToggleSwitch* swStartMin_ = nullptr;
    QLabel* lblHideTg_ = nullptr;
    ToggleSwitch* swHideTg_ = nullptr;

    QLineEdit* pathEdit_ = nullptr;
    QPushButton* browseBtn_ = nullptr;
    QLabel* lblSortGame_ = nullptr;
    QLabel* lblSortHint_ = nullptr;
    ToggleSwitch* swSortGame_ = nullptr;

    QLabel* lblMicCap_ = nullptr;
    QComboBox* micCombo_ = nullptr;
    QLabel* lblMultiTrack_ = nullptr;
    QLabel* lblTracksMap_ = nullptr;
    ToggleSwitch* swMultiTrack_ = nullptr;
};

}  // namespace reliver
