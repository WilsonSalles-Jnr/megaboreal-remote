cmake_minimum_required(VERSION 3.24)
project(boreal-media-engine VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

if(NOT WIN32)
    message(FATAL_ERROR "boreal-media-engine is Windows-only")
endif()

# JSON library for the control protocol. Prefers a local single-header copy
# (third_party/nlohmann or JSON_SINGLE_HEADER); falls back to FetchContent.
set(JSON_SINGLE_HEADER "" CACHE PATH "Path to nlohmann json.hpp single header")
if(NOT JSON_SINGLE_HEADER)
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/third_party/nlohmann/nlohmann/json.hpp")
        set(JSON_SINGLE_HEADER "${CMAKE_CURRENT_SOURCE_DIR}/third_party/nlohmann/nlohmann/json.hpp")
    elseif(DEFINED ENV{NLOHMANN_JSON_HPP} AND EXISTS "$ENV{NLOHMANN_JSON_HPP}")
        set(JSON_SINGLE_HEADER "$ENV{NLOHMANN_JSON_HPP}")
    endif()
endif()

if(JSON_SINGLE_HEADER)
    get_filename_component(JSON_INCLUDE_DIR "${JSON_SINGLE_HEADER}" DIRECTORY)
    get_filename_component(JSON_INCLUDE_DIR "${JSON_INCLUDE_DIR}" DIRECTORY)
    add_library(nlohmann_json INTERFACE)
    add_library(nlohmann_json::nlohmann_json ALIAS nlohmann_json)
    target_include_directories(nlohmann_json INTERFACE "${JSON_INCLUDE_DIR}")
else()
    include(FetchContent)
    FetchContent_Declare(
        nlohmann_json
        GIT_REPOSITORY https://github.com/nlohmann/json.git
        GIT_TAG v3.11.3
        GIT_SHALLOW TRUE
    )
    FetchContent_MakeAvailable(nlohmann_json)
endif()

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
    src/media/JpegEncoder.cpp
)

if(BOREAL_WEBRTC)
    # NOTE: src/webrtc/WebRtcTransport.cpp is NOT in ENGINE_SOURCES — it is
    # compiled separately with clang-cl + Chromium libc++ below, because
    # webrtc.lib uses the std::__Cr ABI which is incompatible with MSVC STL.
endif()

add_executable(boreal-media-engine ${ENGINE_SOURCES})

target_include_directories(boreal-media-engine PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/include
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party/openh264
)

# OpenH264 ships as a prebuilt DLL next to the engine binary.
add_custom_command(TARGET boreal-media-engine POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/third_party/openh264/openh264.dll"
        "$<TARGET_FILE_DIR:boreal-media-engine>/openh264.dll")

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
    windowscodecs
    shlwapi
)

if(BOREAL_WEBRTC)
    target_compile_definitions(boreal-media-engine PRIVATE
        BOREAL_WEBRTC=1
        WEBRTC_WIN=1
        WEBRTC_USE_X11=0
        WIN32_LEAN_AND_MEAN
        NOMINMAX
    )
    # Expect a libwebrtc SDK via -DWEBRTC_SDK_ROOT=<path> or CMAKE_PREFIX_PATH.
    find_path(WEBRTC_INCLUDE_DIR api/peer_connection_interface.h
              HINTS "${WEBRTC_SDK_ROOT}/include" ENV WEBRTC_SDK_ROOT)
    find_library(WEBRTC_LIBRARY webrtc
              HINTS "${WEBRTC_SDK_ROOT}/lib" ENV WEBRTC_SDK_ROOT)
    if(NOT WEBRTC_INCLUDE_DIR OR NOT WEBRTC_LIBRARY)
        message(FATAL_ERROR
            "BOREAL_WEBRTC=ON requires a libwebrtc SDK. "
            "Set WEBRTC_SDK_ROOT or provide webrtc include/lib via CMAKE_PREFIX_PATH.")
    endif()
    target_include_directories(boreal-media-engine PRIVATE
        ${WEBRTC_INCLUDE_DIR}
        ${WEBRTC_INCLUDE_DIR}/third_party/abseil-cpp
        ${WEBRTC_INCLUDE_DIR}/third_party/libyuv/include
        ${WEBRTC_INCLUDE_DIR}/third_party/pffft/src
    )
    target_link_libraries(boreal-media-engine PRIVATE ${WEBRTC_LIBRARY}
        ntdll secur32 crypt32 userenv strmiids wmcodecdspuuid oleaut32
        synchronization iphlpapi winmm msdmo dmoguids
    )

    # WebRtcTransport.cpp must be built with clang-cl against Chromium's
    # libc++ (std::__Cr ABI) to link with webrtc.lib. Its public header is
    # restricted to C types so no STL crosses the MSVC/libc++ boundary.
    find_program(CLANG_CL clang-cl
        PATHS "C:/Program Files/LLVM/bin" "$ENV{ProgramFiles}/LLVM/bin"
        DOC "clang-cl used to compile the WebRTC transport TU")
    if(NOT CLANG_CL)
        message(FATAL_ERROR
            "BOREAL_WEBRTC=ON requires clang-cl (LLVM) to compile "
            "WebRtcTransport.cpp against Chromium libc++.")
    endif()
    set(WEBRTC_TRANSPORT_OBJ
        "${CMAKE_CURRENT_BINARY_DIR}/WebRtcTransport.libcpp.obj")
    add_custom_command(
        OUTPUT "${WEBRTC_TRANSPORT_OBJ}"
        COMMAND ${CMAKE_COMMAND}
            -DSOURCE=${CMAKE_CURRENT_SOURCE_DIR}/src/webrtc/WebRtcTransport.cpp
            -DOBJECT=${WEBRTC_TRANSPORT_OBJ}
            -DBOREAL_ROOT=${CMAKE_CURRENT_SOURCE_DIR}
            -DWEBRTC_INCLUDE_ROOT=${WEBRTC_INCLUDE_DIR}
            -DCLANG_CL=${CLANG_CL}
            -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/CompileWebRtcTransport.cmake
        DEPENDS
            ${CMAKE_CURRENT_SOURCE_DIR}/src/webrtc/WebRtcTransport.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/include/webrtc/WebRtcTransport.h
            ${CMAKE_CURRENT_SOURCE_DIR}/include/encode/Nv12Converter.h
            ${CMAKE_CURRENT_SOURCE_DIR}/cmake/CompileWebRtcTransport.cmake
        COMMENT "Compiling WebRtcTransport.cpp (clang-cl + libc++)"
        VERBATIM)
    target_sources(boreal-media-engine PRIVATE "${WEBRTC_TRANSPORT_OBJ}")
endif()

if(MSVC)
    target_compile_options(boreal-media-engine PRIVATE /W4 /permissive-)
endif()
