#include "audio/WasapiLoopback.h"

#include <windows.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <functiondiscoverykeys_devpkey.h>
#include <mmreg.h>
#include <ksmedia.h>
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
        std::fwprintf(stderr, L"[wasapi] FAIL %hs\n", buf);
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
        // Loopback capture: same render mix format. We poll GetNextPacketSize
        // on a ~5 ms cadence, so EVENTCALLBACK (which would require
        // SetEventHandle) is not needed.
        hr = audioClient->Initialize(
            AUDCLNT_SHAREMODE_SHARED,
            AUDCLNT_STREAMFLAGS_LOOPBACK, 200000, 0, mixFormat, nullptr);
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
    // WAVE_FORMAT_EXTENSIBLE wraps a SubFormat GUID — check it instead of
    // trusting the container tag, otherwise float data gets read as int32
    // (pure noise) or vice-versa.
    GUID subFormat = {};
    UINT32 validBits = 0;
    DWORD channelMask = 0;
    if (mixFormat->wFormatTag == WAVE_FORMAT_EXTENSIBLE &&
        mixFormat->cbSize >= 22) {
        const auto* ext = reinterpret_cast<const WAVEFORMATEXTENSIBLE*>(mixFormat);
        subFormat = ext->SubFormat;
        validBits = ext->Samples.wValidBitsPerSample;
        channelMask = ext->dwChannelMask;
    }
    const bool isFloat =
        (mixFormat->wFormatTag == WAVE_FORMAT_IEEE_FLOAT) ||
        (subFormat == KSDATAFORMAT_SUBTYPE_IEEE_FLOAT);
    const bool isPcm =
        (mixFormat->wFormatTag == WAVE_FORMAT_PCM) ||
        (subFormat == KSDATAFORMAT_SUBTYPE_PCM);
    std::fwprintf(stderr,
                  L"[wasapi] loopback started %uHz ch=%u bits=%u tag=0x%04x "
                  L"float=%d pcm=%d valid=%u mask=0x%08lx sub={%08lx-%04hx-%04hx-%02x%02x-%02x%02x%02x%02x%02x%02x}\n",
                  sampleRate, channels, bits, mixFormat->wFormatTag,
                  isFloat ? 1 : 0, isPcm ? 1 : 0, validBits,
                  static_cast<unsigned long>(channelMask),
                  static_cast<unsigned long>(subFormat.Data1),
                  subFormat.Data2, subFormat.Data3,
                  subFormat.Data4[0], subFormat.Data4[1], subFormat.Data4[2],
                  subFormat.Data4[3], subFormat.Data4[4], subFormat.Data4[5],
                  subFormat.Data4[6], subFormat.Data4[7]);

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
        } else if (!isFloat && bits == 32) {
            // Some render endpoints expose 32-bit integer PCM as the mix
            // format — normalize to float like the int16 path.
            static thread_local std::vector<float> scratch32;
            const std::size_t n = static_cast<std::size_t>(frames) * channels;
            if (scratch32.size() < n) scratch32.resize(n);
            const auto* src = reinterpret_cast<const std::int32_t*>(data);
            for (std::size_t i = 0; i < n; ++i) {
                scratch32[i] = src[i] / 2147483648.0f;
            }
            callback_(scratch32.data(), frames, channels, sampleRate);
        }
        // Anything else is dropped with a one-time warning.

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
            std::fwprintf(stderr, L"[wasapi] fps=%.1f total=%llu\n", fps_,
                          static_cast<unsigned long long>(framesCaptured_));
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
