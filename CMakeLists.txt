cmake_minimum_required(VERSION 3.25)
project(Reliver VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

if(NOT WIN32)
  message(FATAL_ERROR "Reliver supports Windows only")
endif()

find_package(Qt6 REQUIRED COMPONENTS Core Gui Widgets)
find_package(FFMPEG REQUIRED)

# ---- core library (no Qt UI dependencies) ----
add_library(reliver_core STATIC
  src/core/replay_buffer.cpp
  src/core/dxgi_capture.cpp
  src/core/game_detector.cpp
  src/core/game_fps_monitor.cpp
  src/core/hardware_profile.cpp
  src/core/privacy_mask.cpp
  src/core/wasapi_capture.cpp
  src/core/asio_capture.cpp
  src/core/wdmks_capture.cpp
  src/core/video_encoder.cpp
  src/core/audio_encoder.cpp
  src/core/mp4_writer.cpp
  src/core/recorder_engine.cpp
)
target_include_directories(reliver_core PUBLIC src ${FFMPEG_INCLUDE_DIRS})
target_link_libraries(reliver_core PUBLIC ${FFMPEG_LIBRARIES} d3d11 dxgi ole32 winmm dwmapi user32 advapi32 version windowsapp)
if(MSVC)
  target_compile_options(reliver_core PUBLIC /W4 /permissive- /utf-8)
endif()

# ---- GUI application (Qt6) ----
add_executable(reliver WIN32
  src/app/main.cpp
  src/ui/widgets.h
  src/ui/overlay_notification.h
  src/ui/game_overlay.h
  src/ui/game_overlay.cpp
  src/ui/main_window.h
  src/ui/main_window.cpp
  src/ui/main_window_pages.cpp
  resources/reliver.rc
)
target_include_directories(reliver PRIVATE src)
target_link_libraries(reliver PRIVATE reliver_core Qt6::Core Qt6::Gui Qt6::Widgets)
if(MSVC)
  target_compile_options(reliver PRIVATE /W4 /permissive- /utf-8)
endif()

# ---- Standalone Windows Installer & Uninstaller (pure Win32 + COM, zero external DLL dependencies) ----
add_executable(reliver_setup_stub WIN32
  src/installer/installer_main.cpp
  resources/reliver.rc
)
if(MSVC)
  target_compile_options(reliver_setup_stub PRIVATE /W4 /permissive- /utf-8)
  target_link_options(reliver_setup_stub PRIVATE /MANIFESTUAC:level='requireAdministrator')
endif()

add_executable(unins000 WIN32
  src/installer/uninstaller_main.cpp
  resources/reliver.rc
)
if(MSVC)
  target_compile_options(unins000 PRIVATE /W4 /permissive- /utf-8)
  target_link_options(unins000 PRIVATE /MANIFESTUAC:level='requireAdministrator')
endif()

# Копируем Qt6 плагины и DLL рядом с reliver.exe после сборки
find_program(WINDEPLOYQT_EXECUTABLE windeployqt HINTS "C:/Qt/6.8.3/msvc2022_64/bin")
if(WINDEPLOYQT_EXECUTABLE)
  add_custom_command(TARGET reliver POST_BUILD
    COMMAND "${WINDEPLOYQT_EXECUTABLE}" --no-translations --no-compiler-runtime "$<TARGET_FILE:reliver>"
    COMMENT "Deploying Qt6 runtime for reliver.exe"
  )
endif()

# ---- CLI prototype ----
add_executable(reliver_cli src/app/reliver_cli.cpp)
target_link_libraries(reliver_cli PRIVATE reliver_core)
if(MSVC)
  target_compile_options(reliver_cli PRIVATE /W4 /permissive- /utf-8)
endif()

# ---- tests ----
enable_testing()
add_executable(replay_buffer_test tests/replay_buffer_test.cpp)
target_link_libraries(replay_buffer_test PRIVATE reliver_core)
if(MSVC)
  target_compile_options(replay_buffer_test PRIVATE /W4 /permissive- /utf-8)
endif()
add_test(NAME replay_buffer COMMAND replay_buffer_test)

add_executable(privacy_mask_test tests/privacy_mask_test.cpp)
target_link_libraries(privacy_mask_test PRIVATE reliver_core)
if(MSVC)
  target_compile_options(privacy_mask_test PRIVATE /W4 /permissive- /utf-8)
endif()
add_test(NAME privacy_mask COMMAND privacy_mask_test)

add_executable(capture_lifecycle_test tests/capture_lifecycle_test.cpp)
target_link_libraries(capture_lifecycle_test PRIVATE reliver_core)
if(MSVC)
  target_compile_options(capture_lifecycle_test PRIVATE /W4 /permissive- /utf-8)
endif()
add_test(NAME capture_lifecycle COMMAND capture_lifecycle_test)

add_executable(game_and_audio_test tests/game_and_audio_test.cpp)
target_link_libraries(game_and_audio_test PRIVATE reliver_core)
if(MSVC)
  target_compile_options(game_and_audio_test PRIVATE /W4 /permissive- /utf-8)
endif()
add_test(NAME game_and_audio COMMAND game_and_audio_test)
