package com.megaboreal.remote.web.websocket;

import tools.jackson.databind.JsonNode;
import tools.jackson.databind.ObjectMapper;
import tools.jackson.databind.node.ObjectNode;
import com.megaboreal.remote.application.ports.MediaEnginePort;
import com.megaboreal.remote.domain.media.WebRtcSignal;
import com.megaboreal.remote.domain.session.SessionId;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;
import org.springframework.web.socket.BinaryMessage;
import org.springframework.web.socket.TextMessage;
import org.springframework.web.socket.WebSocketSession;

import java.io.IOException;
import java.util.Base64;
import java.util.Map;
import java.util.concurrent.ConcurrentHashMap;

/**
 * Relays WebRTC signaling (SDP offers/answers, trickle ICE) between the
 * remote browser and the native media engine over the /ws/remote channel.
 * Media never travels here — only SDP and ICE candidates.
 */
public class SignalingRelay {

    private static final Logger log = LoggerFactory.getLogger(SignalingRelay.class);

    private final MediaEnginePort mediaEngine;
    private final ObjectMapper mapper;
    private final Map<SessionId, WebSocketSession> clients = new ConcurrentHashMap<>();

    public SignalingRelay(MediaEnginePort mediaEngine, ObjectMapper mapper) {
        this.mediaEngine = mediaEngine;
        this.mapper = mapper;
        mediaEngine.setSignalListener(this::dispatchEngineSignal);
        // DEV-ONLY MJPEG path: forwards JPEG frames as binary WS messages.
        mediaEngine.setFrameListener(this::dispatchFrame);
    }

    public void attach(SessionId sessionId, WebSocketSession session) {
        clients.put(sessionId, session);
    }

    public void detach(SessionId sessionId) {
        clients.remove(sessionId);
    }

    /** Client -> engine. Expects payload {kind, sdp?, candidate?, sdpMid?, sdpMLineIndex?}. */
    public void toEngine(JsonNode payload) {
        String kind = payload.path("kind").asText("");
        WebRtcSignal signal = new WebRtcSignal(
                kind,
                payload.path("sdp").asText(null),
                payload.path("candidate").asText(null),
                payload.path("sdpMid").asText(null),
                payload.hasNonNull("sdpMLineIndex")
                        ? payload.path("sdpMLineIndex").asInt() : null);
        mediaEngine.sendSignal(signal);
    }

    /** Engine -> client. Routes to the single active control session. */
    private void dispatchEngineSignal(WebRtcSignal signal) {
        WebSocketSession session = clients.values().stream().findFirst().orElse(null);
        if (session == null || !session.isOpen()) {
            log.debug("Dropping engine signal, no client connected");
            return;
        }
        try {
            ObjectNode payload = mapper.createObjectNode();
            payload.put("kind", signal.kind());
            if (signal.sdp() != null) payload.put("sdp", signal.sdp());
            if (signal.candidate() != null) payload.put("candidate", signal.candidate());
            if (signal.sdpMid() != null) payload.put("sdpMid", signal.sdpMid());
            if (signal.sdpMLineIndex() != null) {
                payload.put("sdpMLineIndex", signal.sdpMLineIndex());
            }
            ObjectNode msg = mapper.createObjectNode();
            msg.put("version", 1);
            msg.put("type", "WEBRTC_SIGNAL");
            msg.set("payload", payload);
            synchronized (session) {
                session.sendMessage(new TextMessage(mapper.writeValueAsString(msg)));
            }
        } catch (IOException | RuntimeException e) {
            log.warn("Failed to relay engine signal to client", e);
        }
    }

    /** DEV-ONLY: base64 JPEG frame -> binary WS message to the client. */
    private void dispatchFrame(String base64Jpeg) {
        WebSocketSession session = clients.values().stream().findFirst().orElse(null);
        if (session == null || !session.isOpen()) return;
        try {
            byte[] jpeg = Base64.getDecoder().decode(base64Jpeg);
            synchronized (session) {
                session.sendMessage(new BinaryMessage(jpeg));
            }
        } catch (IOException | RuntimeException e) {
            log.debug("Failed to relay frame: {}", e.getMessage());
        }
    }
}
