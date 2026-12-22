#include "core/audio_encoder.h"

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavutil/channel_layout.h>
#include <libavutil/opt.h>
}

#include <algorithm>

namespace reliver {

AudioEncoder::~AudioEncoder() { close(); }

void AudioEncoder::close() {
    if (frame_) av_frame_free(&frame_);
    if (pkt_) av_packet_free(&pkt_);
    if (par_) avcodec_parameters_free(&par_);
    if (ctx_) avcodec_free_context(&ctx_);
}

bool AudioEncoder::open(const AudioEncoderConfig& cfg, std::string* error) {
    close();
    trackIndex_ = cfg.trackIndex;
    sampleRate_ = cfg.sampleRate;

    const AVCodec* codec = avcodec_find_encoder(AV_CODEC_ID_AAC);
    if (!codec) {
        if (error) *error = "AAC encoder not found in FFmpeg";
        return false;
    }

    ctx_ = avcodec_alloc_context3(codec);
    if (!ctx_) {
        if (error) *error = "avcodec_alloc_context3(AAC) failed";
        return false;
    }
    ctx_->sample_fmt = AV_SAMPLE_FMT_FLTP;  // встроенный AAC-энкодер FFmpeg принимает planar float
    ctx_->sample_rate = cfg.sampleRate;
    ctx_->ch_layout = AV_CHANNEL_LAYOUT_STEREO;
    ctx_->bit_rate = static_cast<int64_t>(cfg.bitrateKbps) * 1000;
    ctx_->time_base = {1, cfg.sampleRate};
    ctx_->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;

    if (avcodec_open2(ctx_, codec, nullptr) < 0) {
        if (error) *error = "avcodec_open2(AAC) failed";
        close();
        return false;
    }

    par_ = avcodec_parameters_alloc();
    frame_ = av_frame_alloc();
    pkt_ = av_packet_alloc();
    if (!par_ || !frame_ || !pkt_) {
        if (error) *error = "AAC buffer/packet allocation failed";
        close();
        return false;
    }
    avcodec_parameters_from_context(par_, ctx_);

    frame_->nb_samples = ctx_->frame_size > 0 ? ctx_->frame_size : kFrameSamples;
    frame_->format = ctx_->sample_fmt;
    frame_->ch_layout = AV_CHANNEL_LAYOUT_STEREO;
    if (av_frame_get_buffer(frame_, 0) < 0) {
        if (error) *error = "av_frame_get_buffer(AAC) failed";
        close();
        return false;
    }
    return true;
}

bool AudioEncoder::receive(std::vector<Packet>& out) {
    for (;;) {
        int r = avcodec_receive_packet(ctx_, pkt_);
        if (r == AVERROR(EAGAIN) || r == AVERROR_EOF) return true;
        if (r < 0) return false;

        Packet p;
        p.type = Packet::Type::Audio;
        p.data = std::make_shared<std::vector<uint8_t>>(pkt_->data, pkt_->data + pkt_->size);
        p.pts = pkt_->pts;
        p.dts = pkt_->dts == AV_NOPTS_VALUE ? pkt_->pts : pkt_->dts;
        p.timebaseNum = ctx_->time_base.num;
        p.timebaseDen = ctx_->time_base.den;
        p.dtsUsec = av_rescale_q(p.dts, ctx_->time_base, AVRational{1, 1000000});
        p.keyframe = true;
        p.trackIndex = trackIndex_;
        out.push_back(std::move(p));
        av_packet_unref(pkt_);
    }
}

bool AudioEncoder::encodeFrame(const float* interleavedStereo, int64_t samplePts, std::vector<Packet>& out) {
    if (!ctx_) return false;
    if (av_frame_make_writable(frame_) < 0) return false;

    const int n = frame_->nb_samples;
    auto* left = reinterpret_cast<float*>(frame_->data[0]);
    auto* right = reinterpret_cast<float*>(frame_->data[1]);
    for (int i = 0; i < n; ++i) {
        left[i] = std::clamp(interleavedStereo[i * 2], -1.0f, 1.0f);
        right[i] = std::clamp(interleavedStereo[i * 2 + 1], -1.0f, 1.0f);
    }
    frame_->pts = samplePts;

    if (avcodec_send_frame(ctx_, frame_) < 0) return false;
    return receive(out);
}

bool AudioEncoder::flush(std::vector<Packet>& out) {
    if (!ctx_) return false;
    avcodec_send_frame(ctx_, nullptr);
    return receive(out);
}

}  // namespace reliver
