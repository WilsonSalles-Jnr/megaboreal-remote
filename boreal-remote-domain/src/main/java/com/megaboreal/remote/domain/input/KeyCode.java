package com.megaboreal.remote.domain.input;

/**
 * Virtual key codes allowed to be injected into the Windows session.
 * Only keys that are safe for remote control are listed; arbitrary scan codes
 * or shell-like strings are intentionally not supported.
 */
public enum KeyCode {
    ENTER,
    ESCAPE,
    BACKSPACE,
    TAB,
    SPACE,
    DELETE,
    LEFT,
    RIGHT,
    UP,
    DOWN,
    HOME,
    END,
    PAGE_UP,
    PAGE_DOWN,
    ALT_TAB,
    WIN_TAB
}
