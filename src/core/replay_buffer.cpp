#include "core/replay_buffer.h"

#include <algorithm>

namespace reliver {

namespace {
bool isVideoKey(const Packet& p) { return p.type == Packet::Type::Video && p.keyframe; }
}  // namespace

ReplayBuffer::ReplayBuffer(int64_t maxTimeUsec, int64_t maxBytes)
    : maxTimeUsec_(maxTimeUsec), maxBytes_(maxBytes) {}

void ReplayBuffer::setLimits(int64_t maxTimeUsec, int64_t maxBytes) {
    std::lock_guard lock(mutex_);
    maxTimeUsec_ = maxTimeUsec;
    maxBytes_ = maxBytes;
}

bool ReplayBuffer::popFrontLocked() {
    if (packets_.empty()) return false;
    const Packet& front = packets_.front();
    const bool key = isVideoKey(front);
    if (key) --keyframes_;
    bytes_ -= front.size();
    packets_.pop_front();
    return key;
}

void ReplayBuffer::purgeLocked(const Packet& incoming) {
    // Удаляем «группу»: сначала любые пакеты перед первым видео-keyframe,
    // затем сам видео-keyframe и все пакеты до следующего видео-keyframe.
    auto purgeGroup = [this] {
        while (!packets_.empty() && !isVideoKey(packets_.front())) {
            popFrontLocked();
        }
        if (!packets_.empty() && popFrontLocked()) {
            while (!packets_.empty() && !isVideoKey(packets_.front())) {
                popFrontLocked();
            }
        }
    };

    if (maxBytes_ > 0) {
        while (!packets_.empty() && keyframes_ > kMinKeyframes &&
               static_cast<int64_t>(bytes_ + incoming.size()) > maxBytes_) {
            purgeGroup();
        }
        // Жёсткий предохранитель по памяти, если видеопоток временно ожидал кадр
        while (!packets_.empty() && static_cast<int64_t>(bytes_ + incoming.size()) > maxBytes_ + (64LL * 1024 * 1024)) {
            if (keyframes_ > 1 || !isVideoKey(packets_.front()) || isVideoKey(incoming)) {
                popFrontLocked();
            } else {
                break;
            }
        }
    }
    if (maxTimeUsec_ > 0) {
        while (!packets_.empty() && keyframes_ > kMinKeyframes &&
               incoming.dtsUsec - packets_.front().dtsUsec > maxTimeUsec_) {
            purgeGroup();
        }
        // Жёсткий предохранитель по времени: никогда не даём буферу разрастаться сверх лимита + 6 сек
        while (!packets_.empty() &&
               incoming.dtsUsec - packets_.front().dtsUsec > maxTimeUsec_ + 6'000'000LL) {
            if (keyframes_ > 1) {
                purgeGroup();
            } else if (!isVideoKey(packets_.front()) || isVideoKey(incoming)) {
                popFrontLocked();
            } else {
                break;
            }
        }
    }
}

void ReplayBuffer::push(Packet packet) {
    std::lock_guard lock(mutex_);
    purgeLocked(packet);
    bytes_ += packet.size();
    if (isVideoKey(packet)) ++keyframes_;
    packets_.push_back(std::move(packet));
}

void ReplayBuffer::clear() {
    std::lock_guard lock(mutex_);
    packets_.clear();
    bytes_ = 0;
    keyframes_ = 0;
}

std::vector<Packet> ReplayBuffer::snapshot(int64_t lastUsec) const {
    std::lock_guard lock(mutex_);
    if (packets_.empty()) return {};

    size_t start = 0;
    if (lastUsec > 0) {
        const int64_t cutoff = packets_.back().dtsUsec - lastUsec;
        // последний видео-keyframe, не позже cutoff (захватываем чуть больше, а не меньше)
        for (size_t i = 0; i < packets_.size() && packets_[i].dtsUsec <= cutoff; ++i)
            if (isVideoKey(packets_[i])) start = i + 1;
        start = start ? start - 1 : 0;
    }
    // начало обязано быть видео-keyframe
    while (start < packets_.size() && !isVideoKey(packets_[start])) ++start;
    if (start >= packets_.size()) return {};

    const int64_t videoStartUsec = packets_[start].dtsUsec;
    std::vector<Packet> out;
    out.reserve(packets_.size() - start);
    for (size_t i = start; i < packets_.size(); ++i) {
        if (packets_[i].dtsUsec >= videoStartUsec) out.push_back(packets_[i]);
    }
    std::stable_sort(out.begin(), out.end(),
                     [](const Packet& a, const Packet& b) { return a.dtsUsec < b.dtsUsec; });
    return out;
}

ReplayBufferStats ReplayBuffer::stats() const {
    std::lock_guard lock(mutex_);
    ReplayBufferStats s;
    s.packets = packets_.size();
    s.bytes = bytes_;
    s.keyframes = keyframes_;
    if (!packets_.empty()) {
        if (keyframes_ > 0) {
            size_t kIdx = 0;
            while (kIdx < packets_.size() && !isVideoKey(packets_[kIdx])) ++kIdx;
            if (kIdx < packets_.size()) {
                const int64_t rawDur = std::max<int64_t>(0, packets_.back().dtsUsec - packets_[kIdx].dtsUsec);
                s.durationUsec = (maxTimeUsec_ > 0) ? std::min<int64_t>(rawDur, maxTimeUsec_) : rawDur;
            }
        } else {
            s.durationUsec = 0;
        }
    }
    return s;
}

}  // namespace reliver
