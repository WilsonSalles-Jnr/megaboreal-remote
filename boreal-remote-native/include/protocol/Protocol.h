#pragma once

#include <cstdint>
#include <string>

namespace boreal::protocol {

inline constexpr int kProtocolVersion = 1;

// Control-plane message types exchanged over \\.\pipe\boreal-remote-media.
// Media (video/audio samples) NEVER travels on this channel.
enum class MessageType {
    kStartStream,
    kStopStream,
    kRestartStream,
    kSetBitrate,
    kSetResolution,
    kSetAudioEnabled,
    kGetStatus,
    kShutdown,
    kSignal,        // WebRTC signaling: SDP offer/answer, trickle ICE
    kEngineStatus,
    kWebRtcEvent,   // engine -> Java: ANSWER, ICE candidate, FAILED
    kError,
    kUnknown
};

struct StartStreamParams {
    int width = 1920;
    int height = 1080;
    int fps = 30;
    std::string videoCodec = "H264";
    std::uint64_t videoBitrate = 6'000'000;
    bool audioEnabled = true;
    std::string audioCodec = "OPUS";
    int audioChannels = 2;
    int audioSampleRate = 48'000;
    // True when the payload explicitly carried videoBitrate (vs. the default).
    bool hasVideoBitrate = false;
    // For kSignal only: raw JSON payload (kind/sdp/candidate/sdpMid/sdpMLineIndex).
    std::string signalJson;
};

struct EngineStatus {
    std::string state = "IDLE";   // IDLE|STARTING|RUNNING|STOPPING|STOPPED|FAILED
    bool video = false;
    bool audio = false;
    double captureFps = 0.0;
    double encodedFps = 0.0;
    std::uint64_t videoBitrateBps = 0;
    std::string lastError;
};

// Parses a newline-delimited JSON command. Returns false on malformed input.
bool parseCommand(const std::string& json, MessageType& type, StartStreamParams& params,
                  std::string& requestId, std::string& error);

std::string makeStatusMessage(const std::string& requestId, const EngineStatus& status);
std::string makeErrorMessage(const std::string& requestId, const std::string& error);

// Engine -> Java WebRTC event. kind is "ANSWER" | "ICE" | "FAILED".
// sdp is used for ANSWER; candidate/sdpMid/sdpMLineIndex for ICE.
std::string makeWebRtcEvent(const std::string& kind, const std::string& sdp,
                            const std::string& candidate, const std::string& sdpMid,
                            int sdpMLineIndex);

} // namespace boreal::protocol
