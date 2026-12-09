package com.megaboreal.remote.domain.security;

import java.time.Instant;
import java.util.UUID;

public class PairingCredential {

    private final UUID id;
    private final String pinHash;
    private final Instant expiresAt;
    private int failedAttempts;
    private boolean consumed;

    public PairingCredential(String pinHash, Instant expiresAt) {
        this.id = UUID.randomUUID();
        this.pinHash = pinHash;
        this.expiresAt = expiresAt;
        this.failedAttempts = 0;
        this.consumed = false;
    }

    public UUID id() {
        return id;
    }

    public String pinHash() {
        return pinHash;
    }

    public Instant expiresAt() {
        return expiresAt;
    }

    public int failedAttempts() {
        return failedAttempts;
    }

    public boolean isExpired() {
        return Instant.now().isAfter(expiresAt);
    }

    public boolean isConsumed() {
        return consumed;
    }

    public boolean isUsable() {
        return !consumed && !isExpired();
    }

    public void registerFailedAttempt() {
        this.failedAttempts++;
    }

    public void consume() {
        this.consumed = true;
    }
}
