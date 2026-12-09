package com.megaboreal.remote.domain.input;

public record MouseCommand(
        double deltaX,
        double deltaY,
        MouseButton button,
        Boolean buttonPressed,
        double scrollDeltaX,
        double scrollDeltaY) implements InputCommand {

    public MouseCommand {
        requireFinite(deltaX, "deltaX");
        requireFinite(deltaY, "deltaY");
        requireFinite(scrollDeltaX, "scrollDeltaX");
        requireFinite(scrollDeltaY, "scrollDeltaY");
    }

    private static void requireFinite(double value, String name) {
        if (!Double.isFinite(value)) {
            throw new IllegalArgumentException(name + " must be finite");
        }
    }
}
