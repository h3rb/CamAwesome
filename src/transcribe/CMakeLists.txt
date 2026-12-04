# SPDX-FileCopyrightText: 2026 Entergalactic LC
# SPDX-License-Identifier: GPL-3.0-or-later
# transcribe: on-device speech to text (whisper.cpp, MIT), for captions. Qt-free. Without
# CAMAWESOME_WITH_WHISPER it builds a stub that says so.
add_library(camawesome_transcribe STATIC src/Transcriber.cpp)
add_library(CamAwesome::transcribe ALIAS camawesome_transcribe)
target_include_directories(camawesome_transcribe PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(camawesome_transcribe PUBLIC CamAwesome::core)
camawesome_set_warnings(camawesome_transcribe)

if(CAMAWESOME_WITH_WHISPER)
    include(FetchContent)
    set(WHISPER_BUILD_TESTS OFF CACHE BOOL "" FORCE)
    set(WHISPER_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
    set(WHISPER_BUILD_SERVER OFF CACHE BOOL "" FORCE)
    set(WHISPER_SDL2 OFF CACHE BOOL "" FORCE)
    # Portable CPU code: runs on any x86-64 with AVX2 (2013 on), not only the machine that built it.
    set(GGML_NATIVE OFF CACHE BOOL "" FORCE)
    set(GGML_AVX2 ON CACHE BOOL "" FORCE)
    set(GGML_FMA ON CACHE BOOL "" FORCE)
    set(GGML_F16C ON CACHE BOOL "" FORCE)
    set(GGML_OPENMP OFF CACHE BOOL "" FORCE)
    set(_camawesome_shared ${BUILD_SHARED_LIBS})
    set(BUILD_SHARED_LIBS OFF)
    FetchContent_Declare(whisper
        URL      https://github.com/ggml-org/whisper.cpp/archive/refs/tags/v1.9.6.tar.gz
        SYSTEM
        EXCLUDE_FROM_ALL)
    FetchContent_MakeAvailable(whisper)
    set(BUILD_SHARED_LIBS ${_camawesome_shared})
    target_link_libraries(camawesome_transcribe PRIVATE whisper)
    target_compile_definitions(camawesome_transcribe PRIVATE CAMAWESOME_HAVE_WHISPER)
endif()
