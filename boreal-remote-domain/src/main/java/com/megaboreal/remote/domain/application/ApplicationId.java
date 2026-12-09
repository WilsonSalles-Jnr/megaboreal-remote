package com.megaboreal.remote.domain.application;

import java.util.UUID;

public record ApplicationId(UUID value) {

    public ApplicationId {
        if (value == null) {
            throw new IllegalArgumentException("ApplicationId value must not be null");
        }
    }

    @Override
    public String toString() {
        return value.toString();
    }
}
