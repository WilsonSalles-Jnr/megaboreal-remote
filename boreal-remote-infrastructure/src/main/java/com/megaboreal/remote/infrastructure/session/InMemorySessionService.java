package com.megaboreal.remote.infrastructure.session;

import com.megaboreal.remote.application.ports.GamepadAutomationPort;
import com.megaboreal.remote.application.ports.InputAutomationPort;
import com.megaboreal.remote.application.ports.SessionPort;
import com.megaboreal.remote.domain.device.DeviceId;
import com.megaboreal.remote.domain.exception.DomainException;
import com.megaboreal.remote.domain.session.RemoteSession;
import com.megaboreal.remote.domain.session.SessionId;
import com.megaboreal.remote.domain.session.SessionStatus;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;

import java.util.Map;
import java.util.Optional;
import java.util.concurrent.ConcurrentHashMap;

/**
 * In-memory session registry enforcing the single-controller-session rule.
 * Device authorization via pairing arrives in Phase 6; until then any caller
 * can create the single session (LAN-only, temporary).
 */
public class InMemorySessionService implements SessionPort {

    private static final Logger log = LoggerFactory.getLogger(InMemorySessionService.class);

    private final Map<SessionId, RemoteSession> sessions = new ConcurrentHashMap<>();
    private final InputAutomationPort inputAutomation;
    private final GamepadAutomationPort gamepadAutomation;
    private final int maxControllerSessions;

    public InMemorySessionService(InputAutomationPort inputAutomation,
                                  GamepadAutomationPort gamepadAutomation,
                                  int maxControllerSessions) {
        this.inputAutomation = inputAutomation;
        this.gamepadAutomation = gamepadAutomation;
        this.maxControllerSessions = maxControllerSessions;
    }

    @Override
    public Optional<RemoteSession> currentSession() {
        return sessions.values().stream()
                .filter(s -> !s.isTerminal())
                .findFirst();
    }

    @Override
    public synchronized RemoteSession createSession(DeviceId deviceId) {
        long active = sessions.values().stream().filter(s -> !s.isTerminal()).count();
        if (active >= maxControllerSessions) {
            throw new DomainException("SESSION_BUSY");
        }
        RemoteSession session = new RemoteSession(SessionId.generate(), deviceId);
        // Temporary until Phase 6 pairing: the device is implicitly authorized.
        session.transitionTo(SessionStatus.AUTHENTICATED);
        sessions.put(session.id(), session);
        log.info("Session {} created for device {}", session.id(), deviceId);
        return session;
    }

    @Override
    public synchronized void closeSession(SessionId sessionId) {
        RemoteSession session = sessions.get(sessionId);
        if (session == null || session.isTerminal()) {
            return;
        }
        try {
            if (session.status().canTransitionTo(SessionStatus.CLOSING)) {
                session.transitionTo(SessionStatus.CLOSING);
            }
        } finally {
            inputAutomation.releaseAll();
            gamepadAutomation.releaseAll();
            if (session.status().canTransitionTo(SessionStatus.CLOSED)) {
                session.transitionTo(SessionStatus.CLOSED);
            }
            log.info("Session {} closed", sessionId);
        }
    }

    @Override
    public void releaseAllInputs(SessionId sessionId) {
        inputAutomation.releaseAll();
        gamepadAutomation.releaseAll();
    }

    @Override
    public Optional<RemoteSession> findById(SessionId sessionId) {
        return Optional.ofNullable(sessions.get(sessionId));
    }

    @Override
    public void markConnecting(SessionId sessionId) {
        RemoteSession session = sessions.get(sessionId);
        if (session != null
                && session.status() == SessionStatus.AUTHENTICATED
                && session.status().canTransitionTo(SessionStatus.CONNECTING)) {
            session.transitionTo(SessionStatus.CONNECTING);
        }
    }
}
