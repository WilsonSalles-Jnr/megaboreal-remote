package com.megaboreal.remote.application.ports;

import com.megaboreal.remote.domain.device.DeviceId;
import com.megaboreal.remote.domain.session.RemoteSession;
import com.megaboreal.remote.domain.session.SessionId;

import java.util.Optional;

public interface SessionPort {

    Optional<RemoteSession> currentSession();

    /**
     * Creates a session for an authorized device. Implementations must enforce
     * the single-controller-session rule.
     */
    RemoteSession createSession(DeviceId deviceId);

    void closeSession(SessionId sessionId);

    void releaseAllInputs(SessionId sessionId);
}
