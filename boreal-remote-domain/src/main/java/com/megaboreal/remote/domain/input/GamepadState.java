package com.megaboreal.remote.domain.input;

import java.util.List;

/**
 * Snapshot of the gamepad state sampled by the client. Used for diagnostics
 * and fallback command dispatch; per-event commands still travel as
 * {@link InputCommand}s.
 */
public record GamepadState(
        int gamepadIndex,
        List<Float> axes,
        List<Boolean> buttons,
        long sampledAtMillis) {

    public GamepadState {
        axes = axes == null ? List.of() : List.copyOf(axes);
        buttons = buttons == null ? List.of() : List.copyOf(buttons);
        if (gamepadIndex < 0) {
            throw new IllegalArgumentException("gamepadIndex must be >= 0");
        }
        if (sampledAtMillis < 0) {
            throw new IllegalArgumentException("sampledAtMillis must be >= 0");
        }
    }
}
