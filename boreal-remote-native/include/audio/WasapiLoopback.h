#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <thread>

namespace boreal::audio {

// WASAPI loopback capture of the default render endpoint.
// Produces interleaved float32 PCM frames at the device mix format
// (typically 48 kHz stereo) via the frame callback.
class WasapiLoopback {
public:
    using FrameCallback = std::function<void(const float* pcm,
                                             std::uint32_t frames,
                                             std::uint32_t channels,
                                             std::uint32_t sampleRate)>;

    WasapiLoopback();
    ~WasapiLoopback();

    WasapiLoopback(const WasapiLoopback&) = delete;
    WasapiLoopback& operator=(const WasapiLoopback&) = delete;

    // Starts capture on a dedicated thread. Returns false on failure.
    bool start(FrameCallback cb);
    void stop();

    bool running() const { return running_.load(); }
    double framesPerSecond() const;
    const std::string& lastError() const { return lastError_; }

private:
    void run();

    FrameCallback callback_;
    std::atomic<bool> running_{false};
    std::atomic<bool> stopRequested_{false};
    std::thread thread_;
    std::string lastError_;
    std::uint64_t framesCaptured_ = 0;
    std::uint64_t lastFrameCount_ = 0;
    std::int64_t lastFpsTickMs_ = 0;
    double fps_ = 0.0;
};

} // namespace boreal::audio
