package com.megaboreal.remote.application.ports;

import com.megaboreal.remote.domain.media.MediaStatus;
import com.megaboreal.remote.domain.media.StreamingConfiguration;

public interface MediaEnginePort {

    void start(StreamingConfiguration configuration);

    void stop();

    void restart(StreamingConfiguration configuration);

    MediaEngineStatus status();

    record MediaEngineStatus(MediaStatus status, boolean video, boolean audio, String lastError) {
    }
}
