#pragma once

#include <cstdint>
#include <vector>

namespace boreal::encode {

// Converts a BGRA frame (as delivered by DXGI staging texture) to I420
// (planar Y + U + V, 4:2:0), the input format accepted by OpenH264.
// Returns false if buffers are too small.
bool bgraToI420(const std::uint8_t* bgra, int srcStrideBytes,
                int width, int height,
                std::uint8_t* i420, int i420Size);

// Converts BGRA to I420 while scaling in a single pass (bilinear filter).
// Writes directly into caller-provided planes with their own strides, so no
// intermediate full-resolution buffer is needed. dstW/dstH must be even.
bool bgraToI420Scaled(const std::uint8_t* bgra, int srcStrideBytes,
                      int srcW, int srcH,
                      int dstW, int dstH,
                      std::uint8_t* yPlane, int yStride,
                      std::uint8_t* uPlane, int uStride,
                      std::uint8_t* vPlane, int vStride);

} // namespace boreal::encode
