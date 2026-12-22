#pragma once
// Минималистичные кастомные виджеты Reliver («Obsidian Studio»):
// - CircularBufferGauge: строгий линейный индикатор буфера повтора с крупным таймером
// - AudioMeterBar: тонкий студийный индикатор уровня звука в дБ без визуального шума
// - ToggleSwitch: лаконичный переключатель (40x22)
// - HotkeyCaptureButton: компактная клавиша ввода комбинации

#include <QKeyEvent>
#include <QKeySequence>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QSizePolicy>
#include <QVariantAnimation>
#include <QWidget>
#include <algorithm>
#include <cmath>
#include <vector>

#include "ui/i18n.h"

namespace reliver {

// Строгий линейный индикатор буфера повтора (сохраняет имя класса для совместимости с движком телеметрии)
class CircularBufferGauge : public QWidget {
    Q_OBJECT
public:
    explicit CircularBufferGauge(QWidget* parent = nullptr) : QWidget(parent) {
        setFixedHeight(48);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    }

    void setValues(int currentSec, int maxSec, bool active) {
        const int c = std::max(0, currentSec);
        const int m = std::max(1, maxSec);
        if (currentSec_ == c && maxSec_ == m && active_ == active) return;
        currentSec_ = c;
        maxSec_ = m;
        active_ = active;
        if (isVisible()) update();
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);

        const int w = width();
        const int curM = currentSec_ / 60;
        const int curS = currentSec_ % 60;
        const int maxM = maxSec_ / 60;
        const int maxS = maxSec_ % 60;

        const QString curText = QString("%1:%2").arg(curM, 2, 10, QChar('0')).arg(curS, 2, 10, QChar('0'));
        const QString maxText = QString(" / %1:%2").arg(maxM, 2, 10, QChar('0')).arg(maxS, 2, 10, QChar('0'));

        QFont mainFont = font();
        mainFont.setPixelSize(24);
        mainFont.setWeight(QFont::DemiBold);
        p.setFont(mainFont);
        p.setPen(active_ ? QColor(243, 244, 246) : QColor(133, 141, 155));

        const QFontMetrics fmMain(mainFont);
        const int curW = fmMain.horizontalAdvance(curText);
        p.drawText(QRect(0, 0, curW + 4, 30), Qt::AlignLeft | Qt::AlignBaseline, curText);

        QFont subFont = font();
        subFont.setPixelSize(13);
        subFont.setWeight(QFont::Medium);
        p.setFont(subFont);
        p.setPen(QColor(115, 123, 138));
        p.drawText(QRect(curW + 2, 6, 110, 24), Qt::AlignLeft | Qt::AlignVCenter, maxText);

        // Правый тихий индикатор статуса
        const QString stText = active_ ? i18n::tr("В памяти") : i18n::tr("Остановлен");
        QFont stFont = font();
        stFont.setPixelSize(11);
        stFont.setWeight(QFont::Medium);
        p.setFont(stFont);
        const QFontMetrics fmSt(stFont);
        const int stW = fmSt.horizontalAdvance(stText);
        p.setPen(active_ ? QColor(156, 163, 175) : QColor(107, 114, 128));
        p.drawText(QRect(w - stW, 7, stW, 20), Qt::AlignRight | Qt::AlignVCenter, stText);

        p.setPen(Qt::NoPen);
        p.setBrush(active_ ? QColor(16, 185, 129) : QColor(107, 114, 128));
        p.drawEllipse(QPointF(w - stW - 9.0, 17.0), 3.0, 3.0);

        // Тонкая 4px шкала заполнения буфера
        const QRectF track(0, 38, w, 4);
        p.setBrush(QColor(255, 255, 255, 20));
        p.drawRoundedRect(track, 2, 2);

        if (active_) {
            const double ratio = std::clamp(static_cast<double>(currentSec_) / maxSec_, 0.0, 1.0);
            const double fillW = std::max(4.0, ratio * w);
            p.setBrush(QColor(229, 231, 235));
            p.drawRoundedRect(QRectF(0, 38, fillW, 4), 2, 2);
        }
    }

private:
    int currentSec_ = 0;
    int maxSec_ = 120;
    bool active_ = false;
};

// Тонкий минималистичный индикатор уровня звука (-60 .. 0 dB)
class AudioMeterBar : public QWidget {
    Q_OBJECT
public:
    explicit AudioMeterBar(QWidget* parent = nullptr) : QWidget(parent) {
        setFixedHeight(8);
    }

    void setLevelDb(float db, bool muted = false) {
        const float clamped = muted ? -60.0f : std::clamp(db, -60.0f, 0.0f);
        if (muted_ == muted && std::fabs(db_ - clamped) < 0.25f) return;
        db_ = clamped;
        muted_ = muted;
        if (isVisible()) update();
    }

    void setGateThresholds(bool enabled, float closeDb, float openDb) {
        if (gateEnabled_ == enabled && std::fabs(gateCloseDb_ - closeDb) < 0.1f &&
            std::fabs(gateOpenDb_ - openDb) < 0.1f) {
            return;
        }
        gateEnabled_ = enabled;
        gateCloseDb_ = closeDb;
        gateOpenDb_ = openDb;
        if (isVisible()) update();
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);

        const double w = width();
        const QRectF track(0.0, 2.0, w, 4.0);

        p.setPen(Qt::NoPen);
        p.setBrush(QColor(255, 255, 255, 18));
        p.drawRoundedRect(track, 2.0, 2.0);

        const double norm = (db_ + 60.0) / 60.0;
        if (norm > 0.006 && !muted_) {
            QLinearGradient grad(0, 0, w, 0);
            grad.setColorAt(0.0, QColor(52, 211, 153, 210));
            grad.setColorAt(0.75, QColor(52, 211, 153, 230));
            grad.setColorAt(0.90, QColor(251, 191, 36, 235));
            grad.setColorAt(1.0, QColor(239, 68, 68, 245));

            p.setBrush(grad);
            const double fillW = std::clamp(norm * w, 3.0, w);
            p.drawRoundedRect(QRectF(0.0, 2.0, fillW, 4.0), 2.0, 2.0);
        }

        if (gateEnabled_ && !muted_) {
            const double openNorm = std::clamp((gateOpenDb_ + 60.0) / 60.0, 0.0, 1.0);
            const double openX = openNorm * (w - 2.0) + 1.0;
            p.setPen(QPen(QColor(229, 231, 235, 180), 1.4));
            p.drawLine(QPointF(openX, 0.5), QPointF(openX, 7.5));
        }
    }

private:
    float db_ = -60.0f;
    bool muted_ = false;
    bool gateEnabled_ = false;
    float gateCloseDb_ = -32.0f;
    float gateOpenDb_ = -26.0f;
};

// Лаконичный переключатель (40x22 px, сдержанный студийный синий в активном состоянии)
class ToggleSwitch : public QWidget {
    Q_OBJECT
public:
    explicit ToggleSwitch(bool checked = false, QWidget* parent = nullptr)
        : QWidget(parent), checked_(checked), pos_(checked ? 1.0 : 0.0) {
        setFixedSize(40, 22);
        setCursor(Qt::PointingHandCursor);
        anim_ = new QVariantAnimation(this);
        anim_->setDuration(130);
        anim_->setEasingCurve(QEasingCurve::OutCubic);
        connect(anim_, &QVariantAnimation::valueChanged, this, [this](const QVariant& v) {
            pos_ = v.toDouble();
            update();
        });
    }

    bool isChecked() const { return checked_; }
    void setChecked(bool c) {
        if (checked_ == c) return;
        checked_ = c;
        anim_->stop();
        pos_ = c ? 1.0 : 0.0;
        update();
    }

signals:
    void toggled(bool checked);

protected:
    void mousePressEvent(QMouseEvent* e) override {
        if (e->button() == Qt::LeftButton) {
            checked_ = !checked_;
            anim_->stop();
            anim_->setStartValue(pos_);
            anim_->setEndValue(checked_ ? 1.0 : 0.0);
            anim_->start();
            emit toggled(checked_);
        }
    }

    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);

        const QRectF r(1.0, 1.0, width() - 2.0, height() - 2.0);
        const double rad = r.height() / 2.0;

        p.setPen(QPen(QColor(255, 255, 255, static_cast<int>(24 * (1.0 - pos_))), 1.0));
        p.setBrush(QColor(34, 38, 47));
        p.drawRoundedRect(r, rad, rad);

        if (pos_ > 0.01) {
            p.setPen(Qt::NoPen);
            p.setBrush(QColor(59, 130, 246, static_cast<int>(255 * pos_)));
            p.drawRoundedRect(r, rad, rad);
        }

        const double knobD = height() - 6.0;
        const double knobX = 3.0 + pos_ * (width() - knobD - 6.0);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(0, 0, 0, 65));
        p.drawEllipse(QRectF(knobX, 3.6, knobD, knobD));

        const int cVal = static_cast<int>(190 + 65 * pos_);
        p.setBrush(QColor(cVal, cVal + 2 > 255 ? 255 : cVal + 2, cVal + 5 > 255 ? 255 : cVal + 5));
        p.drawEllipse(QRectF(knobX, 3.0, knobD, knobD));
    }

private:
    bool checked_ = false;
    double pos_ = 0.0;
    QVariantAnimation* anim_ = nullptr;
};

// Компактная клавиша ввода комбинации (Keycap)
class HotkeyCaptureButton : public QPushButton {
    Q_OBJECT
public:
    explicit HotkeyCaptureButton(const QString& seq = {}, QWidget* parent = nullptr)
        : QPushButton(parent), seq_(seq) {
        setCheckable(true);
        setCursor(Qt::PointingHandCursor);
        setMinimumHeight(30);
        updateText();
        connect(this, &QPushButton::toggled, this, [this](bool on) {
            capturing_ = on;
            updateText();
        });
    }

    QString keySequence() const { return seq_; }
    void setKeySequence(const QString& s) {
        seq_ = s;
        capturing_ = false;
        setChecked(false);
        updateText();
    }

signals:
    void keySequenceChanged(const QString& newSeq);

protected:
    void keyPressEvent(QKeyEvent* e) override {
        if (!capturing_) {
            QPushButton::keyPressEvent(e);
            return;
        }
        const int key = e->key();
        if (key == Qt::Key_Control || key == Qt::Key_Shift || key == Qt::Key_Alt || key == Qt::Key_Meta)
            return;
        if (key == Qt::Key_Escape) {
            capturing_ = false;
            setChecked(false);
            updateText();
            return;
        }
        QKeySequence ks(e->modifiers() | key);
        seq_ = ks.toString(QKeySequence::PortableText);
        capturing_ = false;
        setChecked(false);
        updateText();
        emit keySequenceChanged(seq_);
    }

    void focusOutEvent(QFocusEvent* e) override {
        if (capturing_) {
            capturing_ = false;
            setChecked(false);
            updateText();
        }
        QPushButton::focusOutEvent(e);
    }

private:
    void updateText() {
        if (capturing_) {
            setText(i18n::tr("Нажмите клавиши..."));
        } else if (seq_.isEmpty()) {
            setText(i18n::tr("Не задано"));
        } else {
            QString pretty = seq_;
            pretty.replace("+", " + ");
            setText(pretty);
        }
    }

    QString seq_;
    bool capturing_ = false;
};

// Тонкие геометричные векторные иконки (17x17 px @2x HiDPI) для боковой навигации
inline QIcon makeSidebarNavIcon(int index, const QColor& col) {
    QPixmap pm(34, 34);
    pm.setDevicePixelRatio(2.0);
    pm.fill(Qt::transparent);

    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing, true);
    QPen pen(col, 1.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
    p.setPen(pen);
    p.setBrush(Qt::NoBrush);

    switch (index) {
        case 0: {  // Обзор / Главная (4 чистых квадрата сетки)
            p.drawRoundedRect(QRectF(2.5, 2.5, 5.0, 5.0), 1.3, 1.3);
            p.drawRoundedRect(QRectF(9.5, 2.5, 5.0, 5.0), 1.3, 1.3);
            p.drawRoundedRect(QRectF(2.5, 9.5, 5.0, 5.0), 1.3, 1.3);
            p.drawRoundedRect(QRectF(9.5, 9.5, 5.0, 5.0), 1.3, 1.3);
            break;
        }
        case 1: {  // Захват и звук (Экран + лаконичный импульс)
            p.drawRoundedRect(QRectF(2.0, 3.0, 13.0, 9.2), 1.8, 1.8);
            p.drawLine(QPointF(5.8, 14.6), QPointF(11.2, 14.6));
            p.drawLine(QPointF(8.5, 12.2), QPointF(8.5, 14.6));
            QPainterPath wave;
            wave.moveTo(4.8, 7.6);
            wave.lineTo(6.6, 5.6);
            wave.lineTo(8.5, 9.6);
            wave.lineTo(10.4, 6.4);
            wave.lineTo(12.2, 7.6);
            p.drawPath(wave);
            break;
        }
        case 2: {  // Кодирование (Минималистичный кристалл GPU)
            p.drawRoundedRect(QRectF(3.8, 3.8, 9.4, 9.4), 1.8, 1.8);
            p.drawRoundedRect(QRectF(6.5, 6.5, 4.0, 4.0), 0.8, 0.8);
            for (double o : {5.8, 8.5, 11.2}) {
                p.drawLine(QPointF(o, 2.0), QPointF(o, 3.8));
                p.drawLine(QPointF(o, 13.2), QPointF(o, 15.0));
                p.drawLine(QPointF(2.0, o), QPointF(3.8, o));
                p.drawLine(QPointF(13.2, o), QPointF(15.0, o));
            }
            break;
        }
        case 3: default: {  // Настройки (Строгие эквалайзерные линии)
            const double ys[3] = {4.5, 8.5, 12.5};
            const double xs[3] = {6.2, 11.0, 7.8};
            for (int r = 0; r < 3; ++r) {
                p.drawLine(QPointF(2.5, ys[r]), QPointF(14.5, ys[r]));
                p.setBrush(QColor(15, 17, 22));
                p.drawEllipse(QPointF(xs[r], ys[r]), 1.6, 1.6);
            }
            break;
        }
    }
    return QIcon(pm);
}

// Строгий геометричный студийный знак Reliver (матовый анодированный обсидиан, титановая дуга повтора и точка записи)
inline QPixmap makeReliverLogoPixmap(int size) {
    QPixmap pm(size * 2, size * 2);
    pm.setDevicePixelRatio(2.0);
    pm.fill(Qt::transparent);

    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing, true);

    const double s = size;
    const double pad = s * 0.055;
    const QRectF bgRect(pad, pad, s - 2.0 * pad, s - 2.0 * pad);
    const double rad = s * 0.235;

    // 1. Анодированный обсидиановый корпус с мягкой верхней фаской
    QLinearGradient bgGrad(0, bgRect.top(), 0, bgRect.bottom());
    bgGrad.setColorAt(0.0, QColor(35, 39, 48));
    bgGrad.setColorAt(0.45, QColor(19, 21, 27));
    bgGrad.setColorAt(1.0, QColor(10, 12, 16));

    QLinearGradient rimGrad(0, bgRect.top(), 0, bgRect.bottom());
    rimGrad.setColorAt(0.0, QColor(255, 255, 255, 76));
    rimGrad.setColorAt(1.0, QColor(255, 255, 255, 18));

    p.setPen(QPen(QBrush(rimGrad), std::max(0.9, s * 0.025)));
    p.setBrush(bgGrad);
    p.drawRoundedRect(bgRect, rad, rad);

    // 2. Утопленный диск объектива на средних/крупных размерах
    if (size >= 24) {
        const double wellR = s * 0.345;
        const QPointF center(s * 0.5, s * 0.5);
        p.setPen(QPen(QColor(255, 255, 255, 18), std::max(0.8, s * 0.012)));
        p.setBrush(QColor(9, 10, 14, 130));
        p.drawEllipse(center, wellR, wellR);
    }

    // 3. Титаново-белая дуга мгновенного повтора (260 градусов, круглая пятка + плоский стык со стрелкой)
    const double arcR = s * 0.245;
    const double strokeW = std::max(1.55, s * 0.086);
    const QRectF ringRect(s * 0.5 - arcR, s * 0.5 - arcR, arcR * 2.0, arcR * 2.0);
    QLinearGradient arcGrad(0, s * 0.2, 0, s * 0.8);
    arcGrad.setColorAt(0.0, QColor(247, 248, 250));
    arcGrad.setColorAt(1.0, QColor(198, 205, 216));

    QPen arcPen(QBrush(arcGrad), strokeW, Qt::SolidLine, Qt::FlatCap);
    p.setPen(arcPen);
    p.setBrush(Qt::NoBrush);
    p.drawArc(ringRect, -48 * 16, -260 * 16);

    // Скругление стартовой пятки дуги (+48° экранных координат)
    const double tailRad = 48.0 * 3.14159265358979323846 / 180.0;
    p.setPen(Qt::NoPen);
    p.setBrush(arcGrad);
    p.drawEllipse(QPointF(s * 0.5 + arcR * std::cos(tailRad), s * 0.5 + arcR * std::sin(tailRad)),
                  strokeW * 0.5, strokeW * 0.5);

    // 4. Бесшовный острый геометричный наконечник стрелки (-52° экранных координат)
    const double radAng = -52.0 * 3.14159265358979323846 / 180.0;
    const double tipCx = s * 0.5 + arcR * std::cos(radAng);
    const double tipCy = s * 0.5 + arcR * std::sin(radAng);
    const double tx = -std::sin(radAng);
    const double ty = std::cos(radAng);
    const double nx = std::cos(radAng);
    const double ny = std::sin(radAng);
    const double aw = std::max(2.2, s * 0.128);

    QPainterPath arrow;
    arrow.moveTo(tipCx + tx * aw * 0.92, tipCy + ty * aw * 0.92);
    arrow.lineTo(tipCx - tx * aw * 0.10 + nx * aw * 0.72, tipCy - ty * aw * 0.10 + ny * aw * 0.72);
    arrow.lineTo(tipCx - tx * aw * 0.10 - nx * aw * 0.72, tipCy - ty * aw * 0.10 - ny * aw * 0.72);
    arrow.closeSubpath();
    p.setBrush(QColor(245, 247, 250));
    p.drawPath(arrow);

    // 5. Студийная красная точка записи в центре
    const double dotR = std::max(1.45, s * 0.088);
    QLinearGradient dotGrad(s * 0.4, s * 0.4, s * 0.6, s * 0.6);
    dotGrad.setColorAt(0.0, QColor(248, 88, 88));
    dotGrad.setColorAt(1.0, QColor(214, 38, 38));
    p.setBrush(dotGrad);
    p.drawEllipse(QPointF(s * 0.50, s * 0.50), dotR, dotR);
    return pm;
}

inline QIcon makeReliverAppIcon() {
    QIcon icon;
    for (int sz : {16, 24, 32, 48, 64, 128, 256}) {
        icon.addPixmap(makeReliverLogoPixmap(sz));
    }
    return icon;
}

// Сдержанный мини-график частоты кадров (FPS Sparkline)
class FpsSparklineWidget : public QWidget {
    Q_OBJECT
public:
    explicit FpsSparklineWidget(QWidget* parent = nullptr) : QWidget(parent) {
        setFixedHeight(44);
    }

    void setSamples(const std::vector<float>& history, double monitorHz) {
        history_ = history;
        monitorHz_ = std::clamp(monitorHz, 30.0, 500.0);
        if (isVisible()) update();
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);

        const QRectF r = rect().adjusted(0.5, 0.5, -0.5, -0.5);
        p.setPen(QPen(QColor(255, 255, 255, 18), 1.0));
        p.setBrush(QColor(9, 11, 15, 210));
        p.drawRoundedRect(r, 7, 7);

        double maxScale = std::max(60.0, monitorHz_ * 1.08);
        for (float v : history_) {
            if (static_cast<double>(v) * 1.12 > maxScale) {
                maxScale = static_cast<double>(v) * 1.12;
            }
        }

        const double padX = 5.0;
        const double padY = 5.0;
        const double innerW = std::max(1.0, r.width() - padX * 2.0);
        const double innerH = std::max(1.0, r.height() - padY * 2.0);

        p.setPen(QPen(QColor(255, 255, 255, 14), 1.0, Qt::DashLine));
        p.drawLine(QPointF(r.left() + padX, r.top() + padY + innerH * 0.5),
                   QPointF(r.right() - padX, r.top() + padY + innerH * 0.5));

        if (history_.size() < 2) return;

        const size_t n = history_.size();
        QPainterPath linePath;
        QPainterPath fillPath;
        for (size_t i = 0; i < n; ++i) {
            const double normX = static_cast<double>(i) / static_cast<double>(n - 1);
            const double normY = std::clamp(static_cast<double>(history_[i]) / maxScale, 0.0, 1.0);
            const double x = r.left() + padX + normX * innerW;
            const double y = r.bottom() - padY - normY * innerH;
            if (i == 0) {
                linePath.moveTo(x, y);
                fillPath.moveTo(x, r.bottom() - padY);
                fillPath.lineTo(x, y);
            } else {
                linePath.lineTo(x, y);
                fillPath.lineTo(x, y);
            }
        }
        fillPath.lineTo(r.left() + padX + innerW, r.bottom() - padY);
        fillPath.closeSubpath();

        QLinearGradient areaGrad(0, r.top(), 0, r.bottom());
        areaGrad.setColorAt(0.0, QColor(96, 165, 250, 48));
        areaGrad.setColorAt(1.0, QColor(96, 165, 250, 0));
        p.setPen(Qt::NoPen);
        p.setBrush(areaGrad);
        p.drawPath(fillPath);

        p.setPen(QPen(QColor(147, 197, 253), 1.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.setBrush(Qt::NoBrush);
        p.drawPath(linePath);
    }

private:
    std::vector<float> history_;
    double monitorHz_ = 60.0;
};

}  // namespace reliver
