#include "webrtc/WebRtcTransport.h"

#include <api/audio_codecs/builtin_audio_decoder_factory.h>
#include <api/audio_codecs/builtin_audio_encoder_factory.h>
#include <api/create_peerconnection_factory.h>
#include <api/media_stream_interface.h>
#include <api/peer_connection_interface.h>
#include <api/set_remote_description_observer_interface.h>
#include <api/audio/audio_mixer.h>
#include <api/task_queue/default_task_queue_factory.h>
#include <api/video/video_source_interface.h>
#include <media/base/adapted_video_track_source.h>
#include <modules/audio_device/include/audio_device.h>
#include <modules/audio_processing/include/audio_processing.h>
#include <rtc_base/ssl_adapter.h>
#include <rtc_base/thread.h>

#include <nlohmann/json.hpp>

#include <mutex>
#include <utility>

namespace boreal::webrtc {

namespace {

class TransportObserver : public webrtc::PeerConnectionObserver {
public:
    explicit TransportObserver(WebRtcTransport* owner) : owner_(owner) {}

    void OnIceCandidate(const webrtc::IceCandidateInterface* candidate) override {
        if (!candidate) return; // end-of-candidates
        owner_->emit("ICE", "", candidate->candidate().Utf8String(),
                     candidate->sdp_mid().Utf8String(),
                     candidate->sdp_mline_index());
    }

    void OnConnectionChange(
        webrtc::PeerConnectionInterface::PeerConnectionState state) override {
        if (state == webrtc::PeerConnectionInterface::kFailed ||
            state == webrtc::PeerConnectionInterface::kDisconnected) {
            owner_->emit("FAILED",
                         state == webrtc::PeerConnectionInterface::kFailed
                             ? "peer connection failed"
                             : "peer connection disconnected",
                         "", "", -1);
        }
    }

    // Unused PeerConnectionObserver callbacks.
    void OnSignalingChange(webrtc::PeerConnectionInterface::SignalingState) override {}
    void OnAddStream(webrtc::scoped_refptr<webrtc::MediaStreamInterface>) override {}
    void OnRemoveStream(webrtc::scoped_refptr<webrtc::MediaStreamInterface>) override {}
    void OnDataChannel(webrtc::scoped_refptr<webrtc::DataChannelInterface>) override {}
    void OnRenegotiationNeeded() override {}
    void OnIceGatheringChange(webrtc::PeerConnectionInterface::IceGatheringState) override {}
    void OnIceConnectionChange(webrtc::PeerConnectionInterface::IceConnectionState) override {}
    void OnIceCandidateError(const std::string&, int) override {}

private:
    WebRtcTransport* owner_;
};

class SetRemoteDescriptionObserver
    : public webrtc::SetRemoteDescriptionObserverInterface {
public:
    explicit SetRemoteDescriptionObserver(WebRtcTransport* owner) : owner_(owner) {}

    void OnSetRemoteDescriptionComplete(webrtc::RTCError error) override {
        owner_->onSetRemoteDescriptionDone(error.ok() ? "" : error.message());
    }

private:
    WebRtcTransport* owner_;
};

class CreateSessionDescriptionObserver
    : public webrtc::CreateSessionDescriptionObserver {
public:
    explicit CreateSessionDescriptionObserver(WebRtcTransport* owner)
        : owner_(owner) {}

    void OnSuccess(webrtc::SessionDescriptionInterface* desc) override {
        webrtc::scoped_refptr<webrtc::SessionDescriptionInterface> answer(desc);
        owner_->onCreateAnswerDone(answer->ToString(), "");
    }

    void OnFailure(webrtc::RTCError error) override {
        owner_->onCreateAnswerDone("", error.message());
    }

private:
    WebRtcTransport* owner_;
};

} // namespace

struct WebRtcTransport::Impl {
    webrtc::scoped_refptr<webrtc::PeerConnectionFactoryInterface> factory;
    webrtc::scoped_refptr<webrtc::PeerConnectionInterface> pc;
    webrtc::scoped_refptr<webrtc::VideoTrackSourceInterface> videoSource;
    webrtc::scoped_refptr<webrtc::AudioSourceInterface> audioSource;
    std::unique_ptr<TransportObserver> observer;
    std::unique_ptr<CreateSessionDescriptionObserver> answerObserver;
    std::unique_ptr<SetRemoteDescriptionObserver> setRemoteObserver;
};

WebRtcTransport::WebRtcTransport() : impl_(std::make_unique<Impl>()) {
    webrtc::InitializeSSL();

    auto taskQueueFactory = webrtc::CreateDefaultTaskQueueFactory();

    webrtc::PeerConnectionFactoryDependencies deps;
    deps.task_queue_factory = taskQueueFactory;
    deps.network_thread = webrtc::Thread::CreateWithSocketServer();
    deps.network_thread->SetName("boreal-net", nullptr);
    deps.worker_thread = webrtc::Thread::Create();
    deps.worker_thread->SetName("boreal-worker", nullptr);
    deps.signaling_thread = webrtc::Thread::Create();
    deps.signaling_thread->SetName("boreal-signal", nullptr);

    auto audioDevice = webrtc::AudioDeviceModule::Create(
        taskQueueFactory.get(), webrtc::AudioDeviceModule::kDummyAudio);

    impl_->factory = webrtc::CreatePeerConnectionFactory(
        deps.network_thread.get(), deps.worker_thread.get(),
        deps.signaling_thread.get(), audioDevice,
        webrtc::CreateAudioEncoderFactory<webrtc::AudioEncoderOpus>(),
        webrtc::CreateAudioDecoderFactory<webrtc::AudioDecoderOpus>(),
        nullptr, nullptr, webrtc::CreateAudioMixer(), nullptr);
    // TODO(phase-5): wire MediaFoundation H.264 codec providers and enable
    // H264 in SDP negotiation; the nullptr video factories above keep this
    // module compilable before that lands.
}

WebRtcTransport::~WebRtcTransport() {
    close();
    webrtc::CleanupSSL();
}

void WebRtcTransport::setEventCallback(EventCallback cb) {
    std::lock_guard<std::mutex> lock(cbMutex_);
    onEvent_ = std::move(cb);
}

void WebRtcTransport::emit(const std::string& kind, const std::string& sdp,
                           const std::string& candidate, const std::string& sdpMid,
                           int sdpMLineIndex) {
    EventCallback cb;
    {
        std::lock_guard<std::mutex> lock(cbMutex_);
        cb = onEvent_;
    }
    if (cb) cb(kind, sdp, candidate, sdpMid, sdpMLineIndex);
}

void WebRtcTransport::createAnswer() {
    if (!impl_->pc) return;
    webrtc::PeerConnectionInterface::RTCAnswerOptions options;
    impl_->pc->CreateAnswer(impl_->answerObserver.get(), options);
}

void WebRtcTransport::onSetRemoteDescriptionDone(const std::string& error) {
    if (!error.empty()) {
        emit("FAILED", "SetRemoteDescription: " + error, "", "", -1);
        return;
    }
    createAnswer();
}

void WebRtcTransport::onCreateAnswerDone(const std::string& sdp,
                                         const std::string& error) {
    if (!error.empty()) {
        emit("FAILED", "CreateAnswer: " + error, "", "", -1);
        return;
    }
    // SetLocalDescription is required before ICE gathering produces usable
    // candidates; the ANSWER event is emitted regardless so the client can
    // complete setRemoteDescription.
    webrtc::SdpParseError parseErr;
    webrtc::scoped_refptr<webrtc::SessionDescriptionInterface> desc =
        webrtc::CreateSessionDescription(webrtc::SdpType::kAnswer, sdp, &parseErr);
    if (desc && impl_->pc) {
        impl_->pc->SetLocalDescription(
            webrtc::scoped_refptr<
                webrtc::SetSessionDescriptionObserverInterface>(), desc);
    }
    emit("ANSWER", sdp, "", "", -1);
}

void WebRtcTransport::onSignal(const std::string& signalJson) {
    nlohmann::json msg;
    try {
        msg = nlohmann::json::parse(signalJson);
    } catch (const nlohmann::json::exception&) {
        return;
    }
    const std::string kind = msg.value("kind", "");
    const std::string sdp = msg.value("sdp", "");

    if (kind == "OFFER" && !sdp.empty()) {
        handleOffer(sdp);
    } else if (kind == "ICE") {
        handleIce(msg.value("candidate", ""),
                  msg.value("sdpMid", ""),
                  msg.value("sdpMLineIndex", -1));
    }
}

void WebRtcTransport::handleOffer(const std::string& offerSdp) {
    if (!impl_->factory || impl_->pc) return; // one peer at a time

    webrtc::PeerConnectionInterface::RTCConfiguration config;
    // LAN-only: no STUN/TURN; host candidates carry the real address.
    config.sdp_semantics = webrtc::SdpSemantics::kUnifiedPlan;

    impl_->observer = std::make_unique<TransportObserver>(this);
    impl_->setRemoteObserver =
        std::make_unique<SetRemoteDescriptionObserver>(this);
    impl_->answerObserver =
        std::make_unique<CreateSessionDescriptionObserver>(this);

    impl_->factory->CreatePeerConnection(
        config, nullptr, impl_->observer.get(),
        [this, offerSdp](webrtc::scoped_refptr<webrtc::PeerConnectionInterface> pc,
                         webrtc::RTCError error) {
            if (!pc) {
                emit("FAILED", "CreatePeerConnection: " +
                     std::string(error.message()), "", "", -1);
                return;
            }
            impl_->pc = std::move(pc);

            // Sendonly tracks so the answer advertises video+audio m-lines.
            impl_->videoSource = webrtc::AdaptedVideoTrackSource::Create(
                /*is_screencast=*/true,
                webrtc::MediaStreamTrackInterface::kVideoKind);
            impl_->pc->AddTrack(
                impl_->factory->CreateVideoTrack("boreal-video", impl_->videoSource),
                {});

            impl_->audioSource = impl_->factory->CreateAudioSource(
                cricket::AudioOptions(), "boreal-audio");
            impl_->pc->AddTrack(
                impl_->factory->CreateAudioTrack("boreal-audio", impl_->audioSource),
                {});

            webrtc::SdpParseError parseErr;
            webrtc::scoped_refptr<webrtc::SessionDescriptionInterface> offer =
                webrtc::CreateSessionDescription(webrtc::SdpType::kOffer,
                                                 offerSdp, &parseErr);
            if (!offer) {
                emit("FAILED", "invalid remote offer", "", "", -1);
                return;
            }
            impl_->pc->SetRemoteDescription(std::move(offer),
                                            impl_->setRemoteObserver.get());
        });
    active_ = true;
}

void WebRtcTransport::handleIce(const std::string& candidate,
                                const std::string& sdpMid, int sdpMLineIndex) {
    if (!impl_->pc || candidate.empty()) return;

    webrtc::SdpParseError err;
    webrtc::scoped_refptr<webrtc::IceCandidateInterface> ice =
        webrtc::CreateIceCandidate(sdpMid, sdpMLineIndex, candidate, &err);
    if (ice) {
        impl_->pc->AddIceCandidate(std::move(ice));
    }
}

void WebRtcTransport::pushVideo(const std::uint8_t* data, std::uint32_t size,
                                std::int64_t ptsUs) {
    // TODO(phase-5): packetize Annex-B H.264 into RTP and feed the video
    // sender, or feed decoded frames to videoSource->OnFrame(). The capture/
    // encode pipeline already produces encoded samples; wiring them into the
    // negotiated codec (H264 via Media Foundation) is the remaining work.
    (void)data; (void)size; (void)ptsUs;
}

void WebRtcTransport::pushAudio(const std::int16_t* pcm, std::uint32_t samples) {
    if (!impl_->audioSource || samples == 0) return;
    // `samples` is the total interleaved sample count; AudioFrame wants
    // per-channel samples (stereo => /2).
    const std::size_t perChannel = samples / 2;
    impl_->audioSource->OnData(
        webrtc::AudioFrame(pcm, perChannel, 48'000, 2), 48'000);
}

void WebRtcTransport::close() {
    if (impl_) {
        if (impl_->pc) {
            impl_->pc->Close();
            impl_->pc = nullptr;
        }
        impl_->factory = nullptr;
        impl_->videoSource = nullptr;
        impl_->audioSource = nullptr;
        impl_->observer.reset();
        impl_->answerObserver.reset();
        impl_->setRemoteObserver.reset();
    }
    active_ = false;
}

} // namespace boreal::webrtc
