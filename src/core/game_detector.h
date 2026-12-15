#pragma once
// Определение активной игры и автоматическая сортировка записей по подпапкам игр
// (в стиле AMD Adrenalin ReLive: <Папка>/<Название игры>/... и <Папка>/unknown/...).

#include <string>

namespace reliver {

struct DetectedGameInfo {
    std::string folderName = "unknown";        // Безопасное имя подпапки (например "Counter-Strike 2", "dota-2", "unknown")
    std::string displayName = "Рабочий стол";  // Человекочитаемое название игры или экрана для UI/оверлея
    std::string exeName;                       // Например "cs2.exe"
    bool isGame = false;                       // true, если распознана игра (а не рабочий стол / браузер / мессенджер)
};

// Очищает название от запрещённых в именах папок Windows символов; если пусто — возвращает "unknown".
std::string sanitizeGameFolderName(const std::string& raw);

// Возвращает true для системной оболочки, браузеров, мессенджеров и утилит (для них подпапка — "unknown").
bool isNonGameUtilityExe(const std::string& exeName);

// Чистое определение имени папки игры по exe, описанию PE-версии и заголовку окна.
std::string classifyGameNameFromMeta(const std::string& exeName,
                                     const std::string& productDesc,
                                     const std::string& windowTitle);

// Определяет активную игру по целевому процессу или окну на переднем плане.
// Если задан outputDir, переиспользует уже существующую подпапку с эквивалентным именем (например "dota-2" / "minecraft").
DetectedGameInfo detectActiveGame(const std::string& captureTarget = "",
                                  void* preferredHwnd = nullptr,
                                  const std::string& outputDir = "");

// Вычисляет и создаёт итоговую папку сохранения (UTF-8):
// при sortByGameFolder == true -> <baseOutputDir>/<folderName>, иначе <baseOutputDir>.
std::string resolveOutputSubdir(const std::string& baseOutputDir,
                                bool sortByGameFolder,
                                const std::string& captureTarget = "",
                                void* preferredHwnd = nullptr,
                                DetectedGameInfo* outInfo = nullptr);

}  // namespace reliver
