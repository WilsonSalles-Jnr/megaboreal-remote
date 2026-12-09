package com.megaboreal.remote.domain.session;

import com.megaboreal.remote.domain.device.DeviceId;

import java.time.Instant;

public class RemoteSession {

    private final SessionId id;
    private final DeviceId deviceId;
    private SessionStatus status;
    private final Instant createdAt;
    private Instant updatedAt;

    public RemoteSession(SessionId id, DeviceId deviceId) {
        this.id = id;
        this.deviceId = deviceId;
        this.status = SessionStatus.CREATED;
        this.createdAt = Instant.now();
        this.updatedAt = this.createdAt;
    }

    public SessionId id() {
        return id;
    }

    public DeviceId deviceId() {
        return deviceId;
    }

    public SessionStatus status() {
        return status;
    }

    public Instant createdAt() {
        return createdAt;
    }

    public Instant updatedAt() {
        return updatedAt;
    }

    public void transitionTo(SessionStatus newStatus) {
        if (!status.canTransitionTo(newStatus)) {
            throw new IllegalStateException(
                    "Invalid session transition: " + status + " -> " + newStatus);
        }
        this.status = newStatus;
        this.updatedAt = Instant.now();
    }

    public boolean isActive() {
        return status == SessionStatus.STREAMING || status == SessionStatus.RECONNECTING;
    }

    public boolean isTerminal() {
        return status == SessionStatus.CLOSED || status == SessionStatus.FAILED;
    }
}
