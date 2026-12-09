package com.megaboreal.remote.application.ports;

import com.megaboreal.remote.domain.input.MouseButton;
import com.megaboreal.remote.domain.input.KeyCode;

public interface InputAutomationPort {

    void moveMouse(double deltaX, double deltaY);

    void mouseButton(MouseButton button, boolean pressed);

    void key(KeyCode key, boolean pressed);

    void scroll(double deltaX, double deltaY);

    /**
     * Releases every pressed key/button. Must be safe to call at any time and
     * is invoked on session end, disconnect and engine failure.
     */
    void releaseAll();
}
