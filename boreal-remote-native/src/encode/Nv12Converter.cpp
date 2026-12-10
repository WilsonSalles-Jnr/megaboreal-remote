#include "encode/Nv12Converter.h"

namespace boreal::encode {

// BT.601 limited-range luma + chroma, matching what Media Foundation expects.
bool bgraToNv12(const std::uint8_t* bgra, int srcStrideBytes,
                int width, int height,
                std::uint8_t* nv12, int nv12Size) {
    const int ySize = width * height;
    const int uvSize = width * height / 2; // NV12: Y plane + interleaved UV
    if (nv12Size < ySize + uvSize) return false;

    std::uint8_t* yPlane = nv12;
    std::uint8_t* uvPlane = nv12 + ySize;

    for (int y = 0; y < height; ++y) {
        const std::uint8_t* src = bgra + static_cast<size_t>(y) * srcStrideBytes;
        std::uint8_t* dstY = yPlane + static_cast<size_t>(y) * width;
        for (int x = 0; x < width; ++x) {
            const std::uint8_t b = src[x * 4 + 0];
            const std::uint8_t g = src[x * 4 + 1];
            const std::uint8_t r = src[x * 4 + 2];
            // integer BT.601 limited range
            int yy = ((66 * r + 129 * g + 25 * b + 128) >> 8) + 16;
            dstY[x] = static_cast<std::uint8_t>(yy < 0 ? 0 : (yy > 255 ? 255 : yy));
        }
    }

    for (int y = 0; y < height; y += 2) {
        const std::uint8_t* src0 = bgra + static_cast<size_t>(y) * srcStrideBytes;
        const std::uint8_t* src1 = bgra + static_cast<size_t>(y + 1 < height ? y + 1 : y) * srcStrideBytes;
        std::uint8_t* dstUV = uvPlane + static_cast<size_t>(y / 2) * width;
        for (int x = 0; x < width; x += 2) {
            // average 2x2 block then convert
            int b = 0, g = 0, r = 0, n = 0;
            for (int dy = 0; dy < 2 && y + dy < height; ++dy) {
                const std::uint8_t* s = (dy == 0 ? src0 : src1) + x * 4;
                for (int dx = 0; dx < 2 && x + dx < width; ++dx) {
                    b += s[dx * 4 + 0];
                    g += s[dx * 4 + 1];
                    r += s[dx * 4 + 2];
                    ++n;
                }
            }
            b /= n; g /= n; r /= n;
            int uu = ((-38 * r - 74 * g + 112 * b + 128) >> 8) + 128;
            int vv = ((112 * r - 94 * g - 18 * b + 128) >> 8) + 128;
            const int idx = (y / 2) * width + x;
            dstUV[idx] = static_cast<std::uint8_t>(uu < 0 ? 0 : (uu > 255 ? 255 : uu));
            dstUV[idx + 1] = static_cast<std::uint8_t>(vv < 0 ? 0 : (vv > 255 ? 255 : vv));
        }
    }
    return true;
}

} // namespace boreal::encode
