#include "core/mp4_writer.h"
#include "core/logger.h"

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/dict.h>
}

#include <algorithm>

namespace reliver {

bool saveReplayMp4(const std::string& path, const std::vector<Packet>& packets,
                   const AVCodecParameters* videoParams, int videoTbNum, int videoTbDen,
                   const std::vector<AudioTrackStream>& audioTracks, std::string* error) {
    auto fail = [&](const std::string& m) {
        logError("mp4", "saveReplayMp4 failed (" + path + "): " + m);
        if (error) *error = m;
        return false;
    };
    if (packets.empty()) return fail("буфер пуст");
    if (!videoParams) return fail("отсутствуют параметры видеопотока");

    AVFormatContext* fmt = nullptr;
    if (avformat_alloc_output_context2(&fmt, nullptr, "mp4", path.c_str()) < 0 || !fmt)
        return fail("не удалось создать контекст mp4");

    AVStream* videoStream = avformat_new_stream(fmt, nullptr);
    if (!videoStream || avcodec_parameters_copy(videoStream->codecpar, videoParams) < 0) {
        avformat_free_context(fmt);
        return fail("не удалось создать видеопоток");
    }
    videoStream->time_base = {videoTbNum, videoTbDen};
    videoStream->codecpar->codec_tag = 0;

    std::vector<AVStream*> audioStreams(audioTracks.size(), nullptr);
    for (size_t i = 0; i < audioTracks.size(); ++i) {
        if (!audioTracks[i].params) continue;
        AVStream* ast = avformat_new_stream(fmt, nullptr);
        if (!ast || avcodec_parameters_copy(ast->codecpar, audioTracks[i].params) < 0) {
            avformat_free_context(fmt);
            return fail("не удалось создать аудиопоток");
        }
        ast->time_base = {audioTracks[i].timebaseNum, audioTracks[i].timebaseDen};
        ast->codecpar->codec_tag = 0;
        if (!audioTracks[i].title.empty())
            av_dict_set(&ast->metadata, "title", audioTracks[i].title.c_str(), 0);
        audioStreams[i] = ast;
    }

    if (avio_open(&fmt->pb, path.c_str(), AVIO_FLAG_WRITE) < 0) {
        avformat_free_context(fmt);
        return fail("не удалось открыть файл: " + path);
    }
    if (avformat_write_header(fmt, nullptr) < 0) {
        avio_closep(&fmt->pb);
        avformat_free_context(fmt);
        return fail("ошибка записи заголовка");
    }

    // Базовые смещения PTS/DTS считаем от единого момента старта первого видеокадра (videoStartUsec),
    // чтобы между видео и аудио не возникало расхождения при обрезке по ключевому кадру.
    int64_t videoBaseDts = 0;
    int64_t videoStartUsec = 0;
    bool foundVideo = false;
    for (const auto& p : packets) {
        if (p.type == Packet::Type::Video) {
            videoBaseDts = p.dts;
            videoStartUsec = p.dtsUsec;
            foundVideo = true;
            break;
        }
    }
    std::vector<int64_t> audioBaseDts(audioTracks.size(), 0);
    for (size_t i = 0; i < audioTracks.size(); ++i) {
        if (foundVideo) {
            audioBaseDts[i] = av_rescale_q(videoStartUsec, AVRational{1, 1000000},
                                           AVRational{audioTracks[i].timebaseNum, audioTracks[i].timebaseDen});
        }
    }
    std::vector<int64_t> lastStreamDts(fmt->nb_streams, -1);

    AVPacket* pkt = av_packet_alloc();
    if (!pkt) {
        avio_closep(&fmt->pb);
        avformat_free_context(fmt);
        return fail("не удалось выделить AVPacket");
    }
    bool ok = true;
    for (const auto& p : packets) {
        AVStream* st = nullptr;
        int64_t baseDts = 0;
        if (p.type == Packet::Type::Video) {
            st = videoStream;
            baseDts = videoBaseDts;
        } else if (p.type == Packet::Type::Audio) {
            if (p.trackIndex < 0 || static_cast<size_t>(p.trackIndex) >= audioStreams.size()) continue;
            st = audioStreams[p.trackIndex];
            if (!st) continue;
            baseDts = audioBaseDts[p.trackIndex];
        }
        if (!st) continue;

        if (av_new_packet(pkt, static_cast<int>(p.size())) < 0) {
            ok = false;
            break;
        }
        std::copy(p.data->begin(), p.data->end(), pkt->data);
        pkt->pts = std::max<int64_t>(0, p.pts - baseDts);
        pkt->dts = std::max<int64_t>(0, p.dts - baseDts);
        pkt->stream_index = st->index;
        if (p.keyframe) pkt->flags |= AV_PKT_FLAG_KEY;
        av_packet_rescale_ts(pkt, AVRational{p.timebaseNum, p.timebaseDen}, st->time_base);

        // Гарантируем строго монотонный DTS внутри каждого потока для мультиплексора MP4.
        if (pkt->dts <= lastStreamDts[st->index]) {
            pkt->dts = lastStreamDts[st->index] + 1;
            if (pkt->pts < pkt->dts) pkt->pts = pkt->dts;
        }
        lastStreamDts[st->index] = pkt->dts;

        if (av_interleaved_write_frame(fmt, pkt) < 0) {
            ok = false;
            av_packet_unref(pkt);
            break;
        }
    }
    av_packet_free(&pkt);
    av_write_trailer(fmt);
    avio_closep(&fmt->pb);
    avformat_free_context(fmt);
    return ok ? true : fail("ошибка записи пакетов");
}

}  // namespace reliver
