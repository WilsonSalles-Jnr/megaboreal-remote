package com.megaboreal.remote.infrastructure.windows.gamepad;

import com.megaboreal.remote.domain.input.GamepadState;
import org.junit.jupiter.api.Test;

import java.util.List;

import static org.junit.jupiter.api.Assertions.assertEquals;

class ViGEmX360GamepadAdapterTest {

    @Test
    void mapsStandardGamepadStateToXusbReport() {
        List<Float> buttons = new java.util.ArrayList<>(java.util.Collections.nCopies(17, 0.0f));
        buttons.set(0, 1.0f);  // A
        buttons.set(6, 0.5f);  // LT analog
        buttons.set(7, 1.0f);  // RT analog
        buttons.set(12, 1.0f); // D-pad up
        buttons.set(16, 1.0f); // Xbox guide

        GamepadState state = new GamepadState(
                0,
                List.of(1.0f, -1.0f, 0.5f, -0.5f),
                buttons,
                1234L);

        ViGEmX360GamepadAdapter.XusbReport report = ViGEmX360GamepadAdapter.toReport(state);

        assertEquals((short) 0x1401, report.wButtons);
        assertEquals((byte) 128, report.bLeftTrigger);
        assertEquals((byte) 255, report.bRightTrigger);
        assertEquals((short) 32767, report.sThumbLX);
        assertEquals((short) 32767, report.sThumbLY);
        assertEquals((short) 16384, report.sThumbRX);
        assertEquals((short) 16384, report.sThumbRY);
    }

    @Test
    void neutralStateProducesNeutralReport() {
        GamepadState state = new GamepadState(0, List.of(), List.of(), 0L);
        ViGEmX360GamepadAdapter.XusbReport report = ViGEmX360GamepadAdapter.toReport(state);

        assertEquals((short) 0, report.wButtons);
        assertEquals((byte) 0, report.bLeftTrigger);
        assertEquals((byte) 0, report.bRightTrigger);
        assertEquals((short) 0, report.sThumbLX);
        assertEquals((short) 0, report.sThumbLY);
        assertEquals((short) 0, report.sThumbRX);
        assertEquals((short) 0, report.sThumbRY);
    }
}
