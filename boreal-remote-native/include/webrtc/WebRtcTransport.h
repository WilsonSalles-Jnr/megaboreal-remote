#pragma once

#include <atomic>
#include <functional>
#include <memory>
#include <mutex>
#include <string>

namespace boreal::webrtc {

// WebRTC transport for the media engine.
//
// The engine is the ANSWERER: the remote browser sends an SDP offer (recvonly)
// and trickle ICE candidates; this class creates the answer and streams the
// captured/encoded media back over the peer connection.
//
// Signaling events are emitted through `onEvent` as JSON payloads shaped like
// the WEBRTC_EVENT contract in protocol/Protocol.h.
//
// NOTE: built only when BOREAL_WEBRTC=ON (requires a libwebrtc SDK).
class WebRtcTransport {
public:
    using EventCallback = std::function<void(const std::string& kind,
                                             const std::string& sdp,
                                             const std::string& candidate,
                                             const std::string& sdpMid,
                                             int sdpMLineIndex)>;

    WebRtcTransport();
    ~WebRtcTransport();

    WebRtcTransport(const WebRtcTransport&) = delete;
    WebRtcTransport& operator=(const WebRtcTransport&) = delete;

    void setEventCallback(EventCallback cb);

    // Handles a SIGNAL command payload ({kind, sdp?, candidate?, sdpMid?,
    // sdpMLineIndex?}). kind is "OFFER" or "ICE" from the client.
    void onSignal(const std::string& signalJson);

    // Feeds encoded H.264 (Annex-B) video into the video track.
    // pts is in microseconds.
    void pushVideo(const std::uint8_t* data, std::uint32_t size, std::int64_t ptsUs);

    // Feeds interleaved 16-bit PCM (48 kHz stereo) into the audio track.
    void pushAudio(const std::int16_t* pcm, std::uint32_t samples);

    void close();
    bool active() const { return active_.load(); }

    // --- Internal plumbing (used by libwebrtc observer callbacks) ---------
    // Public only so the .cpp observer classes can reach them; not part of
    // the engine-facing API.
    void emit(const std::string& kind, const std::string& sdp,
              const std::string& candidate, const std::string& sdpMid,
              int sdpMLineIndex);
    void handleOffer(const std::string& offerSdp);
    void handleIce(const std::string& candidate, const std::string& sdpMid,
                   int sdpMLineIndex);
    void createAnswer();
    void onSetRemoteDescriptionDone(const std::string& error);
    void onCreateAnswerDone(const std::string& sdp, const std::string& error);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
    std::atomic<bool> active_{false};
    std::mutex cbMutex_;
    EventCallback onEvent_;
};

} // namespace boreal::webrtc
