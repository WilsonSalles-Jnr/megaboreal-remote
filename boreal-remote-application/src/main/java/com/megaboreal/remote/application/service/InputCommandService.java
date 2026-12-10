package com.megaboreal.remote.application.service;

import com.megaboreal.remote.application.ports.InputAutomationPort;
import com.megaboreal.remote.application.ports.SessionPort;
import com.megaboreal.remote.domain.exception.DomainException;
import com.megaboreal.remote.domain.input.KeyCode;
import com.megaboreal.remote.domain.input.MouseButton;
import com.megaboreal.remote.domain.session.RemoteSession;
import com.megaboreal.remote.domain.session.SessionId;
import com.megaboreal.remote.domain.session.SessionStatus;
import java.util.Map;
import java.util.Set;
import java.util.concurrent.ConcurrentHashMap;
import java.util.concurrent.atomic.AtomicInteger;

/**
 * Orchestrates remote input commands: validates the session, enforces the
 * per-session event rate limit and delegates to {@link InputAutomationPort}.
 */
public class InputCommandService {

    private static final Set<SessionStatus> INPUT_ALLOWED = Set.of(
            SessionStatus.CONNECTING,
            SessionStatus.STREAMING,
            SessionStatus.RECONNECTING);

    private final InputAutomationPort input;
    private final SessionPort sessions;
    private final int maxEventsPerSecond;

    private final Map<SessionId, Window> windows = new ConcurrentHashMap<>();

    public InputCommandService(InputAutomationPort input, SessionPort sessions, int maxEventsPerSecond) {
        this.input = input;
        this.sessions = sessions;
        this.maxEventsPerSecond = maxEventsPerSecond;
    }

    public void moveMouse(SessionId sessionId, double deltaX, double deltaY) {
        requireActiveSession(sessionId);
        requireRate(sessionId);
        input.moveMouse(deltaX, deltaY);
    }

    public void mouseButton(SessionId sessionId, MouseButton button, boolean pressed) {
        requireActiveSession(sessionId);
        requireRate(sessionId);
        input.mouseButton(button, pressed);
    }

    public void key(SessionId sessionId, KeyCode key, boolean pressed) {
        requireActiveSession(sessionId);
        requireRate(sessionId);
        input.key(key, pressed);
    }

    public void scroll(SessionId sessionId, double deltaX, double deltaY) {
        requireActiveSession(sessionId);
        requireRate(sessionId);
        input.scroll(deltaX, deltaY);
    }

    public void releaseAll(SessionId sessionId) {
        input.releaseAll();
    }

    private void requireActiveSession(SessionId sessionId) {
        RemoteSession session = sessions.findById(sessionId)
                .orElseThrow(() -> new DomainException("Unknown session"));
        if (!INPUT_ALLOWED.contains(session.status())) {
            throw new DomainException("Session is not accepting input");
        }
    }

    private void requireRate(SessionId sessionId) {
        Window window = windows.computeIfAbsent(sessionId, id -> new Window());
        if (!window.tryConsume()) {
            throw new DomainException("Rate limit exceeded");
        }
    }

    /** Fixed one-second window counter per session. */
    private class Window {
        private final AtomicInteger count = new AtomicInteger();
        private volatile long windowStart = System.currentTimeMillis();

        boolean tryConsume() {
            long now = System.currentTimeMillis();
            if (now - windowStart >= 1000) {
                windowStart = now;
                count.set(0);
            }
            return count.incrementAndGet() <= maxEventsPerSecond;
        }
    }
}
