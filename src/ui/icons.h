#pragma once
// Единая библиотека рисованных стилизованных векторных значков Reliver (2x HiDPI QPainter).
// Полностью заменяет системные эмодзи-стикеры на аккуратную неоново-контурную графику в едином стиле.

#include <QColor>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QWidget>
#include <algorithm>
#include <cmath>

namespace reliver {

enum class UiIcon {
    Save,
    Replay,
    Record,
    Stop,
    Camera,
    Image,
    PlayClip,
    Folder,
    FolderOpen,
    Refresh,
    Sliders,
    Dashboard,
    Widgets,
    Monitor,
    Window,
    Gamepad,
    Mic,
    Chat,
    Music,
    Speaker,
    SpeakerMuted,
    Shield,
    Bolt,
    Chip,
    Pin,
    Move,
    Chart,
    Hud,
    Bell,
    FlagOsd,
    Headphones,
    ChevronDown,
    ChevronUp,
    Check,
    Close,
    SparkAuto,
    VendorAmd,
    VendorNvidia,
    VendorIntel,
    VendorDx12,
};

inline void paintStylizedIcon(QPainter& p, UiIcon kind, double s, const QColor& col) {
    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    const double lw = std::max(1.3, s * 0.095);
    QPen pen(col, lw, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
    p.setPen(pen);
    p.setBrush(Qt::NoBrush);

    switch (kind) {
        case UiIcon::Save: {
            QPainterPath box;
            box.moveTo(s * 0.20, s * 0.16);
            box.lineTo(s * 0.68, s * 0.16);
            box.lineTo(s * 0.82, s * 0.30);
            box.lineTo(s * 0.82, s * 0.84);
            box.lineTo(s * 0.20, s * 0.84);
            box.closeSubpath();
            p.drawPath(box);
            p.drawRect(QRectF(s * 0.33, s * 0.16, s * 0.28, s * 0.20));
            p.drawRoundedRect(QRectF(s * 0.30, s * 0.54, s * 0.42, s * 0.30), 1.5, 1.5);
            break;
        }
        case UiIcon::Replay: {
            const QRectF r(s * 0.18, s * 0.18, s * 0.64, s * 0.64);
            p.drawArc(r, 45 * 16, 275 * 16);
            QPainterPath arr;
            arr.moveTo(s * 0.58, s * 0.17);
            arr.lineTo(s * 0.77, s * 0.23);
            arr.lineTo(s * 0.71, s * 0.42);
            p.drawPath(arr);
            break;
        }
        case UiIcon::Record: {
            QColor ring = col;
            ring.setAlpha(115);
            p.setPen(QPen(ring, lw));
            p.drawEllipse(QPointF(s * 0.50, s * 0.50), s * 0.36, s * 0.36);
            p.setPen(Qt::NoPen);
            p.setBrush(col);
            p.drawEllipse(QPointF(s * 0.50, s * 0.50), s * 0.21, s * 0.21);
            break;
        }
        case UiIcon::Stop: {
            p.setPen(Qt::NoPen);
            p.setBrush(col);
            p.drawRoundedRect(QRectF(s * 0.24, s * 0.24, s * 0.52, s * 0.52), s * 0.10, s * 0.10);
            break;
        }
        case UiIcon::Camera: {
            QPainterPath body;
            body.addRoundedRect(QRectF(s * 0.14, s * 0.28, s * 0.72, s * 0.52), s * 0.11, s * 0.11);
            p.drawPath(body);
            QPainterPath top;
            top.moveTo(s * 0.33, s * 0.28);
            top.lineTo(s * 0.39, s * 0.17);
            top.lineTo(s * 0.61, s * 0.17);
            top.lineTo(s * 0.67, s * 0.28);
            p.drawPath(top);
            p.drawEllipse(QPointF(s * 0.50, s * 0.54), s * 0.15, s * 0.15);
            break;
        }
        case UiIcon::Image: {
            p.drawRoundedRect(QRectF(s * 0.15, s * 0.18, s * 0.70, s * 0.64), s * 0.10, s * 0.10);
            p.drawEllipse(QPointF(s * 0.35, s * 0.37), s * 0.06, s * 0.06);
            QPainterPath mtn;
            mtn.moveTo(s * 0.20, s * 0.74);
            mtn.lineTo(s * 0.43, s * 0.50);
            mtn.lineTo(s * 0.57, s * 0.64);
            mtn.lineTo(s * 0.68, s * 0.53);
            mtn.lineTo(s * 0.82, s * 0.74);
            p.drawPath(mtn);
            break;
        }
        case UiIcon::PlayClip: {
            p.drawRoundedRect(QRectF(s * 0.14, s * 0.18, s * 0.72, s * 0.64), s * 0.12, s * 0.12);
            QPainterPath tri;
            tri.moveTo(s * 0.42, s * 0.35);
            tri.lineTo(s * 0.65, s * 0.50);
            tri.lineTo(s * 0.42, s * 0.65);
            tri.closeSubpath();
            p.setBrush(col);
            p.setPen(Qt::NoPen);
            p.drawPath(tri);
            break;
        }
        case UiIcon::Folder: {
            QPainterPath fp;
            fp.moveTo(s * 0.14, s * 0.26);
            fp.lineTo(s * 0.39, s * 0.26);
            fp.lineTo(s * 0.47, s * 0.36);
            fp.lineTo(s * 0.86, s * 0.36);
            fp.lineTo(s * 0.86, s * 0.78);
            fp.lineTo(s * 0.14, s * 0.78);
            fp.closeSubpath();
            p.drawPath(fp);
            break;
        }
        case UiIcon::FolderOpen: {
            QPainterPath back;
            back.moveTo(s * 0.14, s * 0.76);
            back.lineTo(s * 0.14, s * 0.25);
            back.lineTo(s * 0.38, s * 0.25);
            back.lineTo(s * 0.46, s * 0.34);
            back.lineTo(s * 0.78, s * 0.34);
            back.lineTo(s * 0.78, s * 0.45);
            p.drawPath(back);
            QPainterPath flap;
            flap.moveTo(s * 0.14, s * 0.76);
            flap.lineTo(s * 0.25, s * 0.46);
            flap.lineTo(s * 0.88, s * 0.46);
            flap.lineTo(s * 0.77, s * 0.76);
            flap.closeSubpath();
            p.drawPath(flap);
            break;
        }
        case UiIcon::Refresh: {
            const QRectF r(s * 0.20, s * 0.20, s * 0.60, s * 0.60);
            p.drawArc(r, 35 * 16, 130 * 16);
            p.drawArc(r, 215 * 16, 130 * 16);
            QPainterPath a1;
            a1.moveTo(s * 0.63, s * 0.18);
            a1.lineTo(s * 0.78, s * 0.26);
            a1.lineTo(s * 0.69, s * 0.40);
            p.drawPath(a1);
            QPainterPath a2;
            a2.moveTo(s * 0.37, s * 0.82);
            a2.lineTo(s * 0.22, s * 0.74);
            a2.lineTo(s * 0.31, s * 0.60);
            p.drawPath(a2);
            break;
        }
        case UiIcon::Sliders: {
            const double ys[3] = {s * 0.27, s * 0.50, s * 0.73};
            const double xs[3] = {s * 0.36, s * 0.66, s * 0.46};
            for (int i = 0; i < 3; ++i) {
                p.drawLine(QPointF(s * 0.16, ys[i]), QPointF(s * 0.84, ys[i]));
                p.setBrush(QColor(14, 22, 36));
                p.drawEllipse(QPointF(xs[i], ys[i]), s * 0.095, s * 0.095);
                p.setBrush(Qt::NoBrush);
            }
            break;
        }
        case UiIcon::Dashboard: {
            p.drawRoundedRect(QRectF(s * 0.16, s * 0.16, s * 0.29, s * 0.35), 2.0, 2.0);
            p.drawRoundedRect(QRectF(s * 0.55, s * 0.16, s * 0.29, s * 0.22), 2.0, 2.0);
            p.drawRoundedRect(QRectF(s * 0.16, s * 0.61, s * 0.29, s * 0.23), 2.0, 2.0);
            p.drawRoundedRect(QRectF(s * 0.55, s * 0.48, s * 0.29, s * 0.36), 2.0, 2.0);
            break;
        }
        case UiIcon::Widgets: {
            p.drawRoundedRect(QRectF(s * 0.16, s * 0.18, s * 0.28, s * 0.28), 2.0, 2.0);
            p.drawRoundedRect(QRectF(s * 0.16, s * 0.54, s * 0.28, s * 0.28), 2.0, 2.0);
            p.drawRoundedRect(QRectF(s * 0.54, s * 0.54, s * 0.28, s * 0.28), 2.0, 2.0);
            p.save();
            p.translate(s * 0.68, s * 0.32);
            p.rotate(45.0);
            p.drawRoundedRect(QRectF(-s * 0.13, -s * 0.13, s * 0.26, s * 0.26), 1.8, 1.8);
            p.restore();
            break;
        }
        case UiIcon::Monitor: {
            p.drawRoundedRect(QRectF(s * 0.13, s * 0.18, s * 0.74, s * 0.50), s * 0.08, s * 0.08);
            p.drawLine(QPointF(s * 0.50, s * 0.68), QPointF(s * 0.50, s * 0.83));
            p.drawLine(QPointF(s * 0.33, s * 0.83), QPointF(s * 0.67, s * 0.83));
            break;
        }
        case UiIcon::Window: {
            p.drawRoundedRect(QRectF(s * 0.15, s * 0.18, s * 0.70, s * 0.64), s * 0.09, s * 0.09);
            p.drawLine(QPointF(s * 0.15, s * 0.36), QPointF(s * 0.85, s * 0.36));
            p.setPen(Qt::NoPen);
            p.setBrush(col);
            p.drawEllipse(QPointF(s * 0.27, s * 0.27), s * 0.035, s * 0.035);
            p.drawEllipse(QPointF(s * 0.39, s * 0.27), s * 0.035, s * 0.035);
            break;
        }
        case UiIcon::Gamepad: {
            QPainterPath gp;
            gp.moveTo(s * 0.27, s * 0.32);
            gp.lineTo(s * 0.73, s * 0.32);
            gp.quadTo(s * 0.88, s * 0.32, s * 0.87, s * 0.58);
            gp.quadTo(s * 0.86, s * 0.77, s * 0.73, s * 0.75);
            gp.lineTo(s * 0.63, s * 0.63);
            gp.lineTo(s * 0.37, s * 0.63);
            gp.lineTo(s * 0.27, s * 0.75);
            gp.quadTo(s * 0.14, s * 0.77, s * 0.13, s * 0.58);
            gp.quadTo(s * 0.12, s * 0.32, s * 0.27, s * 0.32);
            p.drawPath(gp);
            p.drawLine(QPointF(s * 0.28, s * 0.48), QPointF(s * 0.40, s * 0.48));
            p.drawLine(QPointF(s * 0.34, s * 0.42), QPointF(s * 0.34, s * 0.54));
            p.setPen(Qt::NoPen);
            p.setBrush(col);
            p.drawEllipse(QPointF(s * 0.64, s * 0.45), s * 0.04, s * 0.04);
            p.drawEllipse(QPointF(s * 0.72, s * 0.52), s * 0.04, s * 0.04);
            break;
        }
        case UiIcon::Mic: {
            p.drawRoundedRect(QRectF(s * 0.36, s * 0.14, s * 0.28, s * 0.44), s * 0.14, s * 0.14);
            p.drawArc(QRectF(s * 0.24, s * 0.28, s * 0.52, s * 0.44), 180 * 16, 180 * 16);
            p.drawLine(QPointF(s * 0.50, s * 0.72), QPointF(s * 0.50, s * 0.86));
            p.drawLine(QPointF(s * 0.35, s * 0.86), QPointF(s * 0.65, s * 0.86));
            break;
        }
        case UiIcon::Chat: {
            QPainterPath cb;
            cb.moveTo(s * 0.22, s * 0.20);
            cb.lineTo(s * 0.78, s * 0.20);
            cb.quadTo(s * 0.86, s * 0.20, s * 0.86, s * 0.30);
            cb.lineTo(s * 0.86, s * 0.60);
            cb.quadTo(s * 0.86, s * 0.70, s * 0.76, s * 0.70);
            cb.lineTo(s * 0.44, s * 0.70);
            cb.lineTo(s * 0.26, s * 0.84);
            cb.lineTo(s * 0.28, s * 0.70);
            cb.lineTo(s * 0.22, s * 0.70);
            cb.quadTo(s * 0.14, s * 0.70, s * 0.14, s * 0.60);
            cb.lineTo(s * 0.14, s * 0.30);
            cb.quadTo(s * 0.14, s * 0.20, s * 0.22, s * 0.20);
            p.drawPath(cb);
            p.drawLine(QPointF(s * 0.32, s * 0.40), QPointF(s * 0.68, s * 0.40));
            p.drawLine(QPointF(s * 0.32, s * 0.53), QPointF(s * 0.56, s * 0.53));
            break;
        }
        case UiIcon::Music: {
            p.drawLine(QPointF(s * 0.40, s * 0.70), QPointF(s * 0.40, s * 0.24));
            p.drawLine(QPointF(s * 0.78, s * 0.62), QPointF(s * 0.78, s * 0.18));
            p.drawLine(QPointF(s * 0.40, s * 0.24), QPointF(s * 0.78, s * 0.18));
            p.drawLine(QPointF(s * 0.40, s * 0.36), QPointF(s * 0.78, s * 0.30));
            p.drawEllipse(QPointF(s * 0.30, s * 0.71), s * 0.10, s * 0.08);
            p.drawEllipse(QPointF(s * 0.68, s * 0.63), s * 0.10, s * 0.08);
            break;
        }
        case UiIcon::Speaker: {
            QPainterPath sp;
            sp.moveTo(s * 0.16, s * 0.39);
            sp.lineTo(s * 0.32, s * 0.39);
            sp.lineTo(s * 0.52, s * 0.22);
            sp.lineTo(s * 0.52, s * 0.78);
            sp.lineTo(s * 0.32, s * 0.61);
            sp.lineTo(s * 0.16, s * 0.61);
            sp.closeSubpath();
            p.drawPath(sp);
            p.drawArc(QRectF(s * 0.46, s * 0.33, s * 0.24, s * 0.34), -55 * 16, 110 * 16);
            p.drawArc(QRectF(s * 0.42, s * 0.21, s * 0.42, s * 0.58), -55 * 16, 110 * 16);
            break;
        }
        case UiIcon::SpeakerMuted: {
            QPainterPath sp;
            sp.moveTo(s * 0.14, s * 0.39);
            sp.lineTo(s * 0.29, s * 0.39);
            sp.lineTo(s * 0.48, s * 0.22);
            sp.lineTo(s * 0.48, s * 0.78);
            sp.lineTo(s * 0.29, s * 0.61);
            sp.lineTo(s * 0.14, s * 0.61);
            sp.closeSubpath();
            p.drawPath(sp);
            p.setPen(QPen(QColor(255, 107, 129), lw * 1.05, Qt::SolidLine, Qt::RoundCap));
            p.drawLine(QPointF(s * 0.60, s * 0.37), QPointF(s * 0.84, s * 0.63));
            p.drawLine(QPointF(s * 0.84, s * 0.37), QPointF(s * 0.60, s * 0.63));
            break;
        }
        case UiIcon::Shield: {
            QPainterPath sh;
            sh.moveTo(s * 0.50, s * 0.14);
            sh.lineTo(s * 0.82, s * 0.26);
            sh.lineTo(s * 0.82, s * 0.50);
            sh.quadTo(s * 0.82, s * 0.74, s * 0.50, s * 0.88);
            sh.quadTo(s * 0.18, s * 0.74, s * 0.18, s * 0.50);
            sh.lineTo(s * 0.18, s * 0.26);
            sh.closeSubpath();
            p.drawPath(sh);
            QPainterPath chk;
            chk.moveTo(s * 0.36, s * 0.51);
            chk.lineTo(s * 0.46, s * 0.61);
            chk.lineTo(s * 0.65, s * 0.41);
            p.drawPath(chk);
            break;
        }
        case UiIcon::Bolt: {
            QPainterPath blt;
            blt.moveTo(s * 0.56, s * 0.13);
            blt.lineTo(s * 0.24, s * 0.54);
            blt.lineTo(s * 0.49, s * 0.54);
            blt.lineTo(s * 0.42, s * 0.87);
            blt.lineTo(s * 0.76, s * 0.45);
            blt.lineTo(s * 0.51, s * 0.45);
            blt.closeSubpath();
            p.drawPath(blt);
            break;
        }
        case UiIcon::Chip: {
            p.drawRoundedRect(QRectF(s * 0.25, s * 0.25, s * 0.50, s * 0.50), s * 0.08, s * 0.08);
            p.drawRect(QRectF(s * 0.39, s * 0.39, s * 0.22, s * 0.22));
            for (double k : {0.36, 0.50, 0.64}) {
                p.drawLine(QPointF(s * k, s * 0.12), QPointF(s * k, s * 0.25));
                p.drawLine(QPointF(s * k, s * 0.75), QPointF(s * k, s * 0.88));
                p.drawLine(QPointF(s * 0.12, s * k), QPointF(s * 0.25, s * k));
                p.drawLine(QPointF(s * 0.75, s * k), QPointF(s * 0.88, s * k));
            }
            break;
        }
        case UiIcon::Pin: {
            QPainterPath pin;
            pin.moveTo(s * 0.34, s * 0.18);
            pin.lineTo(s * 0.66, s * 0.18);
            pin.lineTo(s * 0.62, s * 0.44);
            pin.lineTo(s * 0.74, s * 0.56);
            pin.lineTo(s * 0.26, s * 0.56);
            pin.lineTo(s * 0.38, s * 0.44);
            pin.closeSubpath();
            p.drawPath(pin);
            p.drawLine(QPointF(s * 0.50, s * 0.56), QPointF(s * 0.50, s * 0.86));
            break;
        }
        case UiIcon::Move: {
            p.drawLine(QPointF(s * 0.50, s * 0.14), QPointF(s * 0.50, s * 0.86));
            p.drawLine(QPointF(s * 0.14, s * 0.50), QPointF(s * 0.86, s * 0.50));
            p.drawLine(QPointF(s * 0.50, s * 0.14), QPointF(s * 0.40, s * 0.24));
            p.drawLine(QPointF(s * 0.50, s * 0.14), QPointF(s * 0.60, s * 0.24));
            p.drawLine(QPointF(s * 0.50, s * 0.86), QPointF(s * 0.40, s * 0.76));
            p.drawLine(QPointF(s * 0.50, s * 0.86), QPointF(s * 0.60, s * 0.76));
            p.drawLine(QPointF(s * 0.14, s * 0.50), QPointF(s * 0.24, s * 0.40));
            p.drawLine(QPointF(s * 0.14, s * 0.50), QPointF(s * 0.24, s * 0.60));
            p.drawLine(QPointF(s * 0.86, s * 0.50), QPointF(s * 0.76, s * 0.40));
            p.drawLine(QPointF(s * 0.86, s * 0.50), QPointF(s * 0.76, s * 0.60));
            break;
        }
        case UiIcon::Chart: {
            p.drawLine(QPointF(s * 0.16, s * 0.80), QPointF(s * 0.84, s * 0.80));
            QPainterPath ln;
            ln.moveTo(s * 0.18, s * 0.66);
            ln.lineTo(s * 0.38, s * 0.44);
            ln.lineTo(s * 0.54, s * 0.56);
            ln.lineTo(s * 0.80, s * 0.24);
            p.drawPath(ln);
            p.drawLine(QPointF(s * 0.65, s * 0.24), QPointF(s * 0.80, s * 0.24));
            p.drawLine(QPointF(s * 0.80, s * 0.24), QPointF(s * 0.80, s * 0.39));
            break;
        }
        case UiIcon::Hud: {
            p.drawRoundedRect(QRectF(s * 0.13, s * 0.28, s * 0.74, s * 0.44), s * 0.20, s * 0.20);
            p.setPen(Qt::NoPen);
            p.setBrush(col);
            p.drawEllipse(QPointF(s * 0.30, s * 0.50), s * 0.065, s * 0.065);
            p.setPen(pen);
            p.drawLine(QPointF(s * 0.44, s * 0.50), QPointF(s * 0.72, s * 0.50));
            break;
        }
        case UiIcon::Bell: {
            QPainterPath bl;
            bl.moveTo(s * 0.24, s * 0.68);
            bl.lineTo(s * 0.76, s * 0.68);
            bl.lineTo(s * 0.68, s * 0.54);
            bl.lineTo(s * 0.68, s * 0.42);
            bl.quadTo(s * 0.68, s * 0.20, s * 0.50, s * 0.20);
            bl.quadTo(s * 0.32, s * 0.20, s * 0.32, s * 0.42);
            bl.lineTo(s * 0.32, s * 0.54);
            bl.closeSubpath();
            p.drawPath(bl);
            p.drawArc(QRectF(s * 0.41, s * 0.66, s * 0.18, s * 0.18), 180 * 16, 180 * 16);
            break;
        }
        case UiIcon::FlagOsd: {
            QPainterPath fl;
            fl.moveTo(s * 0.26, s * 0.24);
            fl.lineTo(s * 0.84, s * 0.24);
            fl.lineTo(s * 0.84, s * 0.76);
            fl.lineTo(s * 0.16, s * 0.76);
            fl.lineTo(s * 0.16, s * 0.36);
            fl.closeSubpath();
            p.drawPath(fl);
            p.drawLine(QPointF(s * 0.36, s * 0.50), QPointF(s * 0.70, s * 0.50));
            break;
        }
        case UiIcon::Headphones: {
            p.drawArc(QRectF(s * 0.20, s * 0.18, s * 0.60, s * 0.56), 0, 180 * 16);
            p.drawRoundedRect(QRectF(s * 0.16, s * 0.48, s * 0.15, s * 0.30), 2.5, 2.5);
            p.drawRoundedRect(QRectF(s * 0.69, s * 0.48, s * 0.15, s * 0.30), 2.5, 2.5);
            break;
        }
        case UiIcon::ChevronDown: {
            QPainterPath ch;
            ch.moveTo(s * 0.24, s * 0.38);
            ch.lineTo(s * 0.50, s * 0.64);
            ch.lineTo(s * 0.76, s * 0.38);
            p.drawPath(ch);
            break;
        }
        case UiIcon::ChevronUp: {
            QPainterPath ch;
            ch.moveTo(s * 0.24, s * 0.62);
            ch.lineTo(s * 0.50, s * 0.36);
            ch.lineTo(s * 0.76, s * 0.62);
            p.drawPath(ch);
            break;
        }
        case UiIcon::Check: {
            QPainterPath ck;
            ck.moveTo(s * 0.20, s * 0.52);
            ck.lineTo(s * 0.41, s * 0.73);
            ck.lineTo(s * 0.80, s * 0.28);
            p.drawPath(ck);
            break;
        }
        case UiIcon::Close: {
            p.drawLine(QPointF(s * 0.26, s * 0.26), QPointF(s * 0.74, s * 0.74));
            p.drawLine(QPointF(s * 0.74, s * 0.26), QPointF(s * 0.26, s * 0.74));
            break;
        }
        case UiIcon::SparkAuto: {
            QPainterPath st;
            st.moveTo(s * 0.50, s * 0.14);
            st.quadTo(s * 0.53, s * 0.47, s * 0.86, s * 0.50);
            st.quadTo(s * 0.53, s * 0.53, s * 0.50, s * 0.86);
            st.quadTo(s * 0.47, s * 0.53, s * 0.14, s * 0.50);
            st.quadTo(s * 0.47, s * 0.47, s * 0.50, s * 0.14);
            p.drawPath(st);
            break;
        }
        case UiIcon::VendorAmd:
        case UiIcon::VendorNvidia:
        case UiIcon::VendorIntel:
        case UiIcon::VendorDx12: {
            const QColor badgeCol = (kind == UiIcon::VendorAmd)      ? QColor(239, 68, 68)
                                    : (kind == UiIcon::VendorNvidia) ? QColor(34, 197, 94)
                                    : (kind == UiIcon::VendorIntel)  ? QColor(56, 189, 248)
                                                                     : QColor(168, 85, 247);
            QColor fill = badgeCol;
            fill.setAlpha(48);
            p.setPen(QPen(badgeCol, lw));
            p.setBrush(fill);
            p.drawRoundedRect(QRectF(s * 0.18, s * 0.18, s * 0.64, s * 0.64), s * 0.16, s * 0.16);
            p.setPen(Qt::NoPen);
            p.setBrush(badgeCol.lighter(120));
            p.drawEllipse(QPointF(s * 0.50, s * 0.50), s * 0.14, s * 0.14);
            break;
        }
    }
    p.restore();
}

inline QPixmap makeUiPixmap(UiIcon kind, int logicalSize = 16, const QColor& col = QColor(156, 163, 175)) {
    const int px = std::max(8, logicalSize * 2);
    QPixmap pm(px, px);
    pm.setDevicePixelRatio(2.0);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    paintStylizedIcon(p, kind, static_cast<double>(logicalSize), col);
    return pm;
}

inline QIcon makeUiIcon(UiIcon kind, int logicalSize = 16, const QColor& col = QColor(156, 163, 175)) {
    return QIcon(makeUiPixmap(kind, logicalSize, col));
}

inline QLabel* makeIconLabel(UiIcon kind, int logicalSize = 15, const QColor& col = QColor(142, 150, 164),
                             QWidget* parent = nullptr) {
    auto* l = new QLabel(parent);
    l->setPixmap(makeUiPixmap(kind, logicalSize, col));
    l->setFixedSize(logicalSize + 2, logicalSize + 2);
    l->setAlignment(Qt::AlignCenter);
    l->setStyleSheet("background: transparent; border: none;");
    return l;
}

}  // namespace reliver
