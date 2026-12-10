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

} // namespace boreal::encode
