package com.megaboreal.remote.domain.application;

public record AllowedApplication(
        ApplicationId id,
        String name,
        boolean enabled) {

    public AllowedApplication {
        if (id == null) {
            throw new IllegalArgumentException("id must not be null");
        }
        if (name == null || name.isBlank()) {
            throw new IllegalArgumentException("name must not be blank");
        }
    }
}
