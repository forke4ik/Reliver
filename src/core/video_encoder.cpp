#include "core/video_encoder.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <d3d11.h>
#include <dxgi.h>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavutil/hwcontext.h>
#include <libavutil/hwcontext_d3d11va.h>
#include <libavutil/imgutils.h>
#include <libavutil/mem.h>
#include <libavutil/opt.h>
#include <libswscale/swscale.h>
}

#include <algorithm>
#include <cstdlib>
#include <cstring>

namespace reliver {

namespace {

std::string errStr(int e) {
    char buf[AV_ERROR_MAX_STRING_SIZE] = {};
    av_strerror(e, buf, sizeof buf);
    return buf;
}

UINT queryDeviceVendorId(ID3D11Device* dev) {
    if (!dev) return 0;
    IDXGIDevice* dxgiDev = nullptr;
    if (FAILED(dev->QueryInterface(__uuidof(IDXGIDevice), reinterpret_cast<void**>(&dxgiDev))) || !dxgiDev) {
        return 0;
    }
    IDXGIAdapter* adapter = nullptr;
    UINT vendorId = 0;
    if (SUCCEEDED(dxgiDev->GetAdapter(&adapter)) && adapter) {
        DXGI_ADAPTER_DESC desc{};
        if (SUCCEEDED(adapter->GetDesc(&desc))) {
            vendorId = desc.VendorId;
        }
        adapter->Release();
    }
    dxgiDev->Release();
    return vendorId;
}

std::vector<std::string> candidates(const VideoEncoderConfig& c, UINT vendorId) {
    std::vector<std::string> v;
    auto addUnique = [&](const std::string& name) {
        if (std::find(v.begin(), v.end(), name) == v.end()) {
            v.push_back(name);
        }
    };

    const std::string codec = (c.codec == "hevc" || c.codec == "av1") ? c.codec : "h264";

    if (c.backend == "amf") {
        addUnique(codec + "_amf");
    } else if (c.backend == "nvenc") {
        addUnique(codec + "_nvenc");
    } else if (c.backend == "qsv") {
        addUnique(codec + "_qsv");
        addUnique(codec + "_d3d12va");
        addUnique(codec + "_mf");
    } else if (c.backend == "d3d12va") {
        addUnique(codec + "_d3d12va");
    } else if (c.backend == "mf") {
        addUnique(codec + "_mf");
    } else if (c.backend == "sw") {
        addUnique("libx264");
        addUnique("libopenh264");
        addUnique("mpeg4");
    } else {
        // В режиме "auto" ставим кодер видеокарты текущего монитора ПЕРВЫМ
        // (важно для ПК с гибридной графикой, например Ryzen iGPU + NVIDIA GeForce RTX)
        if (vendorId == 0x10DE) {  // NVIDIA
            addUnique(codec + "_nvenc");
        } else if (vendorId == 0x1002) {  // AMD
            addUnique(codec + "_amf");
        } else if (vendorId == 0x8086) {  // Intel
            addUnique(codec + "_qsv");
            addUnique(codec + "_d3d12va");
        }
    }

    // Безопасный аппаратный фоллбэк
    addUnique(codec + "_nvenc");
    addUnique(codec + "_amf");
    addUnique(codec + "_qsv");
    addUnique(codec + "_d3d12va");
    addUnique(codec + "_mf");
    if (codec != "h264") {
        if (vendorId == 0x10DE) addUnique("h264_nvenc");
        if (vendorId == 0x1002) addUnique("h264_amf");
        addUnique("h264_nvenc");
        addUnique("h264_amf");
        addUnique("h264_qsv");
        addUnique("h264_d3d12va");
        addUnique("h264_mf");
    }
    addUnique("mpeg4");
    return v;
}

void setAmfOptions(AVCodecContext* ctx, const std::string& codec) {
    // lowlatency: без B-кадров, минимальная задержка и нагрузка; кадры сразу идут в кольцевой буфер.
    av_opt_set(ctx->priv_data, "usage", "lowlatency", 0);
    av_opt_set(ctx->priv_data, "quality", (codec == "av1") ? "balanced" : "quality", 0);
    av_opt_set(ctx->priv_data, "rc", "cbr", 0);
    av_opt_set_int(ctx->priv_data, "forced_idr", 1, 0);
    av_opt_set_int(ctx->priv_data, "idr_period", ctx->gop_size, 0);
    av_opt_set_int(ctx->priv_data, "gop_size", ctx->gop_size, 0);

    if (codec == "av1") {
        // "frame" (AMF_VIDEO_ENCODER_AV1_HEADER_INSERTION_MODE_KEY_FRAME_ALIGNED):
        // гарантирует вставку Sequence Header для КАЖДОГО ключевого кадра, включая принудительные IDR после сохранения повтора!
        av_opt_set(ctx->priv_data, "header_insertion_mode", "frame", 0);
    } else if (codec == "hevc") {
        av_opt_set(ctx->priv_data, "header_insertion_mode", "idr", 0);
        av_opt_set_int(ctx->priv_data, "gops_per_idr", 1, 0);
    } else if (codec == "h264") {
        av_opt_set_int(ctx->priv_data, "header_spacing", ctx->gop_size, 0);
        av_opt_set(ctx->priv_data, "profile", "high", 0);
        const int64_t mbps = static_cast<int64_t>((ctx->width + 15) / 16) * ((ctx->height + 15) / 16) *
                             (ctx->framerate.num / (ctx->framerate.den ? ctx->framerate.den : 1));
        const char* level = mbps > 983040 ? "5.2" : mbps > 589824 ? "5.1" : nullptr;
        if (level) av_opt_set(ctx->priv_data, "level", level, 0);
    }
}

void setNvencOptions(AVCodecContext* ctx) {
    av_opt_set(ctx->priv_data, "preset", "p4", 0);
    av_opt_set(ctx->priv_data, "tune", "ll", 0);
    av_opt_set(ctx->priv_data, "rc", "cbr", 0);
    av_opt_set_int(ctx->priv_data, "forced-idr", 1, 0);
    av_opt_set_int(ctx->priv_data, "zerolatency", 1, 0);
    av_opt_set_int(ctx->priv_data, "repeat_headers", 1, 0);
    av_opt_set_int(ctx->priv_data, "strict_gop", 1, 0);
    av_opt_set_int(ctx->priv_data, "no-scenecut", 1, 0);
}

void setQsvOrMfOptions(AVCodecContext* ctx, const std::string& name) {
    if (name.find("_mf") != std::string::npos) {
        av_opt_set_int(ctx->priv_data, "hw_encoding", 1, 0);
        av_opt_set_int(ctx->priv_data, "rate_control", 0 /*CBR*/, 0);
    } else if (name.find("_qsv") != std::string::npos) {
        av_opt_set(ctx->priv_data, "preset", "veryfast", 0);
        av_opt_set_int(ctx->priv_data, "forced_idr", 1, 0);
    }
}

bool initD3D11HwContext(ID3D11Device* d3dDevice, ID3D11DeviceContext* d3dContext, int width, int height,
                        AVBufferRef** outDevRef, AVBufferRef** outFramesRef) {
    if (!d3dDevice) return false;

    AVBufferRef* devRef = av_hwdevice_ctx_alloc(AV_HWDEVICE_TYPE_D3D11VA);
    if (!devRef) return false;

    auto* devCtx = reinterpret_cast<AVHWDeviceContext*>(devRef->data);
    auto* d3d11Dev = static_cast<AVD3D11VADeviceContext*>(devCtx->hwctx);
    d3d11Dev->device = d3dDevice;
    d3d11Dev->device->AddRef();
    if (d3dContext) {
        d3d11Dev->device_context = d3dContext;
        d3d11Dev->device_context->AddRef();
    }

    if (av_hwdevice_ctx_init(devRef) < 0) {
        av_buffer_unref(&devRef);
        return false;
    }

    AVBufferRef* framesRef = av_hwframe_ctx_alloc(devRef);
    if (!framesRef) {
        av_buffer_unref(&devRef);
        return false;
    }

    auto* framesCtx = reinterpret_cast<AVHWFramesContext*>(framesRef->data);
    framesCtx->format = AV_PIX_FMT_D3D11;
    framesCtx->sw_format = AV_PIX_FMT_BGRA;
    framesCtx->width = width;
    framesCtx->height = height;
    framesCtx->initial_pool_size = 0;  // отдельные 2D-текстуры (требуется для AMF CreateSurfaceFromDX11Native)

    auto* d3d11Frames = static_cast<AVD3D11VAFramesContext*>(framesCtx->hwctx);
    d3d11Frames->BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;

    if (av_hwframe_ctx_init(framesRef) < 0) {
        av_buffer_unref(&framesRef);
        av_buffer_unref(&devRef);
        return false;
    }

    *outDevRef = devRef;
    *outFramesRef = framesRef;
    return true;
}

}  // namespace

VideoEncoder::~VideoEncoder() { close(); }

void VideoEncoder::close() {
    if (sws_) {
        sws_freeContext(sws_);
        sws_ = nullptr;
    }
    if (frame_) av_frame_free(&frame_);
    if (pkt_) av_packet_free(&pkt_);
    if (par_) avcodec_parameters_free(&par_);
    if (ctx_) avcodec_free_context(&ctx_);
    if (hwFramesCtx_) av_buffer_unref(&hwFramesCtx_);
    if (hwDeviceCtx_) av_buffer_unref(&hwDeviceCtx_);
    name_.clear();
    hwMode_ = false;
}

bool VideoEncoder::open(const VideoEncoderConfig& cfg, std::string* error) {
    close();
    lastKeyPts_ = -1;
    ptsOffset_ = -1;
    lastSubmittedLocalPts_ = 0;
    lastOutputPts_ = -1;
    framesSinceLastKey_ = 0;
    std::string log;

    const int evenW = cfg.width & ~1;
    const int evenH = cfg.height & ~1;
    if (evenW <= 0 || evenH <= 0) {
        if (error) *error = "Некорректный размер кадра";
        return false;
    }

    const UINT vendorId = queryDeviceVendorId(cfg.d3d11Device);

    for (const auto& name : candidates(cfg, vendorId)) {
        const AVCodec* codec = avcodec_find_encoder_by_name(name.c_str());
        if (!codec) {
            log += name + ": не найден; ";
            continue;
        }

        // Zero-Copy D3D11 (attempt 0) разрешаем только когда вендор кодера совпадает с видеокартой монитора
        const bool isAmf = (name.find("_amf") != std::string::npos);
        const bool isNvenc = (name.find("_nvenc") != std::string::npos);
        const bool vendorMatchesHw =
            (isAmf && (vendorId == 0 || vendorId == 0x1002)) ||
            (isNvenc && (vendorId == 0 || vendorId == 0x10DE));
        const int startAttempt =
            (cfg.allowZeroCopy && cfg.d3d11Device && vendorMatchesHw && (isAmf || isNvenc)) ? 0 : 1;
        for (int attempt = startAttempt; attempt < 3; ++attempt) {
            const bool tryHw = (attempt == 0);
            AVBufferRef* devRef = nullptr;
            AVBufferRef* framesRef = nullptr;
            if (tryHw && !initD3D11HwContext(cfg.d3d11Device, cfg.d3d11Context, evenW, evenH, &devRef, &framesRef)) {
                continue;
            }

            AVCodecContext* ctx = avcodec_alloc_context3(codec);
            ctx->width = evenW;
            ctx->height = evenH;
            ctx->time_base = {1, std::max(1, cfg.fps)};
            ctx->framerate = {std::max(1, cfg.fps), 1};
            ctx->bit_rate = static_cast<int64_t>(cfg.bitrateKbps) * 1000;
            ctx->rc_max_rate = ctx->bit_rate;
            ctx->rc_buffer_size = static_cast<int>(ctx->bit_rate);
            ctx->gop_size = std::max(1, cfg.fps * std::max(1, cfg.keyframeIntervalSec));
            ctx->max_b_frames = 0;
            ctx->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;

            if (tryHw) {
                ctx->pix_fmt = AV_PIX_FMT_D3D11;
                ctx->sw_pix_fmt = AV_PIX_FMT_BGRA;
                ctx->hw_device_ctx = av_buffer_ref(devRef);
                ctx->hw_frames_ctx = av_buffer_ref(framesRef);
            } else if (attempt == 1) {
                ctx->pix_fmt = AV_PIX_FMT_BGRA;
            } else {
                ctx->pix_fmt = (name == "mpeg4" || name == "libx264" || name == "libopenh264")
                                   ? AV_PIX_FMT_YUV420P
                                   : AV_PIX_FMT_NV12;
            }

            if (name.find("_amf") != std::string::npos) {
                const std::string cType = (name.rfind("av1", 0) == 0) ? "av1" : (name.rfind("hevc", 0) == 0) ? "hevc" : "h264";
                setAmfOptions(ctx, cType);
            } else if (name.find("_nvenc") != std::string::npos) {
                setNvencOptions(ctx);
            } else {
                setQsvOrMfOptions(ctx, name);
            }

            int r = avcodec_open2(ctx, codec, nullptr);
            if (r < 0) {
                log += name + (tryHw ? "(D3D11): " : ": ") + errStr(r) + "; ";
                avcodec_free_context(&ctx);
                if (framesRef) av_buffer_unref(&framesRef);
                if (devRef) av_buffer_unref(&devRef);
                continue;
            }

            ctx_ = ctx;
            hwDeviceCtx_ = devRef;
            hwFramesCtx_ = framesRef;
            hwMode_ = tryHw;
            name_ = name;
            tbNum_ = ctx_->time_base.num;
            tbDen_ = ctx_->time_base.den;
            par_ = avcodec_parameters_alloc();
            avcodec_parameters_from_context(par_, ctx_);

            frame_ = av_frame_alloc();
            if (!hwMode_) {
                frame_->format = ctx_->pix_fmt;
                frame_->width = ctx_->width;
                frame_->height = ctx_->height;
                av_frame_get_buffer(frame_, 0);
                if (ctx_->pix_fmt != AV_PIX_FMT_BGRA) {
                    sws_ = sws_getContext(ctx_->width, ctx_->height, AV_PIX_FMT_BGRA,
                                          ctx_->width, ctx_->height, ctx_->pix_fmt,
                                          SWS_FAST_BILINEAR, nullptr, nullptr, nullptr);
                }
            }
            pkt_ = av_packet_alloc();
            return true;
        }
    }
    if (error) *error = log;
    return false;
}

bool VideoEncoder::receive(std::vector<Packet>& out) {
    for (;;) {
        int r = avcodec_receive_packet(ctx_, pkt_);
        if (r == AVERROR(EAGAIN) || r == AVERROR_EOF) return true;
        if (r < 0) return false;

        // Обновляем extradata (SPS/PPS/VPS/av1C), если аппаратный кодер (NVENC/QSV/MF) сформировал их на первом пакете
        if (par_) {
            size_t sideSize = 0;
            const uint8_t* sideData = av_packet_get_side_data(pkt_, AV_PKT_DATA_NEW_EXTRADATA, &sideSize);
            if (sideData && sideSize > 0) {
                av_freep(&par_->extradata);
                par_->extradata = static_cast<uint8_t*>(av_mallocz(sideSize + AV_INPUT_BUFFER_PADDING_SIZE));
                if (par_->extradata) {
                    std::memcpy(par_->extradata, sideData, sideSize);
                    par_->extradata_size = static_cast<int>(sideSize);
                }
            } else if (par_->extradata_size == 0 && ctx_->extradata && ctx_->extradata_size > 0) {
                avcodec_parameters_from_context(par_, ctx_);
            }
        }

        Packet p;
        p.type = Packet::Type::Video;
        p.data = std::make_shared<std::vector<uint8_t>>(pkt_->data, pkt_->data + pkt_->size);
        const int64_t off = ptsOffset_ >= 0 ? ptsOffset_ : 0;

        // Нормализация PTS/DTS (некоторые кодеры вроде MediaFoundation/QSV могут отдавать нестандартные метки на старте)
        int64_t rawLocalPts = pkt_->pts;
        const int64_t maxSkew = static_cast<int64_t>(std::max(1, ctx_->framerate.num)) * 4;
        if (rawLocalPts == AV_NOPTS_VALUE || rawLocalPts < 0 ||
            std::llabs(rawLocalPts - lastSubmittedLocalPts_) > maxSkew) {
            rawLocalPts = lastSubmittedLocalPts_;
        }
        int64_t absPts = rawLocalPts + off;
        if (lastOutputPts_ >= 0 && absPts <= lastOutputPts_) {
            absPts = lastOutputPts_ + 1;
        }
        lastOutputPts_ = absPts;

        p.pts = absPts;
        p.dts = absPts;  // max_b_frames == 0: DTS строго совпадает с монотонным PTS
        p.timebaseNum = ctx_->time_base.num;
        p.timebaseDen = ctx_->time_base.den;
        p.dtsUsec = av_rescale_q(p.dts, ctx_->time_base, AVRational{1, 1000000});
        p.keyframe = (pkt_->flags & AV_PKT_FLAG_KEY) != 0;
        if (p.keyframe) {
            framesSinceLastKey_ = 0;
        } else {
            ++framesSinceLastKey_;
            if (ctx_->gop_size > 0 && framesSinceLastKey_ >= ctx_->gop_size * 2) {
                forceKeyframe_.store(true);
            }
        }
        out.push_back(std::move(p));
        av_packet_unref(pkt_);
    }
}

bool VideoEncoder::encodeTexture(ID3D11DeviceContext* d3dCtx, ID3D11Texture2D* srcTex, int64_t pts,
                                 std::vector<Packet>& out) {
    if (!ctx_ || !hwMode_ || !hwFramesCtx_ || !d3dCtx || !srcTex) return false;

    av_frame_unref(frame_);
    if (av_hwframe_get_buffer(hwFramesCtx_, frame_, 0) < 0) return false;

    auto* dstTex = reinterpret_cast<ID3D11Texture2D*>(frame_->data[0]);
    const UINT dstSub = static_cast<UINT>(reinterpret_cast<intptr_t>(frame_->data[1]));
    if (!dstTex) {
        av_frame_unref(frame_);
        return false;
    }

    D3D11_BOX box{0, 0, 0, static_cast<UINT>(ctx_->width), static_cast<UINT>(ctx_->height), 1};
    d3dCtx->CopySubresourceRegion(dstTex, dstSub, 0, 0, 0, srcTex, 0, &box);

    if (ptsOffset_ < 0) ptsOffset_ = pts;
    const int64_t localPts = pts - ptsOffset_;
    lastSubmittedLocalPts_ = localPts;
    frame_->pts = localPts;

    const bool needKey = forceKeyframe_.exchange(false) || lastKeyPts_ < 0 ||
                         pts - lastKeyPts_ >= ctx_->gop_size || framesSinceLastKey_ >= ctx_->gop_size;
    if (needKey) {
        lastKeyPts_ = pts;
        frame_->pict_type = AV_PICTURE_TYPE_I;
        frame_->flags |= AV_FRAME_FLAG_KEY;
    } else {
        frame_->pict_type = AV_PICTURE_TYPE_NONE;
        frame_->flags &= ~AV_FRAME_FLAG_KEY;
    }

    int r = avcodec_send_frame(ctx_, frame_);
    av_frame_unref(frame_);
    if (r < 0) return false;
    return receive(out);
}

bool VideoEncoder::encode(const uint8_t* bgra, int srcStride, int64_t pts, std::vector<Packet>& out) {
    if (!ctx_ || hwMode_ || !bgra) return false;
    if (av_frame_make_writable(frame_) < 0) return false;

    if (ctx_->pix_fmt == AV_PIX_FMT_BGRA) {
        for (int y = 0; y < ctx_->height; ++y)
            std::memcpy(frame_->data[0] + static_cast<size_t>(y) * frame_->linesize[0],
                        bgra + static_cast<size_t>(y) * srcStride, static_cast<size_t>(ctx_->width) * 4);
    } else if (sws_) {
        const uint8_t* srcSlice[1] = {bgra};
        const int srcLinesize[1] = {srcStride};
        sws_scale(sws_, srcSlice, srcLinesize, 0, ctx_->height, frame_->data, frame_->linesize);
    } else {
        return false;
    }

    if (ptsOffset_ < 0) ptsOffset_ = pts;
    const int64_t localPts = pts - ptsOffset_;
    lastSubmittedLocalPts_ = localPts;
    frame_->pts = localPts;

    const bool needKey = forceKeyframe_.exchange(false) || lastKeyPts_ < 0 ||
                         pts - lastKeyPts_ >= ctx_->gop_size || framesSinceLastKey_ >= ctx_->gop_size;
    if (needKey) {
        lastKeyPts_ = pts;
        frame_->pict_type = AV_PICTURE_TYPE_I;
        frame_->flags |= AV_FRAME_FLAG_KEY;
    } else {
        frame_->pict_type = AV_PICTURE_TYPE_NONE;
        frame_->flags &= ~AV_FRAME_FLAG_KEY;
    }

    int r = avcodec_send_frame(ctx_, frame_);
    if (r < 0) return false;
    return receive(out);
}

bool VideoEncoder::flush(std::vector<Packet>& out) {
    if (!ctx_) return false;
    avcodec_send_frame(ctx_, nullptr);
    return receive(out);
}

}  // namespace reliver
