package com.megaboreal.remote.web.controller;

import com.megaboreal.remote.application.ports.SessionPort;
import com.megaboreal.remote.domain.device.DeviceId;
import com.megaboreal.remote.domain.exception.DomainException;
import com.megaboreal.remote.web.dto.SessionResponse;
import org.springframework.http.HttpStatus;
import org.springframework.http.ResponseEntity;
import org.springframework.web.bind.annotation.DeleteMapping;
import org.springframework.web.bind.annotation.PostMapping;
import org.springframework.web.bind.annotation.RequestMapping;
import org.springframework.web.bind.annotation.RestController;

/**
 * Session lifecycle endpoints. Device authentication via pairing is Phase 6;
 * until then sessions are created without credentials (LAN-only, temporary).
 */
@RestController
@RequestMapping("/api/v1/sessions")
public class SessionController {

    private final SessionPort sessions;

    public SessionController(SessionPort sessions) {
        this.sessions = sessions;
    }

    @PostMapping
    public ResponseEntity<SessionResponse> create() {
        try {
            var session = sessions.createSession(DeviceId.generate());
            return ResponseEntity.status(HttpStatus.CREATED).body(SessionResponse.of(session));
        } catch (DomainException e) {
            return ResponseEntity.status(HttpStatus.CONFLICT)
                    .body(new SessionResponse(null, e.getMessage()));
        }
    }

    @DeleteMapping("/current")
    public ResponseEntity<Void> closeCurrent() {
        sessions.currentSession().ifPresent(s -> sessions.closeSession(s.id()));
        return ResponseEntity.noContent().build();
    }
}
