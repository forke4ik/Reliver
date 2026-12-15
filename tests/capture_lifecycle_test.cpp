#include "core/dxgi_capture.h"
#include "core/recorder_engine.h"
#include "core/video_encoder.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <thread>
#include <vector>

using namespace reliver;

#define REQUIRE(cond)                                                                         \
    do {                                                                                      \
        if (!(cond)) {                                                                        \
            std::fprintf(stderr, "CAPTURE_LIFECYCLE_TEST FAILED at line %d: %s\n", __LINE__,  \
                         #cond);                                                              \
            return 1;                                                                         \
        }                                                                                     \
    } while (0)

int main() {
    // 1. Тест 10-минутного КД неактивного окна (с ускоренным порогом 1 сек для автотеста)
    {
        DxgiCapture cap;
        cap.setWindowInactivityTimeoutSec(1);
        cap.setTargetWindow("nonexistent_test_game_xyz.exe");
        REQUIRE(cap.targetWindow() == "nonexistent_test_game_xyz.exe");
        REQUIRE(!cap.consumeAutoSwitchedToFullscreen());

        // Первый вызов фиксирует момент начала неактивности
        REQUIRE(!cap.checkWindowInactivityTimeout());
        REQUIRE(cap.targetWindow() == "nonexistent_test_game_xyz.exe");

        std::this_thread::sleep_for(std::chrono::milliseconds(250));
        REQUIRE(!cap.checkWindowInactivityTimeout());
        REQUIRE(cap.targetWindow() == "nonexistent_test_game_xyz.exe");

        std::this_thread::sleep_for(std::chrono::milliseconds(900));
        REQUIRE(cap.checkWindowInactivityTimeout());
        REQUIRE(cap.targetWindow().empty());
        REQUIRE(cap.consumeAutoSwitchedToFullscreen());
        REQUIRE(!cap.consumeAutoSwitchedToFullscreen());
    }

    // 2. Стресс-тест многократной реинициализации DxgiCapture::init() + Zero-Copy кодирования
    //    (проверка отсутствия stale-текстур от старого D3D11Device и сбоя 0xC0000005 в amdxx64.dll)
    auto monitors = DxgiCapture::listMonitors();
    if (!monitors.empty()) {
        DxgiCapture cap;
        for (int round = 0; round < 3; ++round) {
            REQUIRE(cap.init(-1, ""));
            REQUIRE(cap.hasGpuFrame());
            std::vector<uint8_t> bgra;
            REQUIRE(cap.readbackBgra(bgra));
            REQUIRE(bgra.size() == static_cast<size_t>(cap.width()) * cap.height() * 4);

            VideoEncoder enc;
            VideoEncoderConfig vcfg;
            vcfg.width = cap.width();
            vcfg.height = cap.height();
            vcfg.fps = 60;
            vcfg.bitrateKbps = 15000;
            vcfg.keyframeIntervalSec = 2;
            vcfg.codec = "h264";
            vcfg.backend = "auto";
            vcfg.d3d11Device = cap.device();
            vcfg.d3d11Context = cap.context();
            if (enc.open(vcfg, nullptr) && enc.isHardwareTextureMode()) {
                std::vector<Packet> pkts;
                REQUIRE(enc.encodeTexture(cap.context(), cap.gpuTexture(), round * 10, pkts));
            }
            enc.close();
        }
        cap.shutdown();

        // 3. Тест сохранения ПЕРВОГО мгновенного повтора сразу после запуска / перезапуска движка
        const auto tmpDir = std::filesystem::temp_directory_path() / "reliver_first_replay_test";
        std::filesystem::remove_all(tmpDir);
        std::filesystem::create_directories(tmpDir);

        AppSettings s;
        s.outputDir = tmpDir.string();
        s.sysAudio.deviceId = "none";
        s.micAudio.deviceId = "none";
        s.chatAudio.deviceId = "none";
        s.customAudio.deviceId = "none";
        s.replaySeconds = 30;

        RecorderEngine engine;
        std::string err;
        if (engine.startReplay(s, &err)) {
            std::string savedPath;
            const bool saved = engine.saveReplay(30, savedPath, &err);
            REQUIRE(saved);
            REQUIRE(!savedPath.empty());
            REQUIRE(std::filesystem::exists(savedPath));
            REQUIRE(std::filesystem::file_size(savedPath) > 256);
            engine.stopReplay();
        }
        std::filesystem::remove_all(tmpDir);
    }

    std::printf("capture_lifecycle_test: OK\n");
    return 0;
}
