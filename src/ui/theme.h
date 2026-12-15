#pragma once
// Строгая минималистичная тема оформления Reliver («Obsidian Studio»):
// нейтральный матовый графит, тонкие 1px контуры, чистая типографика и сдержанный монохромный контраст.

namespace reliver {

inline constexpr const char* kThemeStyleSheet = R"(
QMainWindow { background: transparent; }

QToolTip {
    background-color: #16181D;
    color: #ECEEF2;
    border: 1px solid #2A2E37;
    border-radius: 6px;
    padding: 5px 9px;
    font-size: 12px;
}

/* ---------- Типографика ---------- */
QLabel#PageHeader {
    font-size: 16px;
    font-weight: 600;
    color: #F3F4F6;
    letter-spacing: -0.1px;
}
QLabel#PageSubHeader {
    font-size: 12px;
    color: #7E8694;
}
QLabel#CardTitle {
    font-size: 13px;
    font-weight: 600;
    color: #ECEEF2;
    padding: 0px;
    border: none;
}
QLabel#SectionCap {
    font-size: 11px;
    font-weight: 600;
    color: #6E7685;
    letter-spacing: 0.4px;
}
QLabel#MutedText {
    color: #858D9B;
    font-size: 12px;
}
QLabel#ValueText {
    color: #E5E7EB;
    font-weight: 600;
    font-size: 12px;
}
QLabel#Badge {
    background-color: rgba(255, 255, 255, 12);
    border: 1px solid rgba(255, 255, 255, 22);
    border-radius: 6px;
    color: #B6BDC9;
    font-size: 11px;
    font-weight: 600;
    padding: 2px 8px;
}
QFrame#Divider {
    background-color: rgba(255, 255, 255, 16);
    border: none;
    max-height: 1px;
    min-height: 1px;
}

/* ---------- Навигация ---------- */
QPushButton#NavBtn {
    text-align: left;
    padding: 9px 12px;
    border-radius: 8px;
    border: none;
    background-color: transparent;
    color: #8A92A0;
    font-size: 13px;
    font-weight: 500;
}
QPushButton#NavBtn:hover {
    background-color: rgba(255, 255, 255, 11);
    color: #E5E7EB;
}
QPushButton#NavBtn[active="true"] {
    background-color: rgba(255, 255, 255, 20);
    color: #F5F6F8;
    font-weight: 600;
}

/* ---------- Кнопки ---------- */
QPushButton#PrimaryBtn {
    background-color: #EDEDEF;
    border: 1px solid #FFFFFF;
    border-radius: 8px;
    padding: 8px 16px;
    color: #0B0C0F;
    font-weight: 600;
    font-size: 13px;
}
QPushButton#PrimaryBtn:hover {
    background-color: #FFFFFF;
    border-color: #FFFFFF;
}
QPushButton#PrimaryBtn:pressed {
    background-color: #D4D7DD;
    border-color: #D4D7DD;
}

QPushButton#RecordBtn {
    background-color: #191C23;
    border: 1px solid rgba(255, 255, 255, 24);
    border-radius: 8px;
    padding: 8px 14px;
    color: #ECEEF2;
    font-weight: 600;
    font-size: 12px;
}
QPushButton#RecordBtn:hover {
    background-color: #222630;
    border-color: rgba(239, 68, 68, 140);
    color: #FFFFFF;
}
QPushButton#RecordBtn[recording="true"] {
    background-color: #DC2626;
    border: 1px solid #F87171;
    color: #FFFFFF;
}

QPushButton#ActionPill {
    background-color: #181B22;
    border: 1px solid rgba(255, 255, 255, 20);
    border-radius: 8px;
    padding: 6px 12px;
    color: #D5D9E2;
    font-weight: 500;
    font-size: 12px;
}
QPushButton#ActionPill:hover {
    background-color: #21252E;
    border-color: rgba(255, 255, 255, 38);
    color: #F3F4F6;
}
QPushButton#ActionPill:checked {
    background-color: #252A34;
    border-color: rgba(79, 142, 247, 175);
    color: #FFFFFF;
}

QPushButton#GhostLinkBtn {
    background-color: transparent;
    border: none;
    border-radius: 6px;
    padding: 4px 8px;
    color: #8A92A0;
    font-size: 12px;
    font-weight: 500;
}
QPushButton#GhostLinkBtn:hover {
    background-color: rgba(255, 255, 255, 12);
    color: #ECEEF2;
}
QPushButton#GhostLinkBtn:checked {
    background-color: rgba(255, 255, 255, 16);
    color: #F3F4F6;
}

QPushButton#ClipCardBtn {
    text-align: left;
    background-color: #0E1014;
    border: 1px solid rgba(255, 255, 255, 16);
    border-radius: 8px;
    padding: 7px 11px;
    color: #DCE0E8;
    font-size: 12px;
    font-weight: 500;
}
QPushButton#ClipCardBtn:hover {
    background-color: #171A21;
    border-color: rgba(255, 255, 255, 34);
    color: #FFFFFF;
}

QPushButton#TrackBtn {
    background-color: #15181F;
    border: 1px solid rgba(255, 255, 255, 18);
    border-radius: 6px;
    color: #8A92A0;
    font-weight: 600;
    font-size: 11px;
    min-width: 26px;
    max-width: 26px;
    min-height: 26px;
    max-height: 26px;
}
QPushButton#TrackBtn:hover {
    background-color: #1F232D;
    border-color: rgba(255, 255, 255, 36);
    color: #ECEEF2;
}
QPushButton#TrackBtn:checked {
    background-color: #283040;
    border-color: rgba(96, 165, 250, 160);
    color: #F3F4F6;
}

QFrame#TrackSegmentBox {
    background-color: #0D0F13;
    border: 1px solid rgba(255, 255, 255, 16);
    border-radius: 6px;
}

QPushButton#TrackChip {
    background-color: transparent;
    border: 1px solid transparent;
    border-radius: 4px;
    color: #646C7B;
    font-weight: 600;
    font-size: 11px;
    min-width: 21px;
    max-width: 21px;
    min-height: 20px;
    max-height: 20px;
    padding: 0px;
}
QPushButton#TrackChip:hover {
    background-color: rgba(255, 255, 255, 10);
    color: #E5E7EB;
}
QPushButton#TrackChip:checked {
    background-color: #242C3B;
    border-color: rgba(75, 139, 245, 155);
    color: #F3F4F6;
}
QPushButton#TrackChip[dimmed="true"] {
    color: #3D434F;
    background-color: transparent;
    border-color: transparent;
}
QPushButton#TrackChip[dimmed="true"]:hover {
    background-color: rgba(255, 255, 255, 8);
    color: #9CA3AF;
}

QPushButton#ChoicePill {
    background-color: #111318;
    border: 1px solid rgba(255, 255, 255, 16);
    border-radius: 7px;
    padding: 6px 13px;
    color: #8A92A0;
    font-weight: 500;
    font-size: 12px;
}
QPushButton#ChoicePill:hover {
    background-color: #1A1D24;
    border-color: rgba(255, 255, 255, 30);
    color: #E5E7EB;
}
QPushButton#ChoicePill:checked {
    background-color: #242933;
    border-color: rgba(255, 255, 255, 48);
    color: #F5F6F8;
    font-weight: 600;
}

/* ---------- Поля ввода ---------- */
QComboBox, QLineEdit {
    background-color: #0E1014;
    border: 1px solid rgba(255, 255, 255, 20);
    border-radius: 8px;
    padding: 6px 10px;
    color: #ECEEF2;
    font-size: 12px;
    selection-background-color: rgba(75, 139, 245, 95);
}
QComboBox:hover, QLineEdit:hover {
    border-color: rgba(255, 255, 255, 38);
}
QComboBox:focus, QLineEdit:focus {
    border-color: #4B8BF5;
}
QComboBox::drop-down {
    border: none;
    width: 22px;
}
QComboBox QAbstractItemView {
    background-color: #13161C;
    border: 1px solid #2B303B;
    border-radius: 8px;
    selection-background-color: #222733;
    selection-color: #FFFFFF;
    color: #E5E7EB;
    padding: 4px;
    outline: 0;
}

/* ---------- Ползунки ---------- */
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
    width: 12px;
    height: 12px;
    margin: -5px 0;
    border-radius: 6px;
}
QSlider::handle:horizontal:hover {
    background: #FFFFFF;
}

/* ---------- Флажки ---------- */
QCheckBox {
    spacing: 8px;
    color: #D5D9E2;
    font-size: 12px;
}
QCheckBox::indicator {
    width: 16px;
    height: 16px;
    border-radius: 4px;
    border: 1px solid rgba(255, 255, 255, 28);
    background-color: #0E1014;
}
QCheckBox::indicator:hover {
    border-color: rgba(255, 255, 255, 55);
}
QCheckBox::indicator:checked {
    background-color: #3B82F6;
    border-color: #3B82F6;
}

/* ---------- Прокрутка ---------- */
QScrollArea, QScrollArea#MainPageScroll, QWidget#MainPageScrollViewport, QWidget#MainPageBody {
    border: none;
    background: transparent;
}
QScrollBar:vertical {
    border: none;
    background: transparent;
    width: 6px;
    margin: 2px 0;
}
QScrollBar::handle:vertical {
    background: rgba(255, 255, 255, 36);
    min-height: 24px;
    border-radius: 3px;
}
QScrollBar::handle:vertical:hover {
    background: rgba(255, 255, 255, 68);
}
QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical {
    height: 0px;
}
)";

}  // namespace reliver
