package com.megaboreal.remote.infrastructure.windows.gamepad;

import com.megaboreal.remote.application.ports.GamepadAutomationPort;
import com.megaboreal.remote.domain.input.GamepadState;

/** No-op gamepad adapter used when virtual controller support is disabled. */
public class NoopGamepadAdapter implements GamepadAutomationPort, AutoCloseable {

    @Override
    public void update(GamepadState state) {
    }

    @Override
    public void releaseAll() {
    }

    @Override
    public void close() {
    }
}
