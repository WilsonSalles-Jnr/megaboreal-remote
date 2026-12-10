package com.megaboreal.remote.web.dto;

import com.megaboreal.remote.domain.session.RemoteSession;

public record SessionResponse(String sessionId, String status) {

    public static SessionResponse of(RemoteSession session) {
        return new SessionResponse(session.id().toString(), session.status().name());
    }
}
