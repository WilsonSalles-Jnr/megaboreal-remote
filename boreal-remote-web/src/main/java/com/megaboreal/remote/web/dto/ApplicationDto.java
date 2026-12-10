package com.megaboreal.remote.web.dto;

import com.megaboreal.remote.domain.application.AllowedApplication;

public record ApplicationDto(String id, String name, boolean enabled) {

    public static ApplicationDto of(AllowedApplication app) {
        return new ApplicationDto(app.id().toString(), app.name(), app.enabled());
    }
}
