#pragma once
// Локализация интерфейса Reliver на 6 языков:
// Русский (ru), English (en), Українська (uk), Deutsch (de), Español (es), 简体中文 (zh).
// Поддерживает автоопределение по языку Windows ("auto") и рекурсивный перевод дерева виджетов Qt.

#include <QAbstractButton>
#include <QAction>
#include <QComboBox>
#include <QLabel>
#include <QLocale>
#include <QString>
#include <QWidget>

#include <array>
#include <string>
#include <string_view>
#include <unordered_map>

namespace reliver::i18n {

enum class Lang : int {
    Ru = 0,
    En = 1,
    Uk = 2,
    De = 3,
    Es = 4,
    Zh = 5,
};

struct LangOption {
    const char* code;
    const char* nativeName;
};

inline constexpr std::array<LangOption, 7> kLanguageOptions = {{
    {"auto", "Auto (Windows)"},
    {"ru", "Русский"},
    {"en", "English"},
    {"uk", "Українська"},
    {"de", "Deutsch"},
    {"es", "Español"},
    {"zh", "简体中文"},
}};

inline Lang& activeLangStorage() {
    static Lang lang = Lang::Ru;
    return lang;
}

inline std::string& configuredCodeStorage() {
    static std::string code = "auto";
    return code;
}

inline Lang detectSystemLanguage() {
    switch (QLocale::system().language()) {
        case QLocale::Russian:
            return Lang::Ru;
        case QLocale::Ukrainian:
            return Lang::Uk;
        case QLocale::German:
            return Lang::De;
        case QLocale::Spanish:
            return Lang::Es;
        case QLocale::Chinese:
            return Lang::Zh;
        default:
            return Lang::En;
    }
}

inline Lang parseLanguageCode(const std::string& code) {
    if (code == "ru") return Lang::Ru;
    if (code == "en") return Lang::En;
    if (code == "uk") return Lang::Uk;
    if (code == "de") return Lang::De;
    if (code == "es") return Lang::Es;
    if (code == "zh") return Lang::Zh;
    return detectSystemLanguage();
}

inline void setLanguage(const std::string& code) {
    configuredCodeStorage() = code.empty() ? "auto" : code;
    activeLangStorage() = parseLanguageCode(configuredCodeStorage());
}

inline Lang currentLang() { return activeLangStorage(); }
inline const std::string& configuredLanguageCode() { return configuredCodeStorage(); }

// Порядок в массиве: { En, Uk, De, Es, Zh }
inline const std::unordered_map<std::string_view, std::array<const char*, 5>>& dictionary() {
    static const std::unordered_map<std::string_view, std::array<const char*, 5>> kDict = {
        // --- Навигация и шапка ---
        {"Обзор", {"Overview", "Огляд", "Übersicht", "Resumen", "概览"}},
        {"Захват и звук", {"Capture & Audio", "Захоплення та звук", "Aufnahme & Audio", "Captura y audio", "捕获与音频"}},
        {"Кодирование", {"Encoding", "Кодування", "Kodierung", "Codificación", "编码"}},
        {"Настройки", {"Settings", "Налаштування", "Einstellungen", "Ajustes", "设置"}},
        {"Оверлей", {"Overlay", "Оверлей", "Overlay", "Superposición", "悬浮窗"}},
        {"Игровой оверлей", {"Game Overlay", "Ігровий оверлей", "Spiel-Overlay", "Superposición de juego", "游戏悬浮窗"}},
        {"Свернуть", {"Minimize", "Згорнути", "Minimieren", "Minimizar", "最小化"}},
        {"Развернуть на весь экран", {"Maximize", "Розгорнути", "Maximieren", "Maximizar", "最大化"}},
        {"Восстановить размер окна", {"Restore", "Відновити розмір", "Wiederherstellen", "Restaurar", "还原"}},
        {"Закрыть", {"Close", "Закрити", "Schließen", "Cerrar", "关闭"}},
        {"Выход", {"Quit", "Вихід", "Beenden", "Salir", "退出"}},
        {"Открыть Reliver", {"Open Reliver", "Відкрити Reliver", "Reliver öffnen", "Abrir Reliver", "打开 Reliver"}},
        {"Открыть оверлей (Alt+Z)", {"Open Overlay (Alt+Z)", "Відкрити оверлей (Alt+Z)", "Overlay öffnen (Alt+Z)", "Abrir superposición (Alt+Z)", "打开悬浮窗 (Alt+Z)"}},
        {"Reliver — Мгновенный повтор", {"Reliver — Instant Replay", "Reliver — Миттєвий повтор", "Reliver — Sofortige Wiedergabe", "Reliver — Repetición instantánea", "Reliver — 即时回放"}},
        {"Reliver работает в фоне", {"Reliver is running in background", "Reliver працює у фоні", "Reliver läuft im Hintergrund", "Reliver se ejecuta en segundo plano", "Reliver 正在后台运行"}},
        {"Потяните, чтобы изменить размер окна", {"Drag to resize window", "Потягніть, щоб змінити розмір вікна", "Ziehen, um Fenstergröße zu ändern", "Arrastra para cambiar el tamaño", "拖动以调整窗口大小"}},

        // --- Главная страница (Обзор) ---
        {"Предпросмотр", {"Preview", "Попередній перегляд", "Vorschau", "Vista previa", "预览"}},
        {"Источник захвата", {"Capture Source", "Джерело захоплення", "Aufnahmequelle", "Fuente de captura", "捕获源"}},
        {"Ожидание видеопотока...", {"Waiting for video stream...", "Очікування відеопотоку...", "Warte auf Videostream...", "Esperando señal de vídeo...", "等待视频流..."}},
        {"Мгновенный повтор", {"Instant Replay", "Миттєвий повтор", "Sofortige Wiedergabe", "Repetición instantánea", "即时回放"}},
        {"Длина повтора", {"Replay Length", "Тривалість повтору", "Wiedergabelänge", "Duración de repetición", "回放时长"}},
        {"Сохранить повтор", {"Save Replay", "Зберегти повтор", "Replay speichern", "Guardar repetición", "保存回放"}},
        {"Запись и скриншот", {"Recording & Screenshot", "Запис та скриншот", "Aufnahme & Screenshot", "Grabación y captura", "录制与截图"}},
        {"Запись", {"Record", "Запис", "Aufnahme", "Grabar", "录制"}},
        {"Стоп", {"Stop", "Стоп", "Stopp", "Detener", "停止"}},
        {"Скриншот", {"Screenshot", "Скриншот", "Screenshot", "Captura", "截图"}},
        {"Последние записи", {"Recent Captures", "Останні записи", "Letzte Aufnahmen", "Capturas recientes", "最近录制"}},
        {"Последние файлы", {"Recent Files", "Останні файли", "Letzte Dateien", "Archivos recientes", "最近文件"}},
        {"Открыть папку", {"Open Folder", "Відкрити папку", "Ordner öffnen", "Abrir carpeta", "打开文件夹"}},
        {"Открыть папку в Проводнике", {"Open folder in Explorer", "Відкрити папку в Провіднику", "Ordner im Explorer öffnen", "Abrir carpeta en el Explorador", "在资源管理器中打开文件夹"}},
        {"Сохранённых клипов и скриншотов пока нет", {"No saved clips or screenshots yet", "Збережених кліпів та скриншотів поки немає", "Noch keine gespeicherten Clips oder Screenshots", "Aún no hay clips ni capturas", "暂无已保存的剪辑或截图"}},
        {"В памяти", {"In RAM", "У пам'яті", "Im RAM", "En RAM", "内存中"}},
        {"Остановлен", {"Stopped", "Зупинено", "Gestoppt", "Detenido", "已停止"}},
        {"● Активен", {"● Active", "● Активний", "● Aktiv", "● Activo", "● 运行中"}},
        {"○ Остановлен", {"○ Stopped", "○ Зупинено", "○ Gestoppt", "○ Detenido", "○ 已停止"}},
        {"● Идёт запись", {"● Recording", "● Йде запис", "● Aufnahme läuft", "● Grabando", "● 正在录制"}},
        {"● Буфер активен", {"● Replay Active", "● Буфер активний", "● Replay aktiv", "● Búfer activo", "● 回放已启用"}},

        // --- Захват и звук ---
        {"Источник экрана или игры", {"Screen or Game Source", "Джерело екрана або гри", "Bildschirm- oder Spielquelle", "Fuente de pantalla o juego", "屏幕或游戏源"}},
        {"Обновить список открытых окон и мониторов", {"Refresh open windows and monitors", "Оновити список відкритих вікон і моніторів", "Fenster- und Monitorliste aktualisieren", "Actualizar lista de ventanas y monitores", "刷新窗口和显示器列表"}},
        {"Скрывать уведомления Telegram на записи", {"Hide Telegram notifications in recordings", "Приховувати сповіщення Telegram на записі", "Telegram-Benachrichtigungen ausblenden", "Ocultar notificaciones de Telegram", "录制时隐藏 Telegram 通知"}},
        {"Закрашиваются только в видео, на экране остаются видимыми", {"Masked in video only, still visible on your screen", "Маскуються лише у відео, на екрані залишаються видимими", "Nur im Video verdeckt, auf dem Bildschirm sichtbar", "Solo ocultas en el vídeo, visibles en pantalla", "仅在视频中遮挡，屏幕上仍然可见"}},
        {"Аудиоканалы", {"Audio Channels", "Аудіоканали", "Audiokanäle", "Canales de audio", "音频通道"}},
        {"Дорожки MP4", {"MP4 Tracks", "Доріжки MP4", "MP4-Spuren", "Pistas MP4", "MP4 音轨"}},
        {"Дор.", {"Trk", "Дор.", "Spur", "Pista", "音轨"}},
        {"Сохранять раздельные аудиодорожки (1–4) внутри файла MP4 для монтажа", {"Save separate audio tracks (1–4) inside MP4 for editing", "Зберігати окремі аудіодоріжки (1–4) у MP4 для монтажу", "Getrennte Audiospuren (1–4) in MP4 speichern", "Guardar pistas de audio separadas (1–4) en MP4", "在 MP4 中保存独立音轨（1-4）以便剪辑"}},
        {"Включить или выключить многодорожечную запись MP4 (дорожки 1–4)", {"Enable or disable multi-track MP4 audio (tracks 1–4)", "Увімкнути або вимкнути багатодоріжковий запис MP4", "Mehrspur-MP4-Aufnahme umschalten (Spuren 1–4)", "Activar o desactivar audio multipista MP4 (1–4)", "启用或禁用 MP4 多音轨录制（音轨 1-4）"}},
        {"На какие аудиодорожки MP4 (1–4) записывать этот канал", {"Select which MP4 audio tracks (1–4) include this channel", "На які аудіодоріжки MP4 (1–4) записувати цей канал", "Wählen Sie die MP4-Audiospuren (1–4) für diesen Kanal", "Elige en qué pistas MP4 (1–4) grabar este canal", "选择此通道写入哪些 MP4 音轨（1-4）"}},
        {"Дорожка 1 (основной микс)", {"Track 1 (Main Mix)", "Доріжка 1 (основний мікс)", "Spur 1 (Hauptmix)", "Pista 1 (Mezcla principal)", "音轨 1（主混音）"}},
        {"Система / Игра", {"System / Game", "Система / Гра", "System / Spiel", "Sistema / Juego", "系统 / 游戏"}},
        {"Микрофон", {"Microphone", "Мікрофон", "Mikrofon", "Micrófono", "麦克风"}},
        {"Discord / Связь", {"Discord / Chat", "Discord / Зв'язок", "Discord / Chat", "Discord / Chat", "Discord / 语音"}},
        {"Доп. источник", {"Extra Source", "Дод. джерело", "Zusatzquelle", "Fuente extra", "附加音源"}},
        {"Сводить доп. источник в моно (L+R)", {"Downmix extra source to mono (L+R)", "Зводити дод. джерело в моно (L+R)", "Zusatzquelle auf Mono mischen (L+R)", "Mezclar fuente extra a mono (L+R)", "将附加音源混为单声道 (L+R)"}},
        {"Обработка микрофона", {"Microphone Processing", "Обробка мікрофона", "Mikrofonverarbeitung", "Procesado de micrófono", "麦克风处理"}},
        {"Моно-режим (L+R)", {"Mono Mode (L+R)", "Моно-режим (L+R)", "Mono-Modus (L+R)", "Modo mono (L+R)", "单声道模式 (L+R)"}},
        {"Для карт с одним XLR-входом (Focusrite и др.)", {"For single-XLR interfaces (Focusrite, etc.)", "Для карт з одним XLR-входом (Focusrite тощо)", "Für Interfaces mit einem XLR-Eingang (Focusrite usw.)", "Para interfaces con una entrada XLR (Focusrite, etc.)", "适用于单 XLR 接口声卡（如 Focusrite）"}},
        {"Защита от клиппинга", {"Clip Guard", "Захист від кліпінгу", "Clip-Schutz", "Protección anti-clipping", "防爆音限幅"}},
        {"Мягкий лимитер против перегруза на крике", {"Soft limiter preventing distortion on loud peaks", "М'який лімітер проти перевантаження на крику", "Sanfter Limiter gegen Übersteuerung", "Limitador suave contra saturación", "柔和限幅器，防止大声破音"}},
        {"Потолок", {"Ceiling", "Стеля", "Limit", "Techo", "上限"}},
        {"Подавление фонового шума", {"Noise Gate", "Придушення фонового шуму", "Noise Gate", "Puerta de ruido", "背景噪声门"}},
        {"Отсекает тихий шум комнаты и клавиатуры в паузах", {"Cuts quiet room and keyboard noise during pauses", "Відсікає тихий шум кімнати та клавіатури в паузах", "Blendet Raum- und Tastaturgeräusche in Pausen aus", "Corta el ruido de fondo y teclado en pausas", "在停顿时消除房间底噪和键盘声"}},
        {"Порог закрытия", {"Close Threshold", "Поріг закриття", "Schließschwelle", "Umbral de cierre", "关闭阈值"}},
        {"Порог срабатывания", {"Open Threshold", "Поріг спрацьовування", "Öffnungsschwelle", "Umbral de apertura", "开启阈值"}},
        {"Точная настройка огибающей", {"Fine Envelope Tuning", "Точне налаштування огинаючої", "Feinabstimmung der Hüllkurve", "Ajuste fino de envolvente", "精细包络调节"}},
        {"Атака", {"Attack", "Атака", "Attack", "Ataque", "启动"}},
        {"Удержание", {"Hold", "Утримання", "Hold", "Sostener", "保持"}},
        {"Затухание", {"Release", "Затухання", "Release", "Liberación", "释放"}},
        {"Активен", {"Active", "Активний", "Aktiv", "Activo", "已启用"}},
        {"Выкл", {"Off", "Вимк", "Aus", "Off", "关"}},

        // --- Кодирование ---
        {"Видео и аудиопоток", {"Video & Audio Stream", "Відео та аудіопотік", "Video- & Audiostream", "Flujo de vídeo y audio", "视频与音频流"}},
        {"Подобрать под железо", {"Auto-Tune for Hardware", "Підібрати під залізо", "An Hardware anpassen", "Ajustar al hardware", "根据硬件自动匹配"}},
        {"Подбирает кодек (AV1 / HEVC / H.264), битрейт и размер буфера под видеокарту, разрешение монитора и объём ОЗУ.",
         {"Selects codec (AV1 / HEVC / H.264), bitrate and buffer size for your GPU, monitor and RAM.",
          "Підбирає кодек (AV1 / HEVC / H.264), бітрейт і розмір буфера під відеокарту, монітор та ОЗП.",
          "Wählt Codec (AV1 / HEVC / H.264), Bitrate und Puffergröße für GPU, Monitor und RAM.",
          "Elige códec (AV1 / HEVC / H.264), tasa de bits y búfer según tu GPU, monitor y RAM.",
          "根据显卡、显示器分辨率和内存自动选择编码器、码率和缓冲区大小。"}},
        {"Кодировщик", {"Encoder", "Кодувальник", "Encoder", "Codificador", "编码器"}},
        {"Частота кадров", {"Frame Rate", "Частота кадрів", "Bildrate", "Fotogramas (FPS)", "帧率"}},
        {"Битрейт видео", {"Video Bitrate", "Бітрейт відео", "Videobitrate", "Tasa de bits de vídeo", "视频码率"}},
        {"Битрейт аудио", {"Audio Bitrate", "Бітрейт аудіо", "Audiobitrate", "Tasa de bits de audio", "音频码率"}},
        {"Буфер памяти и профиль", {"Memory Buffer & Profile", "Буфер пам'яті та профіль", "Speicherpuffer & Profil", "Búfer de memoria y perfil", "内存缓冲与配置"}},
        {"Длина мгновенного повтора", {"Instant Replay Duration", "Тривалість миттєвого повтору", "Dauer der Sofortwiedergabe", "Duración de repetición", "即时回放时长"}},
        {"Лимит памяти ОЗУ", {"RAM Limit", "Ліміт пам'яті ОЗП", "RAM-Limit", "Límite de RAM", "内存上限"}},
        {"Интервал ключевых кадров", {"Keyframe Interval", "Інтервал ключових кадрів", "Keyframe-Intervall", "Intervalo de fotogramas clave", "关键帧间隔"}},
        {"Кольцевой буфер хранится в оперативной памяти без постоянной перезаписи SSD.",
         {"The ring buffer stays in RAM without constant SSD writes.",
          "Кільцевий буфер зберігається в ОЗП без постійного перезапису SSD.",
          "Der Ringpuffer liegt im RAM ohne ständiges Schreiben auf die SSD.",
          "El búfer circular se guarda en RAM sin desgastar el SSD.",
          "环形缓冲区保存在内存中，避免持续写入损耗 SSD。"}},
        {"Применить параметры", {"Apply Settings", "Застосувати параметри", "Einstellungen übernehmen", "Aplicar ajustes", "应用设置"}},
        {"Автоматический выбор AV1", {"Auto Select AV1", "Автовибір AV1", "AV1 automatisch wählen", "Selección automática AV1", "自动选择 AV1"}},
        {"Автоматический выбор HEVC / H.265", {"Auto Select HEVC / H.265", "Автовибір HEVC / H.265", "HEVC / H.265 automatisch", "Selección automática HEVC", "自动选择 HEVC / H.265"}},
        {"Автоматический выбор H.264 (AMF / NVENC / QSV)", {"Auto Select H.264 (AMF / NVENC / QSV)", "Автовибір H.264 (AMF / NVENC / QSV)", "H.264 automatisch (AMF / NVENC / QSV)", "Selección automática H.264", "自动选择 H.264 (AMF / NVENC / QSV)"}},
        {"Программный CPU (x264)", {"Software CPU (x264)", "Програмний CPU (x264)", "Software-CPU (x264)", "CPU por software (x264)", "软件 CPU (x264)"}},
        {"1 сек", {"1 sec", "1 сек", "1 Sek.", "1 s", "1 秒"}},
        {"2 сек (рекомендуется)", {"2 sec (recommended)", "2 сек (рекомендовано)", "2 Sek. (empfohlen)", "2 s (recomendado)", "2 秒（推荐）"}},
        {"5 сек", {"5 sec", "5 сек", "5 Sek.", "5 s", "5 秒"}},
        {"до 1 ГБ", {"up to 1 GB", "до 1 ГБ", "bis 1 GB", "hasta 1 GB", "最高 1 GB"}},
        {"до 2 ГБ", {"up to 2 GB", "до 2 ГБ", "bis 2 GB", "hasta 2 GB", "最高 2 GB"}},
        {"до 4 ГБ", {"up to 4 GB", "до 4 ГБ", "bis 4 GB", "hasta 4 GB", "最高 4 GB"}},
        {"до 8 ГБ", {"up to 8 GB", "до 8 ГБ", "bis 8 GB", "hasta 8 GB", "最高 8 GB"}},

        // --- Настройки ---
        {"Хранилище", {"Storage", "Сховище", "Speicher", "Almacenamiento", "存储"}},
        {"Обзор...", {"Browse...", "Огляд...", "Durchsuchen...", "Examinar...", "浏览..."}},
        {"Раскладывать записи по папкам игр", {"Sort recordings into game folders", "Сортувати записи по папках ігор", "Aufnahmen nach Spielen sortieren", "Ordenar grabaciones por juego", "按游戏文件夹分类保存"}},
        {"Автоматически создаёт подпапку с названием игры или «unknown»", {"Automatically creates a subfolder per game or «unknown»", "Автоматично створює підпапку з назвою гри або «unknown»", "Erstellt automatisch Unterordner pro Spiel oder «unknown»", "Crea subcarpetas por juego o «unknown»", "自动按游戏名或 «unknown» 创建子文件夹"}},
        {"Система и интерфейс", {"System & Interface", "Система та інтерфейс", "System & Oberfläche", "Sistema e interfaz", "系统与界面"}},
        {"Язык интерфейса", {"Interface Language", "Мова інтерфейсу", "Sprache", "Idioma", "界面语言"}},
        {"Открыть логи", {"Open Logs", "Відкрити логи", "Logs öffnen", "Abrir registros", "打开日志"}},
        {"Запускать вместе с Windows", {"Launch with Windows", "Запускати разом із Windows", "Mit Windows starten", "Iniciar con Windows", "随 Windows 启动"}},
        {"Сворачивать в трей при закрытии", {"Minimize to tray on close", "Згортати у трей при закритті", "Beim Schließen in Tray minimieren", "Minimizar a la bandeja al cerrar", "关闭时最小化到托盘"}},
        {"Запускать свёрнутым в трей", {"Start minimized to tray", "Запускати згорнутим у трей", "Minimiert im Tray starten", "Iniciar minimizado en bandeja", "启动时最小化到托盘"}},
        {"Экранные уведомления (OSD)", {"On-Screen Notifications (OSD)", "Екранні сповіщення (OSD)", "Bildschirmmeldungen (OSD)", "Notificaciones en pantalla (OSD)", "屏幕通知 (OSD)"}},
        {"Звуковой сигнал при сохранении", {"Chime on save", "Звуковий сигнал при збереженні", "Ton beim Speichern", "Sonido al guardar", "保存时播放提示音"}},
        {"Полупрозрачность окна (Acrylic)", {"Window Translucency (Acrylic)", "Напівпрозорість вікна (Acrylic)", "Fenstertransparenz (Acrylic)", "Translucidez de ventana (Acrylic)", "窗口半透明 (Acrylic)"}},
        {"Интенсивность прозрачности", {"Translucency Intensity", "Інтенсивність прозорості", "Transparenzstärke", "Intensidad de translucidez", "透明强度"}},
        {"Горячие клавиши", {"Hotkeys", "Гарячі клавіші", "Tastenkürzel", "Atajos de teclado", "快捷键"}},
        {"Открывать игровой оверлей по клавише", {"Toggle game overlay via hotkey", "Відкривати ігровий оверлей клавішею", "Spiel-Overlay per Hotkey öffnen", "Abrir superposición con atajo", "通过快捷键打开游戏悬浮窗"}},
        {"Запись видео", {"Record Video", "Запис відео", "Video aufnehmen", "Grabar vídeo", "录制视频"}},
        {"Скриншот экрана", {"Take Screenshot", "Скриншот екрана", "Screenshot aufnehmen", "Tomar captura", "屏幕截图"}},
        {"Буфер повтора вкл / выкл", {"Toggle Replay Buffer", "Буфер повтору увімк / вимк", "Replay-Puffer ein / aus", "Activar / desactivar búfer", "开关回放缓冲"}},
        {"Микрофон Mute", {"Mute Microphone", "Вимкнути мікрофон", "Mikrofon stummschalten", "Silenciar micrófono", "麦克风静音"}},
        {"Звук игры Mute", {"Mute Game Audio", "Вимкнути звук гри", "Spielton stummschalten", "Silenciar audio del juego", "游戏音频静音"}},
        {"Сбросить клавишу", {"Clear hotkey", "Скинути клавішу", "Tastenkürzel löschen", "Borrar atajo", "清除快捷键"}},
        {"Не задано", {"Not set", "Не задано", "Nicht belegt", "Sin asignar", "未设置"}},
        {"Нажмите клавиши...", {"Press keys...", "Натисніть клавіші...", "Tasten drücken...", "Pulsa teclas...", "请按快捷键..."}},

        // --- Оверлей Alt+Z ---
        {"Виджеты", {"Widgets", "Віджети", "Widgets", "Widgets", "小组件"}},
        {"Окно", {"Window", "Вікно", "Fenster", "Ventana", "主窗口"}},
        {"Частота кадров в игре (FPS)", {"In-Game Frame Rate (FPS)", "Частота кадрів у грі (FPS)", "Spiel-Bildrate (FPS)", "FPS en el juego", "游戏帧率 (FPS)"}},
        {"Закрепить", {"Pin", "Закріпити", "Anheften", "Fijar", "固定"}},
        {"Закреплён", {"Pinned", "Закріплено", "Angeheftet", "Fijado", "已固定"}},
        {"Позиция FPS", {"Reset FPS Pos", "Позиція FPS", "FPS-Pos. zurücksetzen", "Posición FPS", "重置 FPS 位置"}},
        {"Ожидание 3D-кадров", {"Waiting for 3D frames", "Очікування 3D-кадрів", "Warte auf 3D-Frames", "Esperando fotogramas 3D", "等待 3D 画面"}},
        {"Рабочий стол", {"Desktop", "Робочий стіл", "Desktop", "Escritorio", "桌面"}},
        {"Нет прав ETW", {"No ETW access", "Немає прав ETW", "Kein ETW-Zugriff", "Sin acceso ETW", "无 ETW 权限"}},
        {"Быстрый аудиомикшер (Live)", {"Quick Audio Mixer (Live)", "Швидкий аудіомікшер (Live)", "Schnell-Audiomixer (Live)", "Mezclador rápido (Live)", "快速混音器 (Live)"}},
        {"Фильтры звука", {"Audio Filters", "Фільтри звуку", "Audiofilter", "Filtros de audio", "音频滤镜"}},
        {"Подавление шума", {"Noise Gate", "Шумозаглушення", "Noise Gate", "Puerta de ruido", "噪声门"}},
        {"Источник захвата и Telegram", {"Capture Source & Telegram", "Джерело захоплення і Telegram", "Aufnahmequelle & Telegram", "Fuente de captura y Telegram", "捕获源与 Telegram"}},
        {"Скрывать уведомления Telegram", {"Hide Telegram notifications", "Приховувати сповіщення Telegram", "Telegram-Meldungen ausblenden", "Ocultar notificaciones de Telegram", "隐藏 Telegram 通知"}},
        {"Сортировка по папкам", {"Sort into game folders", "Сортування по папках", "Nach Spielordnern sortieren", "Ordenar en carpetas", "按游戏分类"}},
        {"Разделять аудиодорожки в MP4", {"Split MP4 audio tracks", "Розділяти аудіодоріжки в MP4", "MP4-Audiospuren trennen", "Separar pistas MP4", "分离 MP4 音轨"}},
        {"Статистика кодирования", {"Encoding Stats", "Статистика кодування", "Kodierungsstatistik", "Estadísticas de codificación", "编码统计"}},
        {"Отображаемые виджеты оверлея", {"Visible Overlay Widgets", "Віджети оверлея", "Sichtbare Overlay-Widgets", "Widgets visibles", "显示的悬浮窗组件"}},
        {"Включайте и отключайте нужные блоки — изменения применяются мгновенно и сохраняются.",
         {"Toggle panels on or off — changes apply and save immediately.",
          "Вмикайте й вимикайте потрібні блоки — зміни застосовуються миттєво.",
          "Blöcke ein- oder ausblenden — Änderungen werden sofort gespeichert.",
          "Activa o desactiva bloques — los cambios se guardan al instante.",
          "按需开启或关闭模块，更改即时生效并保存。"}},
        {"Показать все", {"Show All", "Показати всі", "Alle zeigen", "Mostrar todo", "全部显示"}},
        {"Компактный", {"Compact", "Компактний", "Kompakt", "Compacto", "紧凑模式"}},
        {"Закрепить счётчик FPS на экране", {"Pin FPS counter on screen", "Закріпити лічильник FPS на екрані", "FPS-Zähler auf Bildschirm anheften", "Fijar contador FPS en pantalla", "将 FPS 计数器固定在屏幕上"}},
        {"Остаётся поверх игры при закрытом оверлее (клики проходят сквозь)",
         {"Stays on top of games when overlay is closed (click-through)",
          "Залишається поверх гри при закритому оверлеї (кліки проходять крізь)",
          "Bleibt über dem Spiel sichtbar (Klicks gehen durch)",
          "Permanece sobre el juego al cerrar la superposición",
          "关闭悬浮窗后仍置顶显示（鼠标穿透）"}},
        {"Верхняя HUD-плашка", {"Top HUD Bar", "Верхня HUD-панель", "Obere HUD-Leiste", "Barra HUD superior", "顶部 HUD 栏"}},
        {"Кодек, разрешение, битрейт и статус буфера сверху", {"Codec, resolution, bitrate and replay status on top", "Кодек, роздільність, бітрейт і статус буфера зверху", "Codec, Auflösung, Bitrate und Pufferstatus oben", "Códec, resolución, tasa de bits y estado arriba", "顶部显示编码、分辨率、码率与缓冲状态"}},
        {"Таймер буфера, шкала и кнопка сохранения повтора", {"Buffer timer, progress bar and save replay button", "Таймер буфера, шкала та кнопка збереження повтору", "Puffer-Timer, Balken und Replay-Speichern-Button", "Temporizador, barra y botón de guardar repetición", "缓冲计时器、进度条和保存回放按钮"}},
        {"Две быстрые плитки записи и снимка экрана", {"Quick tiles for recording and screenshot", "Дві швидкі плитки запису та скриншота", "Schnellkacheln für Aufnahme und Screenshot", "Botones rápidos de grabación y captura", "快速录制与截图按钮"}},
        {"Выбор экрана/окна, папка игры и скрытие Telegram", {"Screen/window picker, game folder and Telegram mask", "Вибір екрана/вікна, папка гри і приховування Telegram", "Bildschirm-/Fensterwahl, Spielordner & Telegram", "Selector de pantalla, carpeta y filtro Telegram", "屏幕/窗口选择、游戏目录和 Telegram 遮挡"}},
        {"Громкость, Mute и живые шкалы 3 каналов", {"Volume, mute and live meters for 3 channels", "Гучність, Mute та живі шкали 3 каналів", "Lautstärke, Stumm und Pegel für 3 Kanäle", "Volumen, silencio y medidores de 3 canales", "3 通道音量、静音与实时电平"}},
        {"Защита от клиппинга (GR) и Noise Gate микрофона", {"Clip Guard (GR) and microphone Noise Gate", "Захист від кліпінгу (GR) та Noise Gate мікрофона", "Clip-Schutz (GR) und Mikrofon-Noise-Gate", "Clip Guard (GR) y Noise Gate del micrófono", "防爆音 (GR) 与麦克风噪声门"}},
        {"Кодер, пропуски кадров, задержка и память ОЗУ", {"Encoder, dropped frames, latency and RAM usage", "Кодер, пропуски кадрів, затримка та ОЗП", "Encoder, verworfene Frames, Latenz & RAM", "Codificador, fotogramas perdidos, latencia y RAM", "编码器、丢帧、延迟与内存占用"}},
        {"Быстрый доступ к свежим клипам и скриншотам", {"Quick access to recent clips and screenshots", "Швидкий доступ до свіжих кліпів і скриншотів", "Schnellzugriff auf aktuelle Clips & Screenshots", "Acceso rápido a clips y capturas recientes", "快速访问最近剪辑与截图"}},

        // --- Устройства и пресеты ---
        {"Весь экран — Основной монитор", {"Full Screen — Primary Monitor", "Весь екран — Основний монітор", "Vollbild — Hauptmonitor", "Pantalla completa — Monitor principal", "全屏 — 主显示器"}},
        {"Авто-захват активной игры / окна", {"Auto-Capture Active Game / Window", "Автозахоплення активної гри / вікна", "Aktives Spiel / Fenster automatisch", "Autocaptura de juego / ventana activa", "自动捕获活动游戏/窗口"}},
        {"Авто-захват активной игры", {"Auto-Capture Active Game", "Автозахоплення активної гри", "Aktives Spiel automatisch", "Autocaptura de juego activo", "自动捕获活动游戏"}},
        {"Отключено (Не выбрано)", {"Disabled (None)", "Вимкнено (Не обрано)", "Deaktiviert (Keine)", "Desactivado (Ninguno)", "已禁用（未选择）"}},
        {"Отключено", {"Disabled", "Вимкнено", "Deaktiviert", "Desactivado", "已禁用"}},
        {"По умолчанию (Системный звук)", {"Default (System Audio)", "За замовчуванням (Системний звук)", "Standard (Systemaudio)", "Predeterminado (Audio del sistema)", "默认（系统音频）"}},
        {"По умолчанию — Микрофон (RAW без обработки Windows)", {"Default — Microphone (RAW bypassing Windows)", "За замовчуванням — Мікрофон (RAW в обхід Windows)", "Standard — Mikrofon (RAW ohne Windows-DSP)", "Predeterminado — Micrófono (RAW sin Windows)", "默认 — 麦克风（绕过 Windows 处理 RAW）"}},
        {"Показать больше (пресеты, ASIO, WDM-KS)...", {"Show more (presets, ASIO, WDM-KS)...", "Показати більше (пресети, ASIO, WDM-KS)...", "Mehr anzeigen (Presets, ASIO, WDM-KS)...", "Mostrar más (preajustes, ASIO, WDM-KS)...", "显示更多（预设、ASIO、WDM-KS）..."}},
        {"Скрыть дополнительные", {"Hide extra options", "Приховати додаткові", "Zusatzoptionen ausblenden", "Ocultar opciones extra", "隐藏更多选项"}},
        {"Прямой драйвер (WDM-KS) и пресеты ASIO", {"Direct Driver (WDM-KS) & ASIO Presets", "Прямий драйвер (WDM-KS) та пресети ASIO", "Direkt-Treiber (WDM-KS) & ASIO-Presets", "Driver directo (WDM-KS) y preajustes ASIO", "直连驱动 (WDM-KS) 与 ASIO 预设"}},
        {"Драйверы и пресеты ASIO", {"ASIO Drivers & Presets", "Драйвери та пресети ASIO", "ASIO-Treiber & Presets", "Drivers y preajustes ASIO", "ASIO 驱动与预设"}},
        {"Пресеты связи и открытые окна", {"Chat Presets & Open Windows", "Пресети зв'язку та відкриті вікна", "Chat-Presets & offene Fenster", "Preajustes de chat y ventanas", "语音预设与打开的窗口"}},
        {"Пресеты приложений и открытые окна", {"App Presets & Open Windows", "Пресети програм та відкриті вікна", "App-Presets & offene Fenster", "Preajustes de apps y ventanas", "应用预设与打开的窗口"}},
        {"Отдельные окна и приложения", {"Individual Windows & Apps", "Окремі вікна та програми", "Einzelne Fenster & Apps", "Ventanas y aplicaciones", "单独窗口与应用"}},

        // --- Тосты и уведомления ---
        {"Автозапуск включён", {"Autostart enabled", "Автозапуск увімкнено", "Autostart aktiviert", "Inicio automático activado", "已启用开机自启"}},
        {"Автозапуск отключён", {"Autostart disabled", "Автозапуск вимкнено", "Autostart deaktiviert", "Inicio automático desactivado", "已禁用开机自启"}},
        {"Сортировка по папкам игр включена", {"Game folder sorting enabled", "Сортування по папках ігор увімкнено", "Spielordner-Sortierung aktiviert", "Orden por juego activado", "已启用按游戏文件夹分类"}},
        {"Сортировка по папкам игр выключена", {"Game folder sorting disabled", "Сортування по папках ігор вимкнено", "Spielordner-Sortierung deaktiviert", "Orden por juego desactivado", "已关闭按游戏文件夹分类"}},
        {"Уведомления Telegram скрыты на записи", {"Telegram notifications hidden in recordings", "Сповіщення Telegram приховані на записі", "Telegram-Meldungen werden ausgeblendet", "Notificaciones de Telegram ocultas", "录制时已隐藏 Telegram 通知"}},
        {"Скрытие уведомлений Telegram отключено", {"Telegram masking disabled", "Приховування сповіщень Telegram вимкнено", "Telegram-Ausblendung deaktiviert", "Ocultación de Telegram desactivada", "已关闭 Telegram 通知隐藏"}},
        {"Оверлей по горячей клавише включён", {"Overlay hotkey enabled", "Оверлей за гарячою клавішею увімкнено", "Overlay-Hotkey aktiviert", "Atajo de superposición activado", "已启用悬浮窗快捷键"}},
        {"Оверлей по горячей клавише отключён", {"Overlay hotkey disabled", "Оверлей за гарячою клавішею вимкнено", "Overlay-Hotkey deaktiviert", "Atajo de superposición desactivado", "已禁用悬浮窗快捷键"}},
        {"Раздельные аудиодорожки MP4 (1–4) включены", {"Multi-track MP4 audio (1–4) enabled", "Окремі аудіодоріжки MP4 (1–4) увімкнено", "Mehrspur-MP4-Audio (1–4) aktiviert", "Audio multipista MP4 (1–4) activado", "已启用 MP4 多音轨（1-4）"}},
        {"Все каналы записываются в 1 общую дорожку", {"All channels recorded to 1 mixed track", "Усі канали записуються в 1 спільну доріжку", "Alle Kanäle auf 1 gemeinsame Spur", "Todos los canales en 1 pista mixta", "所有通道合并录制到 1 条音轨"}},
        {"Список окон и экранов обновлён", {"Windows and screens refreshed", "Список вікон і екранів оновлено", "Fenster- und Bildschirmliste aktualisiert", "Lista de ventanas y pantallas actualizada", "已刷新窗口和屏幕列表"}},
        {"Настройки успешно применены", {"Settings applied", "Налаштування застосовано", "Einstellungen übernommen", "Ajustes aplicados", "设置已应用"}},
        {"Уведомления включены", {"Notifications enabled", "Сповіщення увімкнено", "Benachrichtigungen aktiviert", "Notificaciones activadas", "通知已开启"}},
        {"Экранный индикатор активен", {"On-screen indicator active", "Екранний індикатор активний", "Bildschirmanzeige aktiv", "Indicador en pantalla activo", "屏幕提示已启用"}},
        {"МГНОВЕННЫЙ ПОВТОР СОХРАНЁН", {"INSTANT REPLAY SAVED", "МИТТЄВИЙ ПОВТОР ЗБЕРЕЖЕНО", "SOFORTWIEDERGABE GESPEICHERT", "REPETICIÓN GUARDADA", "即时回放已保存"}},
        {"ЗАПИСЬ НАЧАТА", {"RECORDING STARTED", "ЗАПИС РОЗПОЧАТО", "AUFNAHME GESTARTET", "GRABACIÓN INICIADA", "开始录制"}},
        {"ЗАПИСЬ СОХРАНЕНА", {"RECORDING SAVED", "ЗАПИС ЗБЕРЕЖЕНО", "AUFNAHME GESPEICHERT", "GRABACIÓN GUARDADA", "录制已保存"}},
        {"СКРИНШОТ СОХРАНЁН", {"SCREENSHOT SAVED", "СКРИНШОТ ЗБЕРЕЖЕНО", "SCREENSHOT GESPEICHERT", "CAPTURA GUARDADA", "截图已保存"}},
        {"МГНОВЕННЫЙ ПОВТОР ВКЛЮЧЁН", {"INSTANT REPLAY ON", "МИТТЄВИЙ ПОВТОР УВІМКНЕНО", "SOFORTWIEDERGABE EIN", "REPETICIÓN ACTIVADA", "即时回放已开启"}},
        {"МГНОВЕННЫЙ ПОВТОР ВЫКЛЮЧЕН", {"INSTANT REPLAY OFF", "МИТТЄВИЙ ПОВТОР ВИМКНЕНО", "SOFORTWIEDERGABE AUS", "REPETICIÓN DESACTIVADA", "即时回放已关闭"}},
        {"МИКРОФОН ВЫКЛЮЧЕН", {"MICROPHONE MUTED", "МІКРОФОН ВИМКНЕНО", "MIKROFON STUMM", "MICRÓFONO SILENCIADO", "麦克风已静音"}},
        {"Микрофон включён", {"Microphone unmuted", "Мікрофон увімкнено", "Mikrofon aktiviert", "Micrófono activado", "麦克风已取消静音"}},
        {"ЗВУК СИСТЕМЫ ВЫКЛЮЧЕН", {"SYSTEM AUDIO MUTED", "ЗВУК СИСТЕМИ ВИМКНЕНО", "SYSTEMAUDIO STUMM", "AUDIO DEL SISTEMA SILENCIADO", "系统音频已静音"}},
        {"ЗВУК СИСТЕМЫ ВКЛЮЧЁН", {"SYSTEM AUDIO ON", "ЗВУК СИСТЕМИ УВІМКНЕНО", "SYSTEMAUDIO EIN", "AUDIO DEL SISTEMA ACTIVADO", "系统音频已开启"}},
        {"ЗАХВАТ: ВЕСЬ ЭКРАН", {"CAPTURE: FULL SCREEN", "ЗАХОПЛЕННЯ: ВЕСЬ ЕКРАН", "AUFNAHME: VOLLBILD", "CAPTURA: PANTALLA COMPLETA", "捕获：全屏"}},
        {"НЕ УДАЛОСЬ СОХРАНИТЬ ПОВТОР", {"FAILED TO SAVE REPLAY", "НЕ ВДАЛОСЯ ЗБЕРЕГТИ ПОВТОР", "REPLAY-SPEICHERUNG FEHLGESCHLAGEN", "ERROR AL GUARDAR REPETICIÓN", "保存回放失败"}},
        {"НЕТ КАДРА ДЛЯ СКРИНШОТА", {"NO FRAME FOR SCREENSHOT", "НЕМАЄ КАДРУ ДЛЯ СКРИНШОТА", "KEIN FRAME FÜR SCREENSHOT", "SIN FOTOGRAMA PARA CAPTURA", "暂无可用画面"}},
        {"Включите буфер мгновенного повтора", {"Enable Instant Replay buffer", "Увімкніть буфер миттєвого повтору", "Sofortwiedergabe-Puffer aktivieren", "Activa el búfer de repetición", "请先启用即时回放缓冲"}},
        {"Счётчик FPS закреплён поверх игр", {"FPS counter pinned over games", "Лічильник FPS закріплено поверх ігор", "FPS-Zähler über Spielen angeheftet", "Contador FPS fijado sobre juegos", "FPS 计数器已置顶固定"}},
        {"Счётчик FPS скрывается вместе с оверлеем", {"FPS counter hides with overlay", "Лічильник FPS приховується з оверлеєм", "FPS-Zähler schließt mit Overlay", "El contador FPS se oculta con la superposición", "FPS 计数器随悬浮窗隐藏"}},
        {"Позиция счётчика FPS сброшена в правый верхний угол", {"FPS counter position reset to top-right", "Позицію лічильника FPS скинуто в правий верхній кут", "FPS-Position auf oben rechts zurückgesetzt", "Posición del contador FPS restablecida", "FPS 位置已重置到右上角"}},
        {"Включены все виджеты оверлея", {"All overlay widgets enabled", "Увімкнено всі віджети оверлея", "Alle Overlay-Widgets aktiviert", "Todos los widgets activados", "已启用全部悬浮窗组件"}},
        {"Включён компактный набор виджетов", {"Compact widget preset enabled", "Увімкнено компактний набір віджетів", "Kompaktes Widget-Preset aktiviert", "Modo compacto activado", "已切换为紧凑组件布局"}},
        {"Эта комбинация занята другим приложением (например, NVIDIA Overlay) — выберите другую",
         {"This hotkey is in use by another app (e.g. NVIDIA Overlay) — pick another",
          "Ця комбінація зайнята іншою програмою (наприклад, NVIDIA Overlay) — оберіть іншу",
          "Dieses Kürzel wird bereits verwendet (z. B. NVIDIA Overlay) — bitte anderes wählen",
          "Este atajo está en uso por otra app (p. ej. NVIDIA Overlay) — elige otro",
          "此快捷键已被其他应用占用（如 NVIDIA Overlay），请选择其他组合"}},
        {"Не удалось отключить системную запись автозапуска — запустите от имени администратора",
         {"Could not remove system autostart entry — run as Administrator",
          "Не вдалося вимкнути системний запис автозапуску — запустіть від імені адміністратора",
          "System-Autostart konnte nicht entfernt werden — als Administrator ausführen",
          "No se pudo quitar el inicio del sistema — ejecuta como Administrador",
          "无法移除系统级自启动项 — 请以管理员身份运行"}},

        // --- Мастер быстрой настройки (Первый запуск) ---
        {"Быстрая настройка", {"Quick Setup", "Швидке налаштування", "Schnelleinrichtung", "Configuración rápida", "快速设置"}},
        {"Выберите язык", {"Choose Your Language", "Оберіть мову", "Sprache wählen", "Elige tu idioma", "选择语言"}},
        {"Язык интерфейса можно изменить в любой момент в настройках.",
         {"You can change the interface language anytime in Settings.",
          "Мову інтерфейсу можна змінити будь-коли в налаштуваннях.",
          "Die Sprache lässt sich jederzeit in den Einstellungen ändern.",
          "Puedes cambiar el idioma en cualquier momento en Ajustes.",
          "您可以随时在设置中更改界面语言。"}},
        {"Запуск и приватность", {"Startup & Privacy", "Запуск та приватність", "Start & Privatsphäre", "Inicio y privacidad", "启动与隐私"}},
        {"Настройте поведение Reliver при включении компьютера и записи экрана.",
         {"Configure how Reliver starts with Windows and handles privacy.",
          "Налаштуйте поведінку Reliver під час запуску Windows і запису.",
          "Lege fest, wie Reliver mit Windows startet und Benachrichtigungen behandelt.",
          "Configura cómo inicia Reliver con Windows y la privacidad.",
          "配置 Reliver 的开机启动与隐私保护行为。"}},
        {"Папка для записей", {"Recording Folder", "Папка для записів", "Aufnahmeordner", "Carpeta de grabaciones", "录制保存目录"}},
        {"Укажите, куда сохранять мгновенные повторы, видео и скриншоты.",
         {"Choose where to save instant replays, recordings and screenshots.",
          "Вкажіть, куди зберігати повтори, відео та скриншоти.",
          "Wähle den Speicherort für Replays, Aufnahmen und Screenshots.",
          "Elige dónde guardar repeticiones, vídeos y capturas.",
          "选择保存即时回放、视频和截图的文件夹。"}},
        {"Звук и дорожки MP4", {"Audio & MP4 Tracks", "Звук та доріжки MP4", "Audio & MP4-Spuren", "Audio y pistas MP4", "音频与 MP4 音轨"}},
        {"Выберите основной микрофон и формат аудиодорожек для монтажа.",
         {"Pick your primary microphone and audio track layout for editing.",
          "Оберіть основний мікрофон і формат аудіодоріжок для монтажу.",
          "Wähle dein Hauptmikrofon und das Audiospur-Layout für den Schnitt.",
          "Elige tu micrófono principal y el formato de pistas de audio.",
          "选择主麦克风以及用于剪辑的音轨方案。"}},
        {"Основной микрофон", {"Primary Microphone", "Основний мікрофон", "Hauptmikrofon", "Micrófono principal", "主麦克风"}},
        {"Записывать на разные дорожки MP4", {"Record separate MP4 audio tracks", "Записувати на різні доріжки MP4", "Getrennte MP4-Audiospuren aufnehmen", "Grabar en pistas MP4 separadas", "录制独立 MP4 音轨"}},
        {"1 · Система / Игра   ·   2 · Микрофон   ·   3 · Discord   ·   4 · Доп.",
         {"1 · System / Game   ·   2 · Microphone   ·   3 · Discord   ·   4 · Extra",
          "1 · Система / Гра   ·   2 · Мікрофон   ·   3 · Discord   ·   4 · Дод.",
          "1 · System / Spiel   ·   2 · Mikrofon   ·   3 · Discord   ·   4 · Extra",
          "1 · Sistema / Juego   ·   2 · Micrófono   ·   3 · Discord   ·   4 · Extra",
          "1 · 系统 / 游戏   ·   2 · 麦克风   ·   3 · Discord   ·   4 · 附加"}},
        {"Пропустить (базовые)", {"Skip (Defaults)", "Пропустити (базові)", "Überspringen (Standard)", "Omitir (básicos)", "跳过（默认设置）"}},
        {"Назад", {"Back", "Назад", "Zurück", "Atrás", "上一步"}},
        {"Далее", {"Next", "Далі", "Weiter", "Siguiente", "下一步"}},
        {"Готово", {"Finish", "Готово", "Fertig", "Finalizar", "完成"}},
    };
    return kDict;
}

inline QString tr(const char* ruKey) {
    if (!ruKey) return {};
    const Lang lang = currentLang();
    if (lang == Lang::Ru) return QString::fromUtf8(ruKey);
    const auto& dict = dictionary();
    const auto it = dict.find(std::string_view(ruKey));
    if (it != dict.end()) {
        const int idx = static_cast<int>(lang) - 1;
        if (idx >= 0 && idx < 5 && it->second[idx] && it->second[idx][0] != '\0') {
            return QString::fromUtf8(it->second[idx]);
        }
    }
    return QString::fromUtf8(ruKey);
}

inline QString translateText(const QString& input) {
    if (currentLang() == Lang::Ru || input.isEmpty()) return input;

    // Сохраняем ведущие и хвостовые пробелы (используются для отступа после иконки на кнопках)
    int lead = 0;
    while (lead < input.size() && input[lead] == QLatin1Char(' ')) ++lead;
    int trail = 0;
    while (trail < input.size() - lead && input[input.size() - 1 - trail] == QLatin1Char(' ')) ++trail;
    const QString core = input.mid(lead, input.size() - lead - trail);
    if (core.isEmpty()) return input;

    const std::string utf8 = core.toStdString();
    const auto& dict = dictionary();
    const auto it = dict.find(std::string_view(utf8));
    if (it != dict.end()) {
        const int idx = static_cast<int>(currentLang()) - 1;
        if (idx >= 0 && idx < 5 && it->second[idx]) {
            return QString(lead, QLatin1Char(' ')) + QString::fromUtf8(it->second[idx]) +
                   QString(trail, QLatin1Char(' '));
        }
    }

    // Составные кнопки с горячей клавишей: "Сохранить повтор · Ctrl+Shift+S"
    for (const QString& sep : {QStringLiteral("  ·  "), QStringLiteral(" · ")}) {
        const int sepPos = core.indexOf(sep);
        if (sepPos > 0) {
            const QString left = core.left(sepPos);
            const QString leftTr = translateText(left);
            if (leftTr != left) {
                return QString(lead, QLatin1Char(' ')) + leftTr + core.mid(sepPos) +
                       QString(trail, QLatin1Char(' '));
            }
        }
    }
    return input;
}

inline void translateWidgetTree(QWidget* root) {
    if (!root || currentLang() == Lang::Ru) return;

    auto applyTooltip = [](QWidget* w) {
        if (!w) return;
        const QString tip = w->toolTip();
        if (!tip.isEmpty()) {
            const QString trTip = translateText(tip);
            if (trTip != tip) w->setToolTip(trTip);
        }
    };

    applyTooltip(root);

    for (QLabel* lbl : root->findChildren<QLabel*>()) {
        const QString t = lbl->text();
        const QString trT = translateText(t);
        if (trT != t) lbl->setText(trT);
        applyTooltip(lbl);
    }
    for (QAbstractButton* btn : root->findChildren<QAbstractButton*>()) {
        const QString t = btn->text();
        const QString trT = translateText(t);
        if (trT != t) btn->setText(trT);
        applyTooltip(btn);
    }
    for (QComboBox* cb : root->findChildren<QComboBox*>()) {
        for (int i = 0; i < cb->count(); ++i) {
            const QString t = cb->itemText(i);
            const QString trT = translateText(t);
            if (trT != t) cb->setItemText(i, trT);
        }
        applyTooltip(cb);
    }
    for (QAction* act : root->findChildren<QAction*>()) {
        const QString t = act->text();
        const QString trT = translateText(t);
        if (trT != t) act->setText(trT);
    }
}

}  // namespace reliver::i18n
