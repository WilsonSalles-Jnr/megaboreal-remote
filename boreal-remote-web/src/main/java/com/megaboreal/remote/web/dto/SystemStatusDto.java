package com.megaboreal.remote.web.dto;

import com.megaboreal.remote.domain.media.MediaStatus;
import com.megaboreal.remote.domain.session.SessionStatus;

/**
 * Read-only snapshot of host state exposed to the dashboard. Never contains
 * secrets, tokens or PINs.
 */
public record SystemStatusDto(
        String hostStatus,
        String sessionStatus,
        String mediaStatus,
        boolean video,
        boolean audio,
        String streamingResolution,
        Integer streamingFps,
        String lastError) {

    public static SystemStatusDto of(
            String hostStatus,
            SessionStatus sessionStatus,
            MediaStatus mediaStatus,
            boolean video,
            boolean audio,
            String streamingResolution,
            Integer streamingFps,
            String lastError) {
        return new SystemStatusDto(
                hostStatus,
                sessionStatus == null ? null : sessionStatus.name(),
                mediaStatus == null ? null : mediaStatus.name(),
                video,
                audio,
                streamingResolution,
                streamingFps,
                lastError);
    }
}
