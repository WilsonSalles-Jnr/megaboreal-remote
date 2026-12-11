#include "capture/DesktopDuplication.h"

#include <chrono>
#include <cstdio>
#include <cstring>
#include <memory>
#include <stdexcept>
#include <vector>

namespace boreal::capture {
namespace {

struct ComDeleter {
    void operator()(IUnknown* p) const { if (p) p->Release(); }
};
template <typename T>
using ComPtr = std::unique_ptr<T, ComDeleter>;

} // namespace

DesktopDuplication::DesktopDuplication() = default;

DesktopDuplication::~DesktopDuplication() {
    stop();
    releaseDxgi();
}

void DesktopDuplication::initialize(int monitorIndex) {
    (void)monitorIndex; // output is auto-selected (attached-to-desktop wins)
    releaseDxgi();

    IDXGIFactory1* rawFactory = nullptr;
    HRESULT hr = CreateDXGIFactory1(__uuidof(IDXGIFactory1),
                                    reinterpret_cast<void**>(&rawFactory));
    if (FAILED(hr)) throw std::runtime_error("CreateDXGIFactory1 failed");
    ComPtr<IDXGIFactory1> factory(rawFactory);

    // Find the DXGI output actually attached to the desktop. Multi-GPU
    // systems may expose several adapters; the first one can be headless.
    ComPtr<IDXGIAdapter1> adapter;
    ComPtr<IDXGIOutput> output;
    DXGI_OUTPUT_DESC outDesc{};
    LONG bestPixels = -1;
    for (UINT ai = 0;; ++ai) {
        IDXGIAdapter1* a = nullptr;
        if (factory->EnumAdapters1(ai, &a) == DXGI_ERROR_NOT_FOUND) break;
        DXGI_ADAPTER_DESC1 adesc{};
        a->GetDesc1(&adesc);
        if (adesc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) {
            a->Release();
            continue;
        }
        for (UINT oi = 0;; ++oi) {
            IDXGIOutput* o = nullptr;
            if (a->EnumOutputs(oi, &o) == DXGI_ERROR_NOT_FOUND) break;
            DXGI_OUTPUT_DESC od{};
            o->GetDesc(&od);
            const bool attached = od.AttachedToDesktop != FALSE;
            const LONG pixels = static_cast<LONG>(
                (od.DesktopCoordinates.right - od.DesktopCoordinates.left) *
                (od.DesktopCoordinates.bottom - od.DesktopCoordinates.top));
            const bool curAttached = outDesc.AttachedToDesktop != FALSE;
            const bool curPrimary = outDesc.DesktopCoordinates.left == 0 &&
                                    outDesc.DesktopCoordinates.top == 0;
            const bool newPrimary = od.DesktopCoordinates.left == 0 &&
                                    od.DesktopCoordinates.top == 0;
            bool better;
            if (!output) {
                better = true; // first candidate; attached ones will replace it
            } else if (attached != curAttached) {
                better = attached;
            } else if (newPrimary != curPrimary) {
                better = newPrimary;
            } else {
                better = pixels > bestPixels;
            }
            if (better) {
                if (adapter.get() != a) adapter.reset(a); // adopts a's ref
                output.reset(o);                          // adopts o's ref
                outDesc = od;
                bestPixels = pixels;
            } else {
                o->Release();
            }
        }
        if (adapter.get() != a) a->Release();
    }
    if (!adapter || !output) {
        throw std::runtime_error("No suitable DXGI output found");
    }
    outputWidth_ = outDesc.DesktopCoordinates.right - outDesc.DesktopCoordinates.left;
    outputHeight_ = outDesc.DesktopCoordinates.bottom - outDesc.DesktopCoordinates.top;

    const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_0};
    hr = D3D11CreateDevice(
        adapter.get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr, 0,
        levels, ARRAYSIZE(levels), D3D11_SDK_VERSION,
        &device_, nullptr, &context_);
    if (FAILED(hr)) throw std::runtime_error("D3D11CreateDevice failed");

    IDXGIOutput1* rawOutput1 = nullptr;
    hr = output->QueryInterface(__uuidof(IDXGIOutput1),
                                reinterpret_cast<void**>(&rawOutput1));
    ComPtr<IDXGIOutput1> output1(rawOutput1);
    if (FAILED(hr)) throw std::runtime_error("QueryInterface IDXGIOutput1 failed");

    hr = output1->DuplicateOutput(device_, &duplication_);
    if (FAILED(hr)) throw std::runtime_error("DuplicateOutput failed");

    // Staging texture for CPU readback, created lazily per frame size.
    width_ = outputWidth_;
    height_ = outputHeight_;
}

void DesktopDuplication::start(FrameCallback onFrame) {
    if (running_.exchange(true)) return;
    thread_ = std::thread(&DesktopDuplication::captureLoop, this, std::move(onFrame));
}

void DesktopDuplication::stop() {
    running_ = false;
    if (thread_.joinable()) thread_.join();
}

double DesktopDuplication::fps() const {
    const auto now = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count();
    const auto start = windowStartMs_.load();
    if (start == 0) return 0.0;
    const double elapsedSec = (now - static_cast<long long>(start)) / 1000.0;
    return elapsedSec > 0 ? frameCount_.load() / elapsedSec : 0.0;
}

void DesktopDuplication::captureLoop(FrameCallback onFrame) {
    windowStartMs_ = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count();

    std::vector<std::uint8_t> pixels;
    int lastW = 0;
    int lastH = 0;
    int lastStride = 0;
    auto lastDeliver = std::chrono::steady_clock::now();
    while (running_) {
        if (!duplication_) {
            // Re-init can fail while an exclusive-fullscreen app owns the
            // output — keep retrying instead of killing the capture thread.
            try {
                initialize(0);
            } catch (const std::exception& e) {
                static long long lastErrLog = 0;
                const long long nowMs = std::chrono::duration_cast<
                    std::chrono::milliseconds>(std::chrono::steady_clock::now()
                        .time_since_epoch()).count();
                if (nowMs - lastErrLog > 5000) {
                    lastErrLog = nowMs;
                    std::fprintf(stderr, "[dxgi] init failed: %s (retrying)\n",
                                 e.what());
                }
                Sleep(1000);
                continue;
            }
        }

        IDXGIResource* rawResource = nullptr;
        DXGI_OUTDUPL_FRAME_INFO frameInfo{};
        HRESULT hr = duplication_->AcquireNextFrame(100, &frameInfo, &rawResource);
        if (hr == DXGI_ERROR_WAIT_TIMEOUT) {
            // DXGI only delivers frames when the desktop changes. On a static
            // screen the WebRTC track would starve and the client shows black,
            // so re-deliver the last captured frame at ~2 fps.
            if (lastW > 0) {
                const auto now = std::chrono::steady_clock::now();
                if (std::chrono::duration_cast<std::chrono::milliseconds>(
                        now - lastDeliver).count() >= 500) {
                    lastDeliver = now;
                    static int redeliverCount = 0;
                    if (++redeliverCount % 20 == 0) {
                        std::fprintf(stderr,
                            "[dxgi] static redeliver x%d (screen idle)\n",
                            redeliverCount);
                    }
                    onFrame(lastW, lastH, lastStride, pixels.data());
                }
            }
            continue;
        }
        if (hr == DXGI_ERROR_ACCESS_LOST) {
            std::fprintf(stderr, "[dxgi] ACCESS_LOST — re-initializing\n");
            releaseDxgi();
            continue; // top of loop re-initializes with retry
        }
        if (FAILED(hr)) {
            static HRESULT lastHr = S_OK;
            if (hr != lastHr) {
                lastHr = hr;
                std::fprintf(stderr, "[dxgi] AcquireNextFrame hr=0x%08lx\n",
                             static_cast<unsigned long>(hr));
            }
            Sleep(100);
            continue;
        }
        ComPtr<IDXGIResource> resource(rawResource);

        // DIAG: log frame arrival cadence.
        {
            static long long lastLog = 0;
            const long long nowMs = std::chrono::duration_cast<
                std::chrono::milliseconds>(std::chrono::steady_clock::now()
                    .time_since_epoch()).count();
            if (nowMs - lastLog > 1000) {
                lastLog = nowMs;
                std::fprintf(stderr,
                    "[dxgi] frame present=%lld accum=%u meta=%u\n",
                    frameInfo.LastPresentTime.QuadPart,
                    frameInfo.AccumulatedFrames,
                    frameInfo.TotalMetadataBufferSize);
            }
        }

        // Only process desktop frames (skip cursor-only updates).
        bool haveDesktop = (frameInfo.LastPresentTime.QuadPart != 0);
        if (haveDesktop && resource) {
            // Pace before the GPU->CPU readback: DXGI delivers at the
            // display refresh rate (e.g. 144 Hz) but consumers only need
            // targetFps frames — skip the staging copy for the rest.
            const int targetFps = targetFps_.load(std::memory_order_relaxed);
            if (targetFps > 0 &&
                std::chrono::steady_clock::now() - lastDeliver <
                    std::chrono::milliseconds(1000 / targetFps)) {
                duplication_->ReleaseFrame();
                continue;
            }
            ID3D11Texture2D* rawTexture = nullptr;
            hr = resource->QueryInterface(__uuidof(ID3D11Texture2D),
                                          reinterpret_cast<void**>(&rawTexture));
            ComPtr<ID3D11Texture2D> frameTexture(rawTexture);
            if (SUCCEEDED(hr) && frameTexture) {
                D3D11_TEXTURE2D_DESC desc{};
                frameTexture->GetDesc(&desc);
                static bool loggedFormat = false;
                if (!loggedFormat) {
                    loggedFormat = true;
                    std::fprintf(stderr,
                        "[dxgi] frame format=0x%x %ux%u bind=0x%x\n",
                        static_cast<unsigned>(desc.Format), desc.Width,
                        desc.Height, static_cast<unsigned>(desc.BindFlags));
                }

                if (!stagingTexture_ ||
                    stagingDescMismatch(desc)) {
                    stagingTexture_ = nullptr;
                    D3D11_TEXTURE2D_DESC sd = desc;
                    sd.Usage = D3D11_USAGE_STAGING;
                    sd.BindFlags = 0;
                    sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
                    sd.MiscFlags = 0;
                    if (SUCCEEDED(device_->CreateTexture2D(&sd, nullptr, &stagingTexture_))) {
                        width_ = static_cast<int>(desc.Width);
                        height_ = static_cast<int>(desc.Height);
                    }
                }

                if (stagingTexture_) {
                    const auto rb0 = std::chrono::steady_clock::now();
                    context_->CopyResource(stagingTexture_, frameTexture.get());
                    D3D11_MAPPED_SUBRESOURCE mapped{};
                    if (SUCCEEDED(context_->Map(stagingTexture_, 0,
                                               D3D11_MAP_READ, 0, &mapped))) {
                        const int w = width_;
                        const int h = height_;
                        const int stride = static_cast<int>(mapped.RowPitch);
                        pixels.resize(static_cast<size_t>(stride) * h);
                        std::memcpy(pixels.data(), mapped.pData,
                                    static_cast<size_t>(stride) * h);
                        context_->Unmap(stagingTexture_, 0);
                        const auto rbUs = std::chrono::duration_cast<
                            std::chrono::microseconds>(
                            std::chrono::steady_clock::now() - rb0).count();
                        static double rbSum = 0;
                        static int rbN = 0;
                        rbSum += static_cast<double>(rbUs);
                        if (++rbN % 300 == 0) {
                            std::fprintf(stderr,
                                "[dxgi] readback avg=%.2fms over %d frames\n",
                                rbSum / rbN / 1000.0, rbN);
                            rbSum = 0;
                            rbN = 0;
                        }
                        ++frameCount_;
                        lastW = w;
                        lastH = h;
                        lastStride = stride;
                        lastDeliver = std::chrono::steady_clock::now();
                        onFrame(w, h, stride, pixels.data());
                    }
                }
            }
        }

        if (frameInfo.LastMouseUpdateTime.QuadPart != 0) {
            // Cursor position changed only; nothing to do.
        }
        duplication_->ReleaseFrame();
    }
}

bool DesktopDuplication::stagingDescMismatch(const D3D11_TEXTURE2D_DESC& desc) const {
    if (!stagingTexture_) return true;
    D3D11_TEXTURE2D_DESC sd{};
    stagingTexture_->GetDesc(&sd);
    return sd.Width != desc.Width || sd.Height != desc.Height ||
           sd.Format != desc.Format;
}

void DesktopDuplication::releaseDxgi() {
    if (stagingTexture_) { stagingTexture_->Release(); stagingTexture_ = nullptr; }
    if (duplication_) { duplication_->Release(); duplication_ = nullptr; }
    if (context_) { context_->Release(); context_ = nullptr; }
    if (device_) { device_->Release(); device_ = nullptr; }
}

} // namespace boreal::capture
