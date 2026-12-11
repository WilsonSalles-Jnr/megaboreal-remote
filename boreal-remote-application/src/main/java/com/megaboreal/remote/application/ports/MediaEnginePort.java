package com.megaboreal.remote.application.ports;

import com.megaboreal.remote.domain.media.MediaStatus;
import com.megaboreal.remote.domain.media.StreamingConfiguration;
import com.megaboreal.remote.domain.media.WebRtcSignal;

import java.util.function.Consumer;

public interface MediaEnginePort {

    void start(StreamingConfiguration configuration);

    void stop();

    void restart(StreamingConfiguration configuration);

    MediaEngineStatus status();

    /**
     * Forwards a WebRTC signaling message (SDP offer/answer, ICE candidate)
     * to the native engine. No-op when the engine does not support it yet.
     */
    default void sendSignal(WebRtcSignal signal) {
    }

    /**
     * Registers a listener for engine-originated signaling events
     * (answers, ICE candidates, failures). Replaces any previous listener.
     */
    default void setSignalListener(Consumer<WebRtcSignal> listener) {
    }

    /**
     * Requests a live streaming resolution change on the engine.
     * Implementations should apply it without restarting the stream.
     * videoBitrateBps caps the encoder/send bitrate (&lt;= 0 keeps current).
     */
    default void setResolution(int width, int height, long videoBitrateBps) {
    }

    /**
     * Enables or disables desktop audio capture on the engine, live.
     */
    default void setAudioEnabled(boolean enabled) {
    }

    /**
     * DEV-ONLY: receives base64 JPEG frames emitted by the engine's debug
     * MJPEG mode. Temporary validation path — production video goes through
     * WebRTC tracks, never through this channel.
     */
    default void setFrameListener(Consumer<String> listener) {
    }

    record MediaEngineStatus(MediaStatus status, boolean video, boolean audio, String lastError) {
    }
}
