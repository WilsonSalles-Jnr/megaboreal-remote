#include "capture/DesktopDuplication.h"

#include <chrono>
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
    releaseDxgi();

    IDXGIFactory1* rawFactory = nullptr;
    HRESULT hr = CreateDXGIFactory1(__uuidof(IDXGIFactory1),
                                    reinterpret_cast<void**>(&rawFactory));
    if (FAILED(hr)) throw std::runtime_error("CreateDXGIFactory1 failed");
    ComPtr<IDXGIFactory1> factory(rawFactory);

    ComPtr<IDXGIAdapter1> adapter;
    for (UINT i = 0;; ++i) {
        IDXGIAdapter1* a = nullptr;
        if (factory->EnumAdapters1(i, &a) == DXGI_ERROR_NOT_FOUND) break;
        DXGI_ADAPTER_DESC1 desc{};
        a->GetDesc1(&desc);
        bool software = (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) != 0;
        if (!software) {
            if (static_cast<int>(i) == monitorIndex || adapter.get() == nullptr) {
                adapter.reset(a);
                if (static_cast<int>(i) == monitorIndex) break;
            } else {
                a->Release();
            }
        } else {
            a->Release();
        }
    }
    if (!adapter) throw std::runtime_error("No suitable DXGI adapter found");

    ComPtr<IDXGIOutput> output;
    for (UINT i = 0;; ++i) {
        IDXGIOutput* o = nullptr;
        if (adapter->EnumOutputs(i, &o) == DXGI_ERROR_NOT_FOUND) break;
        if (output.get() == nullptr) {
            output.reset(o);
        } else {
            o->Release();
        }
    }
    if (!output) throw std::runtime_error("No DXGI output found");

    DXGI_OUTPUT_DESC outDesc{};
    output->GetDesc(&outDesc);
    outputWidth_ = outDesc.DesktopCoordinates.right - outDesc.DesktopCoordinates.left;
    outputHeight_ = outDesc.DesktopCoordinates.bottom - outDesc.DesktopCoordinates.top;

    const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_0};
    hr = D3D11CreateDevice(
        adapter.get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr, 0,
        levels, ARRAYSIZE(levels), D3D11_SDK_VERSION,
        &device_, nullptr, &context_);
    if (FAILED(hr)) throw std::runtime_error("D3D11CreateDevice failed");

    ComPtr<IDXGIDevice> dxgiDevice;
    hr = device_->QueryInterface(__uuidof(IDXGIDevice),
                                 reinterpret_cast<void**>(dxgiDevice.get()));
    if (FAILED(hr)) throw std::runtime_error("QueryInterface IDXGIDevice failed");

    ComPtr<IDXGIOutput1> output1;
    hr = output->QueryInterface(__uuidof(IDXGIOutput1),
                                reinterpret_cast<void**>(output1.get()));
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
    while (running_) {
        if (!duplication_) break;

        ComPtr<IDXGIResource> resource;
        ComPtr<ID3D11Texture2D> frameTexture;
        DXGI_OUTDUPL_FRAME_INFO frameInfo{};
        HRESULT hr = duplication_->AcquireNextFrame(100, &frameInfo, resource.get());
        if (hr == DXGI_ERROR_WAIT_TIMEOUT) continue;
        if (hr == DXGI_ERROR_ACCESS_LOST) {
            releaseDxgi();
            try {
                initialize(0);
            } catch (...) {
                break;
            }
            continue;
        }
        if (FAILED(hr)) {
            Sleep(100);
            continue;
        }

        // Only process desktop frames (skip cursor-only updates).
        bool haveDesktop = (frameInfo.LastPresentTime.QuadPart != 0);
        if (haveDesktop) {
            hr = resource->QueryInterface(__uuidof(ID3D11Texture2D),
                                          reinterpret_cast<void**>(frameTexture.get()));
            if (SUCCEEDED(hr) && frameTexture) {
                D3D11_TEXTURE2D_DESC desc{};
                frameTexture->GetDesc(&desc);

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
                        ++frameCount_;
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
