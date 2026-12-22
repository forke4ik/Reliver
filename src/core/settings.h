#pragma once
// Конфигурация приложения Reliver.

#include <cstdint>
#include <string>

namespace reliver {

struct AudioChannelConfig {
    std::string deviceId = "default";  // "default", "none", ID WASAPI, "in:<ID>" или "app:Discord.exe"
    float volume = 1.0f;               // 0.0 .. 2.0 (1.0 = 0 dB)
    bool muted = false;
    bool mono = false;                 // сведение L+R в оба канала (для XLR-микрофонов)

    // Фильтр «Пропускной уровень шума» (Noise Gate как в OBS Studio)
    bool noiseGateEnabled = false;     // включён ли фильтр
    float noiseGateCloseDb = -32.0f;   // Нижний порог (Порог закрытия, дБ) — стандарт OBS: -32 dB
    float noiseGateOpenDb = -26.0f;    // Верхний порог (Порог открытия, дБ) — стандарт OBS: -26 dB
    int noiseGateAttackMs = 25;        // Время атаки (мс) — стандарт OBS: 25 мс
    int noiseGateHoldMs = 200;         // Время удержания (мс) — стандарт OBS: 200 мс
    int noiseGateReleaseMs = 150;      // Время затухания (мс) — стандарт OBS: 150 мс

    uint8_t trackMask = 0x01;          // битовая маска дорожек 1..4 (бит 0 = дорожка 1)

    // Фильтр защиты от клиппинга (мягкий пиковый лимитер / Anti-Clipping)
    bool clipGuardEnabled = false;     // защита от перегруза и искажений на пиках
    float clipGuardCeilingDb = -1.5f;  // потолок уровня (-12.0 .. -0.5 дБ)
    int clipGuardReleaseMs = 60;       // время восстановления (20 .. 300 мс)
};

struct AppSettings {
    // 1. Буфер повтора
    int replaySeconds = 120;           // 30 .. 900 сек
    int maxBufferMb = 2048;            // лимит в ОЗУ (МБ)

    // 2. Видео и кодирование
    int monitorIndex = -1;             // -1 = основной не-виртуальный монитор
    std::string captureTarget = "";    // "" = весь экран монитора; "__active_game__" = активная игра; "<exe>" = окно процесса
    int fps = 60;                      // 30 | 60 | 120
    int bitrateMbps = 30;              // 10 .. 150 Мбит/с
    int keyframeIntervalSec = 2;       // 1 | 2 | 5 сек
    std::string codec = "h264";        // "h264" | "hevc" | "av1"
    std::string backend = "auto";      // "auto" | "amf" | "nvenc" | "qsv" | "d3d12va" | "mf" | "sw"
    std::string outputDir;             // по умолчанию %USERPROFILE%/Videos/reliver
    bool sortByGameFolder = true;      // как в AMD ReLive: сортировать записи в подпапки игр и «unknown»
    bool hideTelegramNotifications = false;  // закрашивать всплывающие уведомления Telegram в записи (режим «Весь экран»)

    // 3. Звук (4 независимых источника с матрицей маршрутизации по дорожкам 1..4)
    bool multiTrackAudio = true;       // разделять ли дорожки в MP4 (1..4)
    int audioBitrateKbps = 192;        // 128 | 192 | 320
    AudioChannelConfig sysAudio{"default", 1.0f, false, false, false, -32.0f, -26.0f, 25, 200, 150, 0x01, false, -1.0f, 60};          // Дорожка 1: Игра / Система
    AudioChannelConfig micAudio{"default", 1.0f, false, true, false, -32.0f, -26.0f, 25, 200, 150, 0x02, true, -1.5f, 60};            // Дорожка 2: Микрофон (Моно=ВКЛ, Антиклиппинг=ВКЛ)
    AudioChannelConfig chatAudio{"app:Discord.exe", 1.0f, false, false, false, -32.0f, -26.0f, 25, 200, 150, 0x04, false, -1.0f, 60}; // Дорожка 3: Discord / Связь
    AudioChannelConfig customAudio{"none", 1.0f, false, false, false, -32.0f, -26.0f, 25, 200, 150, 0x08, false, -1.0f, 60};          // Дорожка 4: Доп. источник

    // 4. Горячие клавиши (Qt QKeySequence строка)
    std::string hkSaveReplay = "Alt+F10";
    std::string hkToggleReplay = "Alt+Shift+F10";
    std::string hkToggleRecord = "Alt+F9";
    std::string hkScreenshot = "Alt+F1";
    std::string hkMuteMic = "Ctrl+Alt+M";
    std::string hkMuteSys = "Ctrl+Alt+G";
    std::string hkToggleOverlay = "Alt+Z";

    // 5. Общие настройки
    bool autostartWithWindows = false; // автозапуск при старте Windows (HKCU\...\Run)
    std::string language = "auto";     // язык интерфейса: auto / ru / en / uk / de / es / zh
    bool onboardingCompleted = false;  // пройден ли мастер быстрой настройки при первом запуске
    bool minimizeToTray = true;
    bool startMinimized = false;
    bool soundNotifications = true;
    bool overlayNotifications = true;  // всплывающий флажок ShadowPlay в правом верхнем углу экрана
    bool overlayEnabled = true;        // разрешить открытие игрового оверлея по горячей клавише (Alt+Z)
    bool micaBlur = true;
    int blurIntensity = 20;            // по умолчанию 20% при установке (диапазон выбора 0% .. 150%)
    int windowWidth = 1180;            // сохранённая ширина главного окна
    int windowHeight = 750;            // сохранённая высота главного окна

    // 6. Видимость функциональных виджетов в игровом оверлее Alt+Z и закрепляемый счётчик FPS
    bool ovWidgetFps = true;           // Виджет частоты кадров в игре (FPS + 1% Low + график фреймтайма)
    bool ovFpsPinned = false;          // Закрепить счётчик FPS поверх игр даже когда оверлей Alt+Z закрыт
    int ovFpsPosX = -1;                // Сохранённая позиция X счётчика FPS (-1 = правый верхний угол)
    int ovFpsPosY = -1;                // Сохранённая позиция Y счётчика FPS (-1 = правый верхний угол)
    bool ovWidgetHud = true;           // Верхняя HUD-плашка телеметрии потока
    bool ovWidgetReplay = true;        // Карточка «Мгновенный повтор»
    bool ovWidgetActions = true;       // Плитки «Запись» и «Скриншот»
    bool ovWidgetSource = true;        // Источник захвата + приватность Telegram + папка игры
    bool ovWidgetMixer = true;         // Быстрый аудиомикшер (Live)
    bool ovWidgetAudioFx = true;       // Фильтры звука (Защита от клиппинга + Noise Gate)
    bool ovWidgetStats = false;        // Подробная статистика кодирования и буфера ОЗУ
    bool ovWidgetRecent = true;        // Последние клипы и скриншоты
};

}  // namespace reliver
