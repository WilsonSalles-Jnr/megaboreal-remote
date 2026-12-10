package com.megaboreal.remote.web.websocket;

import tools.jackson.databind.JsonNode;
import tools.jackson.databind.ObjectMapper;
import com.megaboreal.remote.application.service.InputCommandService;
import com.megaboreal.remote.application.ports.SessionPort;
import com.megaboreal.remote.domain.exception.DomainException;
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
    private final ObjectMapper objectMapper;

    public RemoteWebSocketHandler(SessionPort sessions,
                                  InputCommandService inputCommands,
                                  SignalingRelay signaling,
                                  ObjectMapper objectMapper) {
        this.sessions = sessions;
        this.inputCommands = inputCommands;
        this.signaling = signaling;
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
            case "GAMEPAD_STATE" -> { /* telemetry only; nothing to dispatch */ }
            case "RELEASE_ALL" -> inputCommands.releaseAll(sessionId);
            case "WEBRTC_SIGNAL" -> signaling.toEngine(body);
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

    @Override
    public void afterConnectionClosed(WebSocketSession session, CloseStatus status) {
        SessionId sessionId = (SessionId) session.getAttributes().get("sessionId");
        if (sessionId != null) {
            inputCommands.releaseAll(sessionId);
            sessions.closeSession(sessionId);
            signaling.detach(sessionId);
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
