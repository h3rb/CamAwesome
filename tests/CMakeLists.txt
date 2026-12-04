# SPDX-FileCopyrightText: 2026 Entergalactic LC
# SPDX-License-Identifier: GPL-3.0-or-later
# Catch2 via FetchContent until vcpkg arrives with FFmpeg (spike 2). Test-only; never shipped.
include(FetchContent)
FetchContent_Declare(Catch2
    GIT_REPOSITORY https://github.com/catchorg/Catch2.git
    GIT_TAG        v3.16.1
    GIT_SHALLOW    TRUE
    SYSTEM
    FIND_PACKAGE_ARGS 3)
FetchContent_MakeAvailable(Catch2)

add_executable(camawesome_tests core/BuildInfoTest.cpp core/CommandBusTest.cpp core/TimelineTest.cpp core/ZoomTest.cpp core/AutoZoomTest.cpp core/CursorTest.cpp core/CaptionsTest.cpp core/TranscribeTest.cpp core/JournalTest.cpp core/RpcTest.cpp capture/FrameStatsTest.cpp
    media/AudioSyncTest.cpp media/FrameSourceTest.cpp media/LimiterTest.cpp plugins/PluginTest.cpp recorder/SessionTest.cpp)
target_link_libraries(camawesome_tests PRIVATE CamAwesome::core CamAwesome::capture CamAwesome::media CamAwesome::plugins CamAwesome::transcribe CamAwesome::recorder
    Catch2::Catch2WithMain)
target_compile_definitions(camawesome_tests PRIVATE CAMAWESOME_BUILTIN_PLUGINS="${CAMAWESOME_BUILTIN_PLUGINS}")
camawesome_set_warnings(camawesome_tests)
# Before test discovery, which runs the executable: on a fresh Windows build nothing else has put the
# FFmpeg DLLs next to it yet.
camawesome_copy_ffmpeg_dlls(camawesome_tests)

include(Catch)
catch_discover_tests(camawesome_tests)

# Crash safety of recordings: drives the recorder's muxer directly, so it needs FFmpeg.
if(CAMAWESOME_WITH_FFMPEG)
    target_sources(camawesome_tests PRIVATE media/RepairTest.cpp)
    target_link_libraries(camawesome_tests PRIVATE CamAwesome::recorder FFmpeg::avcodec FFmpeg::avformat FFmpeg::avutil)
    if(MSVC)
        target_compile_options(camawesome_tests PRIVATE /external:anglebrackets /external:W0)
    endif()
    # The Windows hardware encoder end to end; skips at run time where there is no GPU encoder.
    if(WIN32)
        target_sources(camawesome_tests PRIVATE media/D3D11EncoderTest.cpp)
        target_compile_definitions(camawesome_tests PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)
        target_link_libraries(camawesome_tests PRIVATE d3d11 windowsapp)
    endif()
endif()
