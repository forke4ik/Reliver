#pragma once
// Аудиоэнкодер AAC (48000 Гц, стерео) на базе FFmpeg.
// Каждая инстанция кодирует одну независимую аудиодорожку (trackIndex = 0..3).

#include <cstdint>
#include <string>
#include <vector>

#include "core/replay_buffer.h"

struct AVCodecContext;
struct AVCodecParameters;
struct AVFrame;
struct AVPacket;

namespace reliver {

struct AudioEncoderConfig {
    int sampleRate = 48000;
    int channels = 2;
    int bitrateKbps = 192;  // 128 | 192 | 320
    int trackIndex = 0;     // номер аудиодорожки (0 = дорожка 1 в MP4)
};

class AudioEncoder {
public:
    static constexpr int kFrameSamples = 1024;  // стандартный размер AAC-фрейма

    AudioEncoder() = default;
    ~AudioEncoder();
    AudioEncoder(const AudioEncoder&) = delete;
    AudioEncoder& operator=(const AudioEncoder&) = delete;

    bool open(const AudioEncoderConfig& cfg, std::string* error = nullptr);
    void close();

    // Принимает 1024 стерео-сэмпла (interleaved float: L0, R0, L1, R1, ..., всего 2048 float'ов).
    // samplePts — номер первого сэмпла от старта записи (timebase = 1 / sampleRate).
    bool encodeFrame(const float* interleavedStereo, int64_t samplePts, std::vector<Packet>& out);
    bool flush(std::vector<Packet>& out);

    int trackIndex() const { return trackIndex_; }
    int sampleRate() const { return sampleRate_; }
    const AVCodecParameters* parameters() const { return par_; }

private:
    bool receive(std::vector<Packet>& out);

    AVCodecContext* ctx_ = nullptr;
    AVCodecParameters* par_ = nullptr;
    AVFrame* frame_ = nullptr;
    AVPacket* pkt_ = nullptr;
    int trackIndex_ = 0;
    int sampleRate_ = 48000;
};

}  // namespace reliver
