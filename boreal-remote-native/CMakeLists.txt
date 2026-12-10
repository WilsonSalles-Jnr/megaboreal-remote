cmake_minimum_required(VERSION 3.24)
project(boreal-media-engine VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

if(NOT WIN32)
    message(FATAL_ERROR "boreal-media-engine is Windows-only")
endif()

# Pinned JSON library for the control protocol.
include(FetchContent)
FetchContent_Declare(
    nlohmann_json
    GIT_REPOSITORY https://github.com/nlohmann/json.git
    GIT_TAG v3.11.3
    GIT_SHALLOW TRUE
)
FetchContent_MakeAvailable(nlohmann_json)

# WebRTC transport (libwebrtc) + dependent media path. OFF by default because
# it requires a prebuilt libwebrtc SDK — see docs/BOREAL-REMOTE-ARCHITECTURE.md.
option(BOREAL_WEBRTC "Build the libwebrtc transport, WASAPI loopback and audio path" OFF)

set(ENGINE_SOURCES
    src/main.cpp
    src/protocol/Protocol.cpp
    src/ipc/PipeServer.cpp
    src/ipc/PipeWriter.cpp
    src/capture/DesktopDuplication.cpp
    src/encode/H264Encoder.cpp
    src/encode/Nv12Converter.cpp
    src/audio/WasapiLoopback.cpp
)

if(BOREAL_WEBRTC)
    list(APPEND ENGINE_SOURCES src/webrtc/WebRtcTransport.cpp)
endif()

add_executable(boreal-media-engine ${ENGINE_SOURCES})

target_include_directories(boreal-media-engine PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/include
)

# Windows SDK components: DXGI Desktop Duplication, D3D11, Media Foundation.
target_link_libraries(boreal-media-engine PRIVATE
    nlohmann_json::nlohmann_json
    d3d11
    dxgi
    mf
    mfplat
    mfreadwrite
    mfuuid
    ole32
    mmdevapi
)

if(BOREAL_WEBRTC)
    target_compile_definitions(boreal-media-engine PRIVATE BOREAL_WEBRTC=1)
    # Expect a libwebrtc SDK via -DWEBRTC_SDK_ROOT=<path> or CMAKE_PREFIX_PATH.
    find_path(WEBRTC_INCLUDE_DIR webrtc/api/peer_connection_interface.h
              HINTS "${WEBRTC_SDK_ROOT}/include" ENV WEBRTC_SDK_ROOT)
    find_library(WEBRTC_LIBRARY webrtc
              HINTS "${WEBRTC_SDK_ROOT}/lib" ENV WEBRTC_SDK_ROOT)
    if(NOT WEBRTC_INCLUDE_DIR OR NOT WEBRTC_LIBRARY)
        message(FATAL_ERROR
            "BOREAL_WEBRTC=ON requires a libwebrtc SDK. "
            "Set WEBRTC_SDK_ROOT or provide webrtc include/lib via CMAKE_PREFIX_PATH.")
    endif()
    target_include_directories(boreal-media-engine PRIVATE ${WEBRTC_INCLUDE_DIR})
    target_link_libraries(boreal-media-engine PRIVATE ${WEBRTC_LIBRARY})
endif()

if(MSVC)
    target_compile_options(boreal-media-engine PRIVATE /W4 /permissive-)
endif()
