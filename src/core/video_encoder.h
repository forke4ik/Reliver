#pragma once
// Видеоэнкодер на FFmpeg. Порядок выбора кодера: AMD AMF -> NVIDIA NVENC.
// Поддерживает Zero-Copy режим D3D11 (AV_PIX_FMT_D3D11), при котором кадры передаются
// напрямую между DXGI Desktop Duplication и AMF/NVENC в видеопамяти GPU без участия процессора.

#include <atomic>
#include <cstdint>
#include <string>
#include <vector>

#include "core/replay_buffer.h"

struct ID3D11Device;
struct ID3D11DeviceContext;
struct ID3D11Texture2D;
struct AVBufferRef;
struct AVCodecContext;
struct AVCodecParameters;
struct AVFrame;
struct AVPacket;
struct SwsContext;

namespace reliver {

struct VideoEncoderConfig {
    int width = 0;
    int height = 0;
    int fps = 60;
    int bitrateKbps = 20000;
    int keyframeIntervalSec = 2;
    std::string codec = "h264";    // h264 | hevc | av1
    std::string backend = "auto";  // auto | amf | nvenc
    bool allowZeroCopy = true;     // разрешить Zero-Copy D3D11 (при сбое автоматически откатывается в BGRA/NV12)
    ID3D11Device* d3d11Device = nullptr;
    ID3D11DeviceContext* d3d11Context = nullptr;
};

class VideoEncoder {
public:
    VideoEncoder() = default;
    ~VideoEncoder();
    VideoEncoder(const VideoEncoder&) = delete;
    VideoEncoder& operator=(const VideoEncoder&) = delete;

    bool open(const VideoEncoderConfig& cfg, std::string* error = nullptr);
    void close();

    bool isOpen() const { return ctx_ != nullptr; }
    bool isHardwareTextureMode() const { return hwMode_; }

    // Zero-Copy кодирование напрямую из GPU-текстуры ID3D11Texture2D.
    bool encodeTexture(ID3D11DeviceContext* d3dCtx, ID3D11Texture2D* srcTex, int64_t pts,
                       std::vector<Packet>& out);

    // Кодирует BGRA-кадр из ОЗУ (fallback / синтетические тесты).
    bool encode(const uint8_t* bgra, int srcStride, int64_t pts, std::vector<Packet>& out);
    bool flush(std::vector<Packet>& out);
    void forceNextKeyframe() { forceKeyframe_.store(true); }

    const std::string& name() const { return name_; }
    const AVCodecContext* context() const { return ctx_; }
    const AVCodecParameters* parameters() const { return par_; }
    int timebaseNum() const { return tbNum_; }
    int timebaseDen() const { return tbDen_; }

private:
    bool receive(std::vector<Packet>& out);

    AVCodecContext* ctx_ = nullptr;
    AVCodecParameters* par_ = nullptr;
    AVBufferRef* hwDeviceCtx_ = nullptr;
    AVBufferRef* hwFramesCtx_ = nullptr;
    AVFrame* frame_ = nullptr;
    AVPacket* pkt_ = nullptr;
    SwsContext* sws_ = nullptr;
    std::string name_;
    int tbNum_ = 1;
    int tbDen_ = 60;
    int64_t lastKeyPts_ = -1;
    int64_t ptsOffset_ = -1;
    int64_t lastSubmittedLocalPts_ = 0;
    int64_t lastOutputPts_ = -1;
    int framesSinceLastKey_ = 0;
    std::atomic<bool> forceKeyframe_{false};
    bool hwMode_ = false;
};

}  // namespace reliver
