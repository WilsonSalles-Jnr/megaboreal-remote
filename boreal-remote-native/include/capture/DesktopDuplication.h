#pragma once

#include <d3d11.h>
#include <dxgi1_2.h>
#include <atomic>
#include <cstdint>
#include <functional>
#include <string>
#include <thread>
#include <vector>
#include <windows.h>

namespace boreal::capture {

// Callback receiving one BGRA frame already copied to CPU memory.
// stride is in bytes; pixels.size() == stride * height.
using FrameCallback = std::function<void(int width, int height, int stride,
                                          const std::uint8_t* pixels)>;

class DesktopDuplication {
public:
    DesktopDuplication();
    ~DesktopDuplication();

    DesktopDuplication(const DesktopDuplication&) = delete;
    DesktopDuplication& operator=(const DesktopDuplication&) = delete;

    // Acquires the desktop output (monitor index, default 0) and prepares
    // D3D11 + DXGI duplication. Throws std::runtime_error on failure.
    void initialize(int monitorIndex = 0);

    // Starts the capture thread. `onFrame` runs on that thread.
    void start(FrameCallback onFrame);
    void stop();

    // Current capture stats for telemetry.
    int width() const { return width_; }
    int height() const { return height_; }
    double fps() const;

    // Caps delivered frames per second. DXGI acquires at the display
    // refresh rate; frames beyond this rate are released without the
    // expensive GPU->CPU readback. 0 = deliver every acquired frame.
    void setTargetFps(int fps) { targetFps_.store(fps); }

private:
    void captureLoop(FrameCallback onFrame);
    void releaseDxgi();
    bool stagingDescMismatch(const D3D11_TEXTURE2D_DESC& desc) const;

    ID3D11Device* device_ = nullptr;
    ID3D11DeviceContext* context_ = nullptr;
    IDXGIOutputDuplication* duplication_ = nullptr;
    ID3D11Texture2D* stagingTexture_ = nullptr;

    int width_ = 0;
    int height_ = 0;
    int outputWidth_ = 0;
    int outputHeight_ = 0;

    std::thread thread_;
    std::atomic<bool> running_{false};

    // FPS accounting
    std::atomic<std::uint64_t> frameCount_{0};
    std::atomic<std::uint64_t> windowStartMs_{0};
    std::atomic<int> targetFps_{0};
};

} // namespace boreal::capture
