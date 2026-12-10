package com.megaboreal.remote.application.ports;

import com.megaboreal.remote.domain.input.GamepadState;

/**
 * Sends normalized gamepad snapshots to a host-side controller device.
 * Implementations must keep the device in a neutral state after
 * {@link #releaseAll()} and must be safe to call from any thread.
 */
public interface GamepadAutomationPort {

    void update(GamepadState state);

    void releaseAll();
}
