package com.megaboreal.remote.domain.session;

import java.util.UUID;

public record SessionId(UUID value) {

    public static SessionId generate() {
        return new SessionId(UUID.randomUUID());
    }

    public SessionId {
        if (value == null) {
            throw new IllegalArgumentException("SessionId value must not be null");
        }
    }

    @Override
    public String toString() {
        return value.toString();
    }
}
