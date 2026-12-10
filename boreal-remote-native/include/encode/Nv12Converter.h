#pragma once

#include <cstdint>
#include <vector>

namespace boreal::encode {

// Converts a BGRA frame (as delivered by DXGI staging texture) to NV12,
// the input format accepted by the H.264 encoder MFT.
// Returns false if buffers are too small.
bool bgraToNv12(const std::uint8_t* bgra, int srcStrideBytes,
                int width, int height,
                std::uint8_t* nv12, int nv12Size);

} // namespace boreal::encode
