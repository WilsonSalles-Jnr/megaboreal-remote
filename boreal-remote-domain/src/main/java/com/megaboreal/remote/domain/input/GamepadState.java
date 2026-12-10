package com.megaboreal.remote.domain.input;

import java.util.List;

/**
 * Snapshot of the gamepad state sampled by the client. Axes are normalized to
 * [-1, 1] and button values to [0, 1], matching the Web Gamepad API contract.
 */
public record GamepadState(
        int gamepadIndex,
        List<Float> axes,
        List<Float> buttons,
        long sampledAtMillis) {

    private static final float PRESSED_THRESHOLD = 0.5f;

    public GamepadState {
        axes = normalize(axes, -1.0f, 1.0f);
        buttons = normalize(buttons, 0.0f, 1.0f);
        if (gamepadIndex < 0) {
            throw new IllegalArgumentException("gamepadIndex must be >= 0");
        }
        if (sampledAtMillis < 0) {
            throw new IllegalArgumentException("sampledAtMillis must be >= 0");
        }
    }

    public float axis(int index) {
        return index >= 0 && index < axes.size() ? axes.get(index) : 0.0f;
    }

    public float buttonValue(int index) {
        return index >= 0 && index < buttons.size() ? buttons.get(index) : 0.0f;
    }

    public boolean isPressed(int index) {
        return buttonValue(index) > PRESSED_THRESHOLD;
    }

    private static List<Float> normalize(List<Float> values, float min, float max) {
        if (values == null || values.isEmpty()) {
            return List.of();
        }
        return values.stream()
                .map(value -> {
                    if (value == null || !Float.isFinite(value)) {
                        return 0.0f;
                    }
                    return Math.max(min, Math.min(max, value));
                })
                .toList();
    }
}
