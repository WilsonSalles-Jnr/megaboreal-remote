package com.megaboreal.remote.domain.device;

import java.util.UUID;

public record DeviceId(UUID value) {

    public static DeviceId generate() {
        return new DeviceId(UUID.randomUUID());
    }

    public DeviceId {
        if (value == null) {
            throw new IllegalArgumentException("DeviceId value must not be null");
        }
    }

    @Override
    public String toString() {
        return value.toString();
    }
}
