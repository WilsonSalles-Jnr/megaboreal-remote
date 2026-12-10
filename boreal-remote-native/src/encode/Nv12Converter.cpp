#include "encode/Nv12Converter.h"

namespace boreal::encode {

namespace {

inline int clamp8(int v) {
    return v < 0 ? 0 : (v > 255 ? 255 : v);
}

// BT.601 limited-range sample for one RGB triplet.
inline void rgbToYuv(int r, int g, int b, int& y, int& u, int& v) {
    y = clamp8(((66 * r + 129 * g + 25 * b + 128) >> 8) + 16);
    u = clamp8(((-38 * r - 74 * g + 112 * b + 128) >> 8) + 128);
    v = clamp8(((112 * r - 94 * g - 18 * b + 128) >> 8) + 128);
}

} // namespace

bool bgraToI420(const std::uint8_t* bgra, int srcStrideBytes,
                int width, int height,
                std::uint8_t* i420, int i420Size) {
    const int ySize = width * height;
    const int uvSize = width * height / 4; // per chroma plane
    if (i420Size < ySize + uvSize * 2) return false;

    std::uint8_t* yPlane = i420;
    std::uint8_t* uPlane = i420 + ySize;
    std::uint8_t* vPlane = i420 + ySize + uvSize;
    const int chromaW = width / 2;

    for (int y = 0; y < height; ++y) {
        const std::uint8_t* src = bgra + static_cast<size_t>(y) * srcStrideBytes;
        std::uint8_t* dstY = yPlane + static_cast<size_t>(y) * width;
        for (int x = 0; x < width; ++x) {
            const std::uint8_t b = src[x * 4 + 0];
            const std::uint8_t g = src[x * 4 + 1];
            const std::uint8_t r = src[x * 4 + 2];
            int yy, uu, vv;
            rgbToYuv(r, g, b, yy, uu, vv);
            dstY[x] = static_cast<std::uint8_t>(yy);
        }
    }

    // Chroma: average each 2x2 block, store in separate U and V planes.
    for (int cy = 0; cy < height / 2; ++cy) {
        const std::uint8_t* src0 =
            bgra + static_cast<size_t>(cy * 2) * srcStrideBytes;
        const std::uint8_t* src1 =
            bgra + static_cast<size_t>(cy * 2 + 1 < height ? cy * 2 + 1 : cy * 2)
                * srcStrideBytes;
        std::uint8_t* dstU = uPlane + static_cast<size_t>(cy) * chromaW;
        std::uint8_t* dstV = vPlane + static_cast<size_t>(cy) * chromaW;
        for (int cx = 0; cx < chromaW; ++cx) {
            int b = 0, g = 0, r = 0, n = 0;
            for (int dy = 0; dy < 2 && cy * 2 + dy < height; ++dy) {
                const std::uint8_t* s = (dy == 0 ? src0 : src1) + cx * 8;
                for (int dx = 0; dx < 2 && cx * 2 + dx < width; ++dx) {
                    b += s[dx * 4 + 0];
                    g += s[dx * 4 + 1];
                    r += s[dx * 4 + 2];
                    ++n;
                }
            }
            b /= n; g /= n; r /= n;
            int yy, uu, vv;
            rgbToYuv(r, g, b, yy, uu, vv);
            dstU[cx] = static_cast<std::uint8_t>(uu);
            dstV[cx] = static_cast<std::uint8_t>(vv);
        }
    }
    return true;
}

} // namespace boreal::encode
