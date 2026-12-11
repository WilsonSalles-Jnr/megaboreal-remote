#include "webrtc/WebRtcTransport.h"

#include "encode/Nv12Converter.h"

#include <api/audio/audio_device.h>
#include <api/audio/audio_device_defines.h>
#include <api/audio/create_audio_device_module.h>
#include <api/create_modular_peer_connection_factory.h>
#include <api/enable_media_with_defaults.h>
#include <api/environment/environment_factory.h>
#include <api/jsep.h>
#include <rtc_base/ref_counted_object.h>
#include <api/media_stream_interface.h>
#include <api/peer_connection_interface.h>
#include <api/rtp_sender_interface.h>
#include <api/transport/goog_cc_factory.h>
#include <api/transport/network_control.h>
#include <api/field_trials_view.h>
#include <api/set_local_description_observer_interface.h>
#include <api/set_remote_description_observer_interface.h>
#include <api/task_queue/default_task_queue_factory.h>
#include <api/video/adapted_video_track_source.h>
#include <api/video/i420_buffer.h>
#include <api/video/video_frame.h>
#include <api/video/video_source_interface.h>
#include <rtc_base/ssl_adapter.h>
#include <rtc_base/socket.h>
#include <rtc_base/socket_address.h>
#include <rtc_base/socket_server.h>
#include <rtc_base/thread.h>
#include <rtc_base/logging.h>
#include <rtc_base/win32_socket_init.h>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace boreal::webrtc {

namespace {

// AdaptedVideoTrackSource::OnFrame is protected; this subclass exposes it so
// the capture thread can push raw frames.
class BorealVideoTrackSource : public ::webrtc::AdaptedVideoTrackSource {
public:
    void DeliverFrame(const ::webrtc::VideoFrame& frame) { OnFrame(frame); }

    bool is_screencast() const override { return true; }
    std::optional<bool> needs_denoising() const override { return false; }
    ::webrtc::MediaSourceInterface::SourceState state() const override {
        return ::webrtc::MediaSourceInterface::kLive;
    }
    bool remote() const override { return false; }
};

// Minimal AudioDeviceModule backed by WasapiLoopback PCM pushed through
// deliverPcm(). Reports a single fake "boreal-loopback" capture device;
// playout is answered with silence because the remote side is recvonly.
// This replaces the dummy ADM so the Opus audio track actually carries
// desktop audio to the client.
class BorealAudioDeviceModule : public ::webrtc::AudioDeviceModule {
public:
    BorealAudioDeviceModule() = default;
    ~BorealAudioDeviceModule() override { transport_.store(nullptr); }

    // Called on the WASAPI capture thread; forwards one packet to
    // libwebrtc's AudioDeviceBuffer, which handles resampling/buffering.
    void deliverPcm(const std::int16_t* pcm, std::uint32_t frames,
                    std::uint32_t channels, std::uint32_t sampleRate) {
        ::webrtc::AudioTransport* t = transport_.load();
        static int delivered = 0;
        static bool fmtLogged = false;
        if (!fmtLogged) {
            fmtLogged = true;
            std::fwprintf(stderr,
                          L"[webrtc] audio fmt %uHz ch=%u transport=%p rec=%d\n",
                          sampleRate, channels, static_cast<void*>(t),
                          recording_.load() ? 1 : 0);
        }
        if (!t || !recording_.load()) return;
        ++delivered;
        if (delivered == 1 || delivered % 500 == 0) {
            // Peak level over the packet to verify non-silent PCM.
            std::int16_t peak = 0;
            const std::size_t n =
                static_cast<std::size_t>(frames) * channels;
            for (std::size_t i = 0; i < n; i += 7) {
                const std::int16_t v = pcm[i] < 0 ? -pcm[i] : pcm[i];
                if (v > peak) peak = v;
            }
            std::fwprintf(stderr,
                          L"[webrtc] audio packets=%d peak=%d frames=%u ch=%u rate=%u\n",
                          delivered, peak, frames, channels, sampleRate);
        }
        std::uint32_t newLevel = 0;
        // nBytesPerSample is bytes per frame across all channels
        // (2 * nChannels), matching AudioTransportImpl's DCHECK.
        t->RecordedDataIsAvailable(pcm, frames, channels * sizeof(std::int16_t),
                                   channels, sampleRate, 0, 0, 0, false,
                                   newLevel, std::nullopt);
    }

    int32_t ActiveAudioLayer(AudioLayer* layer) const override {
        *layer = kPlatformDefaultAudio;
        return 0;
    }
    int32_t RegisterAudioCallback(::webrtc::AudioTransport* cb) override {
        transport_.store(cb);
        return 0;
    }
    int32_t Init() override { initialized_ = true; return 0; }
    int32_t Terminate() override {
        initialized_ = false;
        transport_.store(nullptr);
        return 0;
    }
    bool Initialized() const override { return initialized_.load(); }

    int16_t PlayoutDevices() override { return 1; }
    int16_t RecordingDevices() override { return 1; }
    int32_t PlayoutDeviceName(uint16_t, char name[::webrtc::kAdmMaxDeviceNameSize],
                              char*) override {
        std::snprintf(name, ::webrtc::kAdmMaxDeviceNameSize, "Boreal Output");
        return 0;
    }
    int32_t RecordingDeviceName(uint16_t, char name[::webrtc::kAdmMaxDeviceNameSize],
                                char*) override {
        std::snprintf(name, ::webrtc::kAdmMaxDeviceNameSize, "Boreal Loopback");
        return 0;
    }
    int32_t SetPlayoutDevice(uint16_t) override { return 0; }
    int32_t SetPlayoutDevice(WindowsDeviceType) override { return 0; }
    int32_t SetRecordingDevice(uint16_t) override { return 0; }
    int32_t SetRecordingDevice(WindowsDeviceType) override { return 0; }

    int32_t PlayoutIsAvailable(bool* available) override {
        *available = true;
        return 0;
    }
    int32_t InitPlayout() override { return 0; }
    bool PlayoutIsInitialized() const override { return true; }
    int32_t RecordingIsAvailable(bool* available) override {
        *available = true;
        return 0;
    }
    int32_t InitRecording() override { return 0; }
    bool RecordingIsInitialized() const override { return true; }

    int32_t StartPlayout() override {
        playing_ = true;
        std::fwprintf(stderr, L"[webrtc] adm StartPlayout\n");
        return 0;
    }
    int32_t StopPlayout() override { playing_ = false; return 0; }
    bool Playing() const override { return playing_.load(); }
    int32_t StartRecording() override {
        recording_ = true;
        std::fwprintf(stderr, L"[webrtc] adm StartRecording\n");
        return 0;
    }
    int32_t StopRecording() override {
        recording_ = false;
        std::fwprintf(stderr, L"[webrtc] adm StopRecording\n");
        return 0;
    }
    bool Recording() const override { return recording_.load(); }

    int32_t InitSpeaker() override { return 0; }
    bool SpeakerIsInitialized() const override { return true; }
    int32_t InitMicrophone() override { return 0; }
    bool MicrophoneIsInitialized() const override { return true; }

    int32_t SpeakerVolumeIsAvailable(bool* available) override {
        *available = false;
        return 0;
    }
    int32_t SetSpeakerVolume(uint32_t) override { return -1; }
    int32_t SpeakerVolume(uint32_t* volume) const override {
        *volume = 0;
        return 0;
    }
    int32_t MaxSpeakerVolume(uint32_t* v) const override { *v = 0; return 0; }
    int32_t MinSpeakerVolume(uint32_t* v) const override { *v = 0; return 0; }
    int32_t MicrophoneVolumeIsAvailable(bool* available) override {
        *available = false;
        return 0;
    }
    int32_t SetMicrophoneVolume(uint32_t) override { return -1; }
    int32_t MicrophoneVolume(uint32_t* volume) const override {
        *volume = 0;
        return 0;
    }
    int32_t MaxMicrophoneVolume(uint32_t* v) const override { *v = 0; return 0; }
    int32_t MinMicrophoneVolume(uint32_t* v) const override { *v = 0; return 0; }
    int32_t SpeakerMuteIsAvailable(bool* available) override {
        *available = false;
        return 0;
    }
    int32_t SetSpeakerMute(bool) override { return -1; }
    int32_t SpeakerMute(bool* enabled) const override {
        *enabled = false;
        return 0;
    }
    int32_t MicrophoneMuteIsAvailable(bool* available) override {
        *available = false;
        return 0;
    }
    int32_t SetMicrophoneMute(bool) override { return -1; }
    int32_t MicrophoneMute(bool* enabled) const override {
        *enabled = false;
        return 0;
    }

    int32_t StereoPlayoutIsAvailable(bool* available) const override {
        *available = true;
        return 0;
    }
    int32_t SetStereoPlayout(bool) override { return 0; }
    int32_t StereoPlayout(bool* enabled) const override {
        *enabled = true;
        return 0;
    }
    int32_t StereoRecordingIsAvailable(bool* available) const override {
        *available = true;
        return 0;
    }
    int32_t SetStereoRecording(bool) override { return 0; }
    int32_t StereoRecording(bool* enabled) const override {
        *enabled = true;
        return 0;
    }
    int32_t PlayoutDelay(uint16_t* delayMS) const override {
        *delayMS = 0;
        return 0;
    }

    bool BuiltInAECIsAvailable() const override { return false; }
    bool BuiltInAGCIsAvailable() const override { return false; }
    bool BuiltInNSIsAvailable() const override { return false; }
    int32_t EnableBuiltInAEC(bool) override { return 0; }
    int32_t EnableBuiltInAGC(bool) override { return 0; }
    int32_t EnableBuiltInNS(bool) override { return 0; }

private:
    std::atomic<::webrtc::AudioTransport*> transport_{nullptr};
    std::atomic<bool> initialized_{false};
    std::atomic<bool> playing_{false};
    std::atomic<bool> recording_{false};
};

// Wraps the stock GoogCC network controller and clamps the reported target
// rate and pacer rate to a floor. The GCC estimate can collapse to its
// minimum when transport-cc feedback is sparse or loss is misread, starving
// the stream even though the LAN path has headroom — the floor keeps the
// sender from throttling below a sane minimum. The encoding max_bitrate cap
// still limits the actual send rate on top of this.
class BwFloorNetworkController : public ::webrtc::NetworkControllerInterface {
public:
    BwFloorNetworkController(
        std::unique_ptr<::webrtc::NetworkControllerInterface> inner,
        ::webrtc::DataRate floorBps)
        : inner_(std::move(inner)), floor_(floorBps) {}

    ::webrtc::NetworkControlUpdate clamp(::webrtc::NetworkControlUpdate u) {
        const double before =
            u.target_rate ? static_cast<double>(u.target_rate->target_rate.bps())
                          : -1.0;
        bool clamped = false;
        if (u.target_rate && u.target_rate->target_rate < floor_) {
            u.target_rate->target_rate = floor_;
            clamped = true;
        }
        if (u.pacer_config) {
            auto& pc = *u.pacer_config;
            if (pc.data_rate() < floor_) {
                pc.data_window = floor_ * pc.rate_window();
                clamped = true;
            }
        }
        if (clamped) {
            const auto now = std::chrono::steady_clock::now();
            if (now - lastLog_ > std::chrono::seconds(5)) {
                lastLog_ = now;
                std::fwprintf(stderr,
                              L"[webrtc] bwe floor %.0f -> %.0f bps\n", before,
                              static_cast<double>(floor_.bps()));
            }
        } else if (u.target_rate) {
            const auto now = std::chrono::steady_clock::now();
            if (now - lastLog_ > std::chrono::seconds(5)) {
                lastLog_ = now;
                std::fwprintf(stderr,
                              L"[webrtc] bwe gcc target=%.0f bps\n", before);
            }
        }
        return u;
    }

    ::webrtc::NetworkControlUpdate OnNetworkAvailability(
        ::webrtc::NetworkAvailability v) override {
        return clamp(inner_->OnNetworkAvailability(v));
    }
    ::webrtc::NetworkControlUpdate OnNetworkRouteChange(
        ::webrtc::NetworkRouteChange v) override {
        return clamp(inner_->OnNetworkRouteChange(v));
    }
    ::webrtc::NetworkControlUpdate OnProcessInterval(
        ::webrtc::ProcessInterval v) override {
        return clamp(inner_->OnProcessInterval(v));
    }
    ::webrtc::NetworkControlUpdate OnRemoteBitrateReport(
        ::webrtc::RemoteBitrateReport v) override {
        return clamp(inner_->OnRemoteBitrateReport(v));
    }
    ::webrtc::NetworkControlUpdate OnRoundTripTimeUpdate(
        ::webrtc::RoundTripTimeUpdate v) override {
        return clamp(inner_->OnRoundTripTimeUpdate(v));
    }
    ::webrtc::NetworkControlUpdate OnSentPacket(
        ::webrtc::SentPacket v) override {
        return clamp(inner_->OnSentPacket(v));
    }
    ::webrtc::NetworkControlUpdate OnReceivedPacket(
        ::webrtc::ReceivedPacket v) override {
        return clamp(inner_->OnReceivedPacket(v));
    }
    ::webrtc::NetworkControlUpdate OnStreamsConfig(
        ::webrtc::StreamsConfig v) override {
        return clamp(inner_->OnStreamsConfig(v));
    }
    ::webrtc::NetworkControlUpdate OnTargetRateConstraints(
        ::webrtc::TargetRateConstraints v) override {
        return clamp(inner_->OnTargetRateConstraints(v));
    }
    ::webrtc::NetworkControlUpdate OnTransportLossReport(
        ::webrtc::TransportLossReport v) override {
        return clamp(inner_->OnTransportLossReport(v));
    }
    ::webrtc::NetworkControlUpdate OnTransportPacketsFeedback(
        ::webrtc::TransportPacketsFeedback v) override {
        return clamp(inner_->OnTransportPacketsFeedback(v));
    }
    ::webrtc::NetworkControlUpdate OnNetworkStateEstimate(
        ::webrtc::NetworkStateEstimate v) override {
        return clamp(inner_->OnNetworkStateEstimate(v));
    }
    bool SupportsEcnAdaptation() const override {
        return inner_->SupportsEcnAdaptation();
    }

private:
    std::unique_ptr<::webrtc::NetworkControllerInterface> inner_;
    ::webrtc::DataRate floor_;
    std::chrono::steady_clock::time_point lastLog_{};
};

// Field trials view that enables the injected congestion controller: in M160
// PeerConnectionFactoryDependencies::network_controller_factory is only used
// when WebRTC-Bwe-InjectedCongestionController is enabled. All other keys
// report "not configured" so libwebrtc falls back to its defaults.
class BorealFieldTrials : public ::webrtc::FieldTrialsView {
public:
    std::string Lookup(absl::string_view key) const override {
        if (key == "WebRTC-Bwe-InjectedCongestionController") {
            return "Enabled";
        }
        return "";
    }
};

class BwFloorControllerFactory
    : public ::webrtc::NetworkControllerFactoryInterface {
public:
    explicit BwFloorControllerFactory(::webrtc::DataRate floor) : floor_(floor) {}

    std::unique_ptr<::webrtc::NetworkControllerInterface> Create(
        ::webrtc::NetworkControllerConfig config) override {
        std::fwprintf(stderr, L"[webrtc] bwe floor factory create\n");
        return std::make_unique<BwFloorNetworkController>(
            googCc_.Create(std::move(config)), floor_);
    }
    ::webrtc::TimeDelta GetProcessInterval() const override {
        return googCc_.GetProcessInterval();
    }

private:
    ::webrtc::GoogCcNetworkControllerFactory googCc_;
    ::webrtc::DataRate floor_;
};

class TransportObserver : public ::webrtc::PeerConnectionObserver {
public:
    explicit TransportObserver(WebRtcTransport* owner) : owner_(owner) {}

    void OnIceCandidate(const ::webrtc::IceCandidate* candidate) override {
        if (!candidate) return; // end-of-candidates
        const std::string cand = candidate->ToString();
        const std::string mid(candidate->sdp_mid());
        owner_->emit("ICE", "", cand.c_str(), mid.c_str(),
                     candidate->sdp_mline_index());
    }

    void OnConnectionChange(
        ::webrtc::PeerConnectionInterface::PeerConnectionState state) override {
        using State = ::webrtc::PeerConnectionInterface::PeerConnectionState;
        std::fwprintf(stderr, L"[webrtc] pc state=%d\n", static_cast<int>(state));
        if (state == State::kFailed || state == State::kDisconnected) {
            owner_->emit("FAILED",
                         state == State::kFailed
                             ? "peer connection failed"
                             : "peer connection disconnected",
                         "", "", -1);
        }
    }

    // Unused PeerConnectionObserver callbacks.
    void OnSignalingChange(::webrtc::PeerConnectionInterface::SignalingState) override {}
    void OnAddStream(::webrtc::scoped_refptr<::webrtc::MediaStreamInterface>) override {}
    void OnRemoveStream(::webrtc::scoped_refptr<::webrtc::MediaStreamInterface>) override {}
    void OnDataChannel(::webrtc::scoped_refptr<::webrtc::DataChannelInterface>) override {}
    void OnRenegotiationNeeded() override {}
    void OnIceGatheringChange(::webrtc::PeerConnectionInterface::IceGatheringState) override {}
    void OnIceConnectionChange(::webrtc::PeerConnectionInterface::IceConnectionState state) override {
        std::fwprintf(stderr, L"[webrtc] ice state=%d\n", static_cast<int>(state));
    }
    void OnIceCandidateError(const std::string& a, int b, const std::string& c,
                             int d, const std::string& e) override {
        std::fwprintf(stderr, L"[webrtc] ice error: %hs %d %hs %d %hs\n",
                      a.c_str(), b, c.c_str(), d, e.c_str());
    }
    void OnIceCandidateRemoved(const ::webrtc::IceCandidate*) override {}

private:
    WebRtcTransport* owner_;
};

class SetRemoteDescriptionObserver
    : public ::webrtc::SetRemoteDescriptionObserverInterface {
public:
    explicit SetRemoteDescriptionObserver(WebRtcTransport* owner) : owner_(owner) {}

    void OnSetRemoteDescriptionComplete(::webrtc::RTCError error) override {
        if (error.ok()) {
            owner_->onSetRemoteDescriptionDone("");
        } else {
            const std::string msg =
                "SetRemoteDescription: " + std::string(error.message());
            owner_->onSetRemoteDescriptionDone(msg.c_str());
        }
    }

private:
    WebRtcTransport* owner_;
};

class SetLocalDescriptionObserver
    : public ::webrtc::SetLocalDescriptionObserverInterface {
public:
    explicit SetLocalDescriptionObserver(WebRtcTransport* owner) : owner_(owner) {}

    void OnSetLocalDescriptionComplete(::webrtc::RTCError error) override {
        if (!error.ok()) {
            const std::string msg =
                "SetLocalDescription: " + std::string(error.message());
            owner_->emit("FAILED", msg.c_str(), "", "", -1);
        }
    }

private:
    WebRtcTransport* owner_;
};

class CreateSessionDescriptionObserver
    : public ::webrtc::CreateSessionDescriptionObserver {
public:
    explicit CreateSessionDescriptionObserver(WebRtcTransport* owner)
        : owner_(owner) {}

    void OnSuccess(::webrtc::SessionDescriptionInterface* desc) override {
        std::unique_ptr<::webrtc::SessionDescriptionInterface> answer(desc);
        const std::string sdp = answer->ToString();
        owner_->onCreateAnswerDone(sdp.c_str(), "");
    }

    void OnFailure(::webrtc::RTCError error) override {
        const std::string msg = std::string(error.message());
        owner_->onCreateAnswerDone("", msg.c_str());
    }

private:
    WebRtcTransport* owner_;
};

} // namespace

struct WebRtcTransport::Impl {
    // Lifetime owners — must outlive the factory.
    std::unique_ptr<::webrtc::TaskQueueFactory> taskQueueFactory;
    std::optional<::webrtc::Environment> env;
    std::unique_ptr<::webrtc::Thread> networkThread;
    std::unique_ptr<::webrtc::Thread> signalingThread;
    std::unique_ptr<::webrtc::WinsockInitializer> winsockInit;

    ::webrtc::scoped_refptr<::webrtc::PeerConnectionFactoryInterface> factory;
    ::webrtc::scoped_refptr<::webrtc::PeerConnectionInterface> pc;
    ::webrtc::scoped_refptr<::webrtc::RtpSenderInterface> videoSender;
    ::webrtc::scoped_refptr<BorealVideoTrackSource> videoSource;
    ::webrtc::scoped_refptr<::webrtc::AudioSourceInterface> audioSource;
    ::webrtc::scoped_refptr<BorealAudioDeviceModule> adm;

    std::unique_ptr<TransportObserver> observer;
    ::webrtc::scoped_refptr<CreateSessionDescriptionObserver> answerObserver;
    ::webrtc::scoped_refptr<SetRemoteDescriptionObserver> setRemoteObserver;
    ::webrtc::scoped_refptr<SetLocalDescriptionObserver> setLocalObserver;

    // Optional downscale target for incoming frames (0 = native size).
    // Written by the pipe thread, read by the capture thread.
    std::atomic<int> targetWidth{0};
    std::atomic<int> targetHeight{0};

    // Reusable packed-I420 scratch for the native-size conversion path.
    // Only touched by the capture thread.
    std::vector<std::uint8_t> i420Scratch;

    // Bitrate cap for the video sender (-1 = no cap). Written by the pipe
    // thread; applied to the sender whenever it (re)appears.
    std::atomic<std::int64_t> maxBitrateBps{-1};
};

WebRtcTransport::WebRtcTransport() : impl_(std::make_unique<Impl>()) {
    std::fwprintf(stderr, L"[webrtc] ctor begin\n");
    ::webrtc::InitializeSSL();
    impl_->winsockInit = std::make_unique<::webrtc::WinsockInitializer>();
    std::fwprintf(stderr, L"[webrtc] winsock err=%d\n",
                  impl_->winsockInit->error());
#ifdef BOREAL_WEBRTC_DEBUG_LOG
    ::webrtc::LoggingConfig logConfig;
    logConfig.set_log_to_stderr(true);
    logConfig.set_min_severity(::webrtc::LS_INFO);
    ::webrtc::InitializeLogging(std::move(logConfig));
#endif
    std::fwprintf(stderr, L"[webrtc] ssl init\n");

    impl_->taskQueueFactory = ::webrtc::CreateDefaultTaskQueueFactory();
    std::fwprintf(stderr, L"[webrtc] taskqueue factory\n");
    // Field trials live on the Environment: PeerConnectionFactory only honors
    // the injected network_controller_factory when
    // WebRTC-Bwe-InjectedCongestionController is enabled (checked against the
    // factory env's field_trials()).
    ::webrtc::EnvironmentFactory envFactory;
    envFactory.Set(impl_->taskQueueFactory.get());
    envFactory.Set(std::make_unique<BorealFieldTrials>());
    impl_->env = envFactory.Create();
    std::fwprintf(stderr, L"[webrtc] env\n");
    impl_->networkThread = ::webrtc::Thread::CreateWithSocketServer();
    impl_->networkThread->SetName("boreal-net", nullptr);
    impl_->networkThread->Start();
    impl_->signalingThread = ::webrtc::Thread::Create();
    impl_->signalingThread->SetName("boreal-signal", nullptr);
    impl_->signalingThread->Start();
    std::fwprintf(stderr, L"[webrtc] threads\n");

    // DIAG: verify the socket server can create and bind real UDP sockets.
    if (::webrtc::SocketServer* ss = impl_->networkThread->socketserver()) {
        std::fwprintf(stderr, L"[webrtc] socketserver=%p canCreate=%d\n",
                      static_cast<void*>(ss), ss->CanCreateSockets() ? 1 : 0);
        std::unique_ptr<::webrtc::Socket> udp(
            ss->CreateSocket(AF_INET, SOCK_DGRAM));
        if (!udp) {
            std::fwprintf(stderr, L"[webrtc] udp socket create FAILED\n");
        } else {
            int b = udp->Bind(::webrtc::SocketAddress("0.0.0.0", 0));
            ::webrtc::SocketAddress local = udp->GetLocalAddress();
            std::fwprintf(stderr,
                          L"[webrtc] udp bind=%d local=%hs err=%d\n", b,
                          local.ToString().c_str(), udp->GetError());
        }
    } else {
        std::fwprintf(stderr, L"[webrtc] socketserver=NULL\n");
    }

    ::webrtc::PeerConnectionFactoryDependencies deps;
    deps.env = impl_->env.value();
    deps.network_thread = impl_->networkThread.get();
    deps.signaling_thread = impl_->signalingThread.get();
    // Custom ADM fed by WasapiLoopback via pushAudio(); the peer connection
    // pulls Opus-encoded audio from it for the sendonly audio track.
    impl_->adm = ::webrtc::scoped_refptr<BorealAudioDeviceModule>(
        new ::webrtc::RefCountedObject<BorealAudioDeviceModule>());
    deps.adm = impl_->adm;
    std::fwprintf(stderr, L"[webrtc] adm\n");

    // Fills codec factories (Opus/VP8 software) and the media factory.
    ::webrtc::EnableMediaWithDefaults(deps);
    std::fwprintf(stderr, L"[webrtc] media defaults\n");

    // Floor the congestion-control target/pacer rate at 4 Mbps: on LAN the
    // GCC estimate sometimes collapses to ~0.3 Mbps and starves the stream.
    deps.network_controller_factory =
        std::make_unique<BwFloorControllerFactory>(
            ::webrtc::DataRate::BitsPerSec(4'000'000));

    impl_->factory =
        ::webrtc::CreateModularPeerConnectionFactory(std::move(deps));
    std::fwprintf(stderr, L"[webrtc] factory=%p\n",
                  static_cast<void*>(impl_->factory.get()));
}

WebRtcTransport::~WebRtcTransport() {
    close();
    ::webrtc::CleanupSSL();
}

void WebRtcTransport::setEventCallback(EventCallback cb, void* userData) {
    std::lock_guard<std::mutex> lock(cbMutex_);
    onEvent_ = cb;
    onEventUserData_ = userData;
}

void WebRtcTransport::emit(const char* kind, const char* sdp,
                           const char* candidate, const char* sdpMid,
                           int sdpMLineIndex) {
    EventCallback cb;
    void* userData;
    {
        std::lock_guard<std::mutex> lock(cbMutex_);
        cb = onEvent_;
        userData = onEventUserData_;
    }
    if (cb) {
        cb(userData,
           kind ? kind : "",
           sdp ? sdp : "",
           candidate ? candidate : "",
           sdpMid ? sdpMid : "",
           sdpMLineIndex);
    }
}

bool WebRtcTransport::connected() const {
    if (!impl_ || !impl_->pc) return false;
    const auto st = impl_->pc->peer_connection_state();
    static std::atomic<int> lastLogged{-1};
    const int v = static_cast<int>(st);
    int prev = lastLogged.load(std::memory_order_relaxed);
    if (v != prev &&
        lastLogged.compare_exchange_strong(prev, v,
                                           std::memory_order_relaxed)) {
        std::fwprintf(stderr, L"[webrtc] connected() state=%d\n", v);
    }
    return st ==
           ::webrtc::PeerConnectionInterface::PeerConnectionState::kConnected;
}

void WebRtcTransport::createAnswer() {
    if (!impl_->pc) return;
    impl_->pc->CreateAnswer(impl_->answerObserver.get(),
                            ::webrtc::PeerConnectionInterface::RTCOfferAnswerOptions());
}

void WebRtcTransport::onSetRemoteDescriptionDone(const char* error) {
    if (error && *error) {
        const std::string msg = std::string("SetRemoteDescription: ") + error;
        emit("FAILED", msg.c_str(), "", "", -1);
        return;
    }
    createAnswer();
}

void WebRtcTransport::onCreateAnswerDone(const char* sdp, const char* error) {
    if (error && *error) {
        const std::string msg = std::string("CreateAnswer: ") + error;
        emit("FAILED", msg.c_str(), "", "", -1);
        return;
    }
    const std::string answerSdp = sdp ? sdp : "";
    std::fwprintf(stderr, L"[webrtc] answer sdp %zu bytes\n", answerSdp.size());
    if (FILE* f = std::fopen("answer.sdp", "wb")) {
        std::fwrite(answerSdp.data(), 1, answerSdp.size(), f);
        std::fclose(f);
    }

    // Apply the answer locally, then emit it so the client can finish
    // setRemoteDescription. ICE candidates trickle independently.
    ::webrtc::SdpParseError parseErr;
    auto desc = ::webrtc::CreateSessionDescription(::webrtc::SdpType::kAnswer,
                                               answerSdp, &parseErr);
    if (desc && impl_->pc) {
        impl_->pc->SetLocalDescription(
            std::move(desc), impl_->setLocalObserver);
    }
    emit("ANSWER", answerSdp.c_str(), "", "", -1);
}

void WebRtcTransport::onSignal(const char* signalJson) {
    if (!signalJson) return;
    nlohmann::json msg;
    try {
        msg = nlohmann::json::parse(std::string_view(signalJson));
    } catch (const nlohmann::json::exception&) {
        return;
    }
    const std::string kind = msg.value("kind", "");
    const std::string sdp = msg.value("sdp", "");

    if (kind == "OFFER" && !sdp.empty()) {
        handleOffer(sdp.c_str());
    } else if (kind == "ICE") {
        const std::string candidate = msg.value("candidate", "");
        const std::string sdpMid = msg.value("sdpMid", "");
        handleIce(candidate.c_str(), sdpMid.c_str(),
                  msg.value("sdpMLineIndex", -1));
    }
}

void WebRtcTransport::handleOffer(const char* offerSdp) {
    if (!offerSdp || !*offerSdp) return;
    if (!impl_->factory) return;

    // One peer at a time, but a new OFFER means a new session — tear down any
    // stale peer connection or the offer would be silently ignored forever.
    if (impl_->pc) {
        std::fwprintf(stderr, L"[webrtc] replacing stale peer connection\n");
        impl_->pc->Close();
        impl_->pc = nullptr;
        impl_->observer.reset();
        impl_->answerObserver = nullptr;
        impl_->setRemoteObserver = nullptr;
        impl_->setLocalObserver = nullptr;
        impl_->videoSender = nullptr;
        impl_->videoSource = nullptr;
        impl_->audioSource = nullptr;
        active_ = false;
    }

    ::webrtc::PeerConnectionInterface::RTCConfiguration config;
    // LAN-only: no STUN/TURN; host candidates carry the real address.
    config.sdp_semantics = ::webrtc::SdpSemantics::kUnifiedPlan;

    impl_->observer = std::make_unique<TransportObserver>(this);
    impl_->setRemoteObserver =
        ::webrtc::scoped_refptr<SetRemoteDescriptionObserver>(new ::webrtc::RefCountedObject<SetRemoteDescriptionObserver>(this));
    impl_->setLocalObserver =
        ::webrtc::scoped_refptr<SetLocalDescriptionObserver>(new ::webrtc::RefCountedObject<SetLocalDescriptionObserver>(this));
    impl_->answerObserver =
        ::webrtc::scoped_refptr<CreateSessionDescriptionObserver>(new ::webrtc::RefCountedObject<CreateSessionDescriptionObserver>(this));

    ::webrtc::PeerConnectionDependencies pcDeps(impl_->observer.get());
    pcDeps.trials = std::make_unique<BorealFieldTrials>();
    auto result = impl_->factory->CreatePeerConnectionOrError(
        config, std::move(pcDeps));
    if (!result.ok()) {
        const std::string msg =
            "CreatePeerConnection: " + std::string(result.error().message());
        emit("FAILED", msg.c_str(), "", "", -1);
        return;
    }
    impl_->pc = result.MoveValue();

    // Sendonly video track; the answer advertises a sendonly m-line that the
    // client's recvonly offer accepts.
    impl_->videoSource = ::webrtc::scoped_refptr<BorealVideoTrackSource>(new ::webrtc::RefCountedObject<BorealVideoTrackSource>());
    auto videoSenderResult = impl_->pc->AddTrack(
        impl_->factory->CreateVideoTrack(impl_->videoSource, "boreal-video"),
        {});
    if (!videoSenderResult.ok()) {
        const std::string msg =
            "AddTrack(video): " + std::string(videoSenderResult.error().message());
        emit("FAILED", msg.c_str(), "", "", -1);
    } else {
        impl_->videoSender = videoSenderResult.MoveValue();
        applyMaxBitrate();
    }

    // Desktop/game audio is not speech: disable the voice-oriented APM
    // features (EC/NS/AGC/highpass) so music and game SFX are not suppressed.
    ::webrtc::AudioOptions audioOptions;
    audioOptions.echo_cancellation = false;
    audioOptions.noise_suppression = false;
    audioOptions.auto_gain_control = false;
    audioOptions.highpass_filter = false;
    impl_->audioSource = impl_->factory->CreateAudioSource(audioOptions);
    auto audioSender = impl_->pc->AddTrack(
        impl_->factory->CreateAudioTrack("boreal-audio", impl_->audioSource.get()),
        {});
    if (!audioSender.ok()) {
        const std::string msg =
            "AddTrack(audio): " + std::string(audioSender.error().message());
        emit("FAILED", msg.c_str(), "", "", -1);
    }

    ::webrtc::SdpParseError parseErr;
    auto offer = ::webrtc::CreateSessionDescription(::webrtc::SdpType::kOffer,
                                                std::string_view(offerSdp),
                                                &parseErr);
    if (!offer) {
        emit("FAILED", "invalid remote offer", "", "", -1);
        return;
    }
    impl_->pc->SetRemoteDescription(std::move(offer),
                                    impl_->setRemoteObserver);
    active_ = true;
}

void WebRtcTransport::handleIce(const char* candidate, const char* sdpMid,
                                int sdpMLineIndex) {
    if (!impl_->pc || !candidate || !*candidate) return;
    static int iceCount = 0;
    if (++iceCount <= 5 || iceCount % 50 == 0) {
        std::fwprintf(stderr, L"[webrtc] remote ice #%d mid=%hs idx=%d\n",
                      iceCount, sdpMid ? sdpMid : "", sdpMLineIndex);
    }

    ::webrtc::SdpParseError err;
    const std::string candStr(candidate);
    const std::string midStr(sdpMid ? sdpMid : "");
    ::webrtc::IceCandidate* ice =
        ::webrtc::CreateIceCandidate(midStr, sdpMLineIndex, candStr, &err);
    if (ice) {
        impl_->pc->AddIceCandidate(ice);
    }
}

void WebRtcTransport::pushVideoFrame(const std::uint8_t* bgra,
                                     int srcStrideBytes, int width, int height) {
    static auto lastPush = std::chrono::steady_clock::time_point{};
    const auto pushNow = std::chrono::steady_clock::now();
    static double intSum = 0;
    static int intN = 0;
    if (lastPush.time_since_epoch().count() != 0) {
        intSum += std::chrono::duration_cast<std::chrono::microseconds>(
            pushNow - lastPush).count();
        ++intN;
    }
    lastPush = pushNow;
    static bool entryLogged = false;
    if (!entryLogged) {
        entryLogged = true;
        std::fwprintf(stderr, L"[webrtc] pushVideoFrame entered %dx%d src=%p\n",
                      width, height, static_cast<const void*>(bgra));
    }
    if (!impl_ || !impl_->videoSource || width <= 0 || height <= 0) return;
    static int frameCount = 0;
    if (++frameCount == 1 || frameCount % 300 == 0) {
        // Sample luminance to verify captured frames are not black.
        long long lumSum = 0;
        int samples = 0;
        for (int y = 0; y < height; y += 16) {
            const std::uint8_t* row = bgra + static_cast<size_t>(y) * srcStrideBytes;
            for (int x = 0; x < width; x += 16) {
                lumSum += (row[x * 4] * 66 + row[x * 4 + 1] * 129 +
                           row[x * 4 + 2] * 25) >> 8;
                ++samples;
            }
        }
        std::fwprintf(stderr, L"[webrtc] pushVideoFrame #%d %dx%d lum=%lld\n",
                      frameCount, width, height,
                      samples ? lumSum / samples : -1);
    }

    // Optional downscale before encode: libwebrtc encodes whatever resolution
    // we hand it, so a smaller target cuts encoder CPU and uplink bitrate.
    int outWidth = width;
    int outHeight = height;
    const int targetW = impl_->targetWidth.load(std::memory_order_relaxed);
    const int targetH = impl_->targetHeight.load(std::memory_order_relaxed);
    if (targetW > 0 && targetH > 0) {
        const double scale = std::min(
            static_cast<double>(targetW) / width,
            static_cast<double>(targetH) / height);
        if (scale < 1.0) {
            outWidth = std::max(2, (static_cast<int>(width * scale)) & ~1);
            outHeight = std::max(2, (static_cast<int>(height * scale)) & ~1);
        }
    }

    const auto conv0 = std::chrono::steady_clock::now();
    auto buffer = ::webrtc::I420Buffer::Create(outWidth, outHeight);
    if (!buffer) return;

    if (outWidth == width && outHeight == height) {
        // Native size: convert into a reusable packed-I420 scratch, then
        // copy plane-by-plane into the (possibly padded) I420Buffer.
        const int ySize = width * height;
        const int uvSize = ySize / 4;
        const int need = ySize + uvSize * 2;
        if (impl_->i420Scratch.size() < static_cast<size_t>(need)) {
            impl_->i420Scratch.resize(static_cast<size_t>(need));
        }
        std::uint8_t* scratch = impl_->i420Scratch.data();
        if (!encode::bgraToI420(bgra, srcStrideBytes, width, height,
                                scratch, need)) {
            return;
        }
        const std::uint8_t* srcY = scratch;
        const std::uint8_t* srcU = srcY + ySize;
        const std::uint8_t* srcV = srcU + uvSize;
        for (int y = 0; y < height; ++y) {
            std::memcpy(buffer->MutableDataY() + static_cast<size_t>(y) * buffer->StrideY(),
                        srcY + static_cast<size_t>(y) * width, width);
        }
        for (int y = 0; y < height / 2; ++y) {
            const int cw = width / 2;
            std::memcpy(buffer->MutableDataU() + static_cast<size_t>(y) * buffer->StrideU(),
                        srcU + static_cast<size_t>(y) * cw, cw);
            std::memcpy(buffer->MutableDataV() + static_cast<size_t>(y) * buffer->StrideV(),
                        srcV + static_cast<size_t>(y) * cw, cw);
        }
    } else {
        // Scaled: single-pass BGRA->I420 bilinear straight into the buffer
        // planes — no full-resolution intermediate at all.
        if (!encode::bgraToI420Scaled(
                bgra, srcStrideBytes, width, height, outWidth, outHeight,
                buffer->MutableDataY(), buffer->StrideY(),
                buffer->MutableDataU(), buffer->StrideU(),
                buffer->MutableDataV(), buffer->StrideV())) {
            return;
        }
    }

    const auto convUs = std::chrono::duration_cast<std::chrono::microseconds>(
        std::chrono::steady_clock::now() - conv0).count();
    const auto nowUs = std::chrono::duration_cast<std::chrono::microseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
    ::webrtc::VideoFrame frame(buffer, ::webrtc::kVideoRotation_0, nowUs);
    const auto del0 = std::chrono::steady_clock::now();
    impl_->videoSource->DeliverFrame(frame);
    const auto delUs = std::chrono::duration_cast<std::chrono::microseconds>(
        std::chrono::steady_clock::now() - del0).count();
    static double convSum = 0, delSum = 0;
    static int tN = 0;
    convSum += static_cast<double>(convUs);
    delSum += static_cast<double>(delUs);
    if (++tN % 300 == 0) {
        std::fwprintf(stderr,
            L"[webrtc] frame timing conv=%.2fms deliver=%.2fms interval=%.1fms avg over %d\n",
            convSum / tN / 1000.0, delSum / tN / 1000.0,
            intN ? intSum / intN / 1000.0 : 0.0, tN);
        convSum = 0;
        delSum = 0;
        intSum = 0;
        intN = 0;
        tN = 0;
    }
}

void WebRtcTransport::setTargetResolution(int width, int height) {
    impl_->targetWidth.store(width, std::memory_order_relaxed);
    impl_->targetHeight.store(height, std::memory_order_relaxed);
}

void WebRtcTransport::setMaxBitrateBps(std::int64_t bitrateBps) {
    impl_->maxBitrateBps.store(bitrateBps, std::memory_order_relaxed);
    applyMaxBitrate();
}

void WebRtcTransport::applyMaxBitrate() {
    const std::int64_t bps =
        impl_->maxBitrateBps.load(std::memory_order_relaxed);
    if (bps < 0 || !impl_->videoSender) return;
    ::webrtc::RtpParameters params = impl_->videoSender->GetParameters();
    if (params.encodings.empty()) return;
    const int cap = static_cast<int>(bps);
    if (params.encodings[0].max_bitrate_bps.has_value() &&
        *params.encodings[0].max_bitrate_bps == cap) {
        return;
    }
    params.encodings[0].max_bitrate_bps = cap;
    const ::webrtc::RTCError err = impl_->videoSender->SetParameters(params);
    if (err.ok()) {
        std::fwprintf(stderr, L"[webrtc] maxBitrate=%lld bps\n",
                      static_cast<long long>(bps));
    } else {
        std::fwprintf(stderr, L"[webrtc] SetParameters(maxBitrate) failed: %hs\n",
                      err.message());
    }
}

void WebRtcTransport::pushAudio(const std::int16_t* pcm, std::uint32_t frames,
                                std::uint32_t channels,
                                std::uint32_t sampleRate) {
    if (!impl_ || !impl_->adm || !pcm) return;
    impl_->adm->deliverPcm(pcm, frames, channels, sampleRate);
}

void WebRtcTransport::close() {
    if (impl_) {
        if (impl_->pc) {
            impl_->pc->Close();
            impl_->pc = nullptr;
        }
        impl_->factory = nullptr;
        impl_->videoSender = nullptr;
        impl_->videoSource = nullptr;
        impl_->audioSource = nullptr;
        impl_->observer.reset();
        impl_->answerObserver = nullptr;
        impl_->setRemoteObserver = nullptr;
        impl_->setLocalObserver = nullptr;
    }
    active_ = false;
}

} // namespace boreal::webrtc
