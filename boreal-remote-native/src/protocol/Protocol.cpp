#include "protocol/Protocol.h"

#include <nlohmann/json.hpp>

namespace boreal::protocol {
namespace {

MessageType typeFromString(const std::string& s) {
    if (s == "START_STREAM") return MessageType::kStartStream;
    if (s == "STOP_STREAM") return MessageType::kStopStream;
    if (s == "RESTART_STREAM") return MessageType::kRestartStream;
    if (s == "SET_BITRATE") return MessageType::kSetBitrate;
    if (s == "SET_RESOLUTION") return MessageType::kSetResolution;
    if (s == "SET_AUDIO_ENABLED") return MessageType::kSetAudioEnabled;
    if (s == "GET_STATUS") return MessageType::kGetStatus;
    if (s == "SHUTDOWN") return MessageType::kShutdown;
    if (s == "SIGNAL") return MessageType::kSignal;
    return MessageType::kUnknown;
}

} // namespace

bool parseCommand(const std::string& json, MessageType& type, StartStreamParams& params,
                  std::string& requestId, std::string& error) {
    nlohmann::json msg;
    try {
        msg = nlohmann::json::parse(json);
    } catch (const nlohmann::json::exception& e) {
        error = std::string("invalid JSON: ") + e.what();
        return false;
    }

    if (!msg.is_object()) {
        error = "message must be a JSON object";
        return false;
    }

    const int version = msg.value("protocolVersion", -1);
    if (version != kProtocolVersion) {
        error = "unsupported protocolVersion";
        return false;
    }

    requestId = msg.value("requestId", "");
    const std::string typeStr = msg.value("type", "");
    type = typeFromString(typeStr);
    if (type == MessageType::kUnknown) {
        error = "unknown message type: " + typeStr;
        return false;
    }

    if (msg.contains("payload") && msg["payload"].is_object()) {
        const auto& p = msg["payload"];
        params.width = p.value("width", params.width);
        params.height = p.value("height", params.height);
        params.fps = p.value("fps", params.fps);
        params.videoCodec = p.value("videoCodec", params.videoCodec);
        if (p.contains("videoBitrate")) {
            params.videoBitrate = p.value("videoBitrate", params.videoBitrate);
            params.hasVideoBitrate = true;
        }
        params.audioEnabled = p.value("audioEnabled", params.audioEnabled);
        params.audioCodec = p.value("audioCodec", params.audioCodec);
        params.audioChannels = p.value("audioChannels", params.audioChannels);
        params.audioSampleRate = p.value("audioSampleRate", params.audioSampleRate);
    }
    if (type == MessageType::kSignal && msg.contains("payload")) {
        params.signalJson = msg["payload"].dump();
    }
    return true;
}

std::string makeStatusMessage(const std::string& requestId, const EngineStatus& status) {
    nlohmann::json msg;
    msg["protocolVersion"] = kProtocolVersion;
    msg["requestId"] = requestId;
    msg["type"] = "ENGINE_STATUS";
    msg["payload"] = {
        {"status", status.state},
        {"video", status.video},
        {"audio", status.audio},
        {"captureFps", status.captureFps},
        {"encodedFps", status.encodedFps},
        {"videoBitrate", status.videoBitrateBps},
        {"lastError", status.lastError},
    };
    return msg.dump();
}

std::string makeErrorMessage(const std::string& requestId, const std::string& error) {
    nlohmann::json msg;
    msg["protocolVersion"] = kProtocolVersion;
    msg["requestId"] = requestId;
    msg["type"] = "ERROR";
    msg["payload"] = {{"error", error}};
    return msg.dump();
}

std::string makeWebRtcEvent(const std::string& kind, const std::string& sdp,
                            const std::string& candidate, const std::string& sdpMid,
                            int sdpMLineIndex) {
    nlohmann::json msg;
    msg["protocolVersion"] = kProtocolVersion;
    msg["requestId"] = "";
    msg["type"] = "WEBRTC_EVENT";
    nlohmann::json payload;
    payload["kind"] = kind;
    if (!sdp.empty()) payload["sdp"] = sdp;
    if (!candidate.empty()) {
        payload["candidate"] = candidate;
        if (!sdpMid.empty()) payload["sdpMid"] = sdpMid;
        if (sdpMLineIndex >= 0) payload["sdpMLineIndex"] = sdpMLineIndex;
    }
    if (kind == "FAILED") payload["detail"] = sdp; // reuse sdp field for detail
    msg["payload"] = payload;
    return msg.dump();
}

} // namespace boreal::protocol
