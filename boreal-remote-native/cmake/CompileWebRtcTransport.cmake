# Compiles src/webrtc/WebRtcTransport.cpp with clang-cl + Chromium's libc++.
#
# webrtc.lib is built with libc++ (ABI namespace std::__Cr), so every TU that
# includes WebRTC headers must use the same STL. This TU's public interface is
# restricted to C types (see include/webrtc/WebRtcTransport.h), so it can be
# compiled independently and linked into the MSVC-built engine.
#
# Invoked via: cmake -D... -P CompileWebRtcTransport.cmake
# Required -D vars: SOURCE, OBJECT, BOREAL_ROOT, WEBRTC_INCLUDE_ROOT, CLANG_CL

cmake_minimum_required(VERSION 3.24)

foreach(var SOURCE OBJECT BOREAL_ROOT WEBRTC_INCLUDE_ROOT CLANG_CL)
    if(NOT DEFINED ${var} OR "${${var}}" STREQUAL "")
        message(FATAL_ERROR "CompileWebRtcTransport.cmake: -D${var} is required")
    endif()
endforeach()

set(ENGINE_INCLUDE "${BOREAL_ROOT}/include")
set(JSON_INCLUDE "${BOREAL_ROOT}/third_party/nlohmann")
set(OPENH264_INCLUDE "${BOREAL_ROOT}/third_party/openh264")
set(WEBRTC_INCLUDE "${WEBRTC_INCLUDE_ROOT}")

# Chromium libc++ at the revision pinned in webrtc-sdk/webrtc/VERSIONS, plus a
# generated-header dir (__config_site, __assertion_handler).
set(LIBCXX_ROOT "C:/Users/WinADM/third_party/libcxx-src/libcxx")
set(LIBCXX_SITE "C:/Users/WinADM/third_party/libcxx-site")
if(DEFINED ENV{BOREAL_LIBCXX_ROOT} AND EXISTS "$ENV{BOREAL_LIBCXX_ROOT}")
    set(LIBCXX_ROOT "$ENV{BOREAL_LIBCXX_ROOT}")
endif()
if(DEFINED ENV{BOREAL_LIBCXX_SITE} AND EXISTS "$ENV{BOREAL_LIBCXX_SITE}")
    set(LIBCXX_SITE "$ENV{BOREAL_LIBCXX_SITE}")
endif()

set(LIBCXX_INCLUDE "${LIBCXX_ROOT}/include")

# Mirror of the defines Chromium applies to every TU built against its libc++
# (buildtools __config_site + config/c++:runtime_library + config/compiler).
set(DEFINES
    BOREAL_WEBRTC=1
    BOREAL_WEBRTC_DEBUG_LOG=1
    WEBRTC_WIN=1
    WEBRTC_USE_X11=0
    WIN32_LEAN_AND_MEAN
    NOMINMAX
    NDEBUG
    _LIBCPP_DISABLE_VISIBILITY_ANNOTATIONS
    _LIBCPP_INSTRUMENTED_WITH_ASAN=0
    _LIBCPP_HARDENING_MODE=_LIBCPP_HARDENING_MODE_EXTENSIVE
)

set(INCLUDES
    -I${ENGINE_INCLUDE}
    -I${JSON_INCLUDE}
    -I${OPENH264_INCLUDE}
    -I${WEBRTC_INCLUDE}
    -I${WEBRTC_INCLUDE}/third_party/abseil-cpp
    -I${WEBRTC_INCLUDE}/third_party/libyuv/include
    -I${WEBRTC_INCLUDE}/third_party/pffft/src
    -I${LIBCXX_SITE}
    -I${LIBCXX_INCLUDE}
)

set(ARGS /nologo /c /std:c++20 /EHsc /MD /O2 /W3
    -Wno-nullability-completeness
    -Xclang -fcxx-exceptions -Xclang -fexceptions)

foreach(d ${DEFINES})
    list(APPEND ARGS "-D${d}")
endforeach()
list(APPEND ARGS ${INCLUDES})
list(APPEND ARGS "-Fo${OBJECT}")
list(APPEND ARGS "${SOURCE}")

execute_process(
    COMMAND "${CLANG_CL}" ${ARGS}
    RESULT_VARIABLE rc
    OUTPUT_VARIABLE out
    ERROR_VARIABLE err)
if(NOT rc EQUAL 0)
    message(FATAL_ERROR "clang-cl failed (rc=${rc}):\n${out}${err}")
endif()
if(NOT EXISTS "${OBJECT}")
    message(FATAL_ERROR "clang-cl produced no object file: ${OBJECT}")
endif()
message(STATUS "clang-cl: ${SOURCE} -> ${OBJECT}")
