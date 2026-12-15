#pragma once
// Запись пакетов из буфера повтора в mp4 (без перекодирования): видео + до 4 аудиодорожек.

#include <string>
#include <vector>

#include "core/replay_buffer.h"

struct AVCodecParameters;

namespace reliver {

struct AudioTrackStream {
    const AVCodecParameters* params = nullptr;
    int timebaseNum = 1;
    int timebaseDen = 48000;
    std::string title;  // например, "Track 1 - Mix", "Track 2 - Game", "Track 3 - Mic"
};

// Пишет видео- и аудио-пакеты в MP4. Время сдвигается так, чтобы клип начинался с 0.
bool saveReplayMp4(const std::string& path, const std::vector<Packet>& packets,
                   const AVCodecParameters* videoParams, int videoTbNum, int videoTbDen,
                   const std::vector<AudioTrackStream>& audioTracks = {},
                   std::string* error = nullptr);

}  // namespace reliver
