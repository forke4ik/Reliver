#include "ui/game_overlay.h"
#include "ui/icons.h"

#include <QApplication>
#include <QCursor>
#include <QDateTime>
#include <QDir>
#include <QEasingCurve>
#include <QFileInfo>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QScreen>
#include <QScrollArea>
#include <QStyle>
#include <algorithm>
#include <cmath>

namespace reliver {

namespace {

constexpr int kPanelWidth = 428;
constexpr int kPanelMargin = 16;
constexpr int kFpsCardWidth = 288;
constexpr int kReplayQuickDurations[7] = {30, 60, 120, 180, 300, 600, 900};
const char* kReplayQuickLabels[7] = {"30с", "1м", "2м", "3м", "5м", "10м", "15м"};

const char* kOverlayStyleSheet = R"(
QWidget#GameOverlayRoot {
    background: transparent;
    color: #ECEEF2;
    font-family: "Segoe UI Variable Text", "Segoe UI", sans-serif;
    font-size: 13px;
}

QFrame#OverlayPanel, QFrame#OverlayFpsCard {
    background-color: rgba(12, 14, 18, 248);
    border: 1px solid rgba(255, 255, 255, 28);
    border-radius: 14px;
}

QFrame#OverlayHudPill {
    background-color: rgba(12, 14, 18, 246);
    border: 1px solid rgba(255, 255, 255, 24);
    border-radius: 10px;
}

QFrame#OverlayTabBar {
    background-color: rgb(9, 10, 14);
    border: 1px solid rgba(255, 255, 255, 16);
    border-radius: 9px;
}

QPushButton#OverlayTabBtn {
    background-color: transparent;
    border: none;
    border-radius: 7px;
    padding: 6px 10px;
    color: #858D9B;
    font-size: 12px;
    font-weight: 500;
}
QPushButton#OverlayTabBtn:hover {
    background-color: rgba(255, 255, 255, 11);
    color: #E5E7EB;
}
QPushButton#OverlayTabBtn[active="true"] {
    background-color: rgb(32, 36, 46);
    color: #F5F6F8;
    font-weight: 600;
}

QFrame#OverlayCard {
    background-color: rgb(19, 22, 28);
    border: 1px solid rgba(255, 255, 255, 18);
    border-radius: 11px;
}

QFrame#OverlaySubRow {
    background-color: rgb(13, 15, 20);
    border: 1px solid rgba(255, 255, 255, 14);
    border-radius: 8px;
}

QLabel#OverlaySectionTitle {
    font-size: 13px;
    font-weight: 600;
    color: #ECEEF2;
    border: none;
    padding: 0px;
}

QLabel#OverlayMuted {
    color: #7E8694;
    font-size: 11px;
}

QLabel#OverlayValue {
    color: #E5E7EB;
    font-size: 12px;
    font-weight: 600;
}

QLabel#OverlayBadge, QLabel#OverlayGamePill {
    background-color: rgba(255, 255, 255, 14);
    border: 1px solid rgba(255, 255, 255, 22);
    border-radius: 6px;
    color: #B6BDC9;
    font-size: 10px;
    font-weight: 600;
    padding: 2px 7px;
}

QProgressBar#OverlayBufferBar {
    background-color: rgba(255, 255, 255, 20);
    border: none;
    border-radius: 2px;
}
QProgressBar#OverlayBufferBar::chunk {
    background-color: #E5E7EB;
    border-radius: 2px;
}

QPushButton#OverlayPrimaryBtn {
    background-color: #EDEDEF;
    border: 1px solid #FFFFFF;
    border-radius: 8px;
    padding: 9px 14px;
    color: #0B0C0F;
    font-weight: 600;
    font-size: 12px;
}
QPushButton#OverlayPrimaryBtn:hover {
    background-color: #FFFFFF;
}
QPushButton#OverlayPrimaryBtn:pressed {
    background-color: #D4D7DD;
}

QPushButton#OverlayRecordTile {
    background-color: rgb(25, 28, 36);
    border: 1px solid rgba(255, 255, 255, 22);
    border-radius: 9px;
    padding: 8px 10px;
    color: #ECEEF2;
    font-weight: 600;
    font-size: 12px;
}
QPushButton#OverlayRecordTile:hover {
    background-color: rgb(33, 37, 47);
    border-color: rgba(239, 68, 68, 150);
    color: #FFFFFF;
}
QPushButton#OverlayRecordTile[recording="true"] {
    background-color: #DC2626;
    border: 1px solid #F87171;
    color: #FFFFFF;
}

QPushButton#OverlayActionTile {
    background-color: rgb(24, 27, 34);
    border: 1px solid rgba(255, 255, 255, 20);
    border-radius: 9px;
    padding: 8px 10px;
    color: #DCE0E8;
    font-weight: 600;
    font-size: 12px;
}
QPushButton#OverlayActionTile:hover {
    background-color: rgb(33, 37, 47);
    border-color: rgba(255, 255, 255, 42);
    color: #FFFFFF;
}

QPushButton#OverlayChipBtn {
    background-color: rgb(15, 17, 22);
    border: 1px solid rgba(255, 255, 255, 16);
    border-radius: 7px;
    padding: 5px 7px;
    color: #8A92A0;
    font-size: 11px;
    font-weight: 500;
}
QPushButton#OverlayChipBtn:hover {
    background-color: rgb(25, 29, 37);
    color: #E5E7EB;
}
QPushButton#OverlayChipBtn:checked {
    background-color: rgb(36, 41, 52);
    border-color: rgba(255, 255, 255, 48);
    color: #F5F6F8;
    font-weight: 600;
}

QPushButton#OverlayGhostBtn {
    background-color: rgb(22, 25, 32);
    border: 1px solid rgba(255, 255, 255, 20);
    border-radius: 7px;
    padding: 5px 10px;
    color: #D5D9E2;
    font-size: 11px;
    font-weight: 500;
}
QPushButton#OverlayGhostBtn:hover {
    background-color: rgb(32, 36, 46);
    border-color: rgba(255, 255, 255, 40);
    color: #FFFFFF;
}

QPushButton#OverlayCloseBtn {
    background-color: transparent;
    border: 1px solid rgba(255, 255, 255, 18);
    border-radius: 7px;
    color: #9CA3AF;
    font-weight: 600;
    font-size: 12px;
    min-width: 28px;
    max-width: 28px;
    min-height: 28px;
    max-height: 28px;
}
QPushButton#OverlayCloseBtn:hover {
    background-color: #DC2626;
    border-color: #F87171;
    color: #FFFFFF;
}

QPushButton#OverlayMuteBtn {
    background-color: rgb(22, 25, 32);
    border: 1px solid rgba(255, 255, 255, 18);
    border-radius: 6px;
    color: #D5D9E2;
    font-size: 12px;
    min-width: 26px;
    max-width: 26px;
    min-height: 24px;
    max-height: 24px;
}
QPushButton#OverlayMuteBtn:hover {
    border-color: rgba(255, 255, 255, 42);
}
QPushButton#OverlayMuteBtn:checked {
    background-color: rgba(220, 38, 38, 60);
    border-color: rgba(248, 113, 113, 150);
    color: #FECACA;
}

QPushButton#OverlayClipBtn {
    text-align: left;
    background-color: rgb(13, 15, 20);
    border: 1px solid rgba(255, 255, 255, 15);
    border-radius: 8px;
    padding: 7px 10px;
    color: #D5D9E2;
    font-size: 11px;
    font-weight: 500;
}
QPushButton#OverlayClipBtn:hover {
    background-color: rgb(24, 28, 36);
    border-color: rgba(255, 255, 255, 36);
    color: #FFFFFF;
}

QComboBox {
    background-color: rgb(13, 15, 20);
    border: 1px solid rgba(255, 255, 255, 20);
    border-radius: 8px;
    padding: 6px 10px;
    color: #ECEEF2;
    font-size: 12px;
}
QComboBox:hover, QComboBox:focus {
    border-color: rgba(255, 255, 255, 44);
}
QComboBox::drop-down {
    border: none;
    width: 20px;
}
QComboBox QAbstractItemView {
    background-color: #13161C;
    border: 1px solid #2B303B;
    selection-background-color: #222733;
    selection-color: #FFFFFF;
    color: #E5E7EB;
    padding: 4px;
    outline: 0;
}

QSlider::groove:horizontal {
    height: 4px;
    background: rgba(255, 255, 255, 22);
    border-radius: 2px;
}
QSlider::sub-page:horizontal {
    background: #4B8BF5;
    border-radius: 2px;
}
QSlider::handle:horizontal {
    background: #F3F4F6;
    border: 1px solid rgba(0, 0, 0, 110);
    width: 11px;
    height: 11px;
    margin: -4px 0;
    border-radius: 6px;
}

QScrollArea#OverlayScroll, QWidget#OverlayScrollViewport, QWidget#OverlayBody, QStackedWidget#OverlayTabs {
    border: none;
    background: transparent;
}
QScrollBar:vertical {
    background: transparent;
    width: 5px;
    margin: 2px 0;
}
QScrollBar::handle:vertical {
    background: rgba(255, 255, 255, 38);
    border-radius: 2px;
    min-height: 24px;
}
QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical {
    height: 0px;
}
)";

void setLabelIfChanged(QLabel* lbl, const QString& txt) {
    if (lbl && lbl->text() != txt) lbl->setText(txt);
}

QScrollArea* wrapInTransparentScroll(QWidget* parent, QWidget*& outBody, QVBoxLayout*& outBodyLay) {
    auto* scroll = new QScrollArea(parent);
    scroll->setObjectName("OverlayScroll");
    scroll->setWidgetResizable(true);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->viewport()->setObjectName("OverlayScrollViewport");
    scroll->viewport()->setAutoFillBackground(false);

    outBody = new QWidget(scroll);
    outBody->setObjectName("OverlayBody");
    outBody->setAutoFillBackground(false);
    outBodyLay = new QVBoxLayout(outBody);
    outBodyLay->setContentsMargins(0, 0, 8, 0);
    outBodyLay->setSpacing(9);
    scroll->setWidget(outBody);
    return scroll;
}

const char* kFpsHudStyleSheet = R"(
QWidget#FpsHudRoot {
    background: transparent;
    color: #ECEEF2;
    font-family: "Segoe UI Variable Text", "Segoe UI", sans-serif;
    font-size: 12px;
}
QFrame#OverlayFpsCard {
    background-color: rgba(12, 14, 18, 244);
    border: 1px solid rgba(255, 255, 255, 28);
    border-radius: 12px;
}
QFrame#OverlayFpsCard[pinnedHud="true"] {
    background-color: rgba(10, 12, 16, 212);
    border: 1px solid rgba(255, 255, 255, 20);
    border-radius: 10px;
}
QLabel#OverlayGamePill {
    background-color: rgba(255, 255, 255, 14);
    border: 1px solid rgba(255, 255, 255, 22);
    border-radius: 5px;
    color: #B6BDC9;
    font-size: 10px;
    font-weight: 600;
    padding: 1px 6px;
}
QLabel#OverlayMuted {
    color: #7E8694;
    font-size: 10px;
}
QPushButton#FpsPinBtn {
    background-color: rgba(255, 255, 255, 12);
    border: 1px solid rgba(255, 255, 255, 20);
    border-radius: 6px;
    padding: 2px 7px;
    color: #C5CBD6;
    font-size: 10px;
    font-weight: 600;
}
QPushButton#FpsPinBtn:hover {
    border-color: rgba(255, 255, 255, 42);
    color: #FFFFFF;
}
QPushButton#FpsPinBtn:checked {
    background-color: #262B36;
    border-color: rgba(96, 165, 250, 160);
    color: #FFFFFF;
}
)";

}  // namespace

// ============================================================================
// FpsHudWindow — независимый перетаскиваемый и закрепляемый счётчик FPS
// ============================================================================
FpsHudWindow::FpsHudWindow(QWidget* parent)
    : QWidget(parent, Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint | Qt::Tool) {
    setObjectName("FpsHudRoot");
    setAttribute(Qt::WA_TranslucentBackground, true);
    setAttribute(Qt::WA_NoSystemBackground, true);
    setAttribute(Qt::WA_ShowWithoutActivating, true);

    QFont f = font();
    f.setStyleStrategy(static_cast<QFont::StyleStrategy>(QFont::PreferAntialias | QFont::NoSubpixelAntialias));
    setFont(f);
    setStyleSheet(kFpsHudStyleSheet);

    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(6, 6, 6, 6);
    outer->setSpacing(0);

    card_ = new QFrame(this);
    card_->setObjectName("OverlayFpsCard");
    card_->setFixedWidth(kFpsCardWidth);
    auto* lay = new QVBoxLayout(card_);
    lay->setContentsMargins(14, 11, 14, 10);
    lay->setSpacing(7);

    auto* head = new QHBoxLayout();
    head->setSpacing(6);

    dragGripLbl_ = makeIconLabel(UiIcon::Move, 13, QColor(142, 150, 164), card_);
    dragGripLbl_->setToolTip("Перетащите счётчик FPS в любую точку экрана");
    head->addWidget(dragGripLbl_);

    auto* title = new QLabel("FPS", card_);
    title->setStyleSheet("font-size: 11px; font-weight: 700; letter-spacing: 0.6px; color: #E5E7EB;");
    head->addWidget(title);

    gameBadge_ = new QLabel("Рабочий стол", card_);
    gameBadge_->setObjectName("OverlayGamePill");
    head->addWidget(gameBadge_);
    head->addStretch();

    pinBtn_ = new QPushButton(" Закрепить", card_);
    pinBtn_->setObjectName("FpsPinBtn");
    pinBtn_->setIcon(makeUiIcon(UiIcon::Pin, 11, QColor(175, 182, 194)));
    pinBtn_->setIconSize(QSize(11, 11));
    pinBtn_->setCheckable(true);
    pinBtn_->setCursor(Qt::PointingHandCursor);
    pinBtn_->setToolTip("Закрепить счётчик FPS поверх игры даже когда оверлей Alt+Z закрыт");
    connect(pinBtn_, &QPushButton::toggled, this, [this](bool on) {
        pinned_ = on;
        pinBtn_->setText(on ? " Закреплён" : " Закрепить");
        emit pinToggled(on);
    });
    head->addWidget(pinBtn_);
    lay->addLayout(head);

    auto* metricRow = new QHBoxLayout();
    metricRow->setSpacing(10);

    auto* leftCol = new QHBoxLayout();
    leftCol->setSpacing(5);
    bigValueLbl_ = new QLabel("—", card_);
    bigValueLbl_->setStyleSheet("font-size: 32px; font-weight: 700; color: #7E8694;");
    leftCol->addWidget(bigValueLbl_);
    auto* unit = new QLabel("FPS", card_);
    unit->setStyleSheet("font-size: 11px; font-weight: 600; color: #7E8694; padding-top: 13px;");
    leftCol->addWidget(unit);
    metricRow->addLayout(leftCol);
    metricRow->addStretch();

    auto* rightCol = new QVBoxLayout();
    rightCol->setSpacing(2);
    low1Lbl_ = new QLabel("1% Low: —", card_);
    low1Lbl_->setStyleSheet("font-size: 11px; font-weight: 600; color: #D5D9E2;");
    low1Lbl_->setAlignment(Qt::AlignRight);
    rightCol->addWidget(low1Lbl_);

    frametimeLbl_ = new QLabel("Кадр: — мс", card_);
    frametimeLbl_->setStyleSheet("font-size: 11px; color: #9CA3AF;");
    frametimeLbl_->setAlignment(Qt::AlignRight);
    rightCol->addWidget(frametimeLbl_);

    monitorHzLbl_ = new QLabel("Монитор: 60 Гц", card_);
    monitorHzLbl_->setStyleSheet("font-size: 10px; color: #6E7685;");
    monitorHzLbl_->setAlignment(Qt::AlignRight);
    rightCol->addWidget(monitorHzLbl_);
    metricRow->addLayout(rightCol);
    lay->addLayout(metricRow);

    graph_ = new FpsSparklineWidget(card_);
    lay->addWidget(graph_);

    footerLbl_ = new QLabel("Поток захвата • Кодер 0 к/с (0.0 мс)", card_);
    footerLbl_->setObjectName("OverlayMuted");
    lay->addWidget(footerLbl_);

    dragHintLbl_ = new QLabel("Перетащите в удобное место экрана", card_);
    dragHintLbl_->setStyleSheet("font-size: 10px; color: #7E8694;");
    dragHintLbl_->setAlignment(Qt::AlignCenter);
    lay->addWidget(dragHintLbl_);

    outer->addWidget(card_);
    adjustSize();
    setFixedWidth(kFpsCardWidth + 12);
}

void FpsHudWindow::applyNativeFlags() {
    HWND hwnd = reinterpret_cast<HWND>(winId());
    if (!hwnd) return;
    LONG_PTR ex = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
    if (interactive_) {
        // Режим редактирования (оверлей открыт): можно перетаскивать мышью и нажимать «Закрепить»
        ex = (ex | WS_EX_TOPMOST | WS_EX_TOOLWINDOW) & ~(WS_EX_TRANSPARENT | WS_EX_NOACTIVATE);
    } else {
        // Закреплённый игровой HUD (оверлей закрыт): клики проходят сквозь в игру, фокус не перехватывается
        ex = (ex | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TRANSPARENT | WS_EX_LAYERED);
    }
    SetWindowLongPtrW(hwnd, GWL_EXSTYLE, ex);
    SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_FRAMECHANGED);

    if (!nativeCaptureExcluded_) {
        nativeCaptureExcluded_ = true;
        SetWindowDisplayAffinity(hwnd, 0x00000011 /*WDA_EXCLUDEFROMCAPTURE*/);
    }
}

void FpsHudWindow::setInteractiveMode(bool interactive) {
    interactive_ = interactive;
    dragging_ = false;
    setCursor(interactive ? Qt::OpenHandCursor : Qt::ArrowCursor);
    if (dragGripLbl_) dragGripLbl_->setVisible(interactive);
    if (pinBtn_) pinBtn_->setVisible(interactive);
    if (dragHintLbl_) dragHintLbl_->setVisible(interactive);
    if (card_) {
        const QString propVal = interactive ? "false" : "true";
        if (card_->property("pinnedHud").toString() != propVal) {
            card_->setProperty("pinnedHud", propVal);
            card_->style()->unpolish(card_);
            card_->style()->polish(card_);
        }
    }
    adjustSize();
    if (isVisible()) {
        applyNativeFlags();
    }
}

void FpsHudWindow::setPinnedState(bool pinned) {
    pinned_ = pinned;
    if (pinBtn_) {
        pinBtn_->blockSignals(true);
        pinBtn_->setChecked(pinned);
        pinBtn_->setText(pinned ? " Закреплён" : " Закрепить");
        pinBtn_->blockSignals(false);
    }
}

void FpsHudWindow::setGameBadge(const QString& gameName) {
    const QString clipped = gameName.size() > 16 ? gameName.left(13) + "..." : gameName;
    setLabelIfChanged(gameBadge_, clipped);
}

void FpsHudWindow::updateFps(const GameFpsSnapshot& fpsSnap, const EngineTelemetry& t) {
    const int fpsInt = static_cast<int>(std::round(fpsSnap.fps));
    const int low1Int = static_cast<int>(std::round(fpsSnap.onePercentLow));
    const int hzInt = static_cast<int>(std::round(fpsSnap.monitorHz));

    if (fpsInt > 0) {
        setLabelIfChanged(bigValueLbl_, QString::number(fpsInt));
        const int colState = (fpsInt >= std::min(90, hzInt - 10)) ? 4
                             : (fpsInt >= 55)                     ? 3
                             : (fpsInt >= 30)                     ? 2
                                                                  : 1;
        if (lastColState_ != colState) {
            lastColState_ = colState;
            const char* col = (colState == 4)   ? "#34D399"
                              : (colState == 3) ? "#F3F4F6"
                              : (colState == 2) ? "#FBBF24"
                                                : "#F87171";
            bigValueLbl_->setStyleSheet(QString("font-size: 32px; font-weight: 700; color: %1;").arg(col));
        }
        setLabelIfChanged(low1Lbl_, QString("1% Low: %1 FPS").arg(low1Int));
        setLabelIfChanged(frametimeLbl_, QString("Кадр: %1 мс").arg(fpsSnap.frametimeMs, 0, 'f', 1));
    } else {
        setLabelIfChanged(bigValueLbl_, "—");
        if (lastColState_ != 0) {
            lastColState_ = 0;
            bigValueLbl_->setStyleSheet("font-size: 32px; font-weight: 700; color: #7E8694;");
        }
        setLabelIfChanged(low1Lbl_, "1% Low: —");
        setLabelIfChanged(frametimeLbl_, "Кадр: — мс");
    }
    setLabelIfChanged(monitorHzLbl_, QString("Монитор: %1 Гц").arg(hzInt));
    if (graph_) graph_->setSamples(fpsSnap.history, fpsSnap.monitorHz);

    QString srcLabel;
    if (fpsSnap.hasLiveWindowFps && !fpsSnap.sourceTag.empty()) {
        srcLabel = QString("Игра (%1)").arg(QString::fromStdString(fpsSnap.sourceTag));
    } else if (fpsSnap.etwAccessDenied) {
        srcLabel = "Нет прав ETW";
    } else if (fpsSnap.usingEtw) {
        srcLabel = "ETW • ожидание игры";
    } else {
        srcLabel = "Ожидание 3D-кадров";
    }
    setLabelIfChanged(footerLbl_,
                      QString("%1  •  Запись %2 к/с (%3 мс)")
                          .arg(srcLabel)
                          .arg(static_cast<int>(std::round(t.captureFps)))
                          .arg(t.avgEncodeMs, 0, 'f', 1));
}

void FpsHudWindow::applySavedPosition(int savedX, int savedY, const QRect& fallbackScreenGeom) {
    adjustSize();
    const int w = width();
    const int h = height();

    if (savedX >= 0 && savedY >= 0) {
        // Проверяем, попадает ли сохранённая точка на какой-либо подключённый монитор
        const QPoint probe(savedX + w / 2, savedY + h / 2);
        QScreen* targetScr = QGuiApplication::screenAt(probe);
        if (!targetScr) targetScr = QGuiApplication::primaryScreen();
        if (targetScr) {
            const QRect sg = targetScr->geometry();
            const int cx = std::clamp(savedX, sg.left() + 2, std::max(sg.left() + 2, sg.right() - w - 2));
            const int cy = std::clamp(savedY, sg.top() + 2, std::max(sg.top() + 2, sg.bottom() - h - 2));
            move(cx, cy);
            return;
        }
    }
    const int defX = std::max(fallbackScreenGeom.left() + 12, fallbackScreenGeom.right() - w - 14);
    const int defY = fallbackScreenGeom.top() + 12;
    move(defX, defY);
}

void FpsHudWindow::setOwnerOverlay(void* ownerHwnd) {
    HWND hwnd = reinterpret_cast<HWND>(winId());
    if (!hwnd) return;
    SetWindowLongPtrW(hwnd, GWLP_HWNDPARENT, reinterpret_cast<LONG_PTR>(ownerHwnd));
}

void FpsHudWindow::raiseAboveOverlay() {
    if (!isVisible()) show();
    applyNativeFlags();
    if (HWND hwnd = reinterpret_cast<HWND>(winId())) {
        SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
    }
}

void FpsHudWindow::hideHud() {
    dragging_ = false;
    if (isVisible()) hide();
}

void FpsHudWindow::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    if (!card_) return;
    const QRect r = card_->geometry();
    p.setPen(Qt::NoPen);
    for (int i = 3; i >= 1; --i) {
        const int sp = i * 2;
        p.setBrush(QColor(0, 0, 0, interactive_ ? (16 - i * 3) : (10 - i * 2)));
        p.drawRoundedRect(r.adjusted(-sp, -sp + 1, sp, sp + 2), 16 + i, 16 + i);
    }
}

void FpsHudWindow::mousePressEvent(QMouseEvent* event) {
    if (interactive_ && event->button() == Qt::LeftButton) {
        dragging_ = true;
        dragOffset_ = event->globalPosition().toPoint() - frameGeometry().topLeft();
        setCursor(Qt::ClosedHandCursor);
        event->accept();
        return;
    }
    QWidget::mousePressEvent(event);
}

void FpsHudWindow::mouseMoveEvent(QMouseEvent* event) {
    if (dragging_ && interactive_) {
        const QPoint gp = event->globalPosition().toPoint();
        QPoint next = gp - dragOffset_;
        QScreen* scr = QGuiApplication::screenAt(gp);
        if (!scr) scr = QGuiApplication::primaryScreen();
        if (scr) {
            const QRect sg = scr->geometry();
            next.setX(std::clamp(next.x(), sg.left() + 2, std::max(sg.left() + 2, sg.right() - width() - 2)));
            next.setY(std::clamp(next.y(), sg.top() + 2, std::max(sg.top() + 2, sg.bottom() - height() - 2)));
        }
        move(next);
        event->accept();
        return;
    }
    QWidget::mouseMoveEvent(event);
}

void FpsHudWindow::mouseReleaseEvent(QMouseEvent* event) {
    if (dragging_ && event->button() == Qt::LeftButton) {
        dragging_ = false;
        setCursor(Qt::OpenHandCursor);
        emit positionChanged(x(), y());
        event->accept();
        return;
    }
    QWidget::mouseReleaseEvent(event);
}

void FpsHudWindow::keyPressEvent(QKeyEvent* event) {
    if (event->key() == Qt::Key_Escape) {
        emit escapePressed();
        event->accept();
        return;
    }
    QWidget::keyPressEvent(event);
}

GameOverlay::GameOverlay(QWidget* parent)
    : QWidget(parent, Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint | Qt::Tool) {
    setObjectName("GameOverlayRoot");
    setAttribute(Qt::WA_TranslucentBackground, true);
    setAttribute(Qt::WA_NoSystemBackground, true);
    setFocusPolicy(Qt::StrongFocus);
    // Отключаем ClearType-субпиксельное сглаживание на полупрозрачном layered-окне:
    // на Windows + Qt6 DirectWrite это полностью убирает цветные/белые субпиксельные артефакты на жирном шрифте.
    QFont f = font();
    f.setStyleStrategy(static_cast<QFont::StyleStrategy>(QFont::PreferAntialias | QFont::NoSubpixelAntialias));
    setFont(f);
    setStyleSheet(kOverlayStyleSheet);

    fpsHud_ = new FpsHudWindow(nullptr);
    connect(fpsHud_, &FpsHudWindow::pinToggled, this, [this](bool pinned) {
        fpsPinned_ = pinned;
        if (widFpsPinSwitch_) {
            widFpsPinSwitch_->blockSignals(true);
            widFpsPinSwitch_->setChecked(pinned);
            widFpsPinSwitch_->blockSignals(false);
        }
        emit fpsPinnedToggled(pinned);
        showInlineFeedback(pinned ? "Счётчик FPS закреплён поверх игр (виден даже без Alt+Z)"
                                  : "Счётчик FPS будет показываться только внутри Alt+Z");
    });
    connect(fpsHud_, &FpsHudWindow::positionChanged, this, [this](int x, int y) {
        savedFpsX_ = x;
        savedFpsY_ = y;
        emit fpsPositionChanged(x, y);
    });
    connect(fpsHud_, &FpsHudWindow::escapePressed, this, [this] { closeOverlay(); });

    buildUi();

    slideAnim_ = new QVariantAnimation(this);
    connect(slideAnim_, &QVariantAnimation::valueChanged, this, [this](const QVariant& v) {
        animProgress_ = v.toDouble();
        layoutFloatingWidgets();
        update();
    });
    connect(slideAnim_, &QVariantAnimation::finished, this, [this] {
        if (!isOpen_) {
            if (fpsHud_) fpsHud_->setOwnerOverlay(nullptr);
            hide();
            restorePreviousForeground();
            syncFpsHudState();
        }
    });

    feedbackHideTimer_ = new QTimer(this);
    feedbackHideTimer_->setSingleShot(true);
    connect(feedbackHideTimer_, &QTimer::timeout, this, [this] {
        if (feedbackBanner_) feedbackBanner_->setVisible(false);
    });
}

GameOverlay::~GameOverlay() {
    fpsMonitor_.stop();
    delete fpsHud_;
    fpsHud_ = nullptr;
}

void GameOverlay::buildUi() {
    // --- 1. Верхний компактный HUD-блок поверх затемнённой части экрана ---
    hudPill_ = new QFrame(this);
    hudPill_->setObjectName("OverlayHudPill");
    auto* hudLay = new QHBoxLayout(hudPill_);
    hudLay->setContentsMargins(14, 8, 14, 8);
    hudLay->setSpacing(10);

    hudStatusDot_ = new QLabel("●", hudPill_);
    hudStatusDot_->setStyleSheet("color: #10B981; font-size: 11px; font-weight: 700;");
    hudLay->addWidget(hudStatusDot_);

    hudStatusLabel_ = new QLabel("Буфер 00:00", hudPill_);
    hudStatusLabel_->setStyleSheet("color: #ECEEF2; font-size: 12px; font-weight: 600;");
    hudLay->addWidget(hudStatusLabel_);

    auto addSep = [&] {
        auto* sep = new QLabel("·", hudPill_);
        sep->setStyleSheet("color: rgba(255, 255, 255, 55); font-size: 13px;");
        hudLay->addWidget(sep);
    };

    addSep();
    hudStreamLabel_ = new QLabel("H264 · 1080p · 60 FPS · 30 Mbps", hudPill_);
    hudStreamLabel_->setStyleSheet("color: #B6BDC9; font-size: 11px; font-weight: 500;");
    hudLay->addWidget(hudStreamLabel_);

    addSep();
    hudPerfLabel_ = new QLabel("60 к/с · 0.0 мс", hudPill_);
    hudPerfLabel_->setStyleSheet("color: #8A92A0; font-size: 11px; font-weight: 500;");
    hudLay->addWidget(hudPerfLabel_);

    addSep();
    hudHintLabel_ = new QLabel("Alt+Z / Esc — скрыть", hudPill_);
    hudHintLabel_->setStyleSheet("color: #6E7685; font-size: 11px;");
    hudLay->addWidget(hudHintLabel_);
    hudPill_->adjustSize();

    // --- 2. Левая матовая панель управления с 3 вкладками ---
    panel_ = new QFrame(this);
    panel_->setObjectName("OverlayPanel");

    auto* panelOuter = new QVBoxLayout(panel_);
    panelOuter->setContentsMargins(14, 14, 14, 11);
    panelOuter->setSpacing(9);

    // Заголовок панели
    auto* headRow = new QHBoxLayout();
    headRow->setSpacing(8);
    auto* logoIcon = new QLabel(panel_);
    logoIcon->setPixmap(makeReliverLogoPixmap(21));
    headRow->addWidget(logoIcon);

    auto* logoTxt = new QLabel("Reliver", panel_);
    logoTxt->setStyleSheet("font-size: 16px; font-weight: 600; color: #F3F4F6; letter-spacing: 0.1px;");
    headRow->addWidget(logoTxt);
    headRow->addStretch();

    auto* openWinBtn = new QPushButton("  Окно", panel_);
    openWinBtn->setObjectName("OverlayGhostBtn");
    openWinBtn->setIcon(makeUiIcon(UiIcon::Window, 13, QColor(175, 182, 194)));
    openWinBtn->setIconSize(QSize(13, 13));
    openWinBtn->setCursor(Qt::PointingHandCursor);
    openWinBtn->setToolTip("Открыть полное окно Reliver");
    connect(openWinBtn, &QPushButton::clicked, this, [this] {
        closeOverlay(true);
        emit openMainWindowRequested();
    });
    headRow->addWidget(openWinBtn);

    auto* closeBtn = new QPushButton("", panel_);
    closeBtn->setObjectName("OverlayCloseBtn");
    closeBtn->setIcon(makeUiIcon(UiIcon::Close, 12, QColor(175, 182, 194)));
    closeBtn->setIconSize(QSize(12, 12));
    closeBtn->setCursor(Qt::PointingHandCursor);
    closeBtn->setToolTip("Закрыть оверлей (Esc / Alt+Z)");
    connect(closeBtn, &QPushButton::clicked, this, [this] { closeOverlay(); });
    headRow->addWidget(closeBtn);
    panelOuter->addLayout(headRow);

    // Переключатель 3 вкладок: Панель / Настройки / Виджеты
    auto* tabBar = new QFrame(panel_);
    tabBar->setObjectName("OverlayTabBar");
    auto* tabLay = new QHBoxLayout(tabBar);
    tabLay->setContentsMargins(3, 3, 3, 3);
    tabLay->setSpacing(3);

    const UiIcon tabIcons[3] = {UiIcon::Dashboard, UiIcon::Sliders, UiIcon::Widgets};
    const char* tabTitles[3] = {"  Панель", "  Настройки", "  Виджеты"};
    for (int i = 0; i < 3; ++i) {
        auto* tb = new QPushButton(tabTitles[i], tabBar);
        tb->setObjectName("OverlayTabBtn");
        tb->setIcon(makeUiIcon(tabIcons[i], 13, QColor(156, 163, 175)));
        tb->setIconSize(QSize(13, 13));
        tb->setCursor(Qt::PointingHandCursor);
        connect(tb, &QPushButton::clicked, this, [this, i] { switchTab(i); });
        tabBtns_[i] = tb;
        tabLay->addWidget(tb, 1);
    }
    panelOuter->addWidget(tabBar);

    // Встроенный баннер обратной связи
    feedbackBanner_ = new QLabel(panel_);
    feedbackBanner_->setWordWrap(true);
    feedbackBanner_->setVisible(false);
    panelOuter->addWidget(feedbackBanner_);

    // Стек вкладок
    tabStack_ = new QStackedWidget(panel_);
    tabStack_->setObjectName("OverlayTabs");
    tabStack_->addWidget(buildTabDashboard(tabStack_));
    tabStack_->addWidget(buildTabQuickSettings(tabStack_));
    tabStack_->addWidget(buildTabWidgetsConfig(tabStack_));
    panelOuter->addWidget(tabStack_, 1);

    // Нижняя подсказка
    footerHintLbl_ = new QLabel("Alt+Z или Esc — вернуться в игру  •  Оверлей скрыт от записи", panel_);
    footerHintLbl_->setObjectName("OverlayMuted");
    footerHintLbl_->setAlignment(Qt::AlignCenter);
    panelOuter->addWidget(footerHintLbl_);

    switchTab(0);
}

QWidget* GameOverlay::buildTabDashboard(QWidget* parent) {
    QWidget* body = nullptr;
    QVBoxLayout* bodyLay = nullptr;
    QScrollArea* scroll = wrapInTransparentScroll(parent, body, bodyLay);

    // === Виджет 1: Мгновенный повтор ===
    replayCard_ = new QFrame(body);
    replayCard_->setObjectName("OverlayCard");
    auto* repLay = new QVBoxLayout(replayCard_);
    repLay->setContentsMargins(13, 11, 13, 11);
    repLay->setSpacing(8);

    auto* repHead = new QHBoxLayout();
    auto* repTitle = new QLabel("Мгновенный повтор", replayCard_);
    repTitle->setObjectName("OverlaySectionTitle");
    repHead->addWidget(repTitle);
    repHead->addStretch();

    replayStateLbl_ = new QLabel("● Активен", replayCard_);
    replayStateLbl_->setStyleSheet("color: #10B981; font-size: 11px; font-weight: 600;");
    repHead->addWidget(replayStateLbl_);

    replaySwitch_ = new ToggleSwitch(true, replayCard_);
    connect(replaySwitch_, &ToggleSwitch::toggled, this, &GameOverlay::replayToggled);
    repHead->addWidget(replaySwitch_);
    repLay->addLayout(repHead);

    auto* bufRow = new QHBoxLayout();
    bufferTimeLbl_ = new QLabel("0:00", replayCard_);
    bufferTimeLbl_->setStyleSheet("font-size: 21px; font-weight: 700; color: #F3F4F6;");
    bufRow->addWidget(bufferTimeLbl_);

    bufferMetaLbl_ = new QLabel("/ 2:00  ·  0.0 МБ", replayCard_);
    bufferMetaLbl_->setStyleSheet("color: #7E8694; font-size: 12px; padding-top: 3px;");
    bufRow->addWidget(bufferMetaLbl_);
    bufRow->addStretch();
    repLay->addLayout(bufRow);

    bufferBar_ = new QProgressBar(replayCard_);
    bufferBar_->setObjectName("OverlayBufferBar");
    bufferBar_->setRange(0, 1000);
    bufferBar_->setValue(0);
    bufferBar_->setTextVisible(false);
    bufferBar_->setFixedHeight(4);
    repLay->addWidget(bufferBar_);

    saveReplayBtn_ = new QPushButton("  Сохранить повтор  ·  Alt+F10", replayCard_);
    saveReplayBtn_->setObjectName("OverlayPrimaryBtn");
    saveReplayBtn_->setIcon(makeUiIcon(UiIcon::Replay, 15, QColor(11, 12, 15)));
    saveReplayBtn_->setIconSize(QSize(15, 15));
    saveReplayBtn_->setCursor(Qt::PointingHandCursor);
    saveReplayBtn_->setMinimumHeight(36);
    connect(saveReplayBtn_, &QPushButton::clicked, this, &GameOverlay::saveReplayRequested);
    repLay->addWidget(saveReplayBtn_);
    bodyLay->addWidget(replayCard_);

    // === Виджет 2: Обычная запись и Скриншот ===
    actionsRowWidget_ = new QWidget(body);
    actionsRowWidget_->setObjectName("OverlayBody");
    auto* tileRow = new QHBoxLayout(actionsRowWidget_);
    tileRow->setContentsMargins(0, 0, 0, 0);
    tileRow->setSpacing(9);

    recordTileBtn_ = new QPushButton("  Запись\nAlt+F9", actionsRowWidget_);
    recordTileBtn_->setObjectName("OverlayRecordTile");
    recordTileBtn_->setIcon(makeUiIcon(UiIcon::Record, 15, QColor(239, 68, 68)));
    recordTileBtn_->setIconSize(QSize(15, 15));
    recordTileBtn_->setCursor(Qt::PointingHandCursor);
    recordTileBtn_->setMinimumHeight(50);
    connect(recordTileBtn_, &QPushButton::clicked, this, &GameOverlay::recordToggled);
    tileRow->addWidget(recordTileBtn_, 1);

    screenshotTileBtn_ = new QPushButton("  Скриншот\nAlt+F1", actionsRowWidget_);
    screenshotTileBtn_->setObjectName("OverlayActionTile");
    screenshotTileBtn_->setIcon(makeUiIcon(UiIcon::Camera, 15, QColor(175, 182, 194)));
    screenshotTileBtn_->setIconSize(QSize(15, 15));
    screenshotTileBtn_->setCursor(Qt::PointingHandCursor);
    screenshotTileBtn_->setMinimumHeight(50);
    connect(screenshotTileBtn_, &QPushButton::clicked, this, &GameOverlay::screenshotRequested);
    tileRow->addWidget(screenshotTileBtn_, 1);
    bodyLay->addWidget(actionsRowWidget_);

    // === Виджет 3: Источник захвата, Приватность и Папка игры ===
    sourceCard_ = new QFrame(body);
    sourceCard_->setObjectName("OverlayCard");
    auto* srcLay = new QVBoxLayout(sourceCard_);
    srcLay->setContentsMargins(13, 10, 13, 10);
    srcLay->setSpacing(7);

    auto* srcHead = new QHBoxLayout();
    srcHead->setSpacing(5);
    auto* srcTitle = new QLabel("Источник захвата", sourceCard_);
    srcTitle->setObjectName("OverlaySectionTitle");
    srcHead->addWidget(srcTitle);
    srcHead->addStretch();

    srcHead->addWidget(makeIconLabel(UiIcon::Folder, 13, QColor(142, 150, 164), sourceCard_));
    gameFolderBadgeLbl_ = new QLabel("unknown", sourceCard_);
    gameFolderBadgeLbl_->setObjectName("OverlayGamePill");
    gameFolderBadgeLbl_->setToolTip("Подпапка для сохранения записей текущей игры");
    srcHead->addWidget(gameFolderBadgeLbl_);

    auto* refreshWinBtn = new QPushButton("", sourceCard_);
    refreshWinBtn->setObjectName("OverlayGhostBtn");
    refreshWinBtn->setIcon(makeUiIcon(UiIcon::Refresh, 13, QColor(165, 173, 186)));
    refreshWinBtn->setIconSize(QSize(13, 13));
    refreshWinBtn->setFixedSize(28, 24);
    refreshWinBtn->setCursor(Qt::PointingHandCursor);
    refreshWinBtn->setToolTip("Обновить список открытых окон");
    connect(refreshWinBtn, &QPushButton::clicked, this, &GameOverlay::refreshWindowsRequested);
    srcHead->addWidget(refreshWinBtn);
    srcLay->addLayout(srcHead);

    sourceCombo_ = new QComboBox(sourceCard_);
    sourceCombo_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    sourceCombo_->setMinimumContentsLength(16);
    sourceCombo_->setIconSize(QSize(14, 14));
    connect(sourceCombo_, &QComboBox::currentIndexChanged, this, [this] {
        if (!sourceCombo_) return;
        const QString key = sourceCombo_->currentData().toString();
        if (!key.isEmpty()) emit videoSourceSelected(key);
    });
    srcLay->addWidget(sourceCombo_);

    auto* privRow = new QHBoxLayout();
    privRow->setSpacing(6);
    privRow->addWidget(makeIconLabel(UiIcon::Shield, 14, QColor(142, 150, 164), sourceCard_));
    auto* privLbl = new QLabel("Скрывать уведомления Telegram", sourceCard_);
    privLbl->setStyleSheet("font-size: 12px; color: #D5D9E2;");
    privRow->addWidget(privLbl, 1);
    privacyTelegramSwitch_ = new ToggleSwitch(false, sourceCard_);
    connect(privacyTelegramSwitch_, &ToggleSwitch::toggled, this, &GameOverlay::privacyTelegramToggled);
    privRow->addWidget(privacyTelegramSwitch_);
    srcLay->addLayout(privRow);
    bodyLay->addWidget(sourceCard_);

    // === Виджет 4: Быстрый аудиомикшер ===
    mixerCard_ = new QFrame(body);
    mixerCard_->setObjectName("OverlayCard");
    auto* audLay = new QVBoxLayout(mixerCard_);
    audLay->setContentsMargins(13, 10, 13, 10);
    audLay->setSpacing(6);

    auto* audHead = new QHBoxLayout();
    auto* audTitle = new QLabel("Аудиоканалы", mixerCard_);
    audTitle->setObjectName("OverlaySectionTitle");
    audHead->addWidget(audTitle);
    audHead->addStretch();
    audLay->addLayout(audHead);

    const UiIcon chIcons[3] = {UiIcon::Speaker, UiIcon::Mic, UiIcon::Chat};
    const char* chTitles[3] = {"Система / Игра", "Микрофон", "Discord / Связь"};
    for (int c = 0; c < 3; ++c) {
        auto* rowBox = new QFrame(mixerCard_);
        rowBox->setObjectName("OverlaySubRow");
        auto* rLay = new QVBoxLayout(rowBox);
        rLay->setContentsMargins(9, 6, 9, 6);
        rLay->setSpacing(5);

        auto* top = new QHBoxLayout();
        top->setSpacing(6);
        top->addWidget(makeIconLabel(chIcons[c], 13, QColor(142, 150, 164), rowBox));
        auto* nameLbl = new QLabel(chTitles[c], rowBox);
        nameLbl->setStyleSheet("font-size: 11px; font-weight: 500; color: #E5E7EB;");
        nameLbl->setMinimumWidth(104);
        top->addWidget(nameLbl);

        audioRows_[c].muteBtn = new QPushButton("", rowBox);
        audioRows_[c].muteBtn->setObjectName("OverlayMuteBtn");
        audioRows_[c].muteBtn->setIcon(makeUiIcon(UiIcon::Speaker, 13, QColor(165, 173, 186)));
        audioRows_[c].muteBtn->setIconSize(QSize(13, 13));
        audioRows_[c].muteBtn->setCheckable(true);
        audioRows_[c].muteBtn->setCursor(Qt::PointingHandCursor);
        connect(audioRows_[c].muteBtn, &QPushButton::toggled, this, [this, c](bool muted) {
            audioRows_[c].muteBtn->setIcon(makeUiIcon(
                muted ? UiIcon::SpeakerMuted : UiIcon::Speaker, 13,
                muted ? QColor(239, 68, 68) : QColor(165, 173, 186)));
            emit audioMuteToggled(c, muted);
        });
        top->addWidget(audioRows_[c].muteBtn);

        audioRows_[c].volumeSlider = new QSlider(Qt::Horizontal, rowBox);
        audioRows_[c].volumeSlider->setRange(0, 150);
        audioRows_[c].volumeSlider->setValue(100);
        connect(audioRows_[c].volumeSlider, &QSlider::valueChanged, this, [this, c](int val) {
            if (audioRows_[c].volLabel) audioRows_[c].volLabel->setText(QString("%1%").arg(val));
            emit audioVolumeChanged(c, val);
        });
        top->addWidget(audioRows_[c].volumeSlider, 1);

        audioRows_[c].volLabel = new QLabel("100%", rowBox);
        audioRows_[c].volLabel->setObjectName("OverlayMuted");
        audioRows_[c].volLabel->setFixedWidth(34);
        audioRows_[c].volLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        top->addWidget(audioRows_[c].volLabel);
        rLay->addLayout(top);

        audioRows_[c].meter = new AudioMeterBar(rowBox);
        rLay->addWidget(audioRows_[c].meter);
        audLay->addWidget(rowBox);
    }
    bodyLay->addWidget(mixerCard_);

    // === Виджет 5: Фильтры звука (ползунки раскрываются только при включении) ===
    audioFxCard_ = new QFrame(body);
    audioFxCard_->setObjectName("OverlayCard");
    auto* fxLay = new QVBoxLayout(audioFxCard_);
    fxLay->setContentsMargins(13, 10, 13, 10);
    fxLay->setSpacing(7);

    auto* fxHead = new QHBoxLayout();
    auto* fxTitle = new QLabel("Обработка голоса", audioFxCard_);
    fxTitle->setObjectName("OverlaySectionTitle");
    fxHead->addWidget(fxTitle);
    fxHead->addStretch();
    fxClipGrBadge_ = new QLabel("Активен", audioFxCard_);
    fxClipGrBadge_->setObjectName("OverlayGamePill");
    fxHead->addWidget(fxClipGrBadge_);
    fxLay->addLayout(fxHead);

    // Антиклиппинг
    auto* clipRow = new QFrame(audioFxCard_);
    clipRow->setObjectName("OverlaySubRow");
    auto* clipLay = new QVBoxLayout(clipRow);
    clipLay->setContentsMargins(9, 6, 9, 6);
    clipLay->setSpacing(5);
    auto* clipTop = new QHBoxLayout();
    clipTop->setSpacing(6);
    clipTop->addWidget(makeIconLabel(UiIcon::Shield, 13, QColor(142, 150, 164), clipRow));
    auto* clipLbl = new QLabel("Защита от клиппинга", clipRow);
    clipLbl->setStyleSheet("font-size: 11px; font-weight: 500; color: #E5E7EB;");
    clipTop->addWidget(clipLbl, 1);
    fxClipGuardSwitch_ = new ToggleSwitch(true, clipRow);
    clipTop->addWidget(fxClipGuardSwitch_);
    clipLay->addLayout(clipTop);

    fxClipSlRowWidget_ = new QWidget(clipRow);
    auto* clipSlRow = new QHBoxLayout(fxClipSlRowWidget_);
    clipSlRow->setContentsMargins(0, 0, 0, 0);
    clipSlRow->setSpacing(6);
    auto* ceilCap = new QLabel("Потолок:", fxClipSlRowWidget_);
    ceilCap->setObjectName("OverlayMuted");
    clipSlRow->addWidget(ceilCap);
    fxClipCeilingSlider_ = new QSlider(Qt::Horizontal, fxClipSlRowWidget_);
    fxClipCeilingSlider_->setRange(-120, -5);
    fxClipCeilingSlider_->setValue(-15);
    clipSlRow->addWidget(fxClipCeilingSlider_, 1);
    fxClipCeilingVal_ = new QLabel("-1.5 dB", fxClipSlRowWidget_);
    fxClipCeilingVal_->setObjectName("OverlayValue");
    fxClipCeilingVal_->setFixedWidth(50);
    fxClipCeilingVal_->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    clipSlRow->addWidget(fxClipCeilingVal_);
    clipLay->addWidget(fxClipSlRowWidget_);
    fxLay->addWidget(clipRow);

    auto emitClipFx = [this] {
        const bool on = fxClipGuardSwitch_->isChecked();
        if (fxClipSlRowWidget_) fxClipSlRowWidget_->setVisible(on);
        const float ceilDb = fxClipCeilingSlider_->value() / 10.0f;
        if (fxClipCeilingVal_) fxClipCeilingVal_->setText(QString("%1 dB").arg(ceilDb, 0, 'f', 1));
        emit micClipGuardChanged(on, ceilDb);
    };
    connect(fxClipGuardSwitch_, &ToggleSwitch::toggled, this, emitClipFx);
    connect(fxClipCeilingSlider_, &QSlider::valueChanged, this, emitClipFx);

    // Noise Gate
    auto* gateRow = new QFrame(audioFxCard_);
    gateRow->setObjectName("OverlaySubRow");
    auto* gateLay = new QVBoxLayout(gateRow);
    gateLay->setContentsMargins(9, 6, 9, 6);
    gateLay->setSpacing(5);
    auto* gateTop = new QHBoxLayout();
    gateTop->setSpacing(6);
    gateTop->addWidget(makeIconLabel(UiIcon::Mic, 13, QColor(142, 150, 164), gateRow));
    auto* gateLbl = new QLabel("Подавление шума", gateRow);
    gateLbl->setStyleSheet("font-size: 11px; font-weight: 500; color: #E5E7EB;");
    gateTop->addWidget(gateLbl, 1);
    fxNoiseGateSwitch_ = new ToggleSwitch(false, gateRow);
    gateTop->addWidget(fxNoiseGateSwitch_);
    gateLay->addLayout(gateTop);

    fxGateSlRowWidget_ = new QWidget(gateRow);
    fxGateSlRowWidget_->setVisible(false);
    auto* gateSlRow = new QHBoxLayout(fxGateSlRowWidget_);
    gateSlRow->setContentsMargins(0, 0, 0, 0);
    gateSlRow->setSpacing(6);
    auto* gateCap = new QLabel("Порог:", fxGateSlRowWidget_);
    gateCap->setObjectName("OverlayMuted");
    gateSlRow->addWidget(gateCap);
    fxGateOpenSlider_ = new QSlider(Qt::Horizontal, fxGateSlRowWidget_);
    fxGateOpenSlider_->setRange(-70, 0);
    fxGateOpenSlider_->setValue(-26);
    gateSlRow->addWidget(fxGateOpenSlider_, 1);
    fxGateOpenVal_ = new QLabel("-26 dB", fxGateSlRowWidget_);
    fxGateOpenVal_->setObjectName("OverlayValue");
    fxGateOpenVal_->setFixedWidth(50);
    fxGateOpenVal_->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    gateSlRow->addWidget(fxGateOpenVal_);
    gateLay->addWidget(fxGateSlRowWidget_);
    fxLay->addWidget(gateRow);

    auto emitGateFx = [this] {
        const bool on = fxNoiseGateSwitch_->isChecked();
        if (fxGateSlRowWidget_) fxGateSlRowWidget_->setVisible(on);
        const float openDb = static_cast<float>(fxGateOpenSlider_->value());
        if (fxGateOpenVal_) fxGateOpenVal_->setText(QString("%1 dB").arg(static_cast<int>(openDb)));
        emit micNoiseGateChanged(on, openDb);
    };
    connect(fxNoiseGateSwitch_, &ToggleSwitch::toggled, this, emitGateFx);
    connect(fxGateOpenSlider_, &QSlider::valueChanged, this, emitGateFx);
    bodyLay->addWidget(audioFxCard_);

    // === Виджет 6: Подробная статистика кодирования и буфера ===
    statsCard_ = new QFrame(body);
    statsCard_->setObjectName("OverlayCard");
    auto* stLay = new QVBoxLayout(statsCard_);
    stLay->setContentsMargins(13, 10, 13, 10);
    stLay->setSpacing(6);
    auto* stTitle = new QLabel("Статистика кодирования", statsCard_);
    stTitle->setObjectName("OverlaySectionTitle");
    stLay->addWidget(stTitle);

    auto* stGrid = new QGridLayout();
    stGrid->setHorizontalSpacing(10);
    stGrid->setVerticalSpacing(5);
    auto addStatCell = [&](int r, int c, const QString& cap, QLabel*& valOut) {
        auto* box = new QFrame(statsCard_);
        box->setObjectName("OverlaySubRow");
        auto* bl = new QVBoxLayout(box);
        bl->setContentsMargins(8, 5, 8, 5);
        bl->setSpacing(1);
        auto* cl = new QLabel(cap, box);
        cl->setObjectName("OverlayMuted");
        bl->addWidget(cl);
        valOut = new QLabel("—", box);
        valOut->setObjectName("OverlayValue");
        bl->addWidget(valOut);
        stGrid->addWidget(box, r, c);
    };
    addStatCell(0, 0, "Кодировщик", statEncVal_);
    addStatCell(0, 1, "Пропуск кадров", statDropVal_);
    addStatCell(1, 0, "Задержка кадра", statLatVal_);
    addStatCell(1, 1, "Буфер в ОЗУ", statMemVal_);
    stLay->addLayout(stGrid);
    bodyLay->addWidget(statsCard_);

    // === Виджет 7: Последние файлы (по всем подпапкам игр) ===
    recentCard_ = new QFrame(body);
    recentCard_->setObjectName("OverlayCard");
    auto* galLay = new QVBoxLayout(recentCard_);
    galLay->setContentsMargins(13, 10, 13, 10);
    galLay->setSpacing(6);

    auto* galHead = new QHBoxLayout();
    auto* galTitle = new QLabel("Последние файлы", recentCard_);
    galTitle->setObjectName("OverlaySectionTitle");
    galHead->addWidget(galTitle);
    galHead->addStretch();

    auto* openDirBtn = new QPushButton("  Папка", recentCard_);
    openDirBtn->setObjectName("OverlayGhostBtn");
    openDirBtn->setIcon(makeUiIcon(UiIcon::FolderOpen, 13, QColor(165, 173, 186)));
    openDirBtn->setIconSize(QSize(13, 13));
    openDirBtn->setCursor(Qt::PointingHandCursor);
    connect(openDirBtn, &QPushButton::clicked, this, [this] {
        closeOverlay(true);
        emit openOutputFolderRequested();
    });
    galHead->addWidget(openDirBtn);
    galLay->addLayout(galHead);

    recentFilesLay_ = new QVBoxLayout();
    recentFilesLay_->setSpacing(5);
    galLay->addLayout(recentFilesLay_);
    bodyLay->addWidget(recentCard_);

    bodyLay->addStretch();
    return scroll;
}

QWidget* GameOverlay::buildTabQuickSettings(QWidget* parent) {
    QWidget* body = nullptr;
    QVBoxLayout* bodyLay = nullptr;
    QScrollArea* scroll = wrapInTransparentScroll(parent, body, bodyLay);

    // 1. Быстрый выбор длины буфера повтора
    auto* durCard = new QFrame(body);
    durCard->setObjectName("OverlayCard");
    auto* durLay = new QVBoxLayout(durCard);
    durLay->setContentsMargins(13, 10, 13, 10);
    durLay->setSpacing(7);
    auto* durTitle = new QLabel("Длина мгновенного повтора", durCard);
    durTitle->setObjectName("OverlaySectionTitle");
    durLay->addWidget(durTitle);

    auto* durRow = new QHBoxLayout();
    durRow->setSpacing(4);
    for (int i = 0; i < 7; ++i) {
        auto* b = new QPushButton(kReplayQuickLabels[i], durCard);
        b->setObjectName("OverlayChipBtn");
        b->setCheckable(true);
        b->setCursor(Qt::PointingHandCursor);
        const int sec = kReplayQuickDurations[i];
        connect(b, &QPushButton::clicked, this, [this, i, sec] {
            for (int k = 0; k < 7; ++k) {
                if (qsReplayDurBtns_[k]) qsReplayDurBtns_[k]->setChecked(k == i);
            }
            emit replayDurationChanged(sec);
            showInlineFeedback(QString("Длина повтора: %1").arg(kReplayQuickLabels[i]));
        });
        qsReplayDurBtns_[i] = b;
        durRow->addWidget(b, 1);
    }
    durLay->addLayout(durRow);
    bodyLay->addWidget(durCard);

    // 2. Видеокодер: FPS, Кодек и Битрейт
    auto* vidCard = new QFrame(body);
    vidCard->setObjectName("OverlayCard");
    auto* vidLay = new QVBoxLayout(vidCard);
    vidLay->setContentsMargins(13, 10, 13, 10);
    vidLay->setSpacing(8);
    auto* vidTitle = new QLabel("Видео и качество записи", vidCard);
    vidTitle->setObjectName("OverlaySectionTitle");
    vidLay->addWidget(vidTitle);

    auto* fpsRow = new QHBoxLayout();
    fpsRow->setSpacing(6);
    auto* fpsCap = new QLabel("FPS:", vidCard);
    fpsCap->setObjectName("OverlayMuted");
    fpsCap->setFixedWidth(48);
    fpsRow->addWidget(fpsCap);
    const char* fpsTxt[3] = {"30", "60", "120"};
    for (int i = 0; i < 3; ++i) {
        auto* b = new QPushButton(fpsTxt[i], vidCard);
        b->setObjectName("OverlayChipBtn");
        b->setCheckable(true);
        b->setCursor(Qt::PointingHandCursor);
        connect(b, &QPushButton::clicked, this, [this, i] {
            for (int k = 0; k < 3; ++k) qsFpsBtns_[k]->setChecked(k == i);
        });
        qsFpsBtns_[i] = b;
        fpsRow->addWidget(b, 1);
    }
    vidLay->addLayout(fpsRow);

    auto* codecRow = new QHBoxLayout();
    codecRow->setSpacing(6);
    auto* codecCap = new QLabel("Кодек:", vidCard);
    codecCap->setObjectName("OverlayMuted");
    codecCap->setFixedWidth(48);
    codecRow->addWidget(codecCap);
    const char* codecTxt[3] = {"H264", "HEVC", "AV1"};
    for (int i = 0; i < 3; ++i) {
        auto* b = new QPushButton(codecTxt[i], vidCard);
        b->setObjectName("OverlayChipBtn");
        b->setCheckable(true);
        b->setCursor(Qt::PointingHandCursor);
        connect(b, &QPushButton::clicked, this, [this, i] {
            for (int k = 0; k < 3; ++k) qsCodecBtns_[k]->setChecked(k == i);
        });
        qsCodecBtns_[i] = b;
        codecRow->addWidget(b, 1);
    }
    vidLay->addLayout(codecRow);

    auto* brRow = new QHBoxLayout();
    auto* brCap = new QLabel("Битрейт:", vidCard);
    brCap->setObjectName("OverlayMuted");
    brRow->addWidget(brCap);
    qsBitrateSlider_ = new QSlider(Qt::Horizontal, vidCard);
    qsBitrateSlider_->setRange(10, 120);
    qsBitrateSlider_->setValue(30);
    connect(qsBitrateSlider_, &QSlider::valueChanged, this, [this](int v) {
        if (qsBitrateValLbl_) qsBitrateValLbl_->setText(QString("%1 Mbps").arg(v));
    });
    brRow->addWidget(qsBitrateSlider_, 1);
    qsBitrateValLbl_ = new QLabel("30 Mbps", vidCard);
    qsBitrateValLbl_->setObjectName("OverlayValue");
    qsBitrateValLbl_->setFixedWidth(56);
    qsBitrateValLbl_->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    brRow->addWidget(qsBitrateValLbl_);
    vidLay->addLayout(brRow);

    auto* applyVidBtn = new QPushButton("  Применить параметры кодера", vidCard);
    applyVidBtn->setObjectName("OverlayPrimaryBtn");
    applyVidBtn->setIcon(makeUiIcon(UiIcon::Check, 14, QColor(11, 12, 15)));
    applyVidBtn->setIconSize(QSize(14, 14));
    applyVidBtn->setCursor(Qt::PointingHandCursor);
    connect(applyVidBtn, &QPushButton::clicked, this, [this] {
        const int fps = (qsFpsBtns_[0] && qsFpsBtns_[0]->isChecked())   ? 30
                        : (qsFpsBtns_[2] && qsFpsBtns_[2]->isChecked()) ? 120
                                                                        : 60;
        const QString codec = (qsCodecBtns_[1] && qsCodecBtns_[1]->isChecked())   ? "hevc"
                              : (qsCodecBtns_[2] && qsCodecBtns_[2]->isChecked()) ? "av1"
                                                                                  : "h264";
        const int br = qsBitrateSlider_ ? qsBitrateSlider_->value() : 30;
        emit videoEncoderQuickApply(fps, codec, br);
        showInlineFeedback(QString("Применено: %1 · %2 FPS · %3 Mbps").arg(codec.toUpper()).arg(fps).arg(br));
    });
    vidLay->addWidget(applyVidBtn);
    bodyLay->addWidget(vidCard);

    // 3. Сортировка записей (как в AMD ReLive / Adrenalin)
    auto* sortCard = new QFrame(body);
    sortCard->setObjectName("OverlayCard");
    auto* sortLay = new QVBoxLayout(sortCard);
    sortLay->setContentsMargins(13, 10, 13, 10);
    sortLay->setSpacing(6);
    auto* sortTitle = new QLabel("Сортировка по папкам", sortCard);
    sortTitle->setObjectName("OverlaySectionTitle");
    sortLay->addWidget(sortTitle);

    auto* sortRow = new QHBoxLayout();
    sortRow->setSpacing(8);
    sortRow->addWidget(makeIconLabel(UiIcon::Folder, 14, QColor(148, 156, 168), sortCard));
    auto* sortLbl = new QLabel("Подпапки по названиям игр и «unknown»", sortCard);
    sortLbl->setStyleSheet("font-size: 12px; color: #D5D9E2;");
    sortLbl->setWordWrap(true);
    sortLbl->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    sortRow->addWidget(sortLbl, 1);
    qsSortByGameSwitch_ = new ToggleSwitch(true, sortCard);
    connect(qsSortByGameSwitch_, &ToggleSwitch::toggled, this, &GameOverlay::sortByGameFolderToggled);
    sortRow->addWidget(qsSortByGameSwitch_, 0, Qt::AlignVCenter);
    sortLay->addLayout(sortRow);

    qsSortPreviewLbl_ = new QLabel("Текущая папка: unknown", sortCard);
    qsSortPreviewLbl_->setObjectName("OverlayMuted");
    qsSortPreviewLbl_->setWordWrap(true);
    sortLay->addWidget(qsSortPreviewLbl_);
    bodyLay->addWidget(sortCard);

    // 4. Быстрые переключатели звука и уведомлений
    auto* miscCard = new QFrame(body);
    miscCard->setObjectName("OverlayCard");
    auto* miscLay = new QVBoxLayout(miscCard);
    miscLay->setContentsMargins(13, 10, 13, 10);
    miscLay->setSpacing(7);
    auto* miscTitle = new QLabel("Звук, приватность и уведомления", miscCard);
    miscTitle->setObjectName("OverlaySectionTitle");
    miscLay->addWidget(miscTitle);

    auto addRowSwitch = [&](UiIcon ic, const QString& text, ToggleSwitch*& outSw, bool def) {
        auto* r = new QHBoxLayout();
        r->setSpacing(8);
        r->addWidget(makeIconLabel(ic, 14, QColor(148, 156, 168), miscCard));
        auto* l = new QLabel(text, miscCard);
        l->setStyleSheet("font-size: 12px; color: #D5D9E2;");
        l->setWordWrap(true);
        l->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
        r->addWidget(l, 1);
        outSw = new ToggleSwitch(def, miscCard);
        r->addWidget(outSw, 0, Qt::AlignVCenter);
        miscLay->addLayout(r);
    };

    addRowSwitch(UiIcon::Shield, "Защита от клиппинга (микрофон + микс)", qsClipGuardSwitch_, true);
    addRowSwitch(UiIcon::Mic, "Шумоподавление микрофона (Noise Gate)", qsNoiseGateSwitch_, false);
    addRowSwitch(UiIcon::Headphones, "Моно для микрофона (L+R)", qsMicMonoSwitch_, true);
    addRowSwitch(UiIcon::Sliders, "Разделять аудиодорожки в MP4", qsMultiTrackSwitch_, true);
    addRowSwitch(UiIcon::Shield, "Скрывать уведомления Telegram", qsPrivacyTgSwitch_, false);
    addRowSwitch(UiIcon::Bell, "Звуковой сигнал при сохранении", qsSoundNotifySwitch_, true);
    addRowSwitch(UiIcon::FlagOsd, "Экранный флажок (ShadowPlay OSD)", qsOsdNotifySwitch_, true);

    connect(qsClipGuardSwitch_, &ToggleSwitch::toggled, this, [this](bool on) {
        const float ceilDb = fxClipCeilingSlider_ ? (fxClipCeilingSlider_->value() / 10.0f) : -1.5f;
        emit micClipGuardChanged(on, ceilDb);
    });
    connect(qsNoiseGateSwitch_, &ToggleSwitch::toggled, this, [this](bool on) {
        const float openDb = fxGateOpenSlider_ ? static_cast<float>(fxGateOpenSlider_->value()) : -26.0f;
        emit micNoiseGateChanged(on, openDb);
    });
    connect(qsMicMonoSwitch_, &ToggleSwitch::toggled, this, &GameOverlay::micMonoToggled);
    connect(qsMultiTrackSwitch_, &ToggleSwitch::toggled, this, &GameOverlay::multiTrackAudioToggled);
    connect(qsPrivacyTgSwitch_, &ToggleSwitch::toggled, this, &GameOverlay::privacyTelegramToggled);
    connect(qsSoundNotifySwitch_, &ToggleSwitch::toggled, this, &GameOverlay::soundNotificationsToggled);
    connect(qsOsdNotifySwitch_, &ToggleSwitch::toggled, this, &GameOverlay::overlayNotificationsToggled);
    bodyLay->addWidget(miscCard);

    bodyLay->addStretch();
    return scroll;
}

QWidget* GameOverlay::buildTabWidgetsConfig(QWidget* parent) {
    QWidget* body = nullptr;
    QVBoxLayout* bodyLay = nullptr;
    QScrollArea* scroll = wrapInTransparentScroll(parent, body, bodyLay);

    auto* card = new QFrame(body);
    card->setObjectName("OverlayCard");
    auto* lay = new QVBoxLayout(card);
    lay->setContentsMargins(13, 11, 13, 11);
    lay->setSpacing(8);

    auto* title = new QLabel("Отображаемые виджеты оверлея", card);
    title->setObjectName("OverlaySectionTitle");
    lay->addWidget(title);

    auto* desc = new QLabel("Включайте и отключайте нужные блоки — изменения применяются мгновенно и сохраняются.", card);
    desc->setObjectName("OverlayMuted");
    desc->setWordWrap(true);
    lay->addWidget(desc);

    auto addWidgetToggle = [&](UiIcon ic, const QString& titleTxt, const QString& sub, const QString& key,
                               ToggleSwitch*& swOut, bool def) {
        auto* rowFrame = new QFrame(card);
        rowFrame->setObjectName("OverlaySubRow");
        auto* rl = new QHBoxLayout(rowFrame);
        rl->setContentsMargins(10, 7, 10, 7);
        rl->setSpacing(9);

        rl->addWidget(makeIconLabel(ic, 15, QColor(148, 156, 168), rowFrame), 0, Qt::AlignVCenter);

        auto* col = new QVBoxLayout();
        col->setSpacing(1);
        auto* tLbl = new QLabel(titleTxt, rowFrame);
        tLbl->setStyleSheet("font-size: 12px; font-weight: 500; color: #ECEEF2;");
        tLbl->setWordWrap(true);
        tLbl->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
        col->addWidget(tLbl);
        auto* sLbl = new QLabel(sub, rowFrame);
        sLbl->setObjectName("OverlayMuted");
        sLbl->setWordWrap(true);
        sLbl->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
        col->addWidget(sLbl);
        rl->addLayout(col, 1);

        swOut = new ToggleSwitch(def, rowFrame);
        if (!key.isEmpty()) {
            connect(swOut, &ToggleSwitch::toggled, this, [this, key](bool on) {
                emit widgetVisibilityChanged(key, on);
            });
        }
        rl->addWidget(swOut, 0, Qt::AlignVCenter);
        lay->addWidget(rowFrame);
    };

    addWidgetToggle(UiIcon::Chart, "Частота кадров в игре (FPS)",
                    "Перетаскиваемый блок: FPS, 1% Low и график фреймтайма", "fps", widFpsSwitch_, true);
    addWidgetToggle(UiIcon::Pin, "Закрепить счётчик FPS на экране",
                    "Остаётся поверх игры при закрытом оверлее (клики проходят сквозь)", "", widFpsPinSwitch_, false);
    connect(widFpsPinSwitch_, &ToggleSwitch::toggled, this, [this](bool on) {
        fpsPinned_ = on;
        if (fpsHud_) fpsHud_->setPinnedState(on);
        emit fpsPinnedToggled(on);
        showInlineFeedback(on ? "Счётчик FPS закреплён поверх игр"
                              : "Счётчик FPS скрывается вместе с оверлеем");
    });
    addWidgetToggle(UiIcon::Hud, "Верхняя HUD-плашка", "Кодек, разрешение, битрейт и статус буфера сверху", "hud",
                    widHudSwitch_, true);
    addWidgetToggle(UiIcon::Replay, "Мгновенный повтор", "Таймер буфера, шкала и кнопка сохранения повтора", "replay",
                    widReplaySwitch_, true);
    addWidgetToggle(UiIcon::Camera, "Запись и Скриншот", "Две быстрые плитки записи и снимка экрана", "actions",
                    widActionsSwitch_, true);
    addWidgetToggle(UiIcon::Monitor, "Источник захвата и Telegram", "Выбор экрана/окна, папка игры и скрытие Telegram",
                    "source", widSourceSwitch_, true);
    addWidgetToggle(UiIcon::Sliders, "Быстрый аудиомикшер (Live)", "Громкость, Mute и живые шкалы 3 каналов", "mixer",
                    widMixerSwitch_, true);
    addWidgetToggle(UiIcon::Shield, "Фильтры звука", "Защита от клиппинга (GR) и Noise Gate микрофона", "audioFx",
                    widAudioFxSwitch_, true);
    addWidgetToggle(UiIcon::Chart, "Статистика кодирования", "Кодер, пропуски кадров, задержка и память ОЗУ", "stats",
                    widStatsSwitch_, false);
    addWidgetToggle(UiIcon::PlayClip, "Последние файлы", "Быстрый доступ к свежим клипам и скриншотам", "recent",
                    widRecentSwitch_, true);

    auto* presetRow = new QHBoxLayout();
    presetRow->setSpacing(6);
    auto* allBtn = new QPushButton("Показать все", card);
    allBtn->setObjectName("OverlayGhostBtn");
    allBtn->setCursor(Qt::PointingHandCursor);
    connect(allBtn, &QPushButton::clicked, this, [this] {
        for (const char* k : {"fps", "hud", "replay", "actions", "source", "mixer", "audioFx", "stats", "recent"}) {
            emit widgetVisibilityChanged(QString::fromLatin1(k), true);
        }
        showInlineFeedback("Включены все виджеты оверлея");
    });
    presetRow->addWidget(allBtn, 1);

    auto* minBtn = new QPushButton("Компактный", card);
    minBtn->setObjectName("OverlayGhostBtn");
    minBtn->setCursor(Qt::PointingHandCursor);
    connect(minBtn, &QPushButton::clicked, this, [this] {
        emit widgetVisibilityChanged("fps", true);
        emit widgetVisibilityChanged("hud", true);
        emit widgetVisibilityChanged("replay", true);
        emit widgetVisibilityChanged("actions", true);
        emit widgetVisibilityChanged("source", false);
        emit widgetVisibilityChanged("mixer", true);
        emit widgetVisibilityChanged("audioFx", false);
        emit widgetVisibilityChanged("stats", false);
        emit widgetVisibilityChanged("recent", false);
        showInlineFeedback("Включён компактный набор виджетов");
    });
    presetRow->addWidget(minBtn, 1);

    auto* resetPosBtn = new QPushButton("  Позиция FPS", card);
    resetPosBtn->setObjectName("OverlayGhostBtn");
    resetPosBtn->setIcon(makeUiIcon(UiIcon::Refresh, 12, QColor(165, 173, 186)));
    resetPosBtn->setIconSize(QSize(12, 12));
    resetPosBtn->setCursor(Qt::PointingHandCursor);
    resetPosBtn->setToolTip("Вернуть перетаскиваемый счётчик FPS в правый верхний угол экрана");
    connect(resetPosBtn, &QPushButton::clicked, this, [this] {
        savedFpsX_ = -1;
        savedFpsY_ = -1;
        emit fpsPositionResetRequested();
        syncFpsHudState();
        showInlineFeedback("Позиция счётчика FPS сброшена в правый верхний угол");
    });
    presetRow->addWidget(resetPosBtn, 1);
    lay->addLayout(presetRow);

    bodyLay->addWidget(card);
    bodyLay->addStretch();
    return scroll;
}

void GameOverlay::switchTab(int index) {
    if (!tabStack_ || index < 0 || index >= tabStack_->count()) return;
    tabStack_->setCurrentIndex(index);
    for (int i = 0; i < 3; ++i) {
        if (!tabBtns_[i]) continue;
        tabBtns_[i]->setProperty("active", i == index ? "true" : "false");
        tabBtns_[i]->style()->unpolish(tabBtns_[i]);
        tabBtns_[i]->style()->polish(tabBtns_[i]);
    }
}

void GameOverlay::syncFpsHudState(const AppSettings* s) {
    if (!fpsHud_) return;
    if (s) {
        showFpsWidget_ = s->ovWidgetFps;
        fpsPinned_ = s->ovFpsPinned;
        savedFpsX_ = s->ovFpsPosX;
        savedFpsY_ = s->ovFpsPosY;
    }
    fpsHud_->setPinnedState(fpsPinned_);

    const bool shouldShow = showFpsWidget_ && (isOpen_ || fpsPinned_);
    if (!shouldShow) {
        fpsHud_->hideHud();
        fpsMonitor_.stop();
        trackedFpsHwnd_ = nullptr;
        return;
    }

    QScreen* scr = resolveTargetScreen();
    const QRect fallbackGeom = scr ? scr->geometry() : QRect(0, 0, 1920, 1080);

    // При открытом оверлее — интерактивный перетаскиваемый виджет с кнопкой «Закрепить».
    // При закрытом оверлее (если закреплён) — кликопрозрачный игровой HUD поверх окон.
    fpsHud_->setInteractiveMode(isOpen_);
    fpsHud_->applySavedPosition(savedFpsX_, savedFpsY_, fallbackGeom);
    fpsHud_->setOwnerOverlay(isOpen_ ? reinterpret_cast<void*>(winId()) : nullptr);
    fpsHud_->raiseAboveOverlay();

    HWND targetHwnd = prevForegroundHwnd_;
    if (!isOpen_) {
        HWND fg = GetForegroundWindow();
        if (fg && IsWindow(fg)) {
            DWORD pid = 0;
            GetWindowThreadProcessId(fg, &pid);
            if (pid != 0 && pid != GetCurrentProcessId()) {
                targetHwnd = fg;
            }
        }
    }
    if (!fpsMonitor_.isRunning() || (targetHwnd != nullptr && targetHwnd != trackedFpsHwnd_)) {
        trackedFpsHwnd_ = targetHwnd;
        fpsMonitor_.start(targetHwnd);
    }
}

void GameOverlay::applyWidgetVisibility(const AppSettings& s) {
    showHudWidget_ = s.ovWidgetHud;
    showFpsWidget_ = s.ovWidgetFps;
    fpsPinned_ = s.ovFpsPinned;
    savedFpsX_ = s.ovFpsPosX;
    savedFpsY_ = s.ovFpsPosY;

    if (hudPill_) hudPill_->setVisible(showHudWidget_);

    if (replayCard_) replayCard_->setVisible(s.ovWidgetReplay);
    if (actionsRowWidget_) actionsRowWidget_->setVisible(s.ovWidgetActions);
    if (sourceCard_) sourceCard_->setVisible(s.ovWidgetSource);
    if (mixerCard_) mixerCard_->setVisible(s.ovWidgetMixer);
    if (audioFxCard_) audioFxCard_->setVisible(s.ovWidgetAudioFx);
    if (statsCard_) statsCard_->setVisible(s.ovWidgetStats);
    if (recentCard_) recentCard_->setVisible(s.ovWidgetRecent);

    auto setSw = [](ToggleSwitch* sw, bool on) {
        if (!sw) return;
        sw->blockSignals(true);
        sw->setChecked(on);
        sw->blockSignals(false);
    };
    setSw(widFpsSwitch_, s.ovWidgetFps);
    setSw(widFpsPinSwitch_, s.ovFpsPinned);
    setSw(widHudSwitch_, s.ovWidgetHud);
    setSw(widReplaySwitch_, s.ovWidgetReplay);
    setSw(widActionsSwitch_, s.ovWidgetActions);
    setSw(widSourceSwitch_, s.ovWidgetSource);
    setSw(widMixerSwitch_, s.ovWidgetMixer);
    setSw(widAudioFxSwitch_, s.ovWidgetAudioFx);
    setSw(widStatsSwitch_, s.ovWidgetStats);
    setSw(widRecentSwitch_, s.ovWidgetRecent);

    syncFpsHudState(&s);
    layoutFloatingWidgets();
}

QScreen* GameOverlay::resolveTargetScreen() const {
    if (prevForegroundHwnd_ && IsWindow(prevForegroundHwnd_) && !IsIconic(prevForegroundHwnd_)) {
        if (HMONITOR hMon = MonitorFromWindow(prevForegroundHwnd_, MONITOR_DEFAULTTONEAREST)) {
            MONITORINFOEXW mi{};
            mi.cbSize = sizeof(mi);
            if (GetMonitorInfoW(hMon, &mi)) {
                const QString devName = QString::fromWCharArray(mi.szDevice);
                for (QScreen* s : QGuiApplication::screens()) {
                    if (s && s->name().compare(devName, Qt::CaseInsensitive) == 0) {
                        return s;
                    }
                }
            }
        }
    }
    if (QScreen* cur = QGuiApplication::screenAt(QCursor::pos())) {
        return cur;
    }
    return QGuiApplication::primaryScreen();
}

void GameOverlay::applyNativeOverlayFlags() {
    HWND hwnd = reinterpret_cast<HWND>(winId());
    if (!hwnd) return;
    if (!winStylesApplied_) {
        winStylesApplied_ = true;
        LONG_PTR ex = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
        ex = (ex | WS_EX_TOPMOST | WS_EX_TOOLWINDOW) & ~(WS_EX_NOACTIVATE | WS_EX_TRANSPARENT);
        SetWindowLongPtrW(hwnd, GWL_EXSTYLE, ex);
        // Исключаем игровой оверлей из видеозаписи, повторов и скриншотов
        SetWindowDisplayAffinity(hwnd, 0x00000011 /*WDA_EXCLUDEFROMCAPTURE*/);
    }
}

void GameOverlay::activateOverGame() {
    HWND hwnd = reinterpret_cast<HWND>(winId());
    if (!hwnd) return;
    SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);

    const DWORD curTid = GetCurrentThreadId();
    const DWORD fgTid = (prevForegroundHwnd_ && IsWindow(prevForegroundHwnd_))
                            ? GetWindowThreadProcessId(prevForegroundHwnd_, nullptr)
                            : 0;
    const bool attached = (fgTid != 0 && fgTid != curTid) && AttachThreadInput(fgTid, curTid, TRUE);
    BringWindowToTop(hwnd);
    SetForegroundWindow(hwnd);
    SetFocus(hwnd);
    if (attached) AttachThreadInput(fgTid, curTid, FALSE);
}

void GameOverlay::restorePreviousForeground() {
    HWND target = prevForegroundHwnd_;
    prevForegroundHwnd_ = nullptr;
    if (target && IsWindow(target) && IsWindowVisible(target) && !IsIconic(target)) {
        SetForegroundWindow(target);
    }
}

void GameOverlay::openOverlay(bool instant) {
    HWND fg = GetForegroundWindow();
    if (fg && IsWindow(fg)) {
        DWORD pid = 0;
        GetWindowThreadProcessId(fg, &pid);
        if (pid != 0 && pid != GetCurrentProcessId()) {
            prevForegroundHwnd_ = fg;
        }
    }

    QScreen* scr = resolveTargetScreen();
    const QRect geom = scr ? scr->geometry() : QRect(0, 0, 1920, 1080);
    setGeometry(geom);

    isOpen_ = true;

    show();
    applyNativeOverlayFlags();
    raise();
    activateWindow();
    activateOverGame();

    // Поднимаем перетаскиваемый счётчик FPS поверх затемнения оверлея в интерактивном режиме
    syncFpsHudState();

    slideAnim_->stop();
    if (instant) {
        animProgress_ = 1.0;
        layoutFloatingWidgets();
        update();
    } else {
        slideAnim_->setDuration(185);
        slideAnim_->setEasingCurve(QEasingCurve::OutCubic);
        slideAnim_->setStartValue(animProgress_);
        slideAnim_->setEndValue(1.0);
        slideAnim_->start();
    }
}

void GameOverlay::closeOverlay(bool instant) {
    if (!isOpen_ && !isVisible()) return;
    isOpen_ = false;
    slideAnim_->stop();

    if (instant) {
        animProgress_ = 0.0;
        if (fpsHud_) fpsHud_->setOwnerOverlay(nullptr);
        hide();
        restorePreviousForeground();
        syncFpsHudState();
    } else {
        slideAnim_->setDuration(135);
        slideAnim_->setEasingCurve(QEasingCurve::InCubic);
        slideAnim_->setStartValue(animProgress_);
        slideAnim_->setEndValue(0.0);
        slideAnim_->start();
    }
}

void GameOverlay::toggleOverlay() {
    if (isOpen_) {
        closeOverlay();
    } else {
        openOverlay();
    }
}

void GameOverlay::layoutFloatingWidgets() {
    const int pw = std::clamp(kPanelWidth, 360, std::max(360, width() - 32));
    const int maxDockH = 1140;
    const int ph = std::min(std::max(360, height() - 36), maxDockH);
    const int py = 18;
    const double px = -static_cast<double>(pw + 24) + animProgress_ * static_cast<double>(pw + 24 + kPanelMargin);
    if (panel_) {
        panel_->setGeometry(static_cast<int>(std::lround(px)), py, pw, ph);
    }

    const int openAreaLeft = kPanelMargin + pw + 18;
    const bool fpsNearDefaultTopRight = (showFpsWidget_ && savedFpsX_ < 0);
    const int fpsRightReserve = fpsNearDefaultTopRight ? (kFpsCardWidth + 32) : 18;

    if (hudPill_ && showHudWidget_) {
        hudPill_->adjustSize();
        const int hw = hudPill_->width();
        const int hh = hudPill_->height();
        const int availW = std::max(hw, width() - openAreaLeft - fpsRightReserve);
        const int hx = std::clamp(openAreaLeft + (availW - hw) / 2, openAreaLeft,
                                  std::max(openAreaLeft, width() - hw - 18));
        const double hy = -static_cast<double>(hh + 12) + animProgress_ * static_cast<double>(hh + 12 + 18);
        hudPill_->move(hx, static_cast<int>(std::lround(hy)));
    }
}

void GameOverlay::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    layoutFloatingWidgets();
}

void GameOverlay::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);

    // 1. Спокойная нейтрально-тёмная вуаль поверх экрана
    const int dimAlpha = static_cast<int>(std::lround(140.0 * animProgress_));
    p.fillRect(rect(), QColor(5, 6, 9, dimAlpha));

    // 2. Мягкое нейтральное затемнение за левой панелью без цветного неона
    if (animProgress_ > 0.02) {
        const int glowW = std::min(width(), kPanelWidth + 180);
        QLinearGradient edgeGlow(0, 0, glowW, 0);
        edgeGlow.setColorAt(0.0, QColor(0, 0, 0, static_cast<int>(110 * animProgress_)));
        edgeGlow.setColorAt(1.0, QColor(0, 0, 0, 0));
        p.fillRect(0, 0, glowW, height(), edgeGlow);
    }

    // 3. Аккуратная тень вокруг левой панели
    if (panel_ && panel_->isVisible() && animProgress_ > 0.02) {
        const QRect pr = panel_->geometry();
        p.setPen(Qt::NoPen);
        for (int i = 3; i >= 1; --i) {
            const int spread = i * 4;
            const int alpha = static_cast<int>((22 - i * 5) * animProgress_);
            p.setBrush(QColor(0, 0, 0, std::max(0, alpha)));
            p.drawRoundedRect(pr.adjusted(-spread, -spread + 2, spread, spread + 4), 14 + i * 2, 14 + i * 2);
        }
    }
}

void GameOverlay::mousePressEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton) {
        const QPoint pos = event->position().toPoint();
        const bool inPanel = panel_ && panel_->isVisible() && panel_->geometry().contains(pos);
        const bool inHud = hudPill_ && hudPill_->isVisible() && hudPill_->geometry().contains(pos);
        if (!inPanel && !inHud) {
            closeOverlay();
            return;
        }
    }
    QWidget::mousePressEvent(event);
}

void GameOverlay::keyPressEvent(QKeyEvent* event) {
    if (event->key() == Qt::Key_Escape) {
        closeOverlay();
        return;
    }
    QWidget::keyPressEvent(event);
}

void GameOverlay::syncFromSettings(const AppSettings& s,
                                   const std::vector<MonitorInfo>& monitors,
                                   const std::vector<WindowTargetInfo>& windows) {
    hkSaveReplay_ = QString::fromStdString(s.hkSaveReplay);
    hkToggleRecord_ = QString::fromStdString(s.hkToggleRecord);
    hkScreenshot_ = QString::fromStdString(s.hkScreenshot);
    hkToggleOverlay_ = QString::fromStdString(s.hkToggleOverlay);

    detectedGame_ = detectActiveGame(s.captureTarget, prevForegroundHwnd_, s.outputDir);
    const QString gameFolder = QString::fromStdString(detectedGame_.folderName);
    const QString gameTitle = QString::fromStdString(detectedGame_.displayName);
    if (fpsHud_) fpsHud_->setGameBadge(gameTitle);
    setLabelIfChanged(gameFolderBadgeLbl_,
                      s.sortByGameFolder ? gameFolder : QString("без сортировки"));
    setLabelIfChanged(qsSortPreviewLbl_,
                      s.sortByGameFolder
                          ? QString("Текущая папка сохранения: %1\\%2")
                                .arg(QString::fromStdString(s.outputDir))
                                .arg(gameFolder)
                          : QString("Сохранение напрямую в: %1").arg(QString::fromStdString(s.outputDir)));

    if (saveReplayBtn_) {
        saveReplayBtn_->setText(
            hkSaveReplay_.isEmpty() ? "  Сохранить повтор" : QString("  Сохранить повтор  ·  %1").arg(hkSaveReplay_));
    }
    if (screenshotTileBtn_) {
        screenshotTileBtn_->setText(
            hkScreenshot_.isEmpty() ? "  Скриншот" : QString("  Скриншот\n%1").arg(hkScreenshot_));
    }
    const QString ovHk = hkToggleOverlay_.isEmpty() ? "Esc" : QString("%1 / Esc").arg(hkToggleOverlay_);
    setLabelIfChanged(hudHintLabel_, QString("%1 — скрыть").arg(ovHk));
    setLabelIfChanged(footerHintLbl_, QString("%1 — вернуться в игру  ·  Оверлей скрыт от записи").arg(ovHk));

    // Источник видеозахвата
    if (sourceCombo_) {
        const QIcon monIcon = makeUiIcon(UiIcon::Monitor, 14, QColor(165, 173, 186));
        const QIcon gameIcon = makeUiIcon(UiIcon::Gamepad, 14, QColor(175, 182, 194));
        const QIcon winIcon = makeUiIcon(UiIcon::Window, 14, QColor(156, 163, 175));

        sourceCombo_->blockSignals(true);
        sourceCombo_->clear();
        sourceCombo_->addItem(monIcon, "Весь экран — Основной монитор", "mon:-1");
        for (const auto& m : monitors) {
            sourceCombo_->addItem(
                monIcon,
                QString("Весь экран — [%1] %2 (%3x%4)")
                    .arg(m.index)
                    .arg(QString::fromStdString(m.adapterName))
                    .arg(m.width)
                    .arg(m.height),
                QString("mon:%1").arg(m.index));
        }
        sourceCombo_->addItem(gameIcon, "Авто-захват активной игры / окна", "win:__active_game__");
        for (const auto& w : windows) {
            sourceCombo_->addItem(winIcon, QString::fromStdString(w.displayName),
                                  QString("win:%1").arg(QString::fromStdString(w.exeName)));
        }

        const QString curKey = s.captureTarget.empty()
                                   ? QString("mon:%1").arg(s.monitorIndex)
                                   : QString("win:%1").arg(QString::fromStdString(s.captureTarget));
        int idx = sourceCombo_->findData(curKey);
        if (idx < 0 && !s.captureTarget.empty()) {
            sourceCombo_->addItem(winIcon, QString("Окно: %1 (ожидание)").arg(QString::fromStdString(s.captureTarget)), curKey);
            idx = sourceCombo_->count() - 1;
        }
        sourceCombo_->setCurrentIndex(idx >= 0 ? idx : 0);
        sourceCombo_->blockSignals(false);
    }

    auto setSw = [](ToggleSwitch* sw, bool on) {
        if (!sw) return;
        sw->blockSignals(true);
        sw->setChecked(on);
        sw->blockSignals(false);
    };
    setSw(privacyTelegramSwitch_, s.hideTelegramNotifications);
    setSw(qsPrivacyTgSwitch_, s.hideTelegramNotifications);
    setSw(qsSortByGameSwitch_, s.sortByGameFolder);
    setSw(fxClipGuardSwitch_, s.micAudio.clipGuardEnabled);
    setSw(qsClipGuardSwitch_, s.micAudio.clipGuardEnabled);
    setSw(fxNoiseGateSwitch_, s.micAudio.noiseGateEnabled);
    setSw(qsNoiseGateSwitch_, s.micAudio.noiseGateEnabled);
    if (fxClipSlRowWidget_) fxClipSlRowWidget_->setVisible(s.micAudio.clipGuardEnabled);
    if (fxGateSlRowWidget_) fxGateSlRowWidget_->setVisible(s.micAudio.noiseGateEnabled);
    setSw(qsMicMonoSwitch_, s.micAudio.mono);
    setSw(qsMultiTrackSwitch_, s.multiTrackAudio);
    setSw(qsSoundNotifySwitch_, s.soundNotifications);
    setSw(qsOsdNotifySwitch_, s.overlayNotifications);

    if (fxClipCeilingSlider_) {
        const int v = std::clamp(static_cast<int>(std::lround(s.micAudio.clipGuardCeilingDb * 10.0f)), -120, -5);
        fxClipCeilingSlider_->blockSignals(true);
        fxClipCeilingSlider_->setValue(v);
        fxClipCeilingSlider_->blockSignals(false);
        setLabelIfChanged(fxClipCeilingVal_, QString("%1 dB").arg(v / 10.0, 0, 'f', 1));
    }
    if (fxGateOpenSlider_) {
        const int v = std::clamp(static_cast<int>(std::lround(s.micAudio.noiseGateOpenDb)), -70, 0);
        fxGateOpenSlider_->blockSignals(true);
        fxGateOpenSlider_->setValue(v);
        fxGateOpenSlider_->blockSignals(false);
        setLabelIfChanged(fxGateOpenVal_, QString("%1 dB").arg(v));
    }

    // Длительность повтора (быстрые кнопки)
    int bestDurIdx = 2;
    int bestDurDiff = 100000;
    for (int i = 0; i < 7; ++i) {
        const int d = std::abs(kReplayQuickDurations[i] - s.replaySeconds);
        if (d < bestDurDiff) {
            bestDurDiff = d;
            bestDurIdx = i;
        }
    }
    for (int i = 0; i < 7; ++i) {
        if (qsReplayDurBtns_[i]) qsReplayDurBtns_[i]->setChecked(i == bestDurIdx);
    }

    // FPS / Кодек / Битрейт на вкладке «Настройки»
    const int fpsIdx = (s.fps <= 35) ? 0 : (s.fps >= 100) ? 2 : 1;
    for (int i = 0; i < 3; ++i) {
        if (qsFpsBtns_[i]) qsFpsBtns_[i]->setChecked(i == fpsIdx);
    }
    const int codecIdx = (s.codec == "hevc") ? 1 : (s.codec == "av1") ? 2 : 0;
    for (int i = 0; i < 3; ++i) {
        if (qsCodecBtns_[i]) qsCodecBtns_[i]->setChecked(i == codecIdx);
    }
    if (qsBitrateSlider_) {
        qsBitrateSlider_->blockSignals(true);
        qsBitrateSlider_->setValue(std::clamp(s.bitrateMbps, 10, 120));
        qsBitrateSlider_->blockSignals(false);
        setLabelIfChanged(qsBitrateValLbl_, QString("%1 Mbps").arg(std::clamp(s.bitrateMbps, 10, 120)));
    }

    // Аудиомикшер (3 основных канала)
    const AudioChannelConfig* chs[3] = {&s.sysAudio, &s.micAudio, &s.chatAudio};
    for (int c = 0; c < 3; ++c) {
        const int volPct = std::clamp(static_cast<int>(std::lround(chs[c]->volume * 100.0f)), 0, 150);
        if (audioRows_[c].muteBtn) {
            audioRows_[c].muteBtn->blockSignals(true);
            audioRows_[c].muteBtn->setChecked(chs[c]->muted);
            audioRows_[c].muteBtn->setIcon(makeUiIcon(
                chs[c]->muted ? UiIcon::SpeakerMuted : UiIcon::Speaker, 13,
                chs[c]->muted ? QColor(239, 68, 68) : QColor(165, 173, 186)));
            audioRows_[c].muteBtn->blockSignals(false);
        }
        if (audioRows_[c].volumeSlider) {
            audioRows_[c].volumeSlider->blockSignals(true);
            audioRows_[c].volumeSlider->setValue(volPct);
            audioRows_[c].volumeSlider->blockSignals(false);
        }
        if (audioRows_[c].volLabel) {
            audioRows_[c].volLabel->setText(QString("%1%").arg(volPct));
        }
    }
    if (audioRows_[1].meter) {
        audioRows_[1].meter->setGateThresholds(s.micAudio.noiseGateEnabled,
                                               s.micAudio.noiseGateCloseDb,
                                               s.micAudio.noiseGateOpenDb);
    }

    applyWidgetVisibility(s);
}

void GameOverlay::updateTelemetry(const EngineTelemetry& t, const AppSettings& s) {
    // Обновляем закреплённый или открытый счётчик FPS в независимом окне FpsHudWindow
    if (showFpsWidget_ && fpsHud_ && fpsHud_->isVisible()) {
        if (!isOpen_) {
            // Когда оверлей закрыт, а счётчик FPS закреплён — раз в ~0.5 сек проверяем смену активного окна игры
            if (++fgPollCounter_ >= 5) {
                fgPollCounter_ = 0;
                HWND fg = GetForegroundWindow();
                if (fg && IsWindow(fg)) {
                    DWORD pid = 0;
                    GetWindowThreadProcessId(fg, &pid);
                    wchar_t cls[64] = {};
                    GetClassNameW(fg, cls, 64);
                    const bool isTaskbar = (_wcsicmp(cls, L"Shell_TrayWnd") == 0 ||
                                            _wcsicmp(cls, L"Shell_SecondaryTrayWnd") == 0 ||
                                            _wcsicmp(cls, L"NotifyIconOverflowWindow") == 0);
                    if (pid != 0 && pid != GetCurrentProcessId() && !isTaskbar && fg != trackedFpsHwnd_) {
                        trackedFpsHwnd_ = fg;
                        fpsMonitor_.start(fg);
                        detectedGame_ = detectActiveGame(s.captureTarget, fg, s.outputDir);
                        fpsHud_->setGameBadge(QString::fromStdString(detectedGame_.displayName));
                    }
                }
            }
        }
        const GameFpsSnapshot fpsSnap = fpsMonitor_.sample();
        fpsHud_->updateFps(fpsSnap, t);
    }

    // Если сам полноэкранный оверлей закрыт — остальные виджеты панели обновлять не нужно
    if (!isVisible()) return;

    if (replaySwitch_) {
        replaySwitch_->blockSignals(true);
        replaySwitch_->setChecked(t.replayActive);
        replaySwitch_->blockSignals(false);
    }

    const int curSec = std::max(0, static_cast<int>(std::round(t.bufferDurationSec)));
    const int maxSec = std::max(1, s.replaySeconds);
    const QString curStr = QString("%1:%2").arg(curSec / 60).arg(curSec % 60, 2, 10, QChar('0'));
    const QString maxStr = QString("%1:%2").arg(maxSec / 60).arg(maxSec % 60, 2, 10, QChar('0'));

    setLabelIfChanged(bufferTimeLbl_, curStr);
    setLabelIfChanged(bufferMetaLbl_, QString("/ %1  ·  %2 МБ").arg(maxStr).arg(t.bufferSizeMb, 0, 'f', 1));
    if (bufferBar_) {
        const int permille = t.replayActive ? std::clamp(curSec * 1000 / maxSec, 20, 1000) : 0;
        if (bufferBar_->value() != permille) bufferBar_->setValue(permille);
    }

    if (recordTileBtn_) {
        const bool isRec = t.recordingActive;
        const QString wantProp = isRec ? "true" : "false";
        if (recordTileBtn_->property("recording").toString() != wantProp) {
            recordTileBtn_->setProperty("recording", wantProp);
            recordTileBtn_->setIcon(makeUiIcon(
                isRec ? UiIcon::Stop : UiIcon::Record, 15,
                isRec ? QColor(255, 255, 255) : QColor(239, 68, 68)));
            recordTileBtn_->style()->unpolish(recordTileBtn_);
            recordTileBtn_->style()->polish(recordTileBtn_);
        }
        if (isRec) {
            const int rSec = std::max(0, static_cast<int>(t.recordingDurationSec));
            const QString rStr = QString("%1:%2").arg(rSec / 60, 2, 10, QChar('0')).arg(rSec % 60, 2, 10, QChar('0'));
            const QString txt = QString("  Стоп  %1\n%2").arg(rStr).arg(hkToggleRecord_);
            if (recordTileBtn_->text() != txt) recordTileBtn_->setText(txt);
        } else {
            const QString txt =
                hkToggleRecord_.isEmpty() ? "  Запись" : QString("  Запись\n%1").arg(hkToggleRecord_);
            if (recordTileBtn_->text() != txt) recordTileBtn_->setText(txt);
        }
    }

    // Статус в карточке повтора и в верхнем HUD-баре
    const int hudState = t.recordingActive ? 2 : (t.replayActive ? 1 : 0);
    if (hudState != lastHudState_) {
        lastHudState_ = hudState;
        if (replayStateLbl_) {
            if (t.replayActive) {
                replayStateLbl_->setText("● Активен");
                replayStateLbl_->setStyleSheet("color: #10B981; font-size: 11px; font-weight: 600;");
            } else {
                replayStateLbl_->setText("○ Остановлен");
                replayStateLbl_->setStyleSheet("color: #7E8694; font-size: 11px; font-weight: 500;");
            }
        }
        if (hudStatusDot_) {
            hudStatusDot_->setStyleSheet(
                hudState == 2   ? "color: #EF4444; font-size: 11px; font-weight: 700;"
                : hudState == 1 ? "color: #10B981; font-size: 11px; font-weight: 700;"
                                : "color: #6E7685; font-size: 11px; font-weight: 700;");
        }
    }

    if (hudState == 2) {
        const int rSec = std::max(0, static_cast<int>(t.recordingDurationSec));
        setLabelIfChanged(hudStatusLabel_,
                          QString("Запись %1:%2").arg(rSec / 60, 2, 10, QChar('0')).arg(rSec % 60, 2, 10, QChar('0')));
    } else if (hudState == 1) {
        setLabelIfChanged(hudStatusLabel_, QString("Буфер %1 / %2").arg(curStr).arg(maxStr));
    } else {
        setLabelIfChanged(hudStatusLabel_, "Остановлен");
    }

    const int dispH = t.height > 0 ? t.height : 1440;
    setLabelIfChanged(hudStreamLabel_,
                      QString("%1 · %2p · %3 FPS · %4 Mbps")
                          .arg(QString::fromStdString(s.codec).toUpper())
                          .arg(dispH)
                          .arg(s.fps)
                          .arg(s.bitrateMbps));
    setLabelIfChanged(hudPerfLabel_,
                      QString("%1 к/с · %2 мс")
                          .arg(static_cast<int>(std::round(t.captureFps)))
                          .arg(t.avgEncodeMs, 0, 'f', 1));

    // Живые индикаторы громкости и подавления перегруза антиклиппинга (GR)
    if (audioRows_[0].meter) audioRows_[0].meter->setLevelDb(t.sysPeakDb, s.sysAudio.muted || s.sysAudio.trackMask == 0);
    if (audioRows_[1].meter) audioRows_[1].meter->setLevelDb(t.micPeakDb, s.micAudio.muted || s.micAudio.trackMask == 0);
    if (audioRows_[2].meter) audioRows_[2].meter->setLevelDb(t.chatPeakDb, s.chatAudio.muted || s.chatAudio.trackMask == 0);

    if (fxClipGrBadge_) {
        const int grState = !s.micAudio.clipGuardEnabled ? 0 : (t.micLimiterGrDb < -0.3f ? 2 : 1);
        if (grState == 0) {
            setLabelIfChanged(fxClipGrBadge_, "ВЫКЛ");
        } else if (grState == 2) {
            setLabelIfChanged(fxClipGrBadge_, QString("GR %1 dB").arg(t.micLimiterGrDb, 0, 'f', 1));
        } else {
            setLabelIfChanged(fxClipGrBadge_, "АКТИВЕН");
        }
        if (lastGrBadgeState_ != grState) {
            lastGrBadgeState_ = grState;
            if (grState == 2) {
                fxClipGrBadge_->setStyleSheet(
                    "background-color: rgba(245, 158, 11, 60); border: 1px solid rgba(251, 191, 36, 175); "
                    "border-radius: 7px; color: #FDE68A; font-size: 10px; font-weight: 800; padding: 2px 8px;");
            } else {
                fxClipGrBadge_->setStyleSheet("");
            }
        }
    }

    // Виджет подробной статистики кодирования
    if (statsCard_ && statsCard_->isVisible()) {
        setLabelIfChanged(statEncVal_, t.encoderName.empty() ? "Ожидание" : QString::fromStdString(t.encoderName));
        const uint64_t total = t.encodedFrames + t.droppedFrames;
        const double dropPct = total > 0 ? (100.0 * t.droppedFrames / total) : 0.0;
        setLabelIfChanged(statDropVal_, QString("%1 (%2%)").arg(t.droppedFrames).arg(dropPct, 0, 'f', 1));
        setLabelIfChanged(statLatVal_, QString("%1 мс").arg(t.avgEncodeMs, 0, 'f', 1));
        setLabelIfChanged(statMemVal_, QString("%1 / %2 МБ").arg(t.bufferSizeMb, 0, 'f', 1).arg(s.maxBufferMb));
    }

    if (hudPill_ && showHudWidget_) {
        const int oldW = hudPill_->width();
        hudPill_->adjustSize();
        if (std::abs(hudPill_->width() - oldW) > 4) {
            layoutFloatingWidgets();
        }
    }
}

void GameOverlay::refreshRecentFiles(const QString& outputDir) {
    if (!recentFilesLay_) return;
    QLayoutItem* item = nullptr;
    while ((item = recentFilesLay_->takeAt(0)) != nullptr) {
        delete item->widget();
        delete item;
    }

    struct ClipEntry {
        QFileInfo fi;
        QString folderTag;
    };
    std::vector<ClipEntry> allFiles;
    QDir rootDir(outputDir);
    for (const QFileInfo& fi : rootDir.entryInfoList({"*.mp4", "*.png"}, QDir::Files)) {
        allFiles.push_back({fi, {}});
    }
    // Сканируем подпапки игр (ReLive-сортировка: <outputDir>/<GameName>/... и <outputDir>/unknown/...)
    for (const QFileInfo& sub : rootDir.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot)) {
        QDir subDir(sub.absoluteFilePath());
        const QString tag = sub.fileName();
        for (const QFileInfo& fi : subDir.entryInfoList({"*.mp4", "*.png"}, QDir::Files)) {
            allFiles.push_back({fi, tag});
        }
    }
    std::sort(allFiles.begin(), allFiles.end(), [](const ClipEntry& a, const ClipEntry& b) {
        return a.fi.lastModified() > b.fi.lastModified();
    });

    if (allFiles.empty()) {
        auto* emptyLbl = new QLabel("Сохранённых клипов и скриншотов пока нет", panel_);
        emptyLbl->setObjectName("OverlayMuted");
        recentFilesLay_->addWidget(emptyLbl);
        return;
    }

    const int count = std::min<int>(static_cast<int>(allFiles.size()), 4);
    for (int i = 0; i < count; ++i) {
        const QFileInfo& fi = allFiles[i].fi;
        const QString& tag = allFiles[i].folderTag;
        const double mb = fi.size() / (1024.0 * 1024.0);
        const bool isImg = fi.suffix().compare("png", Qt::CaseInsensitive) == 0;
        QString name = fi.fileName();
        if (name.size() > 24) name = name.left(21) + "...";

        const QString titlePart = tag.isEmpty() ? name : QString("[%1] %2").arg(tag.left(14), name);
        auto* btn = new QPushButton(
            QString("  %1  •  %2 МБ (%3)")
                .arg(titlePart)
                .arg(mb, 0, 'f', 1)
                .arg(fi.lastModified().toString("HH:mm")),
            panel_);
        btn->setObjectName("OverlayClipBtn");
        btn->setIcon(makeUiIcon(isImg ? UiIcon::Image : UiIcon::PlayClip, 14, QColor(156, 163, 175)));
        btn->setIconSize(QSize(14, 14));
        btn->setCursor(Qt::PointingHandCursor);
        const QString absPath = fi.absoluteFilePath();
        connect(btn, &QPushButton::clicked, this, [this, absPath] {
            closeOverlay(true);
            emit openFileRequested(absPath);
        });
        recentFilesLay_->addWidget(btn);
    }
}

void GameOverlay::showInlineFeedback(const QString& message, bool isError) {
    if (!feedbackBanner_) return;
    feedbackBanner_->setText(message);
    feedbackBanner_->setStyleSheet(
        isError
            ? "background-color: rgb(42, 20, 24); color: #FCA5A5; border: 1px solid rgba(239,68,68,120); "
              "border-radius: 8px; padding: 6px 10px; font-size: 12px; font-weight: 500;"
            : "background-color: rgb(22, 26, 34); color: #E5E7EB; border: 1px solid rgba(255,255,255,28); "
              "border-radius: 8px; padding: 6px 10px; font-size: 12px; font-weight: 500;");
    feedbackBanner_->setVisible(true);
    if (feedbackHideTimer_) feedbackHideTimer_->start(3000);
}

}  // namespace reliver
