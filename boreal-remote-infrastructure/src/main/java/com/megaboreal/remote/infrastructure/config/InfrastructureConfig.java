package com.megaboreal.remote.infrastructure.config;

import com.megaboreal.remote.application.ports.ApplicationLauncherPort;
import com.megaboreal.remote.application.ports.GamepadAutomationPort;
import com.megaboreal.remote.application.ports.InputAutomationPort;
import com.megaboreal.remote.application.ports.SessionPort;
import com.megaboreal.remote.application.ports.MediaEnginePort;
import com.megaboreal.remote.application.service.InputCommandService;
import com.megaboreal.remote.infrastructure.media.NamedPipeMediaEngineAdapter;
import com.megaboreal.remote.infrastructure.session.InMemorySessionService;
import com.megaboreal.remote.infrastructure.windows.input.JnaSendInputAdapter;
import com.megaboreal.remote.infrastructure.windows.gamepad.NoopGamepadAdapter;
import com.megaboreal.remote.infrastructure.windows.gamepad.ViGEmX360GamepadAdapter;
import com.megaboreal.remote.infrastructure.windows.process.ConfigApplicationLauncher;
import com.megaboreal.remote.domain.exception.DomainException;
import com.megaboreal.remote.domain.media.StreamingConfiguration;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;
import org.springframework.boot.ApplicationRunner;
import org.springframework.boot.context.properties.EnableConfigurationProperties;
import org.springframework.context.annotation.Bean;
import org.springframework.context.annotation.Configuration;

@Configuration
@EnableConfigurationProperties(BorealProperties.class)
public class InfrastructureConfig {

    private static final Logger log = LoggerFactory.getLogger(InfrastructureConfig.class);

    /**
     * Prepares the media engine at startup. Until WebRTC transport lands
     * (Phase 5), the engine captures and encodes in the background so the
     * pipeline can be validated via /api/v1/system/status. If the native
     * executable is not built yet, the host continues without it.
     */
    @Bean
    public ApplicationRunner mediaEngineAutoStart(MediaEnginePort mediaEnginePort,
                                                  BorealProperties properties) {
        return args -> {
            var streaming = properties.getStreaming();
            try {
                mediaEnginePort.start(new StreamingConfiguration(
                        streaming.getWidth(), streaming.getHeight(), streaming.getFps(),
                        com.megaboreal.remote.domain.media.VideoCodec.valueOf(
                                streaming.getVideoCodec()),
                        streaming.getVideoBitrate(),
                        streaming.isAudioEnabled(),
                        streaming.isAudioEnabled()
                                ? com.megaboreal.remote.domain.media.AudioCodec.valueOf(
                                        streaming.getAudioCodec())
                                : null,
                        streaming.getAudioChannels(),
                        streaming.getAudioSampleRate()));
                log.info("Media engine streaming started ({}x{}@{}fps)",
                        streaming.getWidth(), streaming.getHeight(), streaming.getFps());
            } catch (DomainException e) {
                log.warn("Media engine unavailable: {}", e.getMessage());
            }
        };
    }

    @Bean
    public InputAutomationPort inputAutomationPort() {
        return new JnaSendInputAdapter();
    }

    @Bean(destroyMethod = "close")
    public GamepadAutomationPort gamepadAutomationPort(BorealProperties properties) {
        String mode = properties.getGamepad().getMode();
        if ("disabled".equalsIgnoreCase(mode) || "none".equalsIgnoreCase(mode)) {
            return new NoopGamepadAdapter();
        }
        if ("vigem-x360".equalsIgnoreCase(mode)) {
            return new ViGEmX360GamepadAdapter(properties.getGamepad().getLibrary());
        }
        log.warn("Unknown gamepad mode '{}'; virtual controller disabled", mode);
        return new NoopGamepadAdapter();
    }

    @Bean
    public SessionPort sessionPort(InputAutomationPort inputAutomationPort,
                                   GamepadAutomationPort gamepadAutomationPort,
                                   BorealProperties properties) {
        return new InMemorySessionService(
                inputAutomationPort, gamepadAutomationPort,
                properties.getSession().getMaxControllerSessions());
    }

    @Bean
    public ApplicationLauncherPort applicationLauncherPort(BorealProperties properties) {
        return new ConfigApplicationLauncher(properties);
    }

    @Bean(destroyMethod = "close")
    public MediaEnginePort mediaEnginePort(BorealProperties properties) {
        return new NamedPipeMediaEngineAdapter(properties);
    }

    @Bean
    public InputCommandService inputCommandService(InputAutomationPort inputAutomationPort,
                                                   GamepadAutomationPort gamepadAutomationPort,
                                                   SessionPort sessionPort,
                                                   BorealProperties properties) {
        return new InputCommandService(
                inputAutomationPort, gamepadAutomationPort, sessionPort,
                properties.getInput().getMaxEventsPerSecond(),
                properties.getGamepad().getMaxEventsPerSecond());
    }
}
