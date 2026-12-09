package com.megaboreal.remote.domain.device;

import java.time.Instant;

public class RemoteDevice {

    private final DeviceId id;
    private String friendlyName;
    private DeviceStatus status;
    private final Instant pairedAt;
    private Instant lastSeenAt;

    public RemoteDevice(DeviceId id, String friendlyName) {
        this.id = id;
        this.friendlyName = friendlyName;
        this.status = DeviceStatus.PENDING;
        this.pairedAt = Instant.now();
    }

    public DeviceId id() {
        return id;
    }

    public String friendlyName() {
        return friendlyName;
    }

    public void rename(String newName) {
        if (newName == null || newName.isBlank()) {
            throw new IllegalArgumentException("Device name must not be blank");
        }
        this.friendlyName = newName;
    }

    public DeviceStatus status() {
        return status;
    }

    public Instant pairedAt() {
        return pairedAt;
    }

    public Instant lastSeenAt() {
        return lastSeenAt;
    }

    public void authorize() {
        this.status = DeviceStatus.AUTHORIZED;
        this.lastSeenAt = Instant.now();
    }

    public void revoke() {
        this.status = DeviceStatus.REVOKED;
    }

    public boolean isAuthorized() {
        return status == DeviceStatus.AUTHORIZED;
    }
}
