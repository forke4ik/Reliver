#pragma once
// Автоматический подбор оптимального стартового конфига под конкретное железо пользователя
// при первом запуске приложения (или по кнопке автонастройки):
// - видеокарта (NVIDIA / AMD / Intel, объём VRAM, реальная проверка аппаратного кодера AV1 / HEVC / H.264);
// - разрешение и герцовка основного игрового монитора (720p / 1080p / 1440p / Ultrawide / 4K);
// - объём оперативной памяти ПК (лимит ОЗУ-буфера повтора и длина мгновенного повтора).

#include <cstdint>
#include <string>

#include "core/settings.h"

namespace reliver {

struct HardwareSpecs {
    uint32_t gpuVendorId = 0;          // 0x10DE = NVIDIA, 0x1002 = AMD, 0x8086 = Intel
    std::string gpuName;               // Например "AMD Radeon RX 7800 XT"
    uint64_t gpuVramMb = 0;            // Выделенная видеопамять (МБ)
    int monitorWidth = 1920;
    int monitorHeight = 1080;
    int monitorHz = 60;
    uint64_t systemRamMb = 16384;      // Оперативная память ПК (МБ)
    bool supportsHwAv1 = false;        // Проверено реальным открытием кодера
    bool supportsHwHevc = false;
    bool supportsHwH264 = true;
};

struct HardwareProfileSummary {
    HardwareSpecs specs;
    std::string summaryText;           // Человекочитаемое описание подобранного профиля (UTF-8)
};

// Детерминированный расчёт оптимальных настроек по характеристикам железа (удобно для модульных тестов).
void computeOptimalSettingsFromSpecs(const HardwareSpecs& specs, AppSettings& ioSettings);

// Определяет реальное железо ПК (GPU, монитор, ОЗУ, доступные аппаратные кодеры) и заполняет оптимальный конфиг.
HardwareProfileSummary applyOptimalHardwareSettings(AppSettings& ioSettings);

}  // namespace reliver
