#pragma once
// Кольцевой буфер закодированных пакетов (мгновенный повтор).
// Логика основана на replay_buffer из OBS (plugins/obs-ffmpeg/obs-ffmpeg-mux.c):
// пакеты копятся в deque, старые удаляются по времени/размеру всегда до
// ближайшего видео-ключевого кадра, в буфере держим минимум 2 keyframe.

#include <cstddef>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <vector>

namespace reliver {

struct Packet {
    enum class Type : uint8_t { Video, Audio };

    Type type = Type::Video;
    std::shared_ptr<const std::vector<uint8_t>> data;  // разделяемые данные: копирование пакета дёшево
    int64_t pts = 0;      // в единицах timebase энкодера
    int64_t dts = 0;
    int32_t timebaseNum = 1;
    int32_t timebaseDen = 1000000;
    int64_t dtsUsec = 0;  // dts в микросекундах (общая ось времени для видео и аудио)
    bool keyframe = false;
    int trackIndex = 0;   // индекс аудиодорожки (для видео не используется)

    size_t size() const { return data ? data->size() : 0; }
};

struct ReplayBufferStats {
    size_t packets = 0;
    size_t bytes = 0;
    size_t keyframes = 0;
    int64_t durationUsec = 0;
};

class ReplayBuffer {
public:
    static constexpr size_t kMinKeyframes = 2;

    ReplayBuffer(int64_t maxTimeUsec = 15'000'000, int64_t maxBytes = 0);

    // maxBytes == 0 — ограничение по размеру отключено.
    void setLimits(int64_t maxTimeUsec, int64_t maxBytes);

    void push(Packet packet);
    void clear();

    // Копия последних `lastUsec` микросекунд (0 = весь буфер). Результат начинается
    // с видео-ключевого кадра, чтобы файл воспроизводился с первого кадра,
    // и отсортирован по dtsUsec (интерливинг аудио/видео).
    std::vector<Packet> snapshot(int64_t lastUsec = 0) const;

    ReplayBufferStats stats() const;

private:
    void purgeLocked(const Packet& incoming);
    bool popFrontLocked();  // true, если удалён видео-keyframe

    mutable std::mutex mutex_;
    std::deque<Packet> packets_;
    int64_t maxTimeUsec_;
    int64_t maxBytes_;
    size_t bytes_ = 0;
    size_t keyframes_ = 0;
};

}  // namespace reliver
