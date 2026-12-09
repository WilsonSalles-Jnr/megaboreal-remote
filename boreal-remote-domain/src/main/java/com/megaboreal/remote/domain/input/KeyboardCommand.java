package com.megaboreal.remote.domain.input;

public record KeyboardCommand(KeyCode key, boolean pressed) implements InputCommand {

    public KeyboardCommand {
        if (key == null) {
            throw new IllegalArgumentException("KeyCode must not be null");
        }
    }
}
