#include "encode/Nv12Converter.h"

#include <libyuv/convert.h>
#include <libyuv/scale_argb.h>

#include <vector>

namespace boreal::encode {

// BGRA in memory is "ARGB little endian" for libyuv. Both entry points are
// single-threaded callers (the capture loop), so function-local scratch is
// safe.

bool bgraToI420(const std::uint8_t* bgra, int srcStrideBytes,
                int width, int height,
                std::uint8_t* i420, int i420Size) {
    const int ySize = width * height;
    const int uvSize = width * height / 4; // per chroma plane
    if (i420Size < ySize + uvSize * 2) return false;

    const int chromaW = width / 2;
    return libyuv::ARGBToI420(
               bgra, srcStrideBytes,
               i420, width,
               i420 + ySize, chromaW,
               i420 + ySize + uvSize, chromaW,
               width, height) == 0;
}

bool bgraToI420Scaled(const std::uint8_t* bgra, int srcStrideBytes,
                      int srcW, int srcH,
                      int dstW, int dstH,
                      std::uint8_t* yPlane, int yStride,
                      std::uint8_t* uPlane, int uStride,
                      std::uint8_t* vPlane, int vStride) {
    if (dstW <= 0 || dstH <= 0 || (dstW & 1) || (dstH & 1)) return false;

    // Scale BGRA -> ARGB at the destination size first (SIMD), then convert
    // to I420 straight into the caller's planes.
    static thread_local std::vector<std::uint8_t> argb;
    const size_t need = static_cast<size_t>(dstW) * dstH * 4;
    if (argb.size() < need) argb.resize(need);
    const int argbStride = dstW * 4;

    if (libyuv::ARGBScale(bgra, srcStrideBytes, srcW, srcH,
                          argb.data(), argbStride, dstW, dstH,
                          libyuv::kFilterBox) != 0) {
        return false;
    }
    return libyuv::ARGBToI420(
               argb.data(), argbStride,
               yPlane, yStride,
               uPlane, uStride,
               vPlane, vStride,
               dstW, dstH) == 0;
}

} // namespace boreal::encode
