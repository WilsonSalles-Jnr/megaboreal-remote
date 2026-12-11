package com.megaboreal.remote.web.websocket;

import tools.jackson.databind.JsonNode;
import tools.jackson.databind.ObjectMapper;
import com.megaboreal.remote.application.service.InputCommandService;
import com.megaboreal.remote.application.ports.MediaEnginePort;
import com.megaboreal.remote.application.ports.SessionPort;
import com.megaboreal.remote.domain.exception.DomainException;
import com.megaboreal.remote.domain.input.GamepadState;
import com.megaboreal.remote.domain.input.KeyCode;
import com.megaboreal.remote.domain.input.MouseButton;
import com.megaboreal.remote.domain.session.SessionId;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;
import org.springframework.web.socket.CloseStatus;
import org.springframework.web.socket.TextMessage;
import org.springframework.web.socket.WebSocketSession;
import org.springframework.web.socket.handler.TextWebSocketHandler;

import java.io.IOException;
import java.net.URI;
import java.util.ArrayList;
import java.util.List;
import java.util.Optional;

/**
 * Command channel at /ws/remote. Accepts only the message types defined in
 * the protocol spec; media never travels over this channel.
 */
public class RemoteWebSocketHandler extends TextWebSocketHandler {

    private static final Logger log = LoggerFactory.getLogger(RemoteWebSocketHandler.class);

    static final int MAX_MESSAGE_CHARS = 8 * 1024;
    static final int PROTOCOL_VERSION = 1;

    private final SessionPort sessions;
    private final InputCommandService inputCommands;
    private final SignalingRelay signaling;
    private final MediaEnginePort mediaEngine;
    private final ObjectMapper objectMapper;
    private final java.util.Map<SessionId, Long> gamepadMessages = new java.util.concurrent.ConcurrentHashMap<>();

    public RemoteWebSocketHandler(SessionPort sessions,
                                  InputCommandService inputCommands,
                                  SignalingRelay signaling,
                                  MediaEnginePort mediaEngine,
                                  ObjectMapper objectMapper) {
        this.sessions = sessions;
        this.inputCommands = inputCommands;
        this.signaling = signaling;
        this.mediaEngine = mediaEngine;
        this.objectMapper = objectMapper;
    }

    @Override
    public void afterConnectionEstablished(WebSocketSession session) {
        Optional<SessionId> sessionId = sessionIdFromUri(session.getUri());
        if (sessionId.isEmpty()
                || sessions.findById(sessionId.get())
                        .filter(s -> !s.isTerminal())
                        .isEmpty()) {
            log.warn("Rejecting WS connection with invalid session");
            closeQuietly(session, CloseStatus.POLICY_VIOLATION);
            return;
        }
        sessions.markConnecting(sessionId.get());
        session.getAttributes().put("sessionId", sessionId.get());
        signaling.attach(sessionId.get(), session);
        sendError(session, "SESSION_STATUS", "connected");
        log.info("Control channel connected for session {}", sessionId.get());
    }

    @Override
    protected void handleTextMessage(WebSocketSession session, TextMessage message) {
        SessionId sessionId = (SessionId) session.getAttributes().get("sessionId");
        if (sessionId == null) {
            closeQuietly(session, CloseStatus.POLICY_VIOLATION);
            return;
        }
        String payload = message.getPayload();
        if (payload.length() > MAX_MESSAGE_CHARS) {
            sendError(session, "ERROR", "message too large");
            return;
        }
        try {
            dispatch(session, sessionId, objectMapper.readTree(payload));
        } catch (DomainException e) {
            log.info("WS DomainException: {}", e.getMessage());
            sendError(session, "ERROR", e.getMessage());
        } catch (Exception e) {
            log.warn("Malformed WS message", e);
            sendError(session, "ERROR", "invalid message");
        }
    }

    private void dispatch(WebSocketSession session, SessionId sessionId, JsonNode msg) {
        int version = msg.path("version").asInt(-1);
        if (version != PROTOCOL_VERSION) {
            throw new DomainException("unsupported protocol version");
        }
        String claimed = msg.path("sessionId").asText(null);
        if (claimed == null || !claimed.equals(sessionId.toString())) {
            throw new DomainException("sessionId mismatch");
        }
        String type = msg.path("type").asText(null);
        JsonNode body = msg.path("payload");
        if (type != null && (type.startsWith("MOUSE") || type.equals("KEYBOARD")
                || type.equals("SCROLL"))) {
            log.info("INPUT {} session={} body={}", type, sessionId, body);
        } else if ("GAMEPAD_STATE".equals(type)) {
            long count = gamepadMessages.merge(sessionId, 1L, Long::sum);
            if (count == 1 || count % 120 == 0) {
                log.info("GAMEPAD_STATE session={} count={} axes={} buttons={}",
                        sessionId, count,
                        body.path("axes").toString(), body.path("buttons").toString());
            }
        }

        switch (type == null ? "" : type) {
            case "MOUSE_MOVE" -> inputCommands.moveMouse(
                    sessionId, finite(body, "deltaX"), finite(body, "deltaY"));
            case "MOUSE_BUTTON" -> inputCommands.mouseButton(
                    sessionId,
                    MouseButton.valueOf(body.path("button").asText("")),
                    body.path("pressed").asBoolean());
            case "KEYBOARD" -> inputCommands.key(
                    sessionId,
                    KeyCode.valueOf(body.path("key").asText("")),
                    body.path("pressed").asBoolean());
            case "SCROLL" -> inputCommands.scroll(
                    sessionId, finite(body, "deltaX"), finite(body, "deltaY"));
            case "GAMEPAD_STATE" -> inputCommands.gamepadState(sessionId, gamepadState(body));
            case "RELEASE_ALL" -> inputCommands.releaseAll(sessionId);
            case "WEBRTC_SIGNAL" -> signaling.toEngine(body);
            case "SET_RESOLUTION" -> {
                int w = body.path("width").asInt(0);
                int h = body.path("height").asInt(0);
                long bitrate = body.path("videoBitrate").asLong(0);
                if (w <= 0 || h <= 0 || w > 7680 || h > 4320
                        || w % 2 != 0 || h % 2 != 0
                        || bitrate < 0 || bitrate > 100_000_000L) {
                    throw new DomainException("invalid resolution");
                }
                mediaEngine.setResolution(w, h, bitrate);
            }
            case "SET_AUDIO_ENABLED" -> mediaEngine.setAudioEnabled(
                    body.path("enabled").asBoolean(true));
            default -> throw new DomainException("unknown message type");
        }
    }

    private static double finite(JsonNode body, String field) {
        double value = body.path(field).asDouble(Double.NaN);
        if (!Double.isFinite(value)) {
            throw new DomainException("invalid numeric value for " + field);
        }
        return value;
    }

    private static GamepadState gamepadState(JsonNode body) {
        List<Float> axes = floatArray(body.path("axes"), 16);
        List<Float> buttons = floatArray(body.path("buttons"), 32);
        JsonNode sampled = body.path("sampledAtMillis");
        long sampledAt = sampled.isNumber()
                ? Math.max(0, sampled.asLong()) : System.currentTimeMillis();
        return new GamepadState(
                Math.max(0, body.path("gamepadIndex").asInt(0)),
                axes,
                buttons,
                sampledAt);
    }

    private static List<Float> floatArray(JsonNode node, int maxSize) {
        List<Float> values = new ArrayList<>();
        if (!node.isArray()) {
            return values;
        }
        for (JsonNode item : node) {
            if (values.size() >= maxSize) {
                break;
            }
            if (!item.isNumber()) {
                throw new DomainException("invalid gamepad numeric value");
            }
            float value = item.floatValue();
            if (!Float.isFinite(value)) {
                throw new DomainException("invalid gamepad numeric value");
            }
            values.add(value);
        }
        return values;
    }

    @Override
    public void afterConnectionClosed(WebSocketSession session, CloseStatus status) {
        SessionId sessionId = (SessionId) session.getAttributes().get("sessionId");
        if (sessionId != null) {
            inputCommands.releaseAll(sessionId);
            sessions.closeSession(sessionId);
            signaling.detach(sessionId);
            gamepadMessages.remove(sessionId);
            log.info("Control channel closed for session {}", sessionId);
        }
    }

    @Override
    public void handleTransportError(WebSocketSession session, Throwable exception) {
        log.warn("WS transport error", exception);
        closeQuietly(session, CloseStatus.SERVER_ERROR);
    }

    private void sendError(WebSocketSession session, String type, String detail) {
        try {
            session.sendMessage(new TextMessage(
                    "{\"version\":1,\"type\":\"" + type + "\",\"payload\":{\"detail\":\""
                            + detail.replace("\"", "'") + "\"}}"));
        } catch (IOException e) {
            log.debug("Failed to send WS error", e);
        }
    }

    private static void closeQuietly(WebSocketSession session, CloseStatus status) {
        try {
            session.close(status);
        } catch (IOException ignored) {
        }
    }

    private static Optional<SessionId> sessionIdFromUri(URI uri) {
        if (uri == null || uri.getQuery() == null) {
            return Optional.empty();
        }
        for (String pair : uri.getQuery().split("&")) {
            int idx = pair.indexOf('=');
            if (idx > 0 && pair.substring(0, idx).equals("sessionId")) {
                try {
                    return Optional.of(SessionId.parse(pair.substring(idx + 1)));
                } catch (IllegalArgumentException e) {
                    return Optional.empty();
                }
            }
        }
        return Optional.empty();
    }
}
