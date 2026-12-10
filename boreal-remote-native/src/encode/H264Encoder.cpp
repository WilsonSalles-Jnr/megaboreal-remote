#include "encode/H264Encoder.h"
#include "encode/Nv12Converter.h"

#include <chrono>
#include <cstring>

namespace boreal::encode {
namespace {

// H.264 Encoder MFT CLSID {6CA50344-051A-4DF0-8C62-66C8C4A63654}
const GUID CLSID_H264_ENCODER_MFT =
    {0x6CA50344, 0x051A, 0x4DF0,
     {0x8C, 0x62, 0x66, 0xC8, 0xC4, 0xA6, 0x36, 0x54}};

std::uint64_t nowMs() {
    return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count());
}

} // namespace

H264Encoder::H264Encoder() {
    HRESULT hr = MFStartup(MF_VERSION, MFSTARTUP_FULL);
    mfStarted_ = SUCCEEDED(hr);
    if (!mfStarted_) {
        fail("MFStartup failed");
    }
}

H264Encoder::~H264Encoder() {
    shutdown();
    if (mfStarted_) MFShutdown();
}

void H264Encoder::setEncodedSampleCallback(EncodedSampleCallback cb) {
    std::lock_guard<std::mutex> lock(mutex_);
    onSample_ = std::move(cb);
}

void H264Encoder::configure(int width, int height, int fps, std::uint64_t bitrateBps) {
    std::lock_guard<std::mutex> lock(mutex_);
    shutdown();

    width_ = width;
    height_ = height;
    fps_ = fps;
    bitrateBps_ = bitrateBps;
    frameIndex_ = 0;
    framesSubmitted_ = framesEncoded_ = bytesEncoded_ = 0;
    fpsWindowStartMs_ = nowMs();

    Microsoft::WRL::ComPtr<IMFAttributes> attrs;
    if (FAILED(MFCreateAttributes(&attrs, 2))) { fail("MFCreateAttributes failed"); return; }

    if (FAILED(MFCreateTransform(CLSID_H264_ENCODER_MFT, attrs.Get(), &encoder_))) {
        fail("MFCreateTransform(H264) failed");
        return;
    }

    Microsoft::WRL::ComPtr<IMFMediaType> inType;
    MFCreateMediaType(&inType);
    inType->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
    inType->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_NV12);
    MFSetAttributeSize(inType.Get(), MF_MT_FRAME_SIZE, width, height);
    MFSetAttributeRatio(inType.Get(), MF_MT_FRAME_RATE, fps, 1);
    MFSetAttributeRatio(inType.Get(), MF_MT_PIXEL_ASPECT_RATIO, 1, 1);

    HRESULT hr = encoder_->SetInputType(0, inType.Get(), 0);
    if (FAILED(hr)) { fail("SetInputType(NV12) failed"); return; }

    Microsoft::WRL::ComPtr<IMFMediaType> outType;
    MFCreateMediaType(&outType);
    outType->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
    outType->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_H264);
    MFSetAttributeSize(outType.Get(), MF_MT_FRAME_SIZE, width, height);
    MFSetAttributeRatio(outType.Get(), MF_MT_FRAME_RATE, fps, 1);
    MFSetAttributeRatio(outType.Get(), MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
    outType->SetUINT64(MF_MT_AVG_BITRATE, bitrateBps);
    outType->SetUINT32(MF_MT_MPEG2_PROFILE, 66); // H.264 Baseline: no B-frames, low latency

    hr = encoder_->SetOutputType(0, outType.Get(), 0);
    if (FAILED(hr)) { fail("SetOutputType(H264) failed"); return; }

    encoder_->ProcessMessage(MFT_MESSAGE_NOTIFY_BEGIN_STREAMING, 0);
    hr = encoder_->ProcessMessage(MFT_MESSAGE_NOTIFY_START_OF_STREAM, 0);
    if (FAILED(hr)) { fail("MFT start-of-stream failed"); return; }

    healthy_ = true;
    lastError_.clear();
}

void H264Encoder::submitFrame(const std::uint8_t* bgra, int srcStrideBytes,
                              int width, int height) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!encoder_ || !healthy_) return;
    if (width != width_ || height != height_) return;

    const int nv12Size = width * height * 3 / 2;
    std::vector<std::uint8_t> nv12(nv12Size);
    if (!bgraToNv12(bgra, srcStrideBytes, width, height, nv12.data(), nv12Size)) {
        fail("NV12 conversion failed");
        return;
    }

    Microsoft::WRL::ComPtr<IMFMediaBuffer> buffer;
    if (FAILED(MFCreateMemoryBuffer(nv12Size, &buffer))) {
        fail("MFCreateMemoryBuffer failed");
        return;
    }
    BYTE* dst = nullptr;
    DWORD maxLen = 0;
    if (FAILED(buffer->Lock(&dst, &maxLen, nullptr)) || maxLen < static_cast<DWORD>(nv12Size)) {
        fail("buffer Lock failed");
        return;
    }
    std::memcpy(dst, nv12.data(), nv12Size);
    buffer->Unlock();
    buffer->SetCurrentLength(nv12Size);

    Microsoft::WRL::ComPtr<IMFSample> sample;
    if (FAILED(MFCreateSample(&sample))) {
        fail("MFCreateSample failed");
        return;
    }
    sample->AddBuffer(buffer.Get());
    const std::int64_t pts = static_cast<std::int64_t>(frameIndex_) * 10'000'000LL / fps_;
    sample->SetSampleTime(pts);
    sample->SetSampleDuration(10'000'000LL / fps_);
    ++frameIndex_;

    HRESULT hr = encoder_->ProcessInput(0, sample.Get(), 0);
    if (FAILED(hr)) {
        fail("ProcessInput failed");
        return;
    }
    ++framesSubmitted_;
    drainOutput();
}

void H264Encoder::drainOutput() {
    for (;;) {
        MFT_OUTPUT_DATA_BUFFER outBuf{};
        outBuf.dwStreamID = 0;
        outBuf.pEvents = nullptr;
        DWORD status = 0;

        HRESULT hr = encoder_->ProcessOutput(0, 1, &outBuf, &status);

        if (hr == MF_E_TRANSFORM_NEED_MORE_INPUT) {
            if (outBuf.pSample) outBuf.pSample->Release();
            if (outBuf.pEvents) outBuf.pEvents->Release();
            break;
        }
        if (hr == MF_E_TRANSFORM_STREAM_CHANGE) {
            // Output type changed; renegotiate is not expected mid-stream.
            if (outBuf.pSample) outBuf.pSample->Release();
            if (outBuf.pEvents) outBuf.pEvents->Release();
            break;
        }
        if (FAILED(hr)) {
            fail("ProcessOutput failed");
            if (outBuf.pSample) outBuf.pSample->Release();
            if (outBuf.pEvents) outBuf.pEvents->Release();
            break;
        }

        if (outBuf.pSample) {
            deliverSample(outBuf.pSample);
            outBuf.pSample->Release();
            ++framesEncoded_;
        }
        if (outBuf.pEvents) outBuf.pEvents->Release();

        if (status & MFT_OUTPUT_DATA_BUFFER_NO_SAMPLE) break;
        if (FAILED(encoder_->GetOutputStatus(&status)) ||
            (status & MFT_OUTPUT_STATUS_READY) == 0) {
            break;
        }
    }
}

void H264Encoder::deliverSample(IMFSample* sample) {
    if (!onSample_) return;
    DWORD count = 0;
    if (FAILED(sample->GetBufferCount(&count))) return;
    const std::int64_t pts = sample->GetSampleTime();
    for (DWORD i = 0; i < count; ++i) {
        Microsoft::WRL::ComPtr<IMFMediaBuffer> buf;
        if (FAILED(sample->GetBufferByIndex(i, &buf))) continue;
        BYTE* data = nullptr;
        DWORD maxLen = 0, curLen = 0;
        if (SUCCEEDED(buf->Lock(&data, &maxLen, &curLen))) {
            onSample_(data, curLen, pts);
            bytesEncoded_ += curLen;
            buf->Unlock();
        }
    }
}

void H264Encoder::flush() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!encoder_) return;
    encoder_->ProcessMessage(MFT_MESSAGE_COMMAND_FLUSH, 0);
    drainOutput();
}

void H264Encoder::setBitrate(std::uint64_t bitrateBps) {
    // Mid-stream bitrate changes require output-type renegotiation, which the
    // current pipeline does not support; store for the next configure().
    bitrateBps_ = bitrateBps;
}

void H264Encoder::shutdown() {
    if (encoder_) {
        encoder_->ProcessMessage(MFT_MESSAGE_NOTIFY_END_OF_STREAM, 0);
        encoder_->ProcessMessage(MFT_MESSAGE_COMMAND_FLUSH, 0);
        encoder_->ProcessMessage(MFT_MESSAGE_NOTIFY_END_STREAMING, 0);
        encoder_.Reset();
    }
    healthy_ = true;
    lastError_.clear();
}

double H264Encoder::encodedFps() const {
    const auto now = nowMs();
    const auto start = fpsWindowStartMs_;
    if (start == 0) return 0.0;
    const double elapsed = (now - start) / 1000.0;
    return elapsed > 0 ? framesEncoded_ / elapsed : 0.0;
}

std::string H264Encoder::lastError() const {
    return lastError_;
}

void H264Encoder::fail(const std::string& error) {
    healthy_ = false;
    lastError_ = error;
}

} // namespace boreal::encode
