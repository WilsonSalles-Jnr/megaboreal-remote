package com.megaboreal.remote.web.controller;

import com.megaboreal.remote.application.ports.MediaEnginePort;
import com.megaboreal.remote.application.ports.SessionPort;
import com.megaboreal.remote.domain.media.StreamingConfiguration;
import com.megaboreal.remote.web.dto.SystemStatusDto;
import org.springframework.beans.factory.ObjectProvider;
import org.springframework.web.bind.annotation.GetMapping;
import org.springframework.web.bind.annotation.RequestMapping;
import org.springframework.web.bind.annotation.RestController;

@RestController
@RequestMapping("/api/v1")
public class SystemStatusController {

    private final ObjectProvider<SessionPort> sessionPort;
    private final ObjectProvider<MediaEnginePort> mediaEnginePort;

    public SystemStatusController(
            ObjectProvider<SessionPort> sessionPort,
            ObjectProvider<MediaEnginePort> mediaEnginePort) {
        this.sessionPort = sessionPort;
        this.mediaEnginePort = mediaEnginePort;
    }

    @GetMapping("/system/status")
    public SystemStatusDto status() {
        var port = sessionPort.getIfAvailable();
        var session = port != null ? port.currentSession().orElse(null) : null;

        var engine = mediaEnginePort.getIfAvailable();
        MediaEnginePort.MediaEngineStatus engineStatus = engine != null
                ? engine.status()
                : new MediaEnginePort.MediaEngineStatus(
                        com.megaboreal.remote.domain.media.MediaStatus.IDLE, false, false, null);

        var config = StreamingConfiguration.defaults1080p30();

        return SystemStatusDto.of(
                "READY",
                session != null ? session.status() : null,
                engineStatus.status(),
                engineStatus.video(),
                engineStatus.audio(),
                config.width() + "x" + config.height(),
                config.fps(),
                engineStatus.lastError());
    }

    @GetMapping("/health")
    public SystemStatusDto health() {
        return status();
    }
}
