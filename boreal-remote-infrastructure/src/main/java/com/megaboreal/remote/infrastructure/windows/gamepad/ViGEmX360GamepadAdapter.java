package com.megaboreal.remote.infrastructure.windows.gamepad;

import com.megaboreal.remote.application.ports.GamepadAutomationPort;
import com.megaboreal.remote.domain.input.GamepadState;
import com.sun.jna.Library;
import com.sun.jna.Native;
import com.sun.jna.Pointer;
import com.sun.jna.Structure;

import java.nio.file.Files;
import java.nio.file.Path;
import java.util.List;

/**
 * Prototype adapter for ViGEmBus. It exposes the browser gamepad as an Xbox
 * 360 controller through vigemclient.dll. ViGEmBus is retired upstream, so
 * this adapter is intentionally isolated behind {@link GamepadAutomationPort}
 * and can be replaced without changing the websocket protocol.
 */
public class ViGEmX360GamepadAdapter implements GamepadAutomationPort, AutoCloseable {

    private static final int VIGEM_ERROR_NONE = 0x20000000;
    private static final int XUSB_BUTTON_A = 0x1000;
    private static final int XUSB_BUTTON_B = 0x2000;
    private static final int XUSB_BUTTON_X = 0x4000;
    private static final int XUSB_BUTTON_Y = 0x8000;
    private static final int XUSB_BUTTON_LEFT_SHOULDER = 0x0100;
    private static final int XUSB_BUTTON_RIGHT_SHOULDER = 0x0200;
    private static final int XUSB_BUTTON_BACK = 0x0020;
    private static final int XUSB_BUTTON_START = 0x0010;
    private static final int XUSB_BUTTON_LEFT_THUMB = 0x0040;
    private static final int XUSB_BUTTON_RIGHT_THUMB = 0x0080;
    private static final int XUSB_BUTTON_DPAD_UP = 0x0001;
    private static final int XUSB_BUTTON_DPAD_DOWN = 0x0002;
    private static final int XUSB_BUTTON_DPAD_LEFT = 0x0004;
    private static final int XUSB_BUTTON_DPAD_RIGHT = 0x0008;
    private static final int XUSB_BUTTON_GUIDE = 0x0400;

    private final String libraryName;
    private final Object lock = new Object();

    private ViGEmClientLibrary library;
    private Pointer client;
    private Pointer target;
    private boolean connected;
    private boolean disabled;
    private int updateCount;
    private int errorCount;

    public ViGEmX360GamepadAdapter(String libraryName) {
        this.libraryName = libraryName == null || libraryName.isBlank()
                ? "vigemclient" : libraryName;
    }

    @Override
    public void update(GamepadState state) {
        if (state == null || disabled) {
            return;
        }
        synchronized (lock) {
            if (!ensureTarget()) {
                return;
            }
            int error = library.vigem_target_x360_update(client, target, toReport(state));
            updateCount++;
            if (error != VIGEM_ERROR_NONE) {
                errorCount++;
                if (errorCount == 1 || errorCount % 120 == 0) {
                    org.slf4j.LoggerFactory.getLogger(ViGEmX360GamepadAdapter.class)
                            .warn("ViGEm update #{} failed: 0x{}", updateCount,
                                    Integer.toHexString(error));
                }
            }
        }
    }

    @Override
    public void releaseAll() {
        synchronized (lock) {
            if (target == null || library == null || client == null) {
                return;
            }
            library.vigem_target_x360_update(client, target, new XusbReport());
        }
    }

    @Override
    public void close() {
        synchronized (lock) {
            if (library == null) {
                return;
            }
            try {
                if (client != null && target != null) {
                    library.vigem_target_remove(client, target);
                }
            } finally {
                try {
                    if (target != null) {
                        library.vigem_target_free(target);
                    }
                } finally {
                    if (client != null) {
                        library.vigem_disconnect(client);
                        library.vigem_free(client);
                    }
                }
                client = null;
                target = null;
                connected = false;
            }
        }
    }

    private boolean ensureTarget() {
        if (target != null) {
            return true;
        }
        try {
            if (library == null) {
                library = ViGEmClientLibrary.load(libraryName);
            }
            if (client == null) {
                client = library.vigem_alloc();
                if (client == null) {
                    throw new IllegalStateException("vigem_alloc returned null");
                }
            }
            if (!connected) {
                int connectError = library.vigem_connect(client);
                if (connectError != VIGEM_ERROR_NONE) {
                    throw new IllegalStateException(
                            "vigem_connect failed: 0x" + Integer.toHexString(connectError));
                }
                connected = true;
            }
            Pointer allocated = library.vigem_target_x360_alloc();
            if (allocated == null) {
                throw new IllegalStateException("vigem_target_x360_alloc returned null");
            }
            int addError = library.vigem_target_add(client, allocated);
            if (addError != VIGEM_ERROR_NONE) {
                library.vigem_target_free(allocated);
                throw new IllegalStateException(
                        "vigem_target_add failed: 0x" + Integer.toHexString(addError));
            }
            target = allocated;
            org.slf4j.LoggerFactory.getLogger(ViGEmX360GamepadAdapter.class)
                    .info("Virtual Xbox 360 controller connected through ViGEmBus");
            return true;
        } catch (RuntimeException | LinkageError e) {
            disabled = true;
            org.slf4j.LoggerFactory.getLogger(ViGEmX360GamepadAdapter.class)
                    .warn("ViGEm gamepad adapter disabled: {}", e.getMessage());
            return false;
        }
    }

    static XusbReport toReport(GamepadState state) {
        XusbReport report = new XusbReport();
        int buttons = 0;
        if (state.isPressed(0)) buttons |= XUSB_BUTTON_A;
        if (state.isPressed(1)) buttons |= XUSB_BUTTON_B;
        if (state.isPressed(2)) buttons |= XUSB_BUTTON_X;
        if (state.isPressed(3)) buttons |= XUSB_BUTTON_Y;
        if (state.isPressed(4)) buttons |= XUSB_BUTTON_LEFT_SHOULDER;
        if (state.isPressed(5)) buttons |= XUSB_BUTTON_RIGHT_SHOULDER;
        if (state.isPressed(8)) buttons |= XUSB_BUTTON_BACK;
        if (state.isPressed(9)) buttons |= XUSB_BUTTON_START;
        if (state.isPressed(10)) buttons |= XUSB_BUTTON_LEFT_THUMB;
        if (state.isPressed(11)) buttons |= XUSB_BUTTON_RIGHT_THUMB;
        if (state.isPressed(12)) buttons |= XUSB_BUTTON_DPAD_UP;
        if (state.isPressed(13)) buttons |= XUSB_BUTTON_DPAD_DOWN;
        if (state.isPressed(14)) buttons |= XUSB_BUTTON_DPAD_LEFT;
        if (state.isPressed(15)) buttons |= XUSB_BUTTON_DPAD_RIGHT;
        if (state.isPressed(16)) buttons |= XUSB_BUTTON_GUIDE;
        report.wButtons = (short) buttons;
        report.bLeftTrigger = toTrigger(state.buttonValue(6));
        report.bRightTrigger = toTrigger(state.buttonValue(7));
        report.sThumbLX = toAxis(state.axis(0));
        report.sThumbLY = toAxis(-state.axis(1));
        report.sThumbRX = toAxis(state.axis(2));
        report.sThumbRY = toAxis(-state.axis(3));
        return report;
    }

    private static byte toTrigger(float value) {
        return (byte) Math.round(clamp(value, 0.0f, 1.0f) * 255.0f);
    }

    private static short toAxis(float value) {
        return (short) Math.round(clamp(value, -1.0f, 1.0f) * 32767.0f);
    }

    private static float clamp(float value, float min, float max) {
        return Math.max(min, Math.min(max, value));
    }

    interface ViGEmClientLibrary extends Library {

        static ViGEmClientLibrary load(String libraryName) {
            Path path = Path.of(libraryName);
            if (Files.isRegularFile(path)) {
                return Native.load(path.toAbsolutePath().toString(), ViGEmClientLibrary.class);
            }
            return Native.load(libraryName, ViGEmClientLibrary.class);
        }

        Pointer vigem_alloc();

        int vigem_connect(Pointer client);

        void vigem_disconnect(Pointer client);

        void vigem_free(Pointer client);

        Pointer vigem_target_x360_alloc();

        void vigem_target_free(Pointer target);

        int vigem_target_add(Pointer client, Pointer target);

        int vigem_target_remove(Pointer client, Pointer target);

        int vigem_target_x360_update(Pointer client, Pointer target, XusbReport report);
    }

    public static class XusbReport extends Structure {
        public short wButtons;
        public byte bLeftTrigger;
        public byte bRightTrigger;
        public short sThumbLX;
        public short sThumbLY;
        public short sThumbRX;
        public short sThumbRY;

        public XusbReport() {
            super();
        }

        @Override
        protected List<String> getFieldOrder() {
            return List.of("wButtons", "bLeftTrigger", "bRightTrigger",
                    "sThumbLX", "sThumbLY", "sThumbRX", "sThumbRY");
        }
    }
}
