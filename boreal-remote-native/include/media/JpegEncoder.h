#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace boreal::media {

// Encodes one BGRA frame to JPEG using Windows Imaging Component (WIC).
// Debug/dev path only — NOT part of the production media pipeline.
class JpegEncoder {
public:
    JpegEncoder();
    ~JpegEncoder();

    JpegEncoder(const JpegEncoder&) = delete;
    JpegEncoder& operator=(const JpegEncoder&) = delete;

    // quality: 1-100. Returns JPEG bytes; empty on failure.
    std::vector<std::uint8_t> encode(const std::uint8_t* bgra, int width,
                                     int height, int stride, int quality = 70);

    const std::string& lastError() const { return lastError_; }

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
    std::string lastError_;
};

// Minimal base64 encoder for binary payloads.
std::string base64Encode(const std::uint8_t* data, std::size_t size);

} // namespace boreal::media
