#include "core/replay_buffer.h"

#include <cstdio>
#include <cstdlib>

using namespace reliver;

#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::fprintf(stderr, "FAILED %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            std::exit(1);                                                        \
        }                                                                        \
    } while (0)

static Packet make(Packet::Type t, int64_t dtsUsec, bool key, size_t size = 100) {
    Packet p;
    p.type = t;
    p.dtsUsec = dtsUsec;
    p.keyframe = key;
    p.data = std::make_shared<std::vector<uint8_t>>(size);
    return p;
}

// 1 fps видео, keyframe каждые 2 кадра + аудио посередине
static void fill(ReplayBuffer& rb, int seconds) {
    for (int s = 0; s < seconds; ++s) {
        rb.push(make(Packet::Type::Video, s * 1'000'000LL, s % 2 == 0));
        rb.push(make(Packet::Type::Audio, s * 1'000'000LL + 500'000, false, 10));
    }
}

int main() {
    {  // удаление по времени, начало всегда keyframe
        ReplayBuffer rb(10'000'000);
        fill(rb, 60);
        auto st = rb.stats();
        CHECK(st.durationUsec <= 10'000'000);
        CHECK(st.durationUsec >= 8'000'000);
        auto snap = rb.snapshot();
        CHECK(!snap.empty());
        CHECK(snap.front().type == Packet::Type::Video && snap.front().keyframe);
        for (size_t i = 1; i < snap.size(); ++i) CHECK(snap[i - 1].dtsUsec <= snap[i].dtsUsec);
    }
    {  // удаление по размеру
        ReplayBuffer rb(1'000'000'000, 1000);
        fill(rb, 60);
        CHECK(rb.stats().bytes <= 1000 + 300);
    }
    {  // snapshot последних N секунд
        ReplayBuffer rb(60'000'000);
        fill(rb, 40);
        auto snap = rb.snapshot(10'000'000);
        CHECK(!snap.empty() && snap.front().keyframe);
        CHECK(snap.back().dtsUsec - snap.front().dtsUsec >= 10'000'000 - 500'000);
        CHECK(snap.back().dtsUsec - snap.front().dtsUsec <= 12'000'000);
    }
    {  // защита от бесконечного роста буфера, если шли только аудиопакеты
        ReplayBuffer rb(10'000'000);
        rb.push(make(Packet::Type::Video, 0, true));
        for (int s = 1; s <= 120; ++s) {
            rb.push(make(Packet::Type::Audio, s * 1'000'000LL, false, 50));
        }
        auto st = rb.stats();
        CHECK(st.durationUsec <= 10'000'000);
    }
    {  // пустой буфер и буфер без keyframe
        ReplayBuffer rb;
        CHECK(rb.snapshot().empty());
        rb.push(make(Packet::Type::Audio, 0, false));
        CHECK(rb.snapshot().empty());
    }
    std::puts("replay_buffer tests passed");
    return 0;
}
