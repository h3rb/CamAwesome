# SPDX-FileCopyrightText: 2026 Entergalactic LC
# SPDX-License-Identifier: GPL-3.0-or-later
qt_add_executable(camawesome WIN32 MACOSX_BUNDLE main.cpp PortableMode.cpp PortableMode.hpp PreviewBench.cpp PreviewBench.hpp)

if(WIN32)
    configure_file(camawesome.rc.in "${CMAKE_CURRENT_BINARY_DIR}/camawesome.rc" @ONLY)
    target_sources(camawesome PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/camawesome.rc")
endif()

qt_add_qml_module(camawesome
    URI CamAwesome
    VERSION 1.0
    QML_FILES qml/Main.qml qml/RecorderPage.qml qml/RegionPicker.qml qml/Countdown.qml qml/TimelineStrip.qml
    SOURCES GlobalShortcut.cpp GlobalShortcut.hpp RecordTray.cpp RecordTray.hpp PreviewItem.cpp PreviewItem.hpp ProjectController.cpp ProjectController.hpp StripTest.cpp StripTest.hpp AgentServer.cpp AgentServer.hpp ExportController.cpp ExportController.hpp RecorderController.cpp RecorderController.hpp Waveforms.cpp Waveforms.hpp Transcription.cpp Transcription.hpp)

target_link_libraries(camawesome PRIVATE CamAwesome::core CamAwesome::media CamAwesome::render CamAwesome::recorder CamAwesome::transcribe
    Qt6::Core Qt6::Gui Qt6::Network Qt6::Widgets Qt6::Qml Qt6::Quick Qt6::QuickControls2)
camawesome_set_warnings(camawesome)
# qmlcachegen's C++ for RegionPicker.qml trips C4702 (unreachable code) inside Qt's templates.
if(MSVC)
    target_compile_options(camawesome PRIVATE /wd4702)
endif()

install(TARGETS camawesome
    BUNDLE  DESTINATION .
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})

# FFmpeg is linked as shared libraries (LGPL): run with its DLLs next to the executable.
camawesome_copy_ffmpeg_dlls(camawesome)

# Built-in plugins load from plugins/ next to the executable.
add_custom_command(TARGET camawesome POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory "${CAMAWESOME_BUILTIN_PLUGINS}" "$<TARGET_FILE_DIR:camawesome>/plugins")

# Deploys Qt shared libraries and QML imports next to the app (windeployqt on Windows).
# Dynamic linking is an LGPLv3 requirement: never switch Qt to static.
qt_generate_deploy_qml_app_script(
    TARGET camawesome
    OUTPUT_SCRIPT deploy_script
    NO_UNSUPPORTED_PLATFORM_ERROR)
install(SCRIPT ${deploy_script})
