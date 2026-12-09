package com.megaboreal.remote.application.ports;

import com.megaboreal.remote.domain.device.DeviceId;
import com.megaboreal.remote.domain.security.PairingCredential;

public interface PairingPort {

    PairingChallenge createChallenge();

    PairingResult verify(String challengeId, String pin);

    void revoke(DeviceId deviceId);

    record PairingChallenge(String challengeId, PairingCredential credential) {
    }

    sealed interface PairingResult permits PairingSuccess, PairingFailure {
    }

    record PairingSuccess(DeviceId deviceId) implements PairingResult {
    }

    record PairingFailure(String reason) implements PairingResult {
    }
}
