#pragma once
// Минималистичное экранное уведомление (OSD) у правого края экрана.
// Плавная 120 FPS анимация выезда матовой графитовой карточки с аккуратным векторным индикатором.

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <QApplication>
#include <QEasingCurve>
#include <QElapsedTimer>
#include <QPainter>
#include <QPainterPath>
#include <QScreen>
#include <QTimer>
#include <QWidget>
#include <algorithm>
#include <cmath>

#include "ui/icons.h"

namespace reliver {

class OverlayNotification : public QWidget {
    Q_OBJECT
public:
    enum class Kind {
        ReplaySaved,
        RecordingStart,
        RecordingSaved,
        Screenshot,
        AudioToggle,
        Error
    };

    explicit OverlayNotification(QWidget* parent = nullptr)
        : QWidget(parent, Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint |
                              Qt::WindowDoesNotAcceptFocus | Qt::WindowTransparentForInput) {
        setAttribute(Qt::WA_TranslucentBackground, true);
        setAttribute(Qt::WA_ShowWithoutActivating, true);
        setAttribute(Qt::WA_OpaquePaintEvent, false);
        setFixedSize(kFullWidth, kHeight);

        animTimer_ = new QTimer(this);
        animTimer_->setTimerType(Qt::PreciseTimer);
        animTimer_->setInterval(8);
        connect(animTimer_, &QTimer::timeout, this, &OverlayNotification::onAnimTick);
    }

    void showOverlay(Kind kind, const QString& title, const QString& subtitle) {
        kind_ = kind;
        title_ = title;
        subtitle_ = subtitle;

        QScreen* scr = QGuiApplication::primaryScreen();
        const QRect sg = scr ? scr->geometry() : QRect(0, 0, 1920, 1080);
        const int winX = sg.right() + 1 - kFullWidth - 16;
        const int topY = sg.top() + 24;

        if (pos() != QPoint(winX, topY)) {
            move(winX, topY);
        }

        clockStarted_ = false;
        clock_.restart();

        if (!isVisible()) {
            show();
        }
        raise();

        if (HWND hwnd = reinterpret_cast<HWND>(winId())) {
            if (!winStylesApplied_) {
                winStylesApplied_ = true;
                LONG_PTR ex = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
                SetWindowLongPtrW(hwnd, GWL_EXSTYLE,
                                  ex | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE);
                SetWindowDisplayAffinity(hwnd, 0x00000011 /*WDA_EXCLUDEFROMCAPTURE*/);
            }
            SetWindowPos(hwnd, HWND_TOPMOST, winX, topY, kFullWidth, kHeight,
                         SWP_NOACTIVATE | SWP_SHOWWINDOW | SWP_NOSENDCHANGING);
        }

        if (!animTimer_->isActive()) animTimer_->start();
        update();
    }

protected:
    void paintEvent(QPaintEvent*) override {
        if (!clockStarted_) {
            clock_.restart();
            clockStarted_ = true;
        }
        const qint64 t = clock_.elapsed();
        if (t >= kTotalMs) return;

        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setRenderHint(QPainter::TextAntialiasing, true);

        double slide = 1.0;
        double alpha = 1.0;
        if (t < kEnterMs) {
            const double u = std::clamp(static_cast<double>(t) / kEnterMs, 0.0, 1.0);
            QEasingCurve c(QEasingCurve::OutQuart);
            slide = c.valueForProgress(u);
            alpha = std::clamp(u * 1.6, 0.0, 1.0);
        } else if (t > kExitStartMs) {
            const double u = std::clamp(static_cast<double>(t - kExitStartMs) / kExitDurationMs, 0.0, 1.0);
            QEasingCurve c(QEasingCurve::InCubic);
            slide = 1.0 - c.valueForProgress(u);
            alpha = std::clamp(1.0 - u * 1.2, 0.0, 1.0);
        }

        const double shiftX = (1.0 - slide) * 44.0;
        const QRectF cardRect(4.0 + shiftX, 4.0, kFullWidth - 8.0, kHeight - 8.0);
        const QColor accent = accentColor();

        // Тонкая мягкая тень
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(0, 0, 0, static_cast<int>(70 * alpha)));
        p.drawRoundedRect(cardRect.adjusted(-2, -1, 2, 3), 12.0, 12.0);

        QPainterPath clipPath;
        clipPath.addRoundedRect(cardRect, 11.0, 11.0);
        p.save();
        p.setClipPath(clipPath);

        // Строгая обсидиановая карточка
        p.fillPath(clipPath, QColor(15, 17, 22, static_cast<int>(244 * alpha)));

        // Тонкий левый акцентный штрих (3px)
        QColor barCol = accent;
        barCol.setAlphaF(alpha);
        p.fillRect(QRectF(cardRect.left(), cardRect.top(), 3.0, cardRect.height()), barCol);

        // Тонкая нижняя линия удержания (1.5px)
        const double holdProg = std::clamp(1.0 - static_cast<double>(t) / kExitStartMs, 0.0, 1.0);
        QColor progCol = accent;
        progCol.setAlphaF(alpha * 0.65);
        p.fillRect(QRectF(cardRect.left(), cardRect.bottom() - 1.5, cardRect.width() * holdProg, 1.5), progCol);

        // Иконка слева
        const QPointF iconCenter(cardRect.left() + 28.0, cardRect.center().y());
        drawBadgeIcon(p, iconCenter, accent, alpha, t);

        // Заголовок (приводим КАПС к спокойному виду, если передан в верхнем регистре)
        QString cleanTitle = title_;
        if (cleanTitle == cleanTitle.toUpper() && cleanTitle.size() > 3) {
            cleanTitle = cleanTitle.left(1).toUpper() + cleanTitle.mid(1).toLower();
        }

        QFont titleFont = font();
        titleFont.setPixelSize(13);
        titleFont.setWeight(QFont::DemiBold);
        p.setFont(titleFont);
        QColor tCol(243, 244, 246);
        tCol.setAlphaF(alpha);
        p.setPen(tCol);
        p.drawText(QRectF(cardRect.left() + 52.0, cardRect.top() + 10.0, cardRect.width() - 64.0, 19.0),
                   Qt::AlignLeft | Qt::AlignVCenter, cleanTitle);

        QFont subFont = font();
        subFont.setPixelSize(11);
        p.setFont(subFont);
        QColor sCol(142, 150, 164);
        sCol.setAlphaF(alpha);
        p.setPen(sCol);
        const QString elidedSub =
            p.fontMetrics().elidedText(subtitle_, Qt::ElideMiddle, static_cast<int>(cardRect.width() - 66.0));
        p.drawText(QRectF(cardRect.left() + 52.0, cardRect.top() + 30.0, cardRect.width() - 64.0, 17.0),
                   Qt::AlignLeft | Qt::AlignVCenter, elidedSub);

        p.restore();

        // Тонкая 1px рамка карточки
        p.setPen(QPen(QColor(255, 255, 255, static_cast<int>(28 * alpha)), 1.0));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(cardRect, 11.0, 11.0);
    }

private:
    static constexpr int kFullWidth = 344;
    static constexpr int kHeight = 66;

    static constexpr qint64 kEnterMs = 240;
    static constexpr qint64 kExitStartMs = 2400;
    static constexpr qint64 kExitDurationMs = 240;
    static constexpr qint64 kTotalMs = kExitStartMs + kExitDurationMs;

    void drawBadgeIcon(QPainter& p, const QPointF& center, const QColor& accent, double alpha, qint64 elapsedMs) {
        p.save();
        QColor ringBg = accent;
        ringBg.setAlphaF(0.14 * alpha);
        p.setPen(QPen(QColor(accent.red(), accent.green(), accent.blue(), static_cast<int>(90 * alpha)), 1.0));
        p.setBrush(ringBg);
        p.drawEllipse(center, 14.0, 14.0);

        QColor fg = accent.lighter(115);
        fg.setAlphaF(alpha);

        if (kind_ == Kind::ReplaySaved || kind_ == Kind::RecordingSaved) {
            const double checkProg = std::clamp((elapsedMs - 60.0) / 260.0, 0.0, 1.0);
            if (checkProg > 0.01) {
                p.setPen(QPen(fg, 2.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
                const QPointF p1(center.x() - 5.0, center.y() + 0.3);
                const QPointF p2(center.x() - 1.2, center.y() + 4.2);
                const QPointF p3(center.x() + 5.8, center.y() - 3.6);
                if (checkProg < 0.45) {
                    p.drawLine(p1, p1 + (p2 - p1) * (checkProg / 0.45));
                } else {
                    p.drawLine(p1, p2);
                    p.drawLine(p2, p2 + (p3 - p2) * ((checkProg - 0.45) / 0.55));
                }
            }
        } else if (kind_ == Kind::RecordingStart) {
            p.setPen(Qt::NoPen);
            p.setBrush(fg);
            p.drawEllipse(center, 5.0, 5.0);
        } else if (kind_ == Kind::Screenshot) {
            p.translate(center.x() - 8.5, center.y() - 8.5);
            paintStylizedIcon(p, UiIcon::Camera, 17.0, fg);
        } else if (kind_ == Kind::AudioToggle) {
            p.translate(center.x() - 8.5, center.y() - 8.5);
            paintStylizedIcon(p, UiIcon::Mic, 17.0, fg);
        } else {
            p.setPen(QPen(fg, 2.0, Qt::SolidLine, Qt::RoundCap));
            p.drawLine(QPointF(center.x(), center.y() - 4.8), QPointF(center.x(), center.y() + 1.2));
            p.setPen(Qt::NoPen);
            p.setBrush(fg);
            p.drawEllipse(QPointF(center.x(), center.y() + 4.8), 1.3, 1.3);
        }
        p.restore();
    }

    void onAnimTick() {
        if (clockStarted_ && clock_.elapsed() >= kTotalMs) {
            animTimer_->stop();
            hide();
            return;
        }
        update();
    }

    QColor accentColor() const {
        switch (kind_) {
            case Kind::ReplaySaved: return QColor(16, 185, 129);
            case Kind::RecordingStart: return QColor(239, 68, 68);
            case Kind::RecordingSaved: return QColor(59, 130, 246);
            case Kind::Screenshot: return QColor(96, 165, 250);
            case Kind::AudioToggle: return QColor(245, 158, 11);
            case Kind::Error: return QColor(239, 68, 68);
        }
        return QColor(59, 130, 246);
    }

    Kind kind_ = Kind::ReplaySaved;
    QString title_;
    QString subtitle_;
    QElapsedTimer clock_;
    QTimer* animTimer_ = nullptr;
    bool clockStarted_ = false;
    bool winStylesApplied_ = false;
};

}  // namespace reliver
