package com.megaboreal.remote.domain.media;

public record StreamingConfiguration(
        int width,
        int height,
        int fps,
        VideoCodec videoCodec,
        long videoBitrate,
        boolean audioEnabled,
        AudioCodec audioCodec,
        int audioChannels,
        int audioSampleRate) {

    public StreamingConfiguration {
        if (width <= 0 || height <= 0) {
            throw new IllegalArgumentException("Resolution must be positive");
        }
        if (fps <= 0 || fps > 120) {
            throw new IllegalArgumentException("fps must be between 1 and 120");
        }
        if (videoBitrate <= 0) {
            throw new IllegalArgumentException("videoBitrate must be positive");
        }
        if (videoCodec == null) {
            throw new IllegalArgumentException("videoCodec must not be null");
        }
        if (audioEnabled && audioCodec == null) {
            throw new IllegalArgumentException("audioCodec must not be null when audio is enabled");
        }
        if (audioChannels <= 0) {
            throw new IllegalArgumentException("audioChannels must be positive");
        }
        if (audioSampleRate <= 0) {
            throw new IllegalArgumentException("audioSampleRate must be positive");
        }
    }

    public static StreamingConfiguration defaults1080p30() {
        return new StreamingConfiguration(
                1920, 1080, 30,
                VideoCodec.H264, 6_000_000L,
                true, AudioCodec.OPUS, 2, 48_000);
    }
}
