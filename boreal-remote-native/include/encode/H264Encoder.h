#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <vector>
#include <windows.h>

class ISVCEncoder;

namespace boreal::encode {

// H.264 encoder backed by OpenH264 (Cisco, BSD-2).
// Input: BGRA frames converted to NV12. Output: Annex-B NAL units delivered
// to `onSample` via the registered callback.
class H264Encoder {
public:
    using EncodedSampleCallback =
        std::function<void(const std::uint8_t* data, std::uint32_t size,
                           std::int64_t pts100ns)>;

    H264Encoder();
    ~H264Encoder();

    H264Encoder(const H264Encoder&) = delete;
    H264Encoder& operator=(const H264Encoder&) = delete;

    // Registers the consumer for encoded samples.
    void setEncodedSampleCallback(EncodedSampleCallback cb);

    // (Re)configures the encoder for the given stream parameters.
    void configure(int width, int height, int fps, std::uint64_t bitrateBps);

    // Converts BGRA -> NV12 and submits one frame. Thread-safe.
    void submitFrame(const std::uint8_t* bgra, int srcStrideBytes,
                     int width, int height);

    // No-op for OpenH264 (frames are emitted synchronously).
    void flush();

    void setBitrate(std::uint64_t bitrateBps);
    void shutdown();

    // Telemetry
    std::uint64_t framesSubmitted() const { return framesSubmitted_; }
    std::uint64_t framesEncoded() const { return framesEncoded_; }
    std::uint64_t bytesEncoded() const { return bytesEncoded_; }
    double encodedFps() const;
    bool healthy() const { return healthy_; }
    std::string lastError() const;

private:
    void fail(const std::string& error);
    bool ensureDll();
    void destroyEncoder(); // caller must hold mutex_

    HMODULE dll_ = nullptr;
    ISVCEncoder* encoder_ = nullptr;
    std::mutex mutex_;

    int width_ = 0;
    int height_ = 0;
    int fps_ = 30;
    std::uint64_t bitrateBps_ = 6'000'000;

    std::uint64_t frameIndex_ = 0;
    std::uint64_t framesSubmitted_ = 0;
    std::uint64_t framesEncoded_ = 0;
    std::uint64_t bytesEncoded_ = 0;
    std::uint64_t fpsWindowStartMs_ = 0;

    EncodedSampleCallback onSample_;
    std::atomic<bool> healthy_{true};
    std::string lastError_;
};

} // namespace boreal::encode
