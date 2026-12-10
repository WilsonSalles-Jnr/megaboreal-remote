#include "encode/H264Encoder.h"
#include "encode/Nv12Converter.h"

#include "codec_api.h"

#include <chrono>
#include <cstdio>
#include <cstring>

namespace boreal::encode {
namespace {

std::uint64_t nowMs() {
    return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count());
}

using WelsCreateSVCEncoder_t = int (*)(ISVCEncoder**);
using WelsDestroySVCEncoder_t = void (*)(ISVCEncoder*);

} // namespace

H264Encoder::H264Encoder() = default;

H264Encoder::~H264Encoder() {
    shutdown();
    if (encoder_ && dll_) {
        auto destroy = reinterpret_cast<WelsDestroySVCEncoder_t>(
            GetProcAddress(dll_, "WelsDestroySVCEncoder"));
        if (destroy) destroy(encoder_);
        encoder_ = nullptr;
    }
    if (dll_) FreeLibrary(dll_);
}

bool H264Encoder::ensureDll() {
    if (dll_) return true;
    // openh264.dll ships next to the engine binary (see CMakeLists.txt).
    dll_ = LoadLibraryW(L"openh264.dll");
    if (!dll_) {
        fail("LoadLibrary(openh264.dll) failed");
        return false;
    }
    return true;
}

void H264Encoder::setEncodedSampleCallback(EncodedSampleCallback cb) {
    std::lock_guard<std::mutex> lock(mutex_);
    onSample_ = std::move(cb);
}

void H264Encoder::destroyEncoder() {
    if (encoder_) {
        auto destroy = reinterpret_cast<WelsDestroySVCEncoder_t>(
            GetProcAddress(dll_, "WelsDestroySVCEncoder"));
        if (destroy) destroy(encoder_);
        encoder_ = nullptr;
    }
}

void H264Encoder::configure(int width, int height, int fps,
                            std::uint64_t bitrateBps) {
    std::lock_guard<std::mutex> lock(mutex_);
    destroyEncoder();
    healthy_ = true;
    lastError_.clear();

    if (!ensureDll()) return;

    auto create = reinterpret_cast<WelsCreateSVCEncoder_t>(
        GetProcAddress(dll_, "WelsCreateSVCEncoder"));
    if (!create) { fail("WelsCreateSVCEncoder not found"); return; }
    if (create(&encoder_) != 0 || !encoder_) {
        fail("WelsCreateSVCEncoder failed");
        return;
    }

    width_ = width;
    height_ = height;
    fps_ = fps;
    bitrateBps_ = bitrateBps;
    frameIndex_ = 0;
    framesSubmitted_ = framesEncoded_ = bytesEncoded_ = 0;
    fpsWindowStartMs_ = nowMs();

    SEncParamExt param;
    if (encoder_->GetDefaultParams(&param) != 0) {
        fail("GetDefaultParams failed");
        return;
    }

    param.iUsageType = CAMERA_VIDEO_REAL_TIME;
    param.iPicWidth = width;
    param.iPicHeight = height;
    param.iTargetBitrate = static_cast<int>(bitrateBps);
    param.iRCMode = RC_BITRATE_MODE;
    param.fMaxFrameRate = static_cast<float>(fps);
    param.iSpatialLayerNum = 1;
    param.sSpatialLayers[0].iVideoWidth = width;
    param.sSpatialLayers[0].iVideoHeight = height;
    param.sSpatialLayers[0].fFrameRate = static_cast<float>(fps);
    param.sSpatialLayers[0].iSpatialBitrate = static_cast<int>(bitrateBps);
    param.sSpatialLayers[0].iMaxSpatialBitrate = static_cast<int>(bitrateBps);
    param.sSpatialLayers[0].uiProfileIdc = PRO_BASELINE;
    param.sSpatialLayers[0].uiLevelIdc = LEVEL_4_0;
    // Baseline profile requires CAVLC and a single reference for low latency.
    param.iEntropyCodingModeFlag = 0;
    param.iNumRefFrame = 1;
    param.bEnableFrameSkip = false;
    param.iMultipleThreadIdc = 1;
    param.uiIntraPeriod = static_cast<unsigned int>(fps * 2);
    param.eSpsPpsIdStrategy = INCREASING_ID;

    std::fwprintf(stderr, L"[h264] InitializeExt %dx%d@%d %llu bps\n",
                 width, height, fps, bitrateBps);
    const int initRv = encoder_->InitializeExt(&param);
    std::fwprintf(stderr, L"[h264] InitializeExt rv=%d\n", initRv);
    if (initRv != 0) {
        fail("InitializeExt failed");
        return;
    }

    healthy_ = true;
    lastError_.clear();
}

void H264Encoder::submitFrame(const std::uint8_t* bgra, int srcStrideBytes,
                              int width, int height) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!encoder_ || !healthy_) return;
    if (width != width_ || height != height_) return;

    if (framesSubmitted_ == 0)
        std::fwprintf(stderr, L"[h264] submitFrame %dx%d stride=%d\n",
                     width, height, srcStrideBytes);
    const int i420Size = width * height * 3 / 2;
    std::vector<std::uint8_t> i420(i420Size);
    if (!bgraToI420(bgra, srcStrideBytes, width, height, i420.data(), i420Size)) {
        fail("I420 conversion failed");
        return;
    }
    if (framesSubmitted_ == 0) std::fwprintf(stderr, L"[h264] i420 done\n");

    const int ySize = width * height;
    const int uvSize = ySize / 4;
    SSourcePicture pic{};
    pic.iColorFormat = videoFormatI420;
    pic.iPicWidth = width;
    pic.iPicHeight = height;
    pic.iStride[0] = width;                    // Y plane stride (bytes)
    pic.pData[0] = i420.data();
    pic.iStride[1] = width / 2;                // U plane stride (bytes)
    pic.pData[1] = i420.data() + ySize;
    pic.iStride[2] = width / 2;                // V plane stride (bytes)
    pic.pData[2] = i420.data() + ySize + uvSize;
    pic.uiTimeStamp = static_cast<long long>(
        frameIndex_ * 1000LL / (fps_ > 0 ? fps_ : 30));

    SFrameBSInfo info{};
    if (frameIndex_ == 0) std::fwprintf(stderr, L"[h264] first EncodeFrame\n");
    const int rv = encoder_->EncodeFrame(&pic, &info);
    if (frameIndex_ == 0) std::fwprintf(stderr, L"[h264] EncodeFrame rv=%d size=%d\n",
                                      rv, info.iFrameSizeInBytes);
    ++frameIndex_;
    if (rv != 0) {
        fail("EncodeFrame failed");
        return;
    }
    if (info.eFrameType == videoFrameTypeSkip || info.iFrameSizeInBytes <= 0) {
        return;
    }

    // Deliver the whole access unit; pBsBuf holds Annex-B NAL units.
    const SLayerBSInfo& layer = info.sLayerInfo[0];
    if (layer.pBsBuf && layer.pNalLengthInByte && info.iFrameSizeInBytes > 0 && onSample_) {
        onSample_(layer.pBsBuf, static_cast<std::uint32_t>(info.iFrameSizeInBytes),
                  pic.uiTimeStamp * 10'000LL); // ms -> 100ns
        bytesEncoded_ += static_cast<std::uint64_t>(info.iFrameSizeInBytes);
    }
    ++framesEncoded_;
    ++framesSubmitted_;
}

void H264Encoder::flush() {
    // OpenH264 emits frames synchronously; nothing to drain.
}

void H264Encoder::setBitrate(std::uint64_t bitrateBps) {
    std::lock_guard<std::mutex> lock(mutex_);
    bitrateBps_ = bitrateBps;
    if (encoder_) {
        int br = static_cast<int>(bitrateBps);
        encoder_->SetOption(ENCODER_OPTION_BITRATE, &br);
    }
}

void H264Encoder::shutdown() {
    std::lock_guard<std::mutex> lock(mutex_);
    destroyEncoder();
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
