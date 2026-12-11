package com.megaboreal.remote.web.websocket;

import tools.jackson.databind.ObjectMapper;
import com.megaboreal.remote.application.ports.MediaEnginePort;
import com.megaboreal.remote.application.ports.SessionPort;
import com.megaboreal.remote.application.service.InputCommandService;
import org.springframework.context.annotation.Bean;
import org.springframework.context.annotation.Configuration;
import org.springframework.web.socket.config.annotation.EnableWebSocket;
import org.springframework.web.socket.config.annotation.WebSocketConfigurer;
import org.springframework.web.socket.config.annotation.WebSocketHandlerRegistry;

@Configuration
@EnableWebSocket
public class WebSocketConfig implements WebSocketConfigurer {

    private final SessionPort sessions;
    private final InputCommandService inputCommands;
    private final MediaEnginePort mediaEngine;
    private final ObjectMapper objectMapper;

    public WebSocketConfig(SessionPort sessions,
                           InputCommandService inputCommands,
                           MediaEnginePort mediaEngine,
                           ObjectMapper objectMapper) {
        this.sessions = sessions;
        this.inputCommands = inputCommands;
        this.mediaEngine = mediaEngine;
        this.objectMapper = objectMapper;
    }

    @Bean
    public SignalingRelay signalingRelay() {
        return new SignalingRelay(mediaEngine, objectMapper);
    }

    @Override
    public void registerWebSocketHandlers(WebSocketHandlerRegistry registry) {
        // TODO(phase-6): replace wildcard origin with strict Origin validation.
        registry.addHandler(new RemoteWebSocketHandler(
                        sessions, inputCommands, signalingRelay(), mediaEngine, objectMapper),
                "/ws/remote")
                .setAllowedOriginPatterns("*");
    }
}
