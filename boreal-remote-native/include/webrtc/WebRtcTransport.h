#pragma once

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>

namespace boreal::webrtc {

// WebRTC transport for the media engine.
//
// The engine is the ANSWERER: the remote browser sends an SDP offer (recvonly)
// and trickle ICE candidates; this class creates the answer and streams the
// captured media back over the peer connection.
//
// Video path: raw BGRA frames are converted to I420 and handed to libwebrtc,
// which encodes and packetizes — no external encoder or RTP packetizer is
// needed on this side.
//
// Signaling events are emitted through the event callback as JSON payloads
// shaped like the WEBRTC_EVENT contract in protocol/Protocol.h.
//
// ABI NOTE: this header deliberately uses only C types. The implementation is
// compiled with clang + Chromium's libc++ (ABI namespace __Cr) to match
// webrtc.lib, while the rest of the engine uses the MSVC STL — STL types must
// never cross this boundary.
//
// NOTE: built only when BOREAL_WEBRTC=ON (requires a libwebrtc SDK).
class WebRtcTransport {
public:
    // kind: "ANSWER" | "ICE" | "FAILED". sdp/candidate/sdpMid are UTF-8
    // NUL-terminated strings (may be empty but never null).
    using EventCallback = void (*)(void* userData, const char* kind,
                                   const char* sdp, const char* candidate,
                                   const char* sdpMid, int sdpMLineIndex);

    WebRtcTransport();
    ~WebRtcTransport();

    WebRtcTransport(const WebRtcTransport&) = delete;
    WebRtcTransport& operator=(const WebRtcTransport&) = delete;

    void setEventCallback(EventCallback cb, void* userData);

    // Handles a SIGNAL command payload ({kind, sdp?, candidate?, sdpMid?,
    // sdpMLineIndex?}). kind is "OFFER" or "ICE" from the client.
    void onSignal(const char* signalJson);

    // Feeds a captured BGRA frame into the video track. Called on the capture
    // thread; internally converts to I420 and forwards to the track source.
    void pushVideoFrame(const std::uint8_t* bgra, int srcStrideBytes,
                        int width, int height);

    // Caps the encoded frame size (aspect-preserving, even dimensions).
    // 0x0 disables scaling and streams at the native capture resolution.
    void setTargetResolution(int width, int height);

    // Caps the video sender bitrate (bps) via RtpParameters. The congestion
    // controller may still go lower; this only prevents overshooting the cap.
    // Negative values clear the cap. Safe to call before/after the offer.
    void setMaxBitrateBps(std::int64_t bitrateBps);

    // Feeds interleaved s16 PCM captured by WasapiLoopback into the audio
    // track. frames = samples per channel; sampleRate/channels come from the
    // WASAPI mix format (libwebrtc resamples as needed).
    void pushAudio(const std::int16_t* pcm, std::uint32_t frames,
                   std::uint32_t channels, std::uint32_t sampleRate);

    void close();
    bool active() const { return active_.load(); }
    // True once a peer connection exists and media can flow.
    bool connected() const;

    // --- Internal plumbing (used by libwebrtc observer callbacks) ---------
    // Public only so the .cpp observer classes can reach them; not part of
    // the engine-facing API. All strings are NUL-terminated UTF-8.
    void emit(const char* kind, const char* sdp, const char* candidate,
              const char* sdpMid, int sdpMLineIndex);
    void handleOffer(const char* offerSdp);
    void handleIce(const char* candidate, const char* sdpMid,
                   int sdpMLineIndex);
    void createAnswer();
    void onSetRemoteDescriptionDone(const char* error);
    void onCreateAnswerDone(const char* sdp, const char* error);
    void applyMaxBitrate();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
    std::atomic<bool> active_{false};
    std::mutex cbMutex_;
    EventCallback onEvent_ = nullptr;
    void* onEventUserData_ = nullptr;
};

} // namespace boreal::webrtc
