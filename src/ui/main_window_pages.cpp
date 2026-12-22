#include "ui/main_window.h"
#include "ui/i18n.h"
#include "ui/icons.h"
#include "core/game_detector.h"
#include "core/hardware_profile.h"
#include "core/logger.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <mmsystem.h>
#include <shlobj.h>

#include <algorithm>
#include <cwctype>
#include <filesystem>
#include <QAbstractItemView>
#include <QApplication>
#include <QCloseEvent>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFrame>
#include <QImage>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPainter>
#include <QPixmap>
#include <QScrollArea>
#include <QStandardItemModel>
#include <QStandardPaths>
#include <QStyle>
#include <QUrl>

namespace reliver {

namespace {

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

bool parseHotkeyWin32(const QString& seqStr, UINT& outMods, UINT& outVk) {
    if (seqStr.trimmed().isEmpty()) return false;
    QKeySequence ks(seqStr, QKeySequence::PortableText);
    if (ks.isEmpty()) return false;

    const int combined = ks[0].toCombined();
    const Qt::KeyboardModifiers mods = Qt::KeyboardModifiers(combined & Qt::KeyboardModifierMask);
    const int key = combined & ~Qt::KeyboardModifierMask;

    outMods = MOD_NOREPEAT;
    if (mods & Qt::AltModifier) outMods |= MOD_ALT;
    if (mods & Qt::ControlModifier) outMods |= MOD_CONTROL;
    if (mods & Qt::ShiftModifier) outMods |= MOD_SHIFT;
    if (mods & Qt::MetaModifier) outMods |= MOD_WIN;

    if (key >= Qt::Key_F1 && key <= Qt::Key_F24) {
        outVk = VK_F1 + (key - Qt::Key_F1);
        return true;
    }
    if (key >= Qt::Key_A && key <= Qt::Key_Z) {
        outVk = 'A' + (key - Qt::Key_A);
        return true;
    }
    if (key >= Qt::Key_0 && key <= Qt::Key_9) {
        outVk = '0' + (key - Qt::Key_0);
        return true;
    }
    switch (key) {
        case Qt::Key_Space: outVk = VK_SPACE; return true;
        case Qt::Key_Tab: outVk = VK_TAB; return true;
        case Qt::Key_Insert: outVk = VK_INSERT; return true;
        case Qt::Key_Delete: outVk = VK_DELETE; return true;
        case Qt::Key_Home: outVk = VK_HOME; return true;
        case Qt::Key_End: outVk = VK_END; return true;
        case Qt::Key_PageUp: outVk = VK_PRIOR; return true;
        case Qt::Key_PageDown: outVk = VK_NEXT; return true;
        default: return false;
    }
}

enum HotkeyId : int {
    HK_SAVE_REPLAY = 1001,
    HK_TOGGLE_REPLAY = 1002,
    HK_TOGGLE_RECORD = 1003,
    HK_SCREENSHOT = 1004,
    HK_MUTE_MIC = 1005,
    HK_MUTE_SYS = 1006,
    HK_TOGGLE_OVERLAY = 1007,
};

bool isStartupApprovedDisabled(HKEY root, const wchar_t* valueName) {
    HKEY hKey = nullptr;
    if (RegOpenKeyExW(root, L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\StartupApproved\\Run", 0,
                      KEY_READ, &hKey) != ERROR_SUCCESS) {
        return false;
    }
    BYTE buf[16]{};
    DWORD type = 0;
    DWORD size = sizeof(buf);
    bool disabled = false;
    if (RegQueryValueExW(hKey, valueName, nullptr, &type, buf, &size) == ERROR_SUCCESS &&
        type == REG_BINARY && size >= 1) {
        // В Windows 10/11 чётный первый байт (обычно 0x02/0x06) = включено, нечётный (0x03/0x07) = отключено в Диспетчере задач
        disabled = ((buf[0] & 0x01) != 0);
    }
    RegCloseKey(hKey);
    return disabled;
}

bool containsReliverExeCaseInsensitive(const std::wstring& s) {
    std::wstring low = s;
    for (wchar_t& ch : low) {
        ch = static_cast<wchar_t>(std::towlower(ch));
    }
    return low.find(L"reliver.exe") != std::wstring::npos;
}

bool hasActiveRunEntry(HKEY root, REGSAM extraFlags = 0) {
    HKEY hKey = nullptr;
    if (RegOpenKeyExW(root, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run", 0, KEY_READ | extraFlags, &hKey) !=
        ERROR_SUCCESS) {
        return false;
    }
    bool found = false;
    DWORD index = 0;
    wchar_t nameBuf[256]{};
    BYTE dataBuf[2048]{};
    while (true) {
        DWORD nameLen = 256;
        DWORD dataLen = sizeof(dataBuf);
        DWORD type = 0;
        const LONG res = RegEnumValueW(hKey, index++, nameBuf, &nameLen, nullptr, &type, dataBuf, &dataLen);
        if (res != ERROR_SUCCESS) break;
        if ((type == REG_SZ || type == REG_EXPAND_SZ) && dataLen >= sizeof(wchar_t)) {
            const std::wstring valName(nameBuf, nameLen);
            const std::wstring valData(reinterpret_cast<const wchar_t*>(dataBuf),
                                       (dataLen / sizeof(wchar_t)) - 1);
            if (_wcsicmp(valName.c_str(), L"Reliver") == 0 || containsReliverExeCaseInsensitive(valData)) {
                if (!isStartupApprovedDisabled(root, valName.c_str())) {
                    found = true;
                    break;
                }
            }
        }
    }
    RegCloseKey(hKey);
    return found;
}

std::filesystem::path getStartupFolderShortcut(const KNOWNFOLDERID& rfid) {
    PWSTR rawPath = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(rfid, 0, nullptr, &rawPath)) && rawPath) {
        std::filesystem::path p = std::filesystem::path(rawPath) / L"Reliver.lnk";
        CoTaskMemFree(rawPath);
        return p;
    }
    return {};
}

bool isWindowsAutostartEnabled() {
    if (hasActiveRunEntry(HKEY_CURRENT_USER) || hasActiveRunEntry(HKEY_CURRENT_USER, KEY_WOW64_32KEY)) {
        return true;
    }
    if (hasActiveRunEntry(HKEY_LOCAL_MACHINE) || hasActiveRunEntry(HKEY_LOCAL_MACHINE, KEY_WOW64_32KEY)) {
        return true;
    }
    std::error_code ec;
    const auto userLnk = getStartupFolderShortcut(FOLDERID_Startup);
    if (!userLnk.empty() && std::filesystem::exists(userLnk, ec)) return true;
    const auto commonLnk = getStartupFolderShortcut(FOLDERID_CommonStartup);
    if (!commonLnk.empty() && std::filesystem::exists(commonLnk, ec)) return true;
    return false;
}

void removeAutostartFromRunKey(HKEY root, REGSAM extraFlags = 0) {
    HKEY hKey = nullptr;
    if (RegOpenKeyExW(root, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run", 0,
                      KEY_READ | KEY_SET_VALUE | extraFlags, &hKey) != ERROR_SUCCESS) {
        return;
    }
    std::vector<std::wstring> toDelete;
    DWORD index = 0;
    wchar_t nameBuf[256]{};
    BYTE dataBuf[2048]{};
    while (true) {
        DWORD nameLen = 256;
        DWORD dataLen = sizeof(dataBuf);
        DWORD type = 0;
        const LONG res = RegEnumValueW(hKey, index++, nameBuf, &nameLen, nullptr, &type, dataBuf, &dataLen);
        if (res != ERROR_SUCCESS) break;
        const std::wstring valName(nameBuf, nameLen);
        bool match = (_wcsicmp(valName.c_str(), L"Reliver") == 0);
        if (!match && (type == REG_SZ || type == REG_EXPAND_SZ) && dataLen >= sizeof(wchar_t)) {
            const std::wstring valData(reinterpret_cast<const wchar_t*>(dataBuf),
                                       (dataLen / sizeof(wchar_t)) - 1);
            match = containsReliverExeCaseInsensitive(valData);
        }
        if (match) {
            toDelete.push_back(valName);
        }
    }
    for (const auto& name : toDelete) {
        RegDeleteValueW(hKey, name.c_str());
    }
    RegCloseKey(hKey);

    HKEY hApproved = nullptr;
    if (RegOpenKeyExW(root, L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\StartupApproved\\Run", 0,
                      KEY_SET_VALUE | extraFlags, &hApproved) == ERROR_SUCCESS) {
        RegDeleteValueW(hApproved, L"Reliver");
        for (const auto& name : toDelete) {
            RegDeleteValueW(hApproved, name.c_str());
        }
        RegCloseKey(hApproved);
    }
}

void setWindowsAutostart(bool enable, bool startMinimized) {
    UnregisterApplicationRestart();

    if (enable) {
        HKEY hKey = nullptr;
        if (RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run", 0, nullptr, 0,
                            KEY_SET_VALUE, nullptr, &hKey, nullptr) == ERROR_SUCCESS) {
            const QString exePath = QDir::toNativeSeparators(QCoreApplication::applicationFilePath());
            const QString cmd =
                startMinimized ? QString("\"%1\" --minimized").arg(exePath) : QString("\"%1\"").arg(exePath);
            const std::wstring wcmd = cmd.toStdWString();
            RegSetValueExW(hKey, L"Reliver", 0, REG_SZ, reinterpret_cast<const BYTE*>(wcmd.c_str()),
                           static_cast<DWORD>((wcmd.size() + 1) * sizeof(wchar_t)));
            RegCloseKey(hKey);
        }
        // Сбрасываем возможную блокировку в Диспетчере задач (StartupApproved), чтобы автозапуск реально работал
        HKEY hApproved = nullptr;
        if (RegOpenKeyExW(HKEY_CURRENT_USER,
                          L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\StartupApproved\\Run", 0,
                          KEY_SET_VALUE, &hApproved) == ERROR_SUCCESS) {
            RegDeleteValueW(hApproved, L"Reliver");
            RegCloseKey(hApproved);
        }
    } else {
        removeAutostartFromRunKey(HKEY_CURRENT_USER);
        removeAutostartFromRunKey(HKEY_CURRENT_USER, KEY_WOW64_32KEY);
        removeAutostartFromRunKey(HKEY_LOCAL_MACHINE);
        removeAutostartFromRunKey(HKEY_LOCAL_MACHINE, KEY_WOW64_32KEY);

        std::error_code ec;
        const auto userLnk = getStartupFolderShortcut(FOLDERID_Startup);
        if (!userLnk.empty()) std::filesystem::remove(userLnk, ec);
        const auto commonLnk = getStartupFolderShortcut(FOLDERID_CommonStartup);
        if (!commonLnk.empty()) std::filesystem::remove(commonLnk, ec);
    }
}

void setLabelTextIfChanged(QLabel* lbl, const QString& text) {
    if (lbl && lbl->text() != text) {
        lbl->setText(text);
    }
}

std::vector<uint8_t> buildChimeWav(double f1Hz, double f2Hz, int durationMs) {
    constexpr int kRate = 48000;
    constexpr int kChannels = 2;
    const int totalSamples = (kRate * durationMs) / 1000;
    const int halfSamples = totalSamples / 2;
    const uint32_t dataBytes = static_cast<uint32_t>(totalSamples * kChannels * sizeof(int16_t));
    const uint32_t riffSize = 36 + dataBytes;

    std::vector<uint8_t> wav(44 + dataBytes, 0);
    auto writeU32 = [&](size_t off, uint32_t v) { std::memcpy(wav.data() + off, &v, 4); };
    auto writeU16 = [&](size_t off, uint16_t v) { std::memcpy(wav.data() + off, &v, 2); };

    std::memcpy(wav.data() + 0, "RIFF", 4);
    writeU32(4, riffSize);
    std::memcpy(wav.data() + 8, "WAVEfmt ", 8);
    writeU32(16, 16);
    writeU16(20, 1);
    writeU16(22, kChannels);
    writeU32(24, kRate);
    writeU32(28, kRate * kChannels * sizeof(int16_t));
    writeU16(32, kChannels * sizeof(int16_t));
    writeU16(34, 16);
    std::memcpy(wav.data() + 36, "data", 4);
    writeU32(40, dataBytes);

    auto* pcm = reinterpret_cast<int16_t*>(wav.data() + 44);
    double phase = 0.0;
    for (int i = 0; i < totalSamples; ++i) {
        const bool secondNote = (i >= halfSamples);
        const double freq = secondNote ? f2Hz : f1Hz;
        const int localIdx = secondNote ? (i - halfSamples) : i;
        const int noteLen = secondNote ? (totalSamples - halfSamples) : halfSamples;

        const double attack = std::min(1.0, localIdx / (0.008 * kRate));
        const double decay = std::exp(-3.8 * static_cast<double>(localIdx) / std::max(1, noteLen));
        const double env = attack * decay * 0.28;

        phase += 2.0 * 3.14159265358979323846 * freq / kRate;
        const double val = (std::sin(phase) + 0.22 * std::sin(phase * 2.0)) * env;
        const int16_t s = static_cast<int16_t>(std::clamp(val * 32767.0, -32767.0, 32767.0));
        pcm[i * 2] = s;
        pcm[i * 2 + 1] = s;
    }
    return wav;
}

void playNotificationChime(bool rising = true) {
    static const std::vector<uint8_t> kRisingWav = buildChimeWav(784.0, 1174.66, 190);
    static const std::vector<uint8_t> kFallingWav = buildChimeWav(987.77, 659.25, 180);
    const auto& buf = rising ? kRisingWav : kFallingWav;
    PlaySoundW(reinterpret_cast<LPCWSTR>(buf.data()), nullptr, SND_MEMORY | SND_ASYNC | SND_NODEFAULT);
}

}  // namespace

QWidget* MainWindow::buildPageQuality() {
    auto* page = new QWidget(this);
    auto* mainLay = new QVBoxLayout(page);
    mainLay->setContentsMargins(22, 18, 22, 18);
    mainLay->setSpacing(14);

    auto* cols = new QHBoxLayout();
    cols->setSpacing(14);

    auto makeHairline = [](QWidget* parent) {
        auto* d = new QFrame(parent);
        d->setObjectName("Divider");
        return d;
    };

    // Левая карточка: Кодировщик, FPS, Битрейт, GOP, Аудио
    auto* vparCard = makeCard(page);
    auto* vparLay = new QVBoxLayout(vparCard);
    vparLay->setContentsMargins(20, 16, 20, 16);
    vparLay->setSpacing(13);
    vparLay->addWidget(makeSectionTitle("Видео и аудиопоток", vparCard));

    auto* encCol = new QVBoxLayout();
    encCol->setSpacing(6);
    auto* encCap = new QLabel("Аппаратный видеокодировщик", vparCard);
    encCap->setObjectName("MutedText");
    encCol->addWidget(encCap);

    qualEncoderCombo_ = new QComboBox(vparCard);
    qualEncoderCombo_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    qualEncoderCombo_->setMinimumContentsLength(18);
    qualEncoderCombo_->setIconSize(QSize(14, 14));
    const QIcon icoAuto = makeUiIcon(UiIcon::Bolt, 14, QColor(175, 182, 194));
    const QIcon icoAmd = makeUiIcon(UiIcon::VendorAmd, 14);
    const QIcon icoNv = makeUiIcon(UiIcon::VendorNvidia, 14);
    const QIcon icoIntel = makeUiIcon(UiIcon::VendorIntel, 14);
    const QIcon icoDx12 = makeUiIcon(UiIcon::VendorDx12, 14);
    const QIcon icoCpu = makeUiIcon(UiIcon::Chip, 14, QColor(142, 150, 164));
    qualEncoderCombo_->addItem(icoAuto, "Автоматический выбор H.264 (AMF / NVENC / QSV)", "auto:h264");
    qualEncoderCombo_->addItem(icoAuto, "Автоматический выбор HEVC / H.265", "auto:hevc");
    qualEncoderCombo_->addItem(icoAuto, "Автоматический выбор AV1", "auto:av1");
    qualEncoderCombo_->addItem(icoAmd, "AMD AMF H.264 / AVC", "amf:h264");
    qualEncoderCombo_->addItem(icoAmd, "AMD AMF HEVC / H.265", "amf:hevc");
    qualEncoderCombo_->addItem(icoAmd, "AMD AMF AV1 (RX 7000+)", "amf:av1");
    qualEncoderCombo_->addItem(icoNv, "NVIDIA NVENC H.264 / AVC", "nvenc:h264");
    qualEncoderCombo_->addItem(icoNv, "NVIDIA NVENC HEVC / H.265", "nvenc:hevc");
    qualEncoderCombo_->addItem(icoNv, "NVIDIA NVENC AV1 (RTX 40 / 50)", "nvenc:av1");
    qualEncoderCombo_->addItem(icoIntel, "Intel QuickSync H.264 / AVC", "qsv:h264");
    qualEncoderCombo_->addItem(icoIntel, "Intel QuickSync HEVC / H.265", "qsv:hevc");
    qualEncoderCombo_->addItem(icoIntel, "Intel QuickSync AV1", "qsv:av1");
    qualEncoderCombo_->addItem(icoDx12, "Direct3D 12 H.264 (D3D12VA)", "d3d12va:h264");
    qualEncoderCombo_->addItem(icoDx12, "Direct3D 12 HEVC (D3D12VA)", "d3d12va:hevc");
    qualEncoderCombo_->addItem(icoDx12, "Direct3D 12 AV1 (D3D12VA)", "d3d12va:av1");
    qualEncoderCombo_->addItem(icoCpu, "Программный CPU (x264)", "sw:h264");
    encCol->addWidget(qualEncoderCombo_);
    vparLay->addLayout(encCol);

    connect(qualEncoderCombo_, &QComboBox::currentIndexChanged, this, [this](int) {
        const QStringList parts = qualEncoderCombo_->currentData().toString().split(':');
        if (parts.size() == 2) {
            settings_.backend = parts[0].toStdString();
            settings_.codec = parts[1].toStdString();
            saveSettingsFile();
        }
    });

    vparLay->addWidget(makeHairline(vparCard));

    auto* fpsRow = new QHBoxLayout();
    fpsRow->setSpacing(6);
    fpsRow->addWidget(new QLabel("Частота кадров", vparCard));
    fpsRow->addStretch();
    const int fpsVals[3] = {30, 60, 120};
    for (int i = 0; i < 3; ++i) {
        auto* b = new QPushButton(QString("%1 FPS").arg(fpsVals[i]), vparCard);
        b->setObjectName("ChoicePill");
        b->setCheckable(true);
        b->setCursor(Qt::PointingHandCursor);
        qualFpsBtns_[i] = b;
        fpsRow->addWidget(b);
        connect(b, &QPushButton::clicked, this, [this, i, fpsVals] {
            for (int j = 0; j < 3; ++j) qualFpsBtns_[j]->setChecked(j == i);
            settings_.fps = fpsVals[i];
            saveSettingsFile();
        });
    }
    qualFpsBtns_[1]->setChecked(true);
    vparLay->addLayout(fpsRow);

    vparLay->addWidget(makeHairline(vparCard));

    auto* brCol = new QVBoxLayout();
    brCol->setSpacing(6);
    auto* brRow = new QHBoxLayout();
    brRow->addWidget(new QLabel("Битрейт видео", vparCard));
    qualBitrateValLabel_ = new QLabel("30 Mbps", vparCard);
    qualBitrateValLabel_->setObjectName("ValueText");
    brRow->addStretch();
    brRow->addWidget(qualBitrateValLabel_);
    brCol->addLayout(brRow);

    qualBitrateSlider_ = new QSlider(Qt::Horizontal, vparCard);
    qualBitrateSlider_->setRange(10, 120);
    qualBitrateSlider_->setValue(30);
    connect(qualBitrateSlider_, &QSlider::valueChanged, this, [this](int mbps) {
        qualBitrateValLabel_->setText(QString("%1 Mbps").arg(mbps));
        settings_.bitrateMbps = mbps;
        updateBufferEstimate();
        saveSettingsFile();
    });
    brCol->addWidget(qualBitrateSlider_);
    vparLay->addLayout(brCol);

    vparLay->addWidget(makeHairline(vparCard));

    auto* keyRow = new QHBoxLayout();
    keyRow->addWidget(new QLabel("Интервал ключевых кадров", vparCard));
    qualKeyintCombo_ = new QComboBox(vparCard);
    qualKeyintCombo_->addItem("1 сек", 1);
    qualKeyintCombo_->addItem("2 сек (рекомендуется)", 2);
    qualKeyintCombo_->addItem("5 сек", 5);
    qualKeyintCombo_->setCurrentIndex(1);
    keyRow->addStretch();
    keyRow->addWidget(qualKeyintCombo_);
    vparLay->addLayout(keyRow);

    connect(qualKeyintCombo_, &QComboBox::currentIndexChanged, this, [this](int) {
        settings_.keyframeIntervalSec = qualKeyintCombo_->currentData().toInt();
        saveSettingsFile();
    });

    vparLay->addWidget(makeHairline(vparCard));

    auto* abrRow = new QHBoxLayout();
    abrRow->setSpacing(6);
    abrRow->addWidget(new QLabel("Битрейт аудио", vparCard));
    abrRow->addStretch();
    const int brVals[3] = {128, 192, 320};
    for (int i = 0; i < 3; ++i) {
        auto* b = new QPushButton(QString("%1 kbps").arg(brVals[i]), vparCard);
        b->setObjectName("ChoicePill");
        b->setCheckable(true);
        b->setCursor(Qt::PointingHandCursor);
        audioBitrateBtns_[i] = b;
        abrRow->addWidget(b);
        connect(b, &QPushButton::clicked, this, [this, i, brVals] {
            for (int j = 0; j < 3; ++j) audioBitrateBtns_[j]->setChecked(j == i);
            settings_.audioBitrateKbps = brVals[i];
            saveSettingsFile();
        });
    }
    audioBitrateBtns_[1]->setChecked(true);
    vparLay->addLayout(abrRow);
    vparLay->addStretch();

    cols->addWidget(vparCard, 56);

    // Правая карточка: Память буфера ОЗУ + автоподбор и применение
    auto* bufCard = makeCard(page);
    auto* bufLay = new QVBoxLayout(bufCard);
    bufLay->setContentsMargins(20, 16, 20, 16);
    bufLay->setSpacing(13);
    bufLay->addWidget(makeSectionTitle("Буфер памяти и профиль", bufCard));

    auto* ramInfo = new QLabel(
        "Кольцевой буфер хранится в оперативной памяти без постоянной перезаписи SSD.",
        bufCard);
    ramInfo->setWordWrap(true);
    ramInfo->setObjectName("MutedText");
    bufLay->addWidget(ramInfo);

    auto* limRow = new QHBoxLayout();
    limRow->addWidget(new QLabel("Лимит памяти ОЗУ", bufCard));
    qualBufferLimitCombo_ = new QComboBox(bufCard);
    qualBufferLimitCombo_->addItem("до 1 ГБ", 1024);
    qualBufferLimitCombo_->addItem("до 2 ГБ", 2048);
    qualBufferLimitCombo_->addItem("до 4 ГБ", 4096);
    qualBufferLimitCombo_->addItem("до 8 ГБ", 8192);
    limRow->addStretch();
    limRow->addWidget(qualBufferLimitCombo_);
    bufLay->addLayout(limRow);

    connect(qualBufferLimitCombo_, &QComboBox::currentIndexChanged, this, [this](int) {
        settings_.maxBufferMb = qualBufferLimitCombo_->currentData().toInt();
        saveSettingsFile();
    });

    qualBufferEstimateLabel_ = new QLabel("~120 сек займёт ~450 МБ в ОЗУ", bufCard);
    qualBufferEstimateLabel_->setObjectName("MutedText");
    qualBufferEstimateLabel_->setStyleSheet("font-size: 11px; color: #7E8694;");
    bufLay->addWidget(qualBufferEstimateLabel_);

    bufLay->addWidget(makeHairline(bufCard));

    auto* hwTitle = new QLabel("Автоматическая калибровка", bufCard);
    hwTitle->setStyleSheet("font-size: 12px; font-weight: 500; color: #ECEEF2;");
    bufLay->addWidget(hwTitle);

    auto* hwDesc = new QLabel(
        "Подбирает кодек (AV1 / HEVC / H.264), битрейт и размер буфера под видеокарту, разрешение монитора и объём ОЗУ.",
        bufCard);
    hwDesc->setWordWrap(true);
    hwDesc->setObjectName("MutedText");
    bufLay->addWidget(hwDesc);

    auto* autoHwBtn = new QPushButton("  Подобрать под железо", bufCard);
    autoHwBtn->setObjectName("ActionPill");
    autoHwBtn->setIcon(makeUiIcon(UiIcon::SparkAuto, 14, QColor(175, 182, 194)));
    autoHwBtn->setIconSize(QSize(14, 14));
    autoHwBtn->setCursor(Qt::PointingHandCursor);
    connect(autoHwBtn, &QPushButton::clicked, this, &MainWindow::resetDefaultSettings);
    bufLay->addWidget(autoHwBtn);

    bufLay->addStretch();

    auto* applyQualBtn = new QPushButton("Применить параметры", bufCard);
    applyQualBtn->setObjectName("PrimaryBtn");
    applyQualBtn->setCursor(Qt::PointingHandCursor);
    applyQualBtn->setMinimumHeight(38);
    connect(applyQualBtn, &QPushButton::clicked, this, &MainWindow::applyAllSettings);
    bufLay->addWidget(applyQualBtn);

    cols->addWidget(bufCard, 44);
    mainLay->addLayout(cols, 1);

    return page;
}

QWidget* MainWindow::buildPageSettings() {
    auto* page = new QWidget(this);
    auto* mainLay = new QVBoxLayout(page);
    mainLay->setContentsMargins(22, 18, 22, 18);
    mainLay->setSpacing(14);

    auto makeHairline = [](QWidget* parent) {
        auto* d = new QFrame(parent);
        d->setObjectName("Divider");
        return d;
    };

    auto* cols = new QHBoxLayout();
    cols->setSpacing(14);

    // --- Левая колонка: Хранилище + Система и внешний вид ---
    auto* leftCol = new QVBoxLayout();
    leftCol->setSpacing(14);

    auto* dirCard = makeCard(page);
    auto* dirLay = new QVBoxLayout(dirCard);
    dirLay->setContentsMargins(20, 15, 20, 15);
    dirLay->setSpacing(11);
    auto* dirHead = new QHBoxLayout();
    dirHead->addWidget(makeSectionTitle("Хранилище", dirCard));
    dirHead->addStretch();
    auto* openLogsBtn = new QPushButton("Открыть логи", dirCard);
    openLogsBtn->setObjectName("GhostLinkBtn");
    openLogsBtn->setCursor(Qt::PointingHandCursor);
    connect(openLogsBtn, &QPushButton::clicked, this, [] {
        const auto logDir = Logger::instance().logDirectory();
        std::error_code ec;
        std::filesystem::create_directories(logDir, ec);
        QDesktopServices::openUrl(QUrl::fromLocalFile(QString::fromStdWString(logDir.wstring())));
    });
    dirHead->addWidget(openLogsBtn);
    dirLay->addLayout(dirHead);

    auto* dirRow = new QHBoxLayout();
    dirRow->setSpacing(8);
    genCachePathEdit_ = new QLineEdit(dirCard);
    genCachePathEdit_->setReadOnly(true);
    dirRow->addWidget(genCachePathEdit_, 1);

    auto* chooseDirBtn = new QPushButton("  Обзор...", dirCard);
    chooseDirBtn->setObjectName("ActionPill");
    chooseDirBtn->setIcon(makeUiIcon(UiIcon::Folder, 14, QColor(175, 182, 194)));
    chooseDirBtn->setIconSize(QSize(14, 14));
    chooseDirBtn->setCursor(Qt::PointingHandCursor);
    connect(chooseDirBtn, &QPushButton::clicked, this, &MainWindow::browseOutputDirectory);
    dirRow->addWidget(chooseDirBtn);

    auto* openDirBtn = new QPushButton(dirCard);
    openDirBtn->setObjectName("TrackBtn");
    openDirBtn->setIcon(makeUiIcon(UiIcon::FolderOpen, 14, QColor(165, 173, 186)));
    openDirBtn->setIconSize(QSize(14, 14));
    openDirBtn->setFixedSize(30, 30);
    openDirBtn->setCursor(Qt::PointingHandCursor);
    openDirBtn->setToolTip("Открыть папку в Проводнике");
    connect(openDirBtn, &QPushButton::clicked, this, [this] {
        QDesktopServices::openUrl(QUrl::fromLocalFile(QString::fromStdString(settings_.outputDir)));
    });
    dirRow->addWidget(openDirBtn);
    dirLay->addLayout(dirRow);

    dirLay->addWidget(makeHairline(dirCard));

    auto* sortRow = new QHBoxLayout();
    sortRow->setSpacing(8);
    auto* sortLbl = new QLabel("Раскладывать записи по папкам игр", dirCard);
    sortLbl->setStyleSheet("font-size: 12px; color: #DCE0E8;");
    sortLbl->setToolTip("Автоматически создаёт подпапку с названием игры или «unknown»");
    sortRow->addWidget(sortLbl, 1);
    genSortByGameToggle_ = new ToggleSwitch(true, dirCard);
    connect(genSortByGameToggle_, &ToggleSwitch::toggled, this, [this](bool on) {
        settings_.sortByGameFolder = on;
        engine_.updateLiveSettings(settings_);
        saveSettingsFile();
        if (gameOverlay_ && gameOverlay_->isVisible()) syncGameOverlay();
        showStatusToast(on ? "Сортировка по папкам игр включена" : "Сортировка по папкам игр выключена");
    });
    sortRow->addWidget(genSortByGameToggle_);
    dirLay->addLayout(sortRow);
    leftCol->addWidget(dirCard);

    // Поведение и интерфейс
    auto* sysCard = makeCard(page);
    auto* sysLay = new QVBoxLayout(sysCard);
    sysLay->setContentsMargins(20, 15, 20, 15);
    sysLay->setSpacing(10);
    sysLay->addWidget(makeSectionTitle("Система и интерфейс", sysCard));

    // Выбор языка интерфейса (6 языков + автоопределение Windows)
    auto* langRow = new QHBoxLayout();
    auto* langLbl = new QLabel("Язык интерфейса", sysCard);
    langLbl->setStyleSheet("font-size: 12px; color: #DCE0E8;");
    langRow->addWidget(langLbl, 1);
    genLanguageCombo_ = new QComboBox(sysCard);
    genLanguageCombo_->setMinimumWidth(156);
    for (const auto& opt : i18n::kLanguageOptions) {
        genLanguageCombo_->addItem(QString::fromUtf8(opt.nativeName), QString::fromUtf8(opt.code));
    }
    connect(genLanguageCombo_, &QComboBox::currentIndexChanged, this, [this](int idx) {
        if (!genLanguageCombo_ || idx < 0) return;
        const std::string code = genLanguageCombo_->itemData(idx).toString().toStdString();
        if (code == settings_.language) return;
        settings_.language = code;
        i18n::setLanguage(code);
        saveSettingsFile();
        quitting_ = true;
        qApp->exit(7777);
    });
    langRow->addWidget(genLanguageCombo_);
    sysLay->addLayout(langRow);
    sysLay->addWidget(makeHairline(sysCard));

    auto addToggleLine = [&](const QString& text, ToggleSwitch*& swOut, bool defVal, bool withLine = true) {
        auto* r = new QHBoxLayout();
        auto* lbl = new QLabel(text, sysCard);
        lbl->setStyleSheet("font-size: 12px; color: #DCE0E8;");
        r->addWidget(lbl, 1);
        swOut = new ToggleSwitch(defVal, sysCard);
        r->addWidget(swOut);
        sysLay->addLayout(r);
        if (withLine) sysLay->addWidget(makeHairline(sysCard));
    };

    addToggleLine("Запускать вместе с Windows", genAutostartToggle_, false);
    addToggleLine("Сворачивать в трей при закрытии", genMinToTrayToggle_, true);
    addToggleLine("Запускать свёрнутым в трей", genStartMinToggle_, false);
    addToggleLine("Экранные уведомления (OSD)", genOverlayNotifyCheck_, true);
    addToggleLine("Звуковой сигнал при сохранении", genSoundNotifyCheck_, true);
    addToggleLine("Полупрозрачность окна (Acrylic)", genMicaToggle_, true, false);

    micaBlurRowWidget_ = new QWidget(sysCard);
    auto* blurLay = new QVBoxLayout(micaBlurRowWidget_);
    blurLay->setContentsMargins(0, 4, 0, 0);
    blurLay->setSpacing(5);
    auto* bRow = new QHBoxLayout();
    auto* bCap = new QLabel("Интенсивность прозрачности", micaBlurRowWidget_);
    bCap->setObjectName("MutedText");
    bRow->addWidget(bCap);
    bRow->addStretch();
    genBlurValLabel_ = new QLabel("20%", micaBlurRowWidget_);
    genBlurValLabel_->setObjectName("ValueText");
    bRow->addWidget(genBlurValLabel_);
    blurLay->addLayout(bRow);

    genBlurSlider_ = new QSlider(Qt::Horizontal, micaBlurRowWidget_);
    genBlurSlider_->setRange(0, 150);
    genBlurSlider_->setValue(20);
    blurLay->addWidget(genBlurSlider_);
    sysLay->addWidget(micaBlurRowWidget_);

    connect(genSoundNotifyCheck_, &ToggleSwitch::toggled, this, [this](bool on) {
        settings_.soundNotifications = on;
        saveSettingsFile();
        if (on) playNotificationChime(true);
    });
    connect(genOverlayNotifyCheck_, &ToggleSwitch::toggled, this, [this](bool on) {
        settings_.overlayNotifications = on;
        saveSettingsFile();
        if (on) {
            showOverlay(OverlayNotification::Kind::ReplaySaved, "Уведомления включены", "Экранный индикатор активен");
        }
    });
    connect(genAutostartToggle_, &ToggleSwitch::toggled, this, [this](bool on) {
        setWindowsAutostart(on, genStartMinToggle_->isChecked());
        const bool actual = isWindowsAutostartEnabled();
        settings_.autostartWithWindows = actual;
        if (actual != on) {
            genAutostartToggle_->setChecked(actual);
        }
        saveSettingsFile();
        if (!on && actual) {
            showStatusToast("Не удалось отключить системную запись автозапуска — запустите от имени администратора");
        } else {
            showStatusToast(actual ? "Автозапуск включён" : "Автозапуск отключён");
        }
    });
    connect(genMinToTrayToggle_, &ToggleSwitch::toggled, this, [this](bool on) {
        settings_.minimizeToTray = on;
        saveSettingsFile();
    });
    connect(genStartMinToggle_, &ToggleSwitch::toggled, this, [this](bool on) {
        settings_.startMinimized = on;
        if (settings_.autostartWithWindows) setWindowsAutostart(true, on);
        saveSettingsFile();
    });

    auto updateBlurLive = [this] {
        const bool micaOn = genMicaToggle_->isChecked();
        if (micaBlurRowWidget_) micaBlurRowWidget_->setVisible(micaOn);
        settings_.micaBlur = micaOn;
        settings_.blurIntensity = genBlurSlider_->value();
        genBlurValLabel_->setText(QString("%1%").arg(settings_.blurIntensity));
        applyBackdropBlur();
        saveSettingsFile();
    };
    connect(genMicaToggle_, &ToggleSwitch::toggled, this, updateBlurLive);
    connect(genBlurSlider_, &QSlider::valueChanged, this, updateBlurLive);

    sysLay->addStretch();
    leftCol->addWidget(sysCard, 1);
    cols->addLayout(leftCol, 50);

    // --- Правая колонка: Чистый список горячих клавиш ---
    auto* hkCard = makeCard(page);
    auto* hkLay = new QVBoxLayout(hkCard);
    hkLay->setContentsMargins(20, 15, 20, 15);
    hkLay->setSpacing(9);
    hkLay->addWidget(makeSectionTitle("Горячие клавиши", hkCard));

    auto* ovToggleRow = new QHBoxLayout();
    auto* ovToggleLbl = new QLabel("Открывать игровой оверлей по клавише", hkCard);
    ovToggleLbl->setStyleSheet("font-size: 12px; color: #DCE0E8;");
    ovToggleRow->addWidget(ovToggleLbl, 1);
    genOverlayEnabledToggle_ = new ToggleSwitch(true, hkCard);
    connect(genOverlayEnabledToggle_, &ToggleSwitch::toggled, this, [this](bool on) {
        settings_.overlayEnabled = on;
        if (!on && gameOverlay_ && gameOverlay_->isOverlayOpen()) {
            gameOverlay_->closeOverlay(true);
        }
        registerGlobalHotkeys();
        refreshActionLabels();
        saveSettingsFile();
        showStatusToast(on ? "Оверлей по горячей клавише включён" : "Оверлей по горячей клавише отключён");
    });
    ovToggleRow->addWidget(genOverlayEnabledToggle_);
    hkLay->addLayout(ovToggleRow);
    hkLay->addWidget(makeHairline(hkCard));

    auto addHkRow = [&](const QString& label, HotkeyCaptureButton*& btnOut, const QString& defSeq, bool withLine = true) {
        auto* r = new QHBoxLayout();
        r->setSpacing(8);
        auto* lbl = new QLabel(label, hkCard);
        lbl->setStyleSheet("font-size: 12px; color: #D5D9E2;");
        r->addWidget(lbl, 1);

        btnOut = new HotkeyCaptureButton(defSeq, hkCard);
        btnOut->setObjectName("ActionPill");
        btnOut->setMinimumWidth(148);
        btnOut->setMinimumHeight(30);
        connect(btnOut, &HotkeyCaptureButton::keySequenceChanged, this, &MainWindow::onHotkeysEdited);
        r->addWidget(btnOut);

        auto* clr = new QPushButton(hkCard);
        clr->setObjectName("TrackBtn");
        clr->setIcon(makeUiIcon(UiIcon::Close, 11, QColor(138, 146, 160)));
        clr->setIconSize(QSize(11, 11));
        clr->setToolTip("Сбросить клавишу");
        clr->setCursor(Qt::PointingHandCursor);
        connect(clr, &QPushButton::clicked, this, [this, btnOut] {
            btnOut->setKeySequence("");
            onHotkeysEdited();
        });
        r->addWidget(clr);
        hkLay->addLayout(r);
        if (withLine) hkLay->addWidget(makeHairline(hkCard));
    };

    addHkRow("Сохранить повтор", hkSaveReplayBtn_, "Alt+F10");
    addHkRow("Запись видео", hkToggleRecordBtn_, "Alt+F9");
    addHkRow("Скриншот экрана", hkScreenshotBtn_, "Alt+F1");
    addHkRow("Игровой оверлей", hkToggleOverlayBtn_, "Alt+Z");
    addHkRow("Буфер повтора вкл / выкл", hkToggleReplayBtn_, "Alt+Shift+S");
    addHkRow("Микрофон Mute", hkMuteMicBtn_, "Ctrl+Alt+M");
    addHkRow("Звук игры Mute", hkMuteSysBtn_, "Ctrl+Alt+G", false);

    hkLay->addStretch();
    cols->addWidget(hkCard, 50);

    mainLay->addLayout(cols, 1);
    return page;
}

void MainWindow::switchPage(int index) {
    if (!pages_ || index < 0 || index >= pages_->count()) return;
    pages_->setCurrentIndex(index);

    const char* kPageTitles[4] = {
        "Обзор",
        "Захват и звук",
        "Кодирование",
        "Настройки",
    };

    if (pageTitleLabel_) pageTitleLabel_->setText(i18n::tr(kPageTitles[index]));

    for (int i = 0; i < static_cast<int>(navButtons_.size()); ++i) {
        const bool active = (i == index);
        navButtons_[i]->setProperty("active", active ? "true" : "false");
        navButtons_[i]->setIcon(makeSidebarNavIcon(i, active ? QColor(243, 244, 246) : QColor(138, 146, 160)));
        navButtons_[i]->style()->unpolish(navButtons_[i]);
        navButtons_[i]->style()->polish(navButtons_[i]);
    }
}

void MainWindow::populateDevices() {
    const auto monitors = DxgiCapture::listMonitors();
    const auto capWins = DxgiCapture::listCaptureWindows();

    if (videoSourceCombo_) {
        videoSourceCombo_->blockSignals(true);
        videoSourceCombo_->clear();
        videoSourceCombo_->setIconSize(QSize(14, 14));
        const QIcon icoMon = makeUiIcon(UiIcon::Monitor, 14, QColor(165, 173, 186));
        const QIcon icoGame = makeUiIcon(UiIcon::Gamepad, 14, QColor(185, 192, 204));
        const QIcon icoWin = makeUiIcon(UiIcon::Window, 14, QColor(156, 163, 175));

        videoSourceCombo_->addItem(icoMon, "Весь экран — Основной монитор", "mon:-1");
        for (const auto& m : monitors) {
            videoSourceCombo_->addItem(
                icoMon,
                QString("Весь экран — [%1] %2 (%3x%4)")
                    .arg(m.index)
                    .arg(QString::fromStdString(m.adapterName))
                    .arg(m.width)
                    .arg(m.height),
                QString("mon:%1").arg(m.index));
        }
        videoSourceCombo_->addItem(icoGame, "Авто-захват активной игры", "win:__active_game__");
        for (const auto& w : capWins) {
            videoSourceCombo_->addItem(icoWin,
                                       QString::fromStdString(w.displayName),
                                       "win:" + QString::fromStdString(w.exeName));
        }
        if (!settings_.captureTarget.empty() && settings_.captureTarget != "__active_game__") {
            const QString savedWin = "win:" + QString::fromStdString(settings_.captureTarget);
            if (videoSourceCombo_->findData(savedWin) < 0) {
                videoSourceCombo_->addItem(icoWin,
                                           QString("Окно: %1 (ожидание)")
                                               .arg(QString::fromStdString(settings_.captureTarget)),
                                           savedWin);
            }
        }
        videoSourceCombo_->blockSignals(false);
    }

    for (int c = 0; c < 4; ++c) {
        rebuildMixerCombo(c);
    }
}

void MainWindow::rebuildMixerCombo(int c) {
    if (c < 0 || c >= 4 || !mixer_[c].deviceCombo) return;
    QComboBox* cb = mixer_[c].deviceCombo;

    const AudioChannelConfig* cfg = (c == 0)   ? &settings_.sysAudio
                                    : (c == 1) ? &settings_.micAudio
                                    : (c == 2) ? &settings_.chatAudio
                                               : &settings_.customAudio;
    const QString activeId = QString::fromStdString(cfg->deviceId);
    const bool expanded = mixerExpanded_[c];

    const auto outDevs = WasapiCapture::listDevices(AudioDeviceType::OutputLoopback);
    const auto inDevs = WasapiCapture::listDevices(AudioDeviceType::InputCapture);
    const auto appTargets = WasapiCapture::listApplicationTargets();
    auto asioInputs = WasapiCapture::listAsioInputs();
    const auto wdmksInputs = WasapiCapture::listWdmKsInputs();

    std::stable_sort(asioInputs.begin(), asioInputs.end(), [](const AudioDeviceInfo& a, const AudioDeviceInfo& b) {
        auto isWrapper = [](const std::string& id) {
            const QString q = QString::fromStdString(id).toLower();
            return q.contains("fl studio") || q.contains("asio4all") || q.contains("generic low latency") ||
                   q.contains("realtek asio");
        };
        return isWrapper(a.id) < isWrapper(b.id);
    });

    const QIcon icoSpeaker = makeUiIcon(UiIcon::Speaker, 14, QColor(165, 173, 186));
    const QIcon icoMic = makeUiIcon(UiIcon::Mic, 14, QColor(165, 173, 186));
    const QIcon icoChat = makeUiIcon(UiIcon::Chat, 14, QColor(165, 173, 186));
    const QIcon icoWin = makeUiIcon(UiIcon::Window, 14, QColor(148, 156, 168));
    const QIcon icoMusic = makeUiIcon(UiIcon::Music, 14, QColor(148, 156, 168));
    const QIcon icoBolt = makeUiIcon(UiIcon::Bolt, 14, QColor(212, 175, 95));
    const QIcon icoChip = makeUiIcon(UiIcon::Chip, 14, QColor(110, 195, 155));
    const QIcon icoOff = makeUiIcon(UiIcon::Close, 13, QColor(115, 123, 138));
    const QIcon icoMore = makeUiIcon(UiIcon::ChevronDown, 14, QColor(156, 163, 175));
    const QIcon icoLess = makeUiIcon(UiIcon::ChevronUp, 14, QColor(156, 163, 175));

    auto addSepHeader = [](QComboBox* box, const QString& title) {
        box->addItem(QString("── %1 ──").arg(title), "__sep__");
        if (auto* m = qobject_cast<QStandardItemModel*>(box->model())) {
            if (QStandardItem* it = m->item(box->count() - 1)) {
                it->setEnabled(false);
                it->setSelectable(false);
                it->setForeground(QColor(115, 145, 182));
            }
        }
    };

    struct ExtraEntry {
        QIcon icon;
        QString label;
        QString data;
        QString group;
    };
    std::vector<ExtraEntry> extras;

    if (auto* v = cb->view()) {
        v->setMinimumWidth(470);
        v->setTextElideMode(Qt::ElideRight);
    }

    cb->blockSignals(true);
    cb->clear();

    if (c == 0) {
        // 0: Игра / Система — сначала основные устройства вывода Windows
        cb->addItem(icoSpeaker, "По умолчанию (Системный звук)", "default");
        for (const auto& dev : outDevs) {
            cb->addItem(icoSpeaker, QString::fromStdString(dev.name), QString::fromStdString(dev.id));
        }
        cb->addItem(icoOff, "Отключено", "none");

        for (const auto& app : appTargets) {
            extras.push_back({icoWin, QString::fromStdString(app.name), QString::fromStdString(app.id),
                              "Отдельные окна и приложения"});
        }
    } else if (c == 1) {
        // 1: Микрофон — сначала основные системные микрофоны (работают с RAW-обходом обработки Windows),
        // а прямой драйвер WDM-KS и пресеты ASIO (в т.ч. FL Studio ASIO) — под кнопкой «Показать больше...»
        cb->addItem(icoMic, "По умолчанию — Микрофон (RAW без обработки Windows)", "default");
        for (const auto& dev : inDevs) {
            cb->addItem(icoMic, QString::fromStdString(dev.name), QString::fromStdString(dev.id));
        }
        cb->addItem(icoOff, "Отключено", "none");

        for (const auto& w : wdmksInputs) {
            extras.push_back({icoChip, QString::fromStdString(w.name), QString::fromStdString(w.id),
                              "Прямой драйвер USB / WDM-KS (в обход WASAPI)"});
        }
        for (const auto& a : asioInputs) {
            extras.push_back({icoBolt, QString::fromStdString(a.name), QString::fromStdString(a.id),
                              "Драйверы и пресеты ASIO"});
        }
    } else if (c == 2) {
        // 2: Discord / Связь — сначала Discord и основные устройства вывода Windows
        if (!appTargets.empty()) {
            cb->addItem(icoChat, QString::fromStdString(appTargets[0].name), QString::fromStdString(appTargets[0].id));
        }
        for (const auto& dev : outDevs) {
            cb->addItem(icoSpeaker, "Устройство: " + QString::fromStdString(dev.name), QString::fromStdString(dev.id));
        }
        cb->addItem(icoOff, "Отключено", "none");

        for (size_t i = 1; i < appTargets.size(); ++i) {
            extras.push_back({icoWin, QString::fromStdString(appTargets[i].name),
                              QString::fromStdString(appTargets[i].id), "Пресеты связи и открытые окна"});
        }
    } else {
        // 3: Кастомный (4) — сначала основные устройства вывода и ввода Windows
        cb->addItem(icoOff, "Отключено (Не выбрано)", "none");
        for (const auto& dev : outDevs) {
            cb->addItem(icoSpeaker, "Выход: " + QString::fromStdString(dev.name), QString::fromStdString(dev.id));
        }
        for (const auto& dev : inDevs) {
            cb->addItem(icoMic, "Вход: " + QString::fromStdString(dev.name), "in:" + QString::fromStdString(dev.id));
        }

        const struct { const char* exe; const char* label; } kPopularApps[] = {
            {"Spotify.exe", "Пресет: Spotify (Spotify.exe)"},
            {"chrome.exe", "Пресет: Google Chrome (chrome.exe)"},
            {"msedge.exe", "Пресет: Microsoft Edge (msedge.exe)"},
            {"firefox.exe", "Пресет: Mozilla Firefox (firefox.exe)"},
            {"vlc.exe", "Пресет: VLC Media Player (vlc.exe)"},
        };
        for (const auto& p : kPopularApps) {
            extras.push_back({icoMusic, QString::fromUtf8(p.label), QString("app:%1").arg(p.exe),
                              "Пресеты приложений и открытые окна"});
        }
        for (const auto& app : appTargets) {
            const QString id = QString::fromStdString(app.id);
            const bool dup = std::any_of(extras.begin(), extras.end(),
                                         [&](const ExtraEntry& e) { return e.data.compare(id, Qt::CaseInsensitive) == 0; });
            if (!dup) {
                extras.push_back({icoWin, QString::fromStdString(app.name), id,
                                  "Пресеты приложений и открытые окна"});
            }
        }
        for (const auto& w : wdmksInputs) {
            extras.push_back({icoChip, QString::fromStdString(w.name), QString::fromStdString(w.id),
                              "Прямой драйвер (WDM-KS) и пресеты ASIO"});
        }
        for (const auto& a : asioInputs) {
            extras.push_back({icoBolt, QString::fromStdString(a.name), QString::fromStdString(a.id),
                              "Прямой драйвер (WDM-KS) и пресеты ASIO"});
        }
    }

    if (!expanded) {
        // Если у пользователя уже выбран элемент из дополнительного списка (например ASIO или пресет приложения),
        // отображаем его в свёрнутом списке, чтобы текущий выбор всегда был виден.
        if (!activeId.isEmpty() && cb->findData(activeId) < 0) {
            bool foundExtra = false;
            for (const auto& ex : extras) {
                if (ex.data == activeId) {
                    cb->addItem(ex.icon, ex.label, ex.data);
                    foundExtra = true;
                    break;
                }
            }
            if (!foundExtra && activeId.startsWith("app:")) {
                cb->addItem(icoWin, QString("Приложение: %1 (авто-захват)").arg(activeId.mid(4)), activeId);
            } else if (!foundExtra && activeId.startsWith("asio:")) {
                cb->addItem(icoBolt, activeId, activeId);
            } else if (!foundExtra && activeId.startsWith("wdmks:")) {
                cb->addItem(icoChip, "WDM-KS (в обход WASAPI)", activeId);
            }
        }
        if (!extras.empty()) {
            cb->addItem(icoMore, "Показать больше (пресеты, ASIO, WDM-KS)...", "__toggle_more__");
        }
    } else {
        QString lastGroup;
        for (const auto& ex : extras) {
            if (cb->findData(ex.data) >= 0) continue;
            if (ex.group != lastGroup) {
                lastGroup = ex.group;
                addSepHeader(cb, lastGroup);
            }
            cb->addItem(ex.icon, ex.label, ex.data);
        }
        if (!activeId.isEmpty() && cb->findData(activeId) < 0 && activeId.startsWith("app:")) {
            cb->addItem(icoWin, QString("Приложение: %1 (авто-захват)").arg(activeId.mid(4)), activeId);
        }
        if (!extras.empty()) {
            cb->addItem(icoLess, "Скрыть дополнительные", "__toggle_less__");
        }
    }

    if (i18n::currentLang() != i18n::Lang::Ru) {
        for (int i = 0; i < cb->count(); ++i) {
            const QString t = cb->itemText(i);
            const QString trT = i18n::translateText(t);
            if (trT != t) cb->setItemText(i, trT);
        }
    }

    int idx = cb->findData(activeId);
    cb->setCurrentIndex(idx >= 0 ? idx : 0);
    cb->blockSignals(false);
}

void MainWindow::syncUiFromSettings() {
    const int stepIdx = secondsToStepIndex(settings_.replaySeconds);
    if (homeBufferSlider_) {
        homeBufferSlider_->blockSignals(true);
        homeBufferSlider_->setValue(stepIdx);
        homeBufferSlider_->blockSignals(false);
    }
    if (homeBufferDurValLabel_) {
        homeBufferDurValLabel_->setText(kReplayStepLabels[stepIdx]);
    }

    auto syncMixerRow = [&](int c, const AudioChannelConfig& cfg) {
        auto& row = mixer_[c];
        if (!row.deviceCombo) return;

        rebuildMixerCombo(c);

        const int v = std::clamp(static_cast<int>(std::round(cfg.volume * 100.0f)), 0, 150);
        row.volumeSlider->blockSignals(true);
        row.volumeSlider->setValue(v);
        row.volumeSlider->blockSignals(false);
        if (row.volLabel) row.volLabel->setText(QString("%1%").arg(v));

        row.muteBtn->blockSignals(true);
        row.muteBtn->setChecked(cfg.muted);
        row.muteBtn->setText("");
        row.muteBtn->setIcon(makeUiIcon(
            cfg.muted ? UiIcon::SpeakerMuted : UiIcon::Speaker,
            13,
            cfg.muted ? QColor(239, 68, 68) : QColor(165, 173, 186)));
        row.muteBtn->blockSignals(false);

        for (int t = 0; t < 4; ++t) {
            if (row.trackBtns[t]) {
                row.trackBtns[t]->blockSignals(true);
                row.trackBtns[t]->setChecked((cfg.trackMask & (1u << t)) != 0);
                row.trackBtns[t]->blockSignals(false);
                if (t > 0) {
                    const bool dim = !settings_.multiTrackAudio;
                    if (row.trackBtns[t]->property("dimmed").toBool() != dim) {
                        row.trackBtns[t]->setProperty("dimmed", dim);
                        row.trackBtns[t]->style()->unpolish(row.trackBtns[t]);
                        row.trackBtns[t]->style()->polish(row.trackBtns[t]);
                    }
                }
            }
        }
    };

    syncMixerRow(0, settings_.sysAudio);
    syncMixerRow(1, settings_.micAudio);
    syncMixerRow(2, settings_.chatAudio);
    syncMixerRow(3, settings_.customAudio);

    if (audioMultiTrackToggle_) {
        audioMultiTrackToggle_->blockSignals(true);
        audioMultiTrackToggle_->setChecked(settings_.multiTrackAudio);
        audioMultiTrackToggle_->blockSignals(false);
    }
    if (audioMicMonoToggle_) {
        audioMicMonoToggle_->blockSignals(true);
        audioMicMonoToggle_->setChecked(settings_.micAudio.mono);
        audioMicMonoToggle_->blockSignals(false);
    }
    if (audioMicMonoCheck_) {
        audioMicMonoCheck_->blockSignals(true);
        audioMicMonoCheck_->setChecked(settings_.micAudio.mono);
        audioMicMonoCheck_->blockSignals(false);
    }
    if (audioCustomMonoCheck_) {
        audioCustomMonoCheck_->blockSignals(true);
        audioCustomMonoCheck_->setChecked(settings_.customAudio.mono);
        audioCustomMonoCheck_->blockSignals(false);
        audioCustomMonoCheck_->setVisible(!settings_.customAudio.deviceId.empty() &&
                                          settings_.customAudio.deviceId != "none");
    }

    if (audioClipGuardCheck_) {
        audioClipGuardCheck_->blockSignals(true);
        audioClipGuardCheck_->setChecked(settings_.micAudio.clipGuardEnabled);
        audioClipGuardCheck_->blockSignals(false);
    }
    if (clipCeilingRowWidget_) {
        clipCeilingRowWidget_->setVisible(settings_.micAudio.clipGuardEnabled);
    }
    const float ceilDb = std::clamp(settings_.micAudio.clipGuardCeilingDb, -12.0f, -0.1f);
    if (audioClipCeilingSlider_) {
        audioClipCeilingSlider_->blockSignals(true);
        audioClipCeilingSlider_->setValue(static_cast<int>(std::round(ceilDb * 10.0f)));
        audioClipCeilingSlider_->blockSignals(false);
    }
    if (audioClipCeilingValLabel_) {
        audioClipCeilingValLabel_->setText(QString("%1 dB").arg(ceilDb, 0, 'f', 1));
    }

    if (audioGateCheck_) {
        audioGateCheck_->blockSignals(true);
        audioGateCheck_->setChecked(settings_.micAudio.noiseGateEnabled);
        audioGateCheck_->blockSignals(false);
    }
    if (gateParamsHost_) {
        gateParamsHost_->setVisible(settings_.micAudio.noiseGateEnabled);
    }

    const int closeDb = std::clamp(static_cast<int>(std::round(settings_.micAudio.noiseGateCloseDb)), -70, 0);
    int openDb = std::clamp(static_cast<int>(std::round(settings_.micAudio.noiseGateOpenDb)), -70, 0);
    if (openDb < closeDb) openDb = closeDb;

    if (audioGateCloseSlider_) {
        audioGateCloseSlider_->blockSignals(true);
        audioGateCloseSlider_->setValue(closeDb);
        audioGateCloseSlider_->blockSignals(false);
    }
    if (audioGateCloseValLabel_) audioGateCloseValLabel_->setText(QString("%1 dB").arg(closeDb));

    if (audioGateSlider_) {
        audioGateSlider_->blockSignals(true);
        audioGateSlider_->setValue(openDb);
        audioGateSlider_->blockSignals(false);
    }
    if (audioGateValLabel_) audioGateValLabel_->setText(QString("%1 dB").arg(openDb));

    const int atkMs = std::clamp(settings_.micAudio.noiseGateAttackMs, 1, 300);
    if (audioGateAttackSlider_) {
        audioGateAttackSlider_->blockSignals(true);
        audioGateAttackSlider_->setValue(atkMs);
        audioGateAttackSlider_->blockSignals(false);
    }
    if (audioGateAttackValLabel_) audioGateAttackValLabel_->setText(QString("%1 мс").arg(atkMs));

    const int holdMs = std::clamp(settings_.micAudio.noiseGateHoldMs, 10, 1000);
    if (audioGateHoldSlider_) {
        audioGateHoldSlider_->blockSignals(true);
        audioGateHoldSlider_->setValue(holdMs);
        audioGateHoldSlider_->blockSignals(false);
    }
    if (audioGateHoldValLabel_) audioGateHoldValLabel_->setText(QString("%1 мс").arg(holdMs));

    const int relMs = std::clamp(settings_.micAudio.noiseGateReleaseMs, 10, 1000);
    if (audioGateReleaseSlider_) {
        audioGateReleaseSlider_->blockSignals(true);
        audioGateReleaseSlider_->setValue(relMs);
        audioGateReleaseSlider_->blockSignals(false);
    }
    if (audioGateReleaseValLabel_) audioGateReleaseValLabel_->setText(QString("%1 мс").arg(relMs));

    if (mixer_[1].meter) {
        mixer_[1].meter->setGateThresholds(settings_.micAudio.noiseGateEnabled, static_cast<float>(closeDb), static_cast<float>(openDb));
    }

    const int brIdx = (settings_.audioBitrateKbps == 128) ? 0 : (settings_.audioBitrateKbps == 320) ? 2 : 1;
    for (int i = 0; i < 3; ++i) {
        if (audioBitrateBtns_[i]) audioBitrateBtns_[i]->setChecked(i == brIdx);
    }

    if (qualEncoderCombo_) {
        const QString encKey = QString::fromStdString(settings_.backend + ":" + settings_.codec);
        int eIdx = qualEncoderCombo_->findData(encKey);
        if (eIdx >= 0) {
            qualEncoderCombo_->blockSignals(true);
            qualEncoderCombo_->setCurrentIndex(eIdx);
            qualEncoderCombo_->blockSignals(false);
        }
    }

    if (qualBufferLimitCombo_) {
        int bIdx = qualBufferLimitCombo_->findData(settings_.maxBufferMb);
        if (bIdx >= 0) {
            qualBufferLimitCombo_->blockSignals(true);
            qualBufferLimitCombo_->setCurrentIndex(bIdx);
            qualBufferLimitCombo_->blockSignals(false);
        }
    }

    const int fIdx = (settings_.fps == 30) ? 0 : (settings_.fps == 120) ? 2 : 1;
    for (int i = 0; i < 3; ++i) {
        if (qualFpsBtns_[i]) qualFpsBtns_[i]->setChecked(i == fIdx);
    }

    const QString vsrcKey = settings_.captureTarget.empty()
                                ? QString("mon:%1").arg(settings_.monitorIndex)
                                : QString("win:%1").arg(QString::fromStdString(settings_.captureTarget));

    if (videoSourceCombo_) {
        int hvIdx = videoSourceCombo_->findData(vsrcKey);
        videoSourceCombo_->blockSignals(true);
        videoSourceCombo_->setCurrentIndex(hvIdx >= 0 ? hvIdx : 0);
        videoSourceCombo_->blockSignals(false);
    }
    if (privacyTelegramToggle_) {
        privacyTelegramToggle_->blockSignals(true);
        privacyTelegramToggle_->setChecked(settings_.hideTelegramNotifications);
        privacyTelegramToggle_->blockSignals(false);
    }

    if (qualBitrateSlider_) {
        qualBitrateSlider_->blockSignals(true);
        qualBitrateSlider_->setValue(std::clamp(settings_.bitrateMbps, 10, 120));
        qualBitrateSlider_->blockSignals(false);
    }
    if (qualBitrateValLabel_) qualBitrateValLabel_->setText(QString("%1 Mbps").arg(settings_.bitrateMbps));

    if (qualKeyintCombo_) {
        int kIdx = qualKeyintCombo_->findData(settings_.keyframeIntervalSec);
        if (kIdx >= 0) {
            qualKeyintCombo_->blockSignals(true);
            qualKeyintCombo_->setCurrentIndex(kIdx);
            qualKeyintCombo_->blockSignals(false);
        }
    }

    const QString outDirStr = QString::fromStdString(settings_.outputDir);
    if (genCachePathEdit_) genCachePathEdit_->setText(outDirStr);
    if (genSortByGameToggle_) {
        genSortByGameToggle_->blockSignals(true);
        genSortByGameToggle_->setChecked(settings_.sortByGameFolder);
        genSortByGameToggle_->blockSignals(false);
    }

    if (hkSaveReplayBtn_) hkSaveReplayBtn_->setKeySequence(QString::fromStdString(settings_.hkSaveReplay));
    if (hkToggleReplayBtn_) hkToggleReplayBtn_->setKeySequence(QString::fromStdString(settings_.hkToggleReplay));
    if (hkToggleRecordBtn_) hkToggleRecordBtn_->setKeySequence(QString::fromStdString(settings_.hkToggleRecord));
    if (hkScreenshotBtn_) hkScreenshotBtn_->setKeySequence(QString::fromStdString(settings_.hkScreenshot));
    if (hkMuteMicBtn_) hkMuteMicBtn_->setKeySequence(QString::fromStdString(settings_.hkMuteMic));
    if (hkMuteSysBtn_) hkMuteSysBtn_->setKeySequence(QString::fromStdString(settings_.hkMuteSys));
    if (hkToggleOverlayBtn_) hkToggleOverlayBtn_->setKeySequence(QString::fromStdString(settings_.hkToggleOverlay));

    refreshActionLabels();
    updateBufferEstimate();

    if (genLanguageCombo_) {
        const int langIdx = genLanguageCombo_->findData(QString::fromStdString(settings_.language));
        genLanguageCombo_->blockSignals(true);
        genLanguageCombo_->setCurrentIndex(langIdx >= 0 ? langIdx : 0);
        genLanguageCombo_->blockSignals(false);
    }
    if (genAutostartToggle_) genAutostartToggle_->setChecked(settings_.autostartWithWindows);
    if (genMinToTrayToggle_) genMinToTrayToggle_->setChecked(settings_.minimizeToTray);
    if (genStartMinToggle_) genStartMinToggle_->setChecked(settings_.startMinimized);
    if (genMicaToggle_) genMicaToggle_->setChecked(settings_.micaBlur);
    if (micaBlurRowWidget_) micaBlurRowWidget_->setVisible(settings_.micaBlur);

    if (genBlurSlider_) {
        genBlurSlider_->blockSignals(true);
        genBlurSlider_->setValue(std::clamp(settings_.blurIntensity, 0, 150));
        genBlurSlider_->blockSignals(false);
    }
    const int bv = std::clamp(settings_.blurIntensity, 0, 150);
    if (genBlurValLabel_) genBlurValLabel_->setText(QString("%1%").arg(bv));

    if (genSoundNotifyCheck_) {
        genSoundNotifyCheck_->blockSignals(true);
        genSoundNotifyCheck_->setChecked(settings_.soundNotifications);
        genSoundNotifyCheck_->blockSignals(false);
    }
    if (genOverlayNotifyCheck_) {
        genOverlayNotifyCheck_->blockSignals(true);
        genOverlayNotifyCheck_->setChecked(settings_.overlayNotifications);
        genOverlayNotifyCheck_->blockSignals(false);
    }
    if (genOverlayEnabledToggle_) {
        genOverlayEnabledToggle_->blockSignals(true);
        genOverlayEnabledToggle_->setChecked(settings_.overlayEnabled);
        genOverlayEnabledToggle_->blockSignals(false);
    }
}

void MainWindow::onVideoSourceChanged() {
    if (!videoSourceCombo_) return;
    const QString val = videoSourceCombo_->currentData().toString();
    const int oldMon = settings_.monitorIndex;
    if (val.startsWith("win:")) {
        settings_.captureTarget = val.mid(4).toStdString();
    } else if (val.startsWith("mon:")) {
        settings_.captureTarget = "";
        settings_.monitorIndex = val.mid(4).toInt();
    }
    saveSettingsFile();
    if (oldMon != settings_.monitorIndex && engine_.isReplayActive()) {
        applyAllSettings();
    } else {
        engine_.updateLiveSettings(settings_);
    }
}

void MainWindow::updateBufferEstimate() {
    if (!qualBufferEstimateLabel_) return;
    const double estMb = (settings_.bitrateMbps / 8.0) * settings_.replaySeconds;
    qualBufferEstimateLabel_->setText(
        QString("~%1 сек повтора займёт ~%2 МБ в ОЗУ при битрейте %3 Mbps")
            .arg(settings_.replaySeconds)
            .arg(static_cast<int>(estMb))
            .arg(settings_.bitrateMbps));
}

void MainWindow::refreshActionLabels() {
    const QString hkReplay = QString::fromStdString(settings_.hkSaveReplay);
    const QString hkRec = QString::fromStdString(settings_.hkToggleRecord);
    const QString hkShot = QString::fromStdString(settings_.hkScreenshot);

    if (homeSaveReplayBtn_) {
        const QString lbl = i18n::tr("Сохранить повтор");
        homeSaveReplayBtn_->setText(
            hkReplay.isEmpty() ? ("  " + lbl) : QString("  %1  ·  %2").arg(lbl, hkReplay));
    }
    if (recordBtn_) {
        const bool isRec = engine_.isRecording();
        recordBtn_->setIcon(makeUiIcon(
            isRec ? UiIcon::Stop : UiIcon::Record,
            14,
            isRec ? QColor(255, 255, 255) : QColor(239, 68, 68)));
        const QString baseTxt = isRec ? i18n::tr("Стоп") : i18n::tr("Запись");
        recordBtn_->setText(hkRec.isEmpty() ? ("  " + baseTxt) : QString("  %1  ·  %2").arg(baseTxt, hkRec));
    }
    if (screenshotBtn_) {
        const QString lbl = i18n::tr("Скриншот");
        screenshotBtn_->setText(
            hkShot.isEmpty() ? ("  " + lbl) : QString("  %1  ·  %2").arg(lbl, hkShot));
    }

    if (sidebarHintLabel_) {
        const QString hkOverlay = settings_.overlayEnabled
                                      ? QString::fromStdString(settings_.hkToggleOverlay)
                                      : i18n::tr("Выкл");
        sidebarHintLabel_->setText(hkOverlay.isEmpty() ? "—" : hkOverlay);
    }
}

void MainWindow::onHotkeysEdited() {
    if (hkSaveReplayBtn_) settings_.hkSaveReplay = hkSaveReplayBtn_->keySequence().toStdString();
    if (hkToggleReplayBtn_) settings_.hkToggleReplay = hkToggleReplayBtn_->keySequence().toStdString();
    if (hkToggleRecordBtn_) settings_.hkToggleRecord = hkToggleRecordBtn_->keySequence().toStdString();
    if (hkScreenshotBtn_) settings_.hkScreenshot = hkScreenshotBtn_->keySequence().toStdString();
    if (hkMuteMicBtn_) settings_.hkMuteMic = hkMuteMicBtn_->keySequence().toStdString();
    if (hkMuteSysBtn_) settings_.hkMuteSys = hkMuteSysBtn_->keySequence().toStdString();
    if (hkToggleOverlayBtn_) settings_.hkToggleOverlay = hkToggleOverlayBtn_->keySequence().toStdString();

    registerGlobalHotkeys();
    refreshActionLabels();
    saveSettingsFile();
    if (gameOverlay_ && gameOverlay_->isVisible()) syncGameOverlay();
}

void MainWindow::collectSettingsFromUi() {
    auto readMask = [&](int c) -> uint8_t {
        uint8_t m = 0;
        for (int t = 0; t < 4; ++t) {
            if (mixer_[c].trackBtns[t] && mixer_[c].trackBtns[t]->isChecked())
                m |= static_cast<uint8_t>(1u << t);
        }
        return m;
    };

    settings_.sysAudio.trackMask = readMask(0);
    settings_.micAudio.trackMask = readMask(1);
    settings_.chatAudio.trackMask = readMask(2);
    settings_.customAudio.trackMask = readMask(3);

    if (audioMultiTrackToggle_) settings_.multiTrackAudio = audioMultiTrackToggle_->isChecked();
    if (audioMicMonoToggle_) settings_.micAudio.mono = audioMicMonoToggle_->isChecked();
    else if (audioMicMonoCheck_) settings_.micAudio.mono = audioMicMonoCheck_->isChecked();
    if (audioCustomMonoCheck_) settings_.customAudio.mono = audioCustomMonoCheck_->isChecked();
    if (audioClipGuardCheck_) settings_.micAudio.clipGuardEnabled = audioClipGuardCheck_->isChecked();
    if (audioClipCeilingSlider_) {
        settings_.micAudio.clipGuardCeilingDb =
            std::clamp(audioClipCeilingSlider_->value() / 10.0f, -12.0f, -0.1f);
    }
    if (audioGateCheck_) settings_.micAudio.noiseGateEnabled = audioGateCheck_->isChecked();

    if (audioGateCloseSlider_) settings_.micAudio.noiseGateCloseDb = static_cast<float>(audioGateCloseSlider_->value());
    if (audioGateSlider_) {
        settings_.micAudio.noiseGateOpenDb = static_cast<float>(audioGateSlider_->value());
        if (settings_.micAudio.noiseGateOpenDb < settings_.micAudio.noiseGateCloseDb) {
            settings_.micAudio.noiseGateOpenDb = settings_.micAudio.noiseGateCloseDb;
        }
    }
    if (audioGateAttackSlider_) settings_.micAudio.noiseGateAttackMs = audioGateAttackSlider_->value();
    if (audioGateHoldSlider_) settings_.micAudio.noiseGateHoldMs = audioGateHoldSlider_->value();
    if (audioGateReleaseSlider_) settings_.micAudio.noiseGateReleaseMs = audioGateReleaseSlider_->value();

    if (audioBitrateBtns_[0] && audioBitrateBtns_[0]->isChecked()) settings_.audioBitrateKbps = 128;
    else if (audioBitrateBtns_[2] && audioBitrateBtns_[2]->isChecked()) settings_.audioBitrateKbps = 320;
    else settings_.audioBitrateKbps = 192;

    if (qualEncoderCombo_) {
        const QString encData = qualEncoderCombo_->currentData().toString();
        const QStringList parts = encData.split(':');
        if (parts.size() == 2) {
            settings_.backend = parts[0].toStdString();
            settings_.codec = parts[1].toStdString();
        }
    }

    if (qualBufferLimitCombo_) settings_.maxBufferMb = qualBufferLimitCombo_->currentData().toInt();

    if (qualFpsBtns_[0] && qualFpsBtns_[0]->isChecked()) settings_.fps = 30;
    else if (qualFpsBtns_[2] && qualFpsBtns_[2]->isChecked()) settings_.fps = 120;
    else settings_.fps = 60;

    if (qualBitrateSlider_) settings_.bitrateMbps = qualBitrateSlider_->value();
    if (qualKeyintCombo_) settings_.keyframeIntervalSec = qualKeyintCombo_->currentData().toInt();

    if (hkSaveReplayBtn_) settings_.hkSaveReplay = hkSaveReplayBtn_->keySequence().toStdString();
    if (hkToggleReplayBtn_) settings_.hkToggleReplay = hkToggleReplayBtn_->keySequence().toStdString();
    if (hkToggleRecordBtn_) settings_.hkToggleRecord = hkToggleRecordBtn_->keySequence().toStdString();
    if (hkScreenshotBtn_) settings_.hkScreenshot = hkScreenshotBtn_->keySequence().toStdString();
    if (hkMuteMicBtn_) settings_.hkMuteMic = hkMuteMicBtn_->keySequence().toStdString();
    if (hkMuteSysBtn_) settings_.hkMuteSys = hkMuteSysBtn_->keySequence().toStdString();
    if (hkToggleOverlayBtn_) settings_.hkToggleOverlay = hkToggleOverlayBtn_->keySequence().toStdString();

    const bool prevAutostart = settings_.autostartWithWindows;
    const bool prevStartMin = settings_.startMinimized;
    if (genSortByGameToggle_) settings_.sortByGameFolder = genSortByGameToggle_->isChecked();
    if (genAutostartToggle_) settings_.autostartWithWindows = genAutostartToggle_->isChecked();
    if (genMinToTrayToggle_) settings_.minimizeToTray = genMinToTrayToggle_->isChecked();
    if (genStartMinToggle_) settings_.startMinimized = genStartMinToggle_->isChecked();
    if (genMicaToggle_) settings_.micaBlur = genMicaToggle_->isChecked();
    if (genBlurSlider_) settings_.blurIntensity = genBlurSlider_->value();
    if (genSoundNotifyCheck_) settings_.soundNotifications = genSoundNotifyCheck_->isChecked();
    if (genOverlayNotifyCheck_) settings_.overlayNotifications = genOverlayNotifyCheck_->isChecked();
    if (genOverlayEnabledToggle_) settings_.overlayEnabled = genOverlayEnabledToggle_->isChecked();
    if (privacyTelegramToggle_) settings_.hideTelegramNotifications = privacyTelegramToggle_->isChecked();

    if (settings_.autostartWithWindows != prevAutostart ||
        (settings_.autostartWithWindows && settings_.startMinimized != prevStartMin)) {
        setWindowsAutostart(settings_.autostartWithWindows, settings_.startMinimized);
        settings_.autostartWithWindows = isWindowsAutostartEnabled();
    }
}

void MainWindow::applyAllSettings() {
    const bool wasReplayActive = engine_.isReplayActive();
    const AppSettings prev = settings_;
    collectSettingsFromUi();
    syncUiFromSettings();
    saveSettingsFile();
    registerGlobalHotkeys();

    const bool encoderParamsChanged =
        (prev.monitorIndex != settings_.monitorIndex) ||
        (prev.fps != settings_.fps) ||
        (prev.bitrateMbps != settings_.bitrateMbps) ||
        (prev.keyframeIntervalSec != settings_.keyframeIntervalSec) ||
        (prev.codec != settings_.codec) ||
        (prev.backend != settings_.backend) ||
        (prev.audioBitrateKbps != settings_.audioBitrateKbps);

    if (wasReplayActive && encoderParamsChanged) {
        std::string err;
        if (!engine_.startReplay(settings_, &err)) {
            showStatusToast("Ошибка перезапуска кодировщика: " + QString::fromStdString(err), true);
            return;
        }
    } else {
        // Не перезапускаем кодировщик и НЕ очищаем накопленный буфер повтора,
        // если менялись только горячие клавиши, папка, микшер, источник окна или оформление!
        engine_.updateLiveSettings(settings_);
    }
    applyBackdropBlur();
    showStatusToast("Настройки успешно применены");
}

void MainWindow::browseOutputDirectory() {
    const QString currentDir = QString::fromStdString(settings_.outputDir);
    const QString dir = QFileDialog::getExistingDirectory(
        this, "Выберите папку для сохранения записей и повторов", currentDir);
    if (dir.isEmpty()) return;

    const QString nativeDir = QDir::toNativeSeparators(dir);
    QDir().mkpath(nativeDir);
    settings_.outputDir = nativeDir.toStdString();

    if (genCachePathEdit_) genCachePathEdit_->setText(nativeDir);
    engine_.updateLiveSettings(settings_);
    saveSettingsFile();
    refreshGallery();
    showStatusToast("Папка сохранения изменена: " + nativeDir);
}

void MainWindow::resetDefaultSettings() {
    const std::string outDir = settings_.outputDir;
    settings_ = AppSettings{};
    settings_.outputDir = outDir;
    const HardwareProfileSummary hw = applyOptimalHardwareSettings(settings_);
    syncUiFromSettings();
    applyAllSettings();
    showStatusToast(QString::fromStdString(hw.summaryText));
}

void MainWindow::toggleReplayBuffer(bool enable) {
    wantReplayActive_ = enable;
    bootRetryTicks_ = 0;
    if (enable) {
        std::string err;
        if (!engine_.startReplay(settings_, &err)) {
            if (replayToggle_) {
                replayToggle_->blockSignals(true);
                replayToggle_->setChecked(false);
                replayToggle_->blockSignals(false);
            }
            showStatusToast("Не удалось запустить буфер повтора: " + QString::fromStdString(err), true);
            showOverlay(OverlayNotification::Kind::Error, "ОШИБКА БУФЕРА ПОВТОРА", QString::fromStdString(err));
            return;
        }
        if (replayToggle_) {
            replayToggle_->blockSignals(true);
            replayToggle_->setChecked(true);
            replayToggle_->blockSignals(false);
        }
        showStatusToast(QString("Буфер мгновенного повтора активен (%1 сек)").arg(settings_.replaySeconds));
        showOverlay(OverlayNotification::Kind::ReplaySaved,
                    "МГНОВЕННЫЙ ПОВТОР ВКЛЮЧЁН",
                    QString("Буфер %1 сек • %2").arg(settings_.replaySeconds).arg(QString::fromStdString(settings_.hkSaveReplay)));
    } else {
        engine_.stopReplay();
        if (replayToggle_) {
            replayToggle_->blockSignals(true);
            replayToggle_->setChecked(false);
            replayToggle_->blockSignals(false);
        }
        showStatusToast("Буфер мгновенного повтора остановлен");
        showOverlay(OverlayNotification::Kind::AudioToggle, "МГНОВЕННЫЙ ПОВТОР ВЫКЛЮЧЕН", "Фоновый захват приостановлен");
    }
}

void MainWindow::triggerSaveReplay() {
    std::string savedPath, err;
    void* gameHwnd = (gameOverlay_ && gameOverlay_->isOverlayOpen()) ? gameOverlay_->previousGameHwnd() : nullptr;
    if (engine_.saveReplay(settings_.replaySeconds, savedPath, &err, gameHwnd)) {
        if (settings_.soundNotifications) playNotificationChime(true);
        const QFileInfo fi(QString::fromStdString(savedPath));
        const QString baseDir = QDir::cleanPath(QString::fromStdString(settings_.outputDir));
        const QString parentDir = QDir::cleanPath(fi.absolutePath());
        const QString dispName = (parentDir.compare(baseDir, Qt::CaseInsensitive) != 0)
                                     ? (QDir(parentDir).dirName() + "/" + fi.fileName())
                                     : fi.fileName();
        showOverlay(OverlayNotification::Kind::ReplaySaved, "МГНОВЕННЫЙ ПОВТОР СОХРАНЁН", dispName);
        if (isVisible() && !isMinimized()) {
            onTelemetryTick();
            showStatusToast("Повтор сохранён: " + dispName);
        }
        if (gameOverlay_ && gameOverlay_->isVisible()) {
            gameOverlay_->showInlineFeedback("✓ Повтор сохранён: " + dispName);
        }
        QTimer::singleShot(650, this, &MainWindow::refreshGallery);
    } else {
        showOverlay(OverlayNotification::Kind::Error, "НЕ УДАЛОСЬ СОХРАНИТЬ ПОВТОР", QString::fromStdString(err));
        if (isVisible() && !isMinimized()) {
            showStatusToast("Не удалось сохранить повтор: " + QString::fromStdString(err), true);
        }
        if (gameOverlay_ && gameOverlay_->isVisible()) {
            gameOverlay_->showInlineFeedback("✕ " + QString::fromStdString(err), true);
        }
    }
}

void MainWindow::toggleRecording() {
    if (!engine_.isReplayActive()) {
        toggleReplayBuffer(true);
        if (!engine_.isReplayActive()) return;
    }

    if (!engine_.isRecording()) {
        if (engine_.startRecording()) {
            if (settings_.soundNotifications) playNotificationChime(true);
            showOverlay(OverlayNotification::Kind::RecordingStart,
                        "ЗАПИСЬ НАЧАТА",
                        QString("Остановить: %1").arg(QString::fromStdString(settings_.hkToggleRecord)));
            if (recordBtn_) {
                recordBtn_->setProperty("recording", "true");
                recordBtn_->setIcon(makeUiIcon(UiIcon::Stop, 14, QColor(255, 255, 255)));
                const QString hkRec = QString::fromStdString(settings_.hkToggleRecord);
                recordBtn_->setText(hkRec.isEmpty() ? "  Стоп" : QString("  Стоп  ·  %1").arg(hkRec));
                recordBtn_->style()->unpolish(recordBtn_);
                recordBtn_->style()->polish(recordBtn_);
            }
            if (isVisible() && !isMinimized()) {
                showStatusToast("Запись начата");
            }
            if (gameOverlay_ && gameOverlay_->isVisible()) {
                gameOverlay_->showInlineFeedback("Запись видео начата");
            }
        }
    } else {
        std::string savedPath, err;
        void* gameHwnd = (gameOverlay_ && gameOverlay_->isOverlayOpen()) ? gameOverlay_->previousGameHwnd() : nullptr;
        const bool ok = engine_.stopRecording(savedPath, &err, gameHwnd);
        if (recordBtn_) {
            recordBtn_->setProperty("recording", "false");
            recordBtn_->setIcon(makeUiIcon(UiIcon::Record, 14, QColor(239, 68, 68)));
            const QString hkRec = QString::fromStdString(settings_.hkToggleRecord);
            recordBtn_->setText(hkRec.isEmpty() ? "  Запись" : QString("  Запись  ·  %1").arg(hkRec));
            recordBtn_->style()->unpolish(recordBtn_);
            recordBtn_->style()->polish(recordBtn_);
        }
        if (ok) {
            if (settings_.soundNotifications) playNotificationChime(false);
            const QFileInfo fi(QString::fromStdString(savedPath));
            const QString baseDir = QDir::cleanPath(QString::fromStdString(settings_.outputDir));
            const QString parentDir = QDir::cleanPath(fi.absolutePath());
            const QString dispName = (parentDir.compare(baseDir, Qt::CaseInsensitive) != 0)
                                         ? (QDir(parentDir).dirName() + "/" + fi.fileName())
                                         : fi.fileName();
            showOverlay(OverlayNotification::Kind::RecordingSaved, "ЗАПИСЬ СОХРАНЕНА", dispName);
            if (isVisible() && !isMinimized()) {
                onTelemetryTick();
                showStatusToast("Запись сохранена: " + dispName);
            }
            if (gameOverlay_ && gameOverlay_->isVisible()) {
                gameOverlay_->showInlineFeedback("✓ Запись сохранена: " + dispName);
            }
            QTimer::singleShot(650, this, &MainWindow::refreshGallery);
        } else {
            showOverlay(OverlayNotification::Kind::Error, "ОШИБКА СОХРАНЕНИЯ ЗАПИСИ", QString::fromStdString(err));
            if (isVisible() && !isMinimized()) {
                showStatusToast("Ошибка сохранения записи: " + QString::fromStdString(err), true);
            }
            if (gameOverlay_ && gameOverlay_->isVisible()) {
                gameOverlay_->showInlineFeedback("✕ " + QString::fromStdString(err), true);
            }
        }
    }
}

void MainWindow::triggerScreenshot() {
    std::vector<uint8_t> bgra;
    int w = 0, h = 0;
    if (!engine_.getLatestFrame(bgra, w, h)) {
        showOverlay(OverlayNotification::Kind::Error, "НЕТ КАДРА ДЛЯ СКРИНШОТА", "Включите буфер мгновенного повтора");
        if (isVisible() && !isMinimized()) {
            showStatusToast("Нет кадра для скриншота (включите буфер повтора)", true);
        }
        if (gameOverlay_ && gameOverlay_->isVisible()) {
            gameOverlay_->showInlineFeedback("✕ Нет кадра для скриншота", true);
        }
        return;
    }
    void* gameHwnd = (gameOverlay_ && gameOverlay_->isOverlayOpen()) ? gameOverlay_->previousGameHwnd() : nullptr;
    DetectedGameInfo gameInfo;
    const QString targetDir = QString::fromStdString(
        resolveOutputSubdir(settings_.outputDir, settings_.sortByGameFolder, settings_.captureTarget, gameHwnd, &gameInfo));
    QDir().mkpath(targetDir);
    const QString fileName =
        QString("Screenshot_%1.png").arg(QDateTime::currentDateTime().toString("yyyy-MM-dd_HH-mm-ss"));
    const QString fullPath = QDir(targetDir).filePath(fileName);
    const QString dispName = settings_.sortByGameFolder
                                 ? (QString::fromStdString(gameInfo.folderName) + "/" + fileName)
                                 : fileName;

    QImage img(bgra.data(), w, h, w * 4, QImage::Format_ARGB32);
    if (img.save(fullPath, "PNG")) {
        if (settings_.soundNotifications) playNotificationChime(true);
        showOverlay(OverlayNotification::Kind::Screenshot, "СКРИНШОТ СОХРАНЁН", dispName);
        if (isVisible() && !isMinimized()) {
            showStatusToast("Скриншот сохранён: " + dispName);
        }
        if (gameOverlay_ && gameOverlay_->isVisible()) {
            gameOverlay_->showInlineFeedback("✓ Скриншот сохранён: " + dispName);
        }
        QTimer::singleShot(650, this, &MainWindow::refreshGallery);
    } else {
        showOverlay(OverlayNotification::Kind::Error, "ОШИБКА СОХРАНЕНИЯ СКРИНШОТА", dispName);
        if (isVisible() && !isMinimized()) {
            showStatusToast("Не удалось сохранить скриншот", true);
        }
        if (gameOverlay_ && gameOverlay_->isVisible()) {
            gameOverlay_->showInlineFeedback("✕ Не удалось сохранить скриншот", true);
        }
    }
}

void MainWindow::onTelemetryTick() {
    const bool mainVisible = isVisible() && !isMinimized();
    const bool overlayVisible = gameOverlay_ && gameOverlay_->isVisible();
    const bool fpsHudVisible = gameOverlay_ && gameOverlay_->isFpsHudVisible();
    if (!mainVisible && !overlayVisible && !fpsHudVisible) return;

    const EngineTelemetry t = engine_.telemetry();
    if (overlayVisible || fpsHudVisible) {
        gameOverlay_->updateTelemetry(t, settings_);
    }
    if (!mainVisible) return;

    // Обновляем сдержанный статус в верхнем баре
    if (statusPill_) {
        static int lastTopPillState = -1;
        const int pillState = t.recordingActive ? 2 : (t.replayActive ? 1 : 0);
        if (t.recordingActive) {
            const int sec = static_cast<int>(t.recordingDurationSec);
            setLabelTextIfChanged(statusPill_,
                                  QString("● Запись · %1:%2")
                                      .arg(sec / 60, 2, 10, QChar('0'))
                                      .arg(sec % 60, 2, 10, QChar('0')));
        } else if (t.replayActive) {
            const int curSec = static_cast<int>(std::round(t.bufferDurationSec));
            const int maxSec = std::max(1, settings_.replaySeconds);
            setLabelTextIfChanged(statusPill_,
                                  QString("● Буфер · %1:%2 / %3:%4")
                                      .arg(curSec / 60, 2, 10, QChar('0'))
                                      .arg(curSec % 60, 2, 10, QChar('0'))
                                      .arg(maxSec / 60, 2, 10, QChar('0'))
                                      .arg(maxSec % 60, 2, 10, QChar('0')));
        } else {
            setLabelTextIfChanged(statusPill_, "○ Остановлен");
        }
        if (lastTopPillState != pillState) {
            lastTopPillState = pillState;
            if (pillState == 2) {
                statusPill_->setStyleSheet(
                    "background-color: #241316; border: 1px solid rgba(239,68,68,120); border-radius: 6px; "
                    "color: #FCA5A5; font-weight: 600; font-size: 12px; padding: 4px 10px;");
            } else if (pillState == 1) {
                statusPill_->setStyleSheet(
                    "background-color: #14161C; border: 1px solid rgba(255,255,255,18); border-radius: 6px; "
                    "color: #D5D9E2; font-weight: 500; font-size: 12px; padding: 4px 10px;");
            } else {
                statusPill_->setStyleSheet(
                    "background-color: #121419; border: 1px solid rgba(255,255,255,14); border-radius: 6px; "
                    "color: #7E8694; font-weight: 500; font-size: 12px; padding: 4px 10px;");
            }
        }
    }

    // Обновляем аудиомикшер на странице Захват
    if (mixer_[0].meter) mixer_[0].meter->setLevelDb(t.sysPeakDb, settings_.sysAudio.muted || settings_.sysAudio.trackMask == 0);
    if (mixer_[1].meter) mixer_[1].meter->setLevelDb(t.micPeakDb, settings_.micAudio.muted || settings_.micAudio.trackMask == 0);
    if (mixer_[2].meter) mixer_[2].meter->setLevelDb(t.chatPeakDb, settings_.chatAudio.muted || settings_.chatAudio.trackMask == 0);
    if (mixer_[3].meter) mixer_[3].meter->setLevelDb(t.customPeakDb, settings_.customAudio.muted || settings_.customAudio.trackMask == 0);

    // Статус прямого ASIO/WDM-KS захвата под соответствующим каналом микшера
    if (pages_ && pages_->currentIndex() == 1) {
        for (int c = 0; c < 4; ++c) {
            QLabel* sl = mixer_[c].statusLabel;
            if (!sl) continue;
            const QString st = QString::fromStdString(engine_.audioSourceStatus(c));
            setLabelTextIfChanged(sl, st);
            if (sl->isVisible() == st.isEmpty()) sl->setVisible(!st.isEmpty());
        }
    }

    // Индикатор лимитера (Gain Reduction dB)
    if (audioClipGrLiveLabel_) {
        static int lastClipStyle = -1;
        const bool enabled = settings_.micAudio.clipGuardEnabled;
        const float gr = t.micLimiterGrDb;
        const int clipStyle = !enabled ? 0 : (gr <= -0.4f ? 2 : 1);
        if (!enabled) {
            setLabelTextIfChanged(audioClipGrLiveLabel_, "Выкл");
        } else if (gr <= -0.4f) {
            setLabelTextIfChanged(audioClipGrLiveLabel_, QString("GR %1 dB").arg(gr, 0, 'f', 1));
        } else {
            setLabelTextIfChanged(audioClipGrLiveLabel_, "Активен");
        }
        if (lastClipStyle != clipStyle) {
            lastClipStyle = clipStyle;
            if (clipStyle == 2) {
                audioClipGrLiveLabel_->setStyleSheet(
                    "background-color: rgba(245, 158, 11, 34); border: 1px solid rgba(251, 191, 36, 130); "
                    "border-radius: 6px; color: #FDE68A; font-size: 11px; font-weight: 600; padding: 2px 7px;");
            } else {
                audioClipGrLiveLabel_->setStyleSheet("");
            }
        }
    }

    // Индикатор фильтра шума микрофона
    if (audioGateLiveDbLabel_) {
        if (settings_.micAudio.muted || settings_.micAudio.trackMask == 0) {
            setLabelTextIfChanged(audioGateLiveDbLabel_, "Mute");
        } else if (t.micPeakDb <= -59.5f) {
            setLabelTextIfChanged(audioGateLiveDbLabel_, "-60 dB");
        } else {
            setLabelTextIfChanged(audioGateLiveDbLabel_, QString("%1 dB").arg(t.micPeakDb, 0, 'f', 1));
        }
    }

    // Обновляем страницу Обзор
    if (homeGauge_) {
        homeGauge_->setValues(static_cast<int>(std::round(t.bufferDurationSec)), settings_.replaySeconds, t.replayActive);
    }

    if (recTimerLabel_) {
        const int sec = static_cast<int>(t.recordingActive ? t.recordingDurationSec : 0);
        setLabelTextIfChanged(recTimerLabel_,
                              QString("%1:%2:%3")
                                  .arg(sec / 3600, 2, 10, QChar('0'))
                                  .arg((sec % 3600) / 60, 2, 10, QChar('0'))
                                  .arg(sec % 60, 2, 10, QChar('0')));
    }

    if (recStateLabel_) {
        const int recState = t.recordingActive ? 2 : 1;
        if (lastRecState_ != recState) {
            lastRecState_ = recState;
            if (recState == 2) {
                recStateLabel_->setText("● Идёт запись");
                recStateLabel_->setStyleSheet("color: #F87171; font-weight: 600; font-size: 12px;");
            } else {
                recStateLabel_->setText("Запись и скриншот");
                recStateLabel_->setStyleSheet("color: #9CA3AF; font-weight: 500; font-size: 12px;");
            }
        }
    }

    const uint64_t totalFrames = t.encodedFrames + t.droppedFrames;
    const double dropPct = totalFrames > 0 ? (100.0 * t.droppedFrames / totalFrames) : 0.0;
    setLabelTextIfChanged(statDroppedLabel_, QString("Пропуски %1%").arg(dropPct, 0, 'f', 1));
    setLabelTextIfChanged(statLatencyLabel_, QString("Кадр %1 мс").arg(t.avgEncodeMs, 0, 'f', 1));

    const QString codecUpper = QString::fromStdString(settings_.codec).toUpper();
    const int dispH = t.height > 0 ? t.height : 1440;
    setLabelTextIfChanged(
        statCaptureInfoLabel_,
        QString("%1 · %2p · %3 FPS · %4 Mbps").arg(codecUpper).arg(dispH).arg(settings_.fps).arg(settings_.bitrateMbps));

    setLabelTextIfChanged(statBitrateSizeLabel_, QString("ОЗУ %1 МБ").arg(t.bufferSizeMb, 0, 'f', 1));
}

void MainWindow::onPreviewTick() {
    if (!isVisible() || isMinimized() || !previewCanvas_ || !previewCanvas_->isVisible()) return;
    std::vector<uint8_t> bgra;
    int w = 0, h = 0;
    if (!engine_.getLatestFrame(bgra, w, h)) return;

    QImage img(bgra.data(), w, h, w * 4, QImage::Format_ARGB32);
    QPixmap pix = QPixmap::fromImage(
        img.scaled(previewCanvas_->size() - QSize(6, 6), Qt::KeepAspectRatio, Qt::FastTransformation));

    previewCanvas_->setPixmap(pix);
}

void MainWindow::onBackgroundWatchdog() {
    if (quitting_) return;

    // 1. Следим, чтобы иконка системного трея не пропадала при раннем старте с Windows или перезапуске проводника
    if (trayIcon_ && !trayIcon_->isVisible() && QSystemTrayIcon::isSystemTrayAvailable()) {
        trayIcon_->show();
    }

    // 2. Автоматическое переключение с захвата окна на «Весь экран» после 10 минут неактивности окна
    if (engine_.consumeAutoSwitchedToFullscreen()) {
        settings_.captureTarget.clear();
        syncUiFromSettings();
        saveSettingsFile();
        if (gameOverlay_ && gameOverlay_->isVisible()) syncGameOverlay();
        showOverlay(OverlayNotification::Kind::AudioToggle,
                    "ЗАХВАТ: ВЕСЬ ЭКРАН",
                    "Окно захвата было неактивно 10 минут");
        if (isVisible() && !isMinimized()) {
            showStatusToast("Окно захвата неактивно 10 минут — переключено на «Весь экран»");
        }
    }

    // 3. Автоматический дозапуск буфера повтора после загрузки Windows, если драйвер GPU был ещё не готов на старте
    if (wantReplayActive_ && !engine_.isReplayActive()) {
        ++bootRetryTicks_;
        if (bootRetryTicks_ >= 2) {
            bootRetryTicks_ = 0;
            std::string err;
            if (engine_.startReplay(settings_, &err)) {
                if (replayToggle_) {
                    replayToggle_->blockSignals(true);
                    replayToggle_->setChecked(true);
                    replayToggle_->blockSignals(false);
                }
            }
        }
    } else {
        bootRetryTicks_ = 0;
    }
}

void MainWindow::refreshGallery() {
    if (gameOverlay_) {
        gameOverlay_->refreshRecentFiles(QString::fromStdString(settings_.outputDir));
    }
    if (!galleryLayout_) return;
    QLayoutItem* item = nullptr;
    while ((item = galleryLayout_->takeAt(0)) != nullptr) {
        delete item->widget();
        delete item;
    }

    QDir rootDir(QString::fromStdString(settings_.outputDir));
    QFileInfoList files = rootDir.entryInfoList({"*.mp4", "*.png"}, QDir::Files);
    const QFileInfoList subdirs = rootDir.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot);
    for (const QFileInfo& sub : subdirs) {
        QDir sd(sub.absoluteFilePath());
        files.append(sd.entryInfoList({"*.mp4", "*.png"}, QDir::Files));
    }
    std::sort(files.begin(), files.end(), [](const QFileInfo& a, const QFileInfo& b) {
        return a.lastModified() > b.lastModified();
    });

    if (files.isEmpty()) {
        auto* emptyLbl = new QLabel(
            "Сохранённых файлов пока нет — нажмите кнопку «Сохранить повтор» или Alt+F10", this);
        emptyLbl->setObjectName("MutedText");
        galleryLayout_->addWidget(emptyLbl);
        galleryLayout_->addStretch();
        return;
    }

    const QString rootClean = QDir::cleanPath(rootDir.absolutePath());
    const int count = std::min<int>(static_cast<int>(files.size()), 4);
    for (int i = 0; i < count; ++i) {
        const QFileInfo& fi = files[i];
        const double mb = fi.size() / (1024.0 * 1024.0);
        const bool isPng = fi.suffix().compare("png", Qt::CaseInsensitive) == 0;
        const QString parentClean = QDir::cleanPath(fi.absolutePath());
        const QString subTag = (parentClean.compare(rootClean, Qt::CaseInsensitive) != 0)
                                   ? (QDir(parentClean).dirName() + " · ")
                                   : QString();
        QString shortName = fi.completeBaseName();
        if (shortName.size() > 26) shortName = shortName.left(24) + "…";

        auto* cardBtn = new QPushButton(
            QString("  %1\n  %2%3 МБ · %4")
                .arg(shortName)
                .arg(subTag)
                .arg(mb, 0, 'f', 0)
                .arg(fi.lastModified().toString("HH:mm")),
            this);
        cardBtn->setObjectName("ClipCardBtn");
        cardBtn->setIcon(makeUiIcon(
            isPng ? UiIcon::Image : UiIcon::PlayClip,
            15,
            QColor(156, 163, 175)));
        cardBtn->setIconSize(QSize(15, 15));
        cardBtn->setCursor(Qt::PointingHandCursor);
        cardBtn->setMinimumHeight(48);
        const QString filePath = fi.absoluteFilePath();
        connect(cardBtn, &QPushButton::clicked, this, [filePath] {
            QDesktopServices::openUrl(QUrl::fromLocalFile(filePath));
        });
        galleryLayout_->addWidget(cardBtn, 1);
    }
    for (int k = count; k < 4; ++k) {
        galleryLayout_->addStretch(1);
    }
}

void MainWindow::syncGameOverlay() {
    if (!gameOverlay_) return;
    gameOverlay_->syncFromSettings(settings_, DxgiCapture::listMonitors(), DxgiCapture::listCaptureWindows());
    gameOverlay_->updateTelemetry(engine_.telemetry(), settings_);
    gameOverlay_->refreshRecentFiles(QString::fromStdString(settings_.outputDir));
}

void MainWindow::toggleGameOverlay() {
    if (!gameOverlay_) return;
    if (gameOverlay_->isOverlayOpen()) {
        gameOverlay_->closeOverlay();
    } else {
        syncGameOverlay();
        gameOverlay_->openOverlay();
    }
}

void MainWindow::registerGlobalHotkeys() {
    unregisterGlobalHotkeys();
    HWND hwnd = reinterpret_cast<HWND>(winId());
    if (!hwnd) return;

    auto reg = [&](int id, const std::string& seq) -> bool {
        UINT mods = 0, vk = 0;
        if (parseHotkeyWin32(QString::fromStdString(seq), mods, vk))
            return RegisterHotKey(hwnd, id, mods, vk) != FALSE;
        return true;
    };

    reg(HK_SAVE_REPLAY, settings_.hkSaveReplay);
    reg(HK_TOGGLE_REPLAY, settings_.hkToggleReplay);
    reg(HK_TOGGLE_RECORD, settings_.hkToggleRecord);
    reg(HK_SCREENSHOT, settings_.hkScreenshot);
    reg(HK_MUTE_MIC, settings_.hkMuteMic);
    reg(HK_MUTE_SYS, settings_.hkMuteSys);
    if (!settings_.overlayEnabled) {
        if (hkToggleOverlayBtn_) {
            hkToggleOverlayBtn_->setToolTip("Открытие оверлея по горячей клавише отключено (комбинация свободна)");
        }
    } else if (!reg(HK_TOGGLE_OVERLAY, settings_.hkToggleOverlay) && hkToggleOverlayBtn_) {
        hkToggleOverlayBtn_->setToolTip("Эта комбинация занята другим приложением (например, NVIDIA Overlay) — выберите другую");
    } else if (hkToggleOverlayBtn_) {
        hkToggleOverlayBtn_->setToolTip("Открыть или скрыть игровой оверлей поверх окон и игр");
    }
}

void MainWindow::unregisterGlobalHotkeys() {
    HWND hwnd = reinterpret_cast<HWND>(winId());
    if (!hwnd) return;
    for (int id = HK_SAVE_REPLAY; id <= HK_TOGGLE_OVERLAY; ++id) UnregisterHotKey(hwnd, id);
}

bool MainWindow::nativeEventFilter(const QByteArray& eventType, void* message, qintptr* result) {
    Q_UNUSED(eventType);
    Q_UNUSED(result);
    static const UINT kActivateMsg = RegisterWindowMessageW(L"Reliver_ActivateExistingInstance_v1");
    static const UINT kTaskbarCreatedMsg = RegisterWindowMessageW(L"TaskbarCreated");
    auto* msg = static_cast<MSG*>(message);
    if (!msg) return false;

    if (msg->message == WM_QUERYENDSESSION || msg->message == WM_ENDSESSION) {
        quitting_ = true;
        return false;
    }
    if (kTaskbarCreatedMsg != 0 && msg->message == kTaskbarCreatedMsg) {
        // Проводник Windows перезапустился или только что догрузился после старта системы — восстанавливаем иконку в трее
        if (trayIcon_) {
            trayIcon_->hide();
            trayIcon_->show();
        }
        return false;
    }
    if (kActivateMsg != 0 && msg->message == kActivateMsg) {
        if (trayIcon_ && !trayIcon_->isVisible() && QSystemTrayIcon::isSystemTrayAvailable()) {
            trayIcon_->show();
        }
        show();
        showNormal();
        raise();
        activateWindow();
        if (HWND hwnd = reinterpret_cast<HWND>(winId())) {
            SetForegroundWindow(hwnd);
        }
        showStatusToast("Reliver уже запущен — окно открыто");
        return true;
    }
    if (msg->message == WM_HOTKEY) {
        switch (static_cast<int>(msg->wParam)) {
            case HK_SAVE_REPLAY:
                triggerSaveReplay();
                return true;
            case HK_TOGGLE_REPLAY:
                toggleReplayBuffer(!engine_.isReplayActive());
                return true;
            case HK_TOGGLE_RECORD:
                toggleRecording();
                return true;
            case HK_SCREENSHOT:
                triggerScreenshot();
                return true;
            case HK_MUTE_MIC:
                settings_.micAudio.muted = !settings_.micAudio.muted;
                syncUiFromSettings();
                if (gameOverlay_ && gameOverlay_->isVisible()) syncGameOverlay();
                engine_.updateLiveSettings(settings_);
                saveSettingsFile();
                showStatusToast(settings_.micAudio.muted ? "Микрофон выключен (Mute)" : "Микрофон включён");
                showOverlay(OverlayNotification::Kind::AudioToggle,
                            settings_.micAudio.muted ? "МИКРОФОН ВЫКЛЮЧЕН" : "МИКРОФОН ВКЛЮЧЁН",
                            settings_.micAudio.muted ? "Канал микрофона заглушен" : "Запись голоса активна");
                return true;
            case HK_MUTE_SYS:
                settings_.sysAudio.muted = !settings_.sysAudio.muted;
                syncUiFromSettings();
                if (gameOverlay_ && gameOverlay_->isVisible()) syncGameOverlay();
                engine_.updateLiveSettings(settings_);
                saveSettingsFile();
                showStatusToast(settings_.sysAudio.muted ? "Звук системы выключен (Mute)" : "Звук системы включён");
                showOverlay(OverlayNotification::Kind::AudioToggle,
                            settings_.sysAudio.muted ? "ЗВУК СИСТЕМЫ ВЫКЛЮЧЕН" : "ЗВУК СИСТЕМЫ ВКЛЮЧЁН",
                            settings_.sysAudio.muted ? "Системное аудио заглушено" : "Запись звука игры активна");
                return true;
            case HK_TOGGLE_OVERLAY:
                if (settings_.overlayEnabled) {
                    toggleGameOverlay();
                }
                return true;
            default:
                break;
        }
    }
    return false;
}

void MainWindow::closeEvent(QCloseEvent* event) {
    saveSettingsFile();
    if (!quitting_ && settings_.minimizeToTray) {
        if (trayIcon_ && !trayIcon_->isVisible() && QSystemTrayIcon::isSystemTrayAvailable()) {
            trayIcon_->show();
        }
        hide();
        if (trayIcon_ && trayIcon_->isVisible()) {
            trayIcon_->showMessage("Reliver работает в фоне",
                                   QString("Нажмите %1 для сохранения мгновенного повтора")
                                       .arg(QString::fromStdString(settings_.hkSaveReplay)),
                                   QSystemTrayIcon::Information, 2500);
        }
        event->ignore();
        return;
    }
    quitting_ = true;
    event->accept();
    qApp->quit();
}

void MainWindow::showStatusToast(const QString& message, bool isError) {
    if (isError) {
        logError("ui", message.toStdString());
    }
    if (!statusBanner_) return;
    statusBanner_->setText(i18n::translateText(message));
    statusBanner_->setStyleSheet(
        isError
            ? "background-color: #291418; color: #FCA5A5; padding: 6px 22px; "
              "border-bottom: 1px solid rgba(239,68,68,110); font-size: 12px; font-weight: 500;"
            : "background-color: #161921; color: #E5E7EB; padding: 6px 22px; "
              "border-bottom: 1px solid rgba(255,255,255,22); font-size: 12px; font-weight: 500;");
    statusBanner_->setVisible(true);
    if (toastHideTimer_) toastHideTimer_->start(2800);
}

void MainWindow::showOverlay(OverlayNotification::Kind kind, const QString& title, const QString& subtitle) {
    if (!settings_.overlayNotifications) return;
    if (overlay_) {
        overlay_->showOverlay(kind, i18n::translateText(title), i18n::translateText(subtitle));
    }
}

void MainWindow::loadSettingsFile() {
    settings_.autostartWithWindows = isWindowsAutostartEnabled();
    i18n::setLanguage(settings_.language);

    const QString appDataDir = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + "/Reliver";
    const QString appDataCfg = QDir(appDataDir).filePath("reliver_settings.json");
    const QString localCfg = QDir(QCoreApplication::applicationDirPath()).filePath("reliver_settings.json");

    QFile f(QFile::exists(appDataCfg) ? appDataCfg : localCfg);
    if (!f.open(QIODevice::ReadOnly)) {
        // Первый запуск приложения (конфиг ещё не создавался): автоматически подбираем оптимальные параметры
        // под видеокарту, разрешение монитора и объём оперативной памяти ПК.
        const HardwareProfileSummary hw = applyOptimalHardwareSettings(settings_);
        firstRunAutoSummary_ = hw.summaryText;
        settings_.onboardingCompleted = false;
        return;
    }

    const QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
    if (o.isEmpty()) {
        const HardwareProfileSummary hw = applyOptimalHardwareSettings(settings_);
        firstRunAutoSummary_ = hw.summaryText;
        settings_.onboardingCompleted = false;
        return;
    }

    settings_.replaySeconds = o.value("replaySeconds").toInt(settings_.replaySeconds);
    settings_.maxBufferMb = o.value("maxBufferMb").toInt(settings_.maxBufferMb);
    settings_.monitorIndex = o.value("monitorIndex").toInt(settings_.monitorIndex);
    settings_.captureTarget =
        o.value("captureTarget").toString(QString::fromStdString(settings_.captureTarget)).toStdString();
    settings_.fps = o.value("fps").toInt(settings_.fps);
    settings_.bitrateMbps = o.value("bitrateMbps").toInt(settings_.bitrateMbps);
    settings_.keyframeIntervalSec = o.value("keyframeIntervalSec").toInt(settings_.keyframeIntervalSec);
    settings_.codec = o.value("codec").toString(QString::fromStdString(settings_.codec)).toStdString();
    settings_.backend = o.value("backend").toString(QString::fromStdString(settings_.backend)).toStdString();
    settings_.outputDir = o.value("outputDir").toString(QString::fromStdString(settings_.outputDir)).toStdString();
    settings_.sortByGameFolder = o.value("sortByGameFolder").toBool(settings_.sortByGameFolder);
    settings_.multiTrackAudio = o.value("multiTrackAudio").toBool(settings_.multiTrackAudio);
    settings_.audioBitrateKbps = o.value("audioBitrateKbps").toInt(settings_.audioBitrateKbps);
    settings_.sysAudio.deviceId =
        o.value("sysDeviceId").toString(QString::fromStdString(settings_.sysAudio.deviceId)).toStdString();
    settings_.micAudio.deviceId =
        o.value("micDeviceId").toString(QString::fromStdString(settings_.micAudio.deviceId)).toStdString();
    settings_.chatAudio.deviceId =
        o.value("chatDeviceId").toString(QString::fromStdString(settings_.chatAudio.deviceId)).toStdString();
    settings_.customAudio.deviceId =
        o.value("customDeviceId").toString(QString::fromStdString(settings_.customAudio.deviceId)).toStdString();

    // Автоматическая миграция с неактивного Focusrite Thunderbolt ASIO на Focusrite USB ASIO
    bool migratedAsio = false;
    auto migrateFocusriteAsio = [&](std::string& id) {
        const std::string tbPrefix = "asio:Focusrite Thunderbolt ASIO|";
        if (id.rfind(tbPrefix, 0) == 0) {
            id = "asio:Focusrite USB ASIO|" + id.substr(tbPrefix.size());
            migratedAsio = true;
        }
    };
    migrateFocusriteAsio(settings_.micAudio.deviceId);
    migrateFocusriteAsio(settings_.customAudio.deviceId);
    settings_.sysAudio.volume = static_cast<float>(o.value("sysVolume").toDouble(settings_.sysAudio.volume));
    settings_.micAudio.volume = static_cast<float>(o.value("micVolume").toDouble(settings_.micAudio.volume));
    settings_.chatAudio.volume = static_cast<float>(o.value("chatVolume").toDouble(settings_.chatAudio.volume));
    settings_.customAudio.volume = static_cast<float>(o.value("customVolume").toDouble(settings_.customAudio.volume));
    settings_.sysAudio.muted = o.value("sysMuted").toBool(settings_.sysAudio.muted);
    settings_.micAudio.muted = o.value("micMuted").toBool(settings_.micAudio.muted);
    settings_.chatAudio.muted = o.value("chatMuted").toBool(settings_.chatAudio.muted);
    settings_.customAudio.muted = o.value("customMuted").toBool(settings_.customAudio.muted);
    settings_.sysAudio.trackMask =
        static_cast<uint8_t>(std::clamp(o.value("sysTrackMask").toInt(settings_.sysAudio.trackMask), 0, 15));
    settings_.micAudio.trackMask =
        static_cast<uint8_t>(std::clamp(o.value("micTrackMask").toInt(settings_.micAudio.trackMask), 0, 15));
    settings_.chatAudio.trackMask =
        static_cast<uint8_t>(std::clamp(o.value("chatTrackMask").toInt(settings_.chatAudio.trackMask), 0, 15));
    settings_.customAudio.trackMask =
        static_cast<uint8_t>(std::clamp(o.value("customTrackMask").toInt(settings_.customAudio.trackMask), 0, 15));
    settings_.micAudio.mono = o.value("micMono").toBool(settings_.micAudio.mono);
    settings_.customAudio.mono = o.value("customMono").toBool(settings_.customAudio.mono);
    if (o.contains("micGateEnabled")) {
        settings_.micAudio.noiseGateEnabled = o.value("micGateEnabled").toBool(settings_.micAudio.noiseGateEnabled);
    } else if (o.contains("micGateDb")) {
        const float legacyDb = static_cast<float>(o.value("micGateDb").toDouble(-60.0));
        settings_.micAudio.noiseGateEnabled = (legacyDb > -59.0f);
        if (settings_.micAudio.noiseGateEnabled) {
            settings_.micAudio.noiseGateOpenDb = std::clamp(legacyDb, -70.0f, 0.0f);
            settings_.micAudio.noiseGateCloseDb = std::clamp(legacyDb - 6.0f, -70.0f, 0.0f);
        }
    }
    settings_.micAudio.noiseGateCloseDb = std::clamp(
        static_cast<float>(o.value("micGateCloseDb").toDouble(settings_.micAudio.noiseGateCloseDb)), -70.0f, 0.0f);
    settings_.micAudio.noiseGateOpenDb = std::clamp(
        static_cast<float>(o.value("micGateOpenDb").toDouble(settings_.micAudio.noiseGateOpenDb)),
        settings_.micAudio.noiseGateCloseDb,
        0.0f);
    settings_.micAudio.noiseGateAttackMs =
        std::clamp(o.value("micGateAttackMs").toInt(settings_.micAudio.noiseGateAttackMs), 1, 300);
    settings_.micAudio.noiseGateHoldMs =
        std::clamp(o.value("micGateHoldMs").toInt(settings_.micAudio.noiseGateHoldMs), 10, 1000);
    settings_.micAudio.noiseGateReleaseMs =
        std::clamp(o.value("micGateReleaseMs").toInt(settings_.micAudio.noiseGateReleaseMs), 10, 1000);
    settings_.micAudio.clipGuardEnabled = o.value("micClipGuardEnabled").toBool(settings_.micAudio.clipGuardEnabled);
    settings_.micAudio.clipGuardCeilingDb = std::clamp(
        static_cast<float>(o.value("micClipGuardCeilingDb").toDouble(settings_.micAudio.clipGuardCeilingDb)),
        -12.0f,
        -0.1f);
    settings_.micAudio.clipGuardReleaseMs =
        std::clamp(o.value("micClipGuardReleaseMs").toInt(settings_.micAudio.clipGuardReleaseMs), 10, 500);
    settings_.hkSaveReplay =
        o.value("hkSaveReplay").toString(QString::fromStdString(settings_.hkSaveReplay)).toStdString();
    settings_.hkToggleReplay =
        o.value("hkToggleReplay").toString(QString::fromStdString(settings_.hkToggleReplay)).toStdString();
    settings_.hkToggleRecord =
        o.value("hkToggleRecord").toString(QString::fromStdString(settings_.hkToggleRecord)).toStdString();
    settings_.hkScreenshot =
        o.value("hkScreenshot").toString(QString::fromStdString(settings_.hkScreenshot)).toStdString();
    settings_.hkMuteMic =
        o.value("hkMuteMic").toString(QString::fromStdString(settings_.hkMuteMic)).toStdString();
    settings_.hkMuteSys =
        o.value("hkMuteSys").toString(QString::fromStdString(settings_.hkMuteSys)).toStdString();
    settings_.hkToggleOverlay =
        o.value("hkToggleOverlay").toString(QString::fromStdString(settings_.hkToggleOverlay)).toStdString();
    settings_.minimizeToTray = o.value("minimizeToTray").toBool(settings_.minimizeToTray);
    settings_.startMinimized = o.value("startMinimized").toBool(settings_.startMinimized);
    settings_.language = o.value("language").toString("auto").toStdString();
    settings_.onboardingCompleted = o.value("onboardingCompleted").toBool(true);
    i18n::setLanguage(settings_.language);
    // Источник истины для автозапуска — реальное состояние в Windows (реестр Run + StartupApproved).
    // Не включаем автозапуск повторно из JSON, если пользователь отключил его в Windows или Диспетчере задач.
    settings_.autostartWithWindows = isWindowsAutostartEnabled();
    if (settings_.autostartWithWindows) {
        setWindowsAutostart(true, settings_.startMinimized);
    }
    settings_.micaBlur = o.value("micaBlur").toBool(settings_.micaBlur);
    settings_.blurIntensity = std::clamp(o.value("blurIntensity").toInt(20), 0, 150);
    settings_.windowWidth = std::clamp(o.value("windowWidth").toInt(settings_.windowWidth), 980, 3840);
    settings_.windowHeight = std::clamp(o.value("windowHeight").toInt(settings_.windowHeight), 640, 2160);
    settings_.soundNotifications = o.value("soundNotifications").toBool(settings_.soundNotifications);
    settings_.overlayNotifications = o.value("overlayNotifications").toBool(settings_.overlayNotifications);
    settings_.overlayEnabled = o.value("overlayEnabled").toBool(settings_.overlayEnabled);
    settings_.hideTelegramNotifications =
        o.value("hideTelegramNotifications").toBool(settings_.hideTelegramNotifications);
    settings_.ovWidgetFps = o.value("ovWidgetFps").toBool(settings_.ovWidgetFps);
    settings_.ovFpsPinned = o.value("ovFpsPinned").toBool(settings_.ovFpsPinned);
    settings_.ovFpsPosX = o.value("ovFpsPosX").toInt(settings_.ovFpsPosX);
    settings_.ovFpsPosY = o.value("ovFpsPosY").toInt(settings_.ovFpsPosY);
    settings_.ovWidgetHud = o.value("ovWidgetHud").toBool(settings_.ovWidgetHud);
    settings_.ovWidgetReplay = o.value("ovWidgetReplay").toBool(settings_.ovWidgetReplay);
    settings_.ovWidgetActions = o.value("ovWidgetActions").toBool(settings_.ovWidgetActions);
    settings_.ovWidgetSource = o.value("ovWidgetSource").toBool(settings_.ovWidgetSource);
    settings_.ovWidgetMixer = o.value("ovWidgetMixer").toBool(settings_.ovWidgetMixer);
    settings_.ovWidgetAudioFx = o.value("ovWidgetAudioFx").toBool(settings_.ovWidgetAudioFx);
    settings_.ovWidgetStats = o.value("ovWidgetStats").toBool(settings_.ovWidgetStats);
    settings_.ovWidgetRecent = o.value("ovWidgetRecent").toBool(settings_.ovWidgetRecent);
    if (migratedAsio) {
        saveSettingsFile();
    }
}

void MainWindow::saveSettingsFile() const {
    QJsonObject o;
    o["replaySeconds"] = settings_.replaySeconds;
    o["maxBufferMb"] = settings_.maxBufferMb;
    o["monitorIndex"] = settings_.monitorIndex;
    o["captureTarget"] = QString::fromStdString(settings_.captureTarget);
    o["fps"] = settings_.fps;
    o["bitrateMbps"] = settings_.bitrateMbps;
    o["keyframeIntervalSec"] = settings_.keyframeIntervalSec;
    o["codec"] = QString::fromStdString(settings_.codec);
    o["backend"] = QString::fromStdString(settings_.backend);
    o["outputDir"] = QString::fromStdString(settings_.outputDir);
    o["sortByGameFolder"] = settings_.sortByGameFolder;
    o["multiTrackAudio"] = settings_.multiTrackAudio;
    o["audioBitrateKbps"] = settings_.audioBitrateKbps;
    o["sysDeviceId"] = QString::fromStdString(settings_.sysAudio.deviceId);
    o["micDeviceId"] = QString::fromStdString(settings_.micAudio.deviceId);
    o["chatDeviceId"] = QString::fromStdString(settings_.chatAudio.deviceId);
    o["customDeviceId"] = QString::fromStdString(settings_.customAudio.deviceId);
    o["sysVolume"] = settings_.sysAudio.volume;
    o["micVolume"] = settings_.micAudio.volume;
    o["chatVolume"] = settings_.chatAudio.volume;
    o["customVolume"] = settings_.customAudio.volume;
    o["sysMuted"] = settings_.sysAudio.muted;
    o["micMuted"] = settings_.micAudio.muted;
    o["chatMuted"] = settings_.chatAudio.muted;
    o["customMuted"] = settings_.customAudio.muted;
    o["sysTrackMask"] = static_cast<int>(settings_.sysAudio.trackMask);
    o["micTrackMask"] = static_cast<int>(settings_.micAudio.trackMask);
    o["chatTrackMask"] = static_cast<int>(settings_.chatAudio.trackMask);
    o["customTrackMask"] = static_cast<int>(settings_.customAudio.trackMask);
    o["micMono"] = settings_.micAudio.mono;
    o["customMono"] = settings_.customAudio.mono;
    o["micGateEnabled"] = settings_.micAudio.noiseGateEnabled;
    o["micGateCloseDb"] = settings_.micAudio.noiseGateCloseDb;
    o["micGateOpenDb"] = settings_.micAudio.noiseGateOpenDb;
    o["micGateAttackMs"] = settings_.micAudio.noiseGateAttackMs;
    o["micGateHoldMs"] = settings_.micAudio.noiseGateHoldMs;
    o["micGateReleaseMs"] = settings_.micAudio.noiseGateReleaseMs;
    o["micClipGuardEnabled"] = settings_.micAudio.clipGuardEnabled;
    o["micClipGuardCeilingDb"] = settings_.micAudio.clipGuardCeilingDb;
    o["micClipGuardReleaseMs"] = settings_.micAudio.clipGuardReleaseMs;
    o["hkSaveReplay"] = QString::fromStdString(settings_.hkSaveReplay);
    o["hkToggleReplay"] = QString::fromStdString(settings_.hkToggleReplay);
    o["hkToggleRecord"] = QString::fromStdString(settings_.hkToggleRecord);
    o["hkScreenshot"] = QString::fromStdString(settings_.hkScreenshot);
    o["hkMuteMic"] = QString::fromStdString(settings_.hkMuteMic);
    o["hkMuteSys"] = QString::fromStdString(settings_.hkMuteSys);
    o["hkToggleOverlay"] = QString::fromStdString(settings_.hkToggleOverlay);
    o["autostartWithWindows"] = settings_.autostartWithWindows;
    o["language"] = QString::fromStdString(settings_.language);
    o["onboardingCompleted"] = settings_.onboardingCompleted;
    o["minimizeToTray"] = settings_.minimizeToTray;
    o["startMinimized"] = settings_.startMinimized;
    o["micaBlur"] = settings_.micaBlur;
    o["blurIntensity"] = settings_.blurIntensity;
    o["windowWidth"] = settings_.windowWidth;
    o["windowHeight"] = settings_.windowHeight;
    o["soundNotifications"] = settings_.soundNotifications;
    o["overlayNotifications"] = settings_.overlayNotifications;
    o["overlayEnabled"] = settings_.overlayEnabled;
    o["hideTelegramNotifications"] = settings_.hideTelegramNotifications;
    o["ovWidgetFps"] = settings_.ovWidgetFps;
    o["ovFpsPinned"] = settings_.ovFpsPinned;
    o["ovFpsPosX"] = settings_.ovFpsPosX;
    o["ovFpsPosY"] = settings_.ovFpsPosY;
    o["ovWidgetHud"] = settings_.ovWidgetHud;
    o["ovWidgetReplay"] = settings_.ovWidgetReplay;
    o["ovWidgetActions"] = settings_.ovWidgetActions;
    o["ovWidgetSource"] = settings_.ovWidgetSource;
    o["ovWidgetMixer"] = settings_.ovWidgetMixer;
    o["ovWidgetAudioFx"] = settings_.ovWidgetAudioFx;
    o["ovWidgetStats"] = settings_.ovWidgetStats;
    o["ovWidgetRecent"] = settings_.ovWidgetRecent;

    const QByteArray payload = QJsonDocument(o).toJson();

    const QString appDataDir = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + "/Reliver";
    QDir().mkpath(appDataDir);
    QFile fApp(QDir(appDataDir).filePath("reliver_settings.json"));
    if (fApp.open(QIODevice::WriteOnly)) {
        fApp.write(payload);
    }

    QFile fLocal(QDir(QCoreApplication::applicationDirPath()).filePath("reliver_settings.json"));
    if (fLocal.open(QIODevice::WriteOnly)) {
        fLocal.write(payload);
    }
}

}  // namespace reliver
