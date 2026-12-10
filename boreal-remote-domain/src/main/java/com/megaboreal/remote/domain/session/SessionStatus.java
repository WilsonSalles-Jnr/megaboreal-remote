package com.megaboreal.remote.domain.session;

import java.util.EnumSet;
import java.util.Map;
import java.util.Set;

public enum SessionStatus {
    CREATED,
    AUTHENTICATED,
    CONNECTING,
    STREAMING,
    RECONNECTING,
    CLOSING,
    CLOSED,
    FAILED;

    private static final Map<SessionStatus, Set<SessionStatus>> TRANSITIONS = Map.of(
            CREATED, EnumSet.of(AUTHENTICATED, FAILED),
            AUTHENTICATED, EnumSet.of(CONNECTING, CLOSING, FAILED),
            CONNECTING, EnumSet.of(STREAMING, CLOSING, FAILED),
            STREAMING, EnumSet.of(RECONNECTING, CLOSING, FAILED),
            RECONNECTING, EnumSet.of(STREAMING, CLOSING, FAILED),
            CLOSING, EnumSet.of(CLOSED, FAILED),
            CLOSED, EnumSet.noneOf(SessionStatus.class),
            FAILED, EnumSet.noneOf(SessionStatus.class)
    );

    public boolean canTransitionTo(SessionStatus target) {
        return TRANSITIONS.get(this).contains(target);
    }
}
