#pragma once

#include <mfapi.h>
#include <mfidl.h>
#include <mfobjects.h>
#include <mftransform.h>
#include <wrl/client.h>
#include <atomic>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <vector>

namespace boreal::encode {

// H.264 encoder backed by the Media Foundation H.264 Encoder MFT.
// Input: NV12 frames. Output: encoded samples delivered to `onSample`
// (Annex-B style byte stream as produced by the MFT).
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

    // Configures the MFT for the given stream parameters.
    void configure(int width, int height, int fps, std::uint64_t bitrateBps);

    // Converts BGRA -> NV12 and submits one frame. Thread-safe.
    void submitFrame(const std::uint8_t* bgra, int srcStrideBytes,
                     int width, int height);

    // Drains remaining output samples (call before destruction/config change).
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
    void drainOutput();
    void deliverSample(IMFSample* sample);
    void fail(const std::string& error);

    Microsoft::WRL::ComPtr<IMFTransform> encoder_;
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
    bool mfStarted_ = false;
};

} // namespace boreal::encode
