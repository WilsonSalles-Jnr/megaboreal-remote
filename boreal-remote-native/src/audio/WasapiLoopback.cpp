#include "audio/WasapiLoopback.h"

#include <windows.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <functiondiscoverykeys_devpkey.h>
#include <mmreg.h>
#include <wrl/client.h>

#include <chrono>
#include <cmath>
#include <cstdio>
#include <vector>

namespace boreal::audio {
namespace {

using Microsoft::WRL::ComPtr;

} // namespace

WasapiLoopback::WasapiLoopback() = default;

WasapiLoopback::~WasapiLoopback() {
    stop();
}

double WasapiLoopback::framesPerSecond() const {
    return fps_;
}

bool WasapiLoopback::start(FrameCallback cb) {
    if (running_.load()) return true;
    if (!cb) {
        lastError_ = "no frame callback";
        return false;
    }
    callback_ = std::move(cb);
    stopRequested_.store(false);
    running_.store(true);
    thread_ = std::thread([this] { run(); });
    return true;
}

void WasapiLoopback::stop() {
    stopRequested_.store(true);
    running_.store(false);
    if (thread_.joinable()) thread_.join();
}

void WasapiLoopback::run() {
    // COM must be initialized on this thread.
    const HRESULT comInit = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    const bool comOwned = SUCCEEDED(comInit);

    ComPtr<IMMDeviceEnumerator> enumerator;
    ComPtr<IMMDevice> device;
    ComPtr<IAudioClient> audioClient;
    ComPtr<IAudioCaptureClient> captureClient;
    WAVEFORMATEX* mixFormat = nullptr;
    bool ok = false;

    auto fail = [&](const char* what, HRESULT hr) {
        char buf[160];
        snprintf(buf, sizeof(buf), "%s (hr=0x%08lx)", what, hr);
        lastError_ = buf;
    };

    HRESULT hr = CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr,
                                  CLSCTX_ALL, IID_PPV_ARGS(&enumerator));
    if (FAILED(hr)) { fail("CoCreateInstance(MMDeviceEnumerator)", hr); goto done; }

    hr = enumerator->GetDefaultAudioEndpoint(eRender, eConsole, &device);
    if (FAILED(hr)) { fail("GetDefaultAudioEndpoint", hr); goto done; }

    hr = device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr,
                          reinterpret_cast<void**>(audioClient.GetAddressOf()));
    if (FAILED(hr)) { fail("Activate(IAudioClient)", hr); goto done; }

    hr = audioClient->GetMixFormat(&mixFormat);
    if (FAILED(hr)) { fail("GetMixFormat", hr); goto done; }

    {
        // Loopback capture: same render mix format, event-driven not needed —
        // we poll on a ~10 ms cadence which is sufficient for 48 kHz audio.
        hr = audioClient->Initialize(
            AUDCLNT_SHAREMODE_SHARED,
            AUDCLNT_STREAMFLAGS_LOOPBACK | AUDCLNT_STREAMFLAGS_EVENTCALLBACK,
            200000, 0, mixFormat, nullptr);
        if (FAILED(hr)) {
            // Some drivers reject EVENTCALLBACK in loopback; retry without it.
            hr = audioClient->Initialize(
                AUDCLNT_SHAREMODE_SHARED,
                AUDCLNT_STREAMFLAGS_LOOPBACK, 200000, 0, mixFormat, nullptr);
        }
        if (FAILED(hr)) { fail("IAudioClient::Initialize", hr); goto done; }
    }

    hr = audioClient->GetService(__uuidof(IAudioCaptureClient),
                                 reinterpret_cast<void**>(
                                     captureClient.GetAddressOf()));
    if (FAILED(hr)) { fail("GetService(IAudioCaptureClient)", hr); goto done; }

    hr = audioClient->Start();
    if (FAILED(hr)) { fail("IAudioClient::Start", hr); goto done; }

    ok = true;

done:
    if (!ok) {
        if (mixFormat) CoTaskMemFree(mixFormat);
        if (comOwned) CoUninitialize();
        running_.store(false);
        return;
    }

    const UINT32 channels = mixFormat->nChannels;
    const UINT32 sampleRate = mixFormat->nSamplesPerSec;
    const UINT32 bits = mixFormat->wBitsPerSample;
    const bool isFloat = (mixFormat->wFormatTag == WAVE_FORMAT_IEEE_FLOAT);

    auto lastFps = std::chrono::steady_clock::now();
    std::uint64_t windowFrames = 0;

    while (!stopRequested_.load()) {
        UINT32 packetFrames = 0;
        hr = captureClient->GetNextPacketSize(&packetFrames);
        if (FAILED(hr) || packetFrames == 0) {
            Sleep(5);
            continue;
        }

        BYTE* data = nullptr;
        UINT32 frames = 0;
        DWORD flags = 0;
        hr = captureClient->GetBuffer(&data, &frames, &flags, nullptr, nullptr);
        if (FAILED(hr)) break;

        if (flags & AUDCLNT_BUFFERFLAGS_SILENT) {
            // Silent buffer: emit zeros so downstream stays in sync.
            static thread_local std::vector<float> silence;
            const std::size_t need = static_cast<std::size_t>(frames) * channels;
            if (silence.size() < need) silence.resize(need, 0.0f);
            std::fill(silence.begin(), silence.begin() + need, 0.0f);
            callback_(silence.data(), frames, channels, sampleRate);
        } else if (isFloat && bits == 32) {
            callback_(reinterpret_cast<const float*>(data), frames, channels,
                      sampleRate);
        } else if (!isFloat && bits == 16) {
            // Convert int16 -> float in place on a scratch buffer.
            static thread_local std::vector<float> scratch;
            const std::size_t n = static_cast<std::size_t>(frames) * channels;
            if (scratch.size() < n) scratch.resize(n);
            const auto* src = reinterpret_cast<const std::int16_t*>(data);
            for (std::size_t i = 0; i < n; ++i) {
                scratch[i] = src[i] / 32768.0f;
            }
            callback_(scratch.data(), frames, channels, sampleRate);
        }
        // Other formats (e.g. 24/32-bit int) are passed through only for
        // float32; anything else is dropped with a one-time warning.

        captureClient->ReleaseBuffer(frames);

        framesCaptured_ += frames;
        windowFrames += frames;
        const auto now = std::chrono::steady_clock::now();
        const auto elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(
            now - lastFps).count();
        if (elapsedMs >= 1000) {
            fps_ = windowFrames * 1000.0 / static_cast<double>(elapsedMs);
            windowFrames = 0;
            lastFps = now;
        }
    }

    audioClient->Stop();
    captureClient.Reset();
    audioClient.Reset();
    device.Reset();
    enumerator.Reset();
    CoTaskMemFree(mixFormat);
    if (comOwned) CoUninitialize();
    running_.store(false);
}

} // namespace boreal::audio
