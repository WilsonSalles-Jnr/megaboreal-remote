package com.megaboreal.remote.infrastructure.windows.input;

import com.megaboreal.remote.application.ports.InputAutomationPort;
import com.megaboreal.remote.domain.input.KeyCode;
import com.megaboreal.remote.domain.input.MouseButton;
import com.sun.jna.platform.win32.BaseTSD;
import com.sun.jna.platform.win32.User32;
import com.sun.jna.platform.win32.WinDef;
import com.sun.jna.platform.win32.WinUser;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;

import java.util.Map;
import java.util.Set;
import java.util.concurrent.ConcurrentHashMap;

/**
 * Sends mouse and keyboard input to the interactive Windows session via
 * SendInput (User32). Subject to UIPI: it cannot control processes running
 * at a higher integrity level, the secure desktop or UAC prompts.
 */
public class JnaSendInputAdapter implements InputAutomationPort {

    private static final Logger log = LoggerFactory.getLogger(JnaSendInputAdapter.class);

    // dwFlags values (winuser.h)
    private static final int MOUSEEVENTF_MOVE = 0x0001;
    private static final int MOUSEEVENTF_LEFTDOWN = 0x0002;
    private static final int MOUSEEVENTF_LEFTUP = 0x0004;
    private static final int MOUSEEVENTF_RIGHTDOWN = 0x0008;
    private static final int MOUSEEVENTF_RIGHTUP = 0x0010;
    private static final int MOUSEEVENTF_MIDDLEDOWN = 0x0020;
    private static final int MOUSEEVENTF_MIDDLEUP = 0x0040;
    private static final int MOUSEEVENTF_WHEEL = 0x0800;
    private static final int MOUSEEVENTF_HWHEEL = 0x1000;
    private static final int KEYEVENTF_KEYUP = 0x0002;

    private static final Map<KeyCode, Integer> VK_CODES = Map.ofEntries(
            Map.entry(KeyCode.ENTER, 0x0D),
            Map.entry(KeyCode.ESCAPE, 0x1B),
            Map.entry(KeyCode.BACKSPACE, 0x08),
            Map.entry(KeyCode.TAB, 0x09),
            Map.entry(KeyCode.SPACE, 0x20),
            Map.entry(KeyCode.DELETE, 0x2E),
            Map.entry(KeyCode.LEFT, 0x25),
            Map.entry(KeyCode.UP, 0x26),
            Map.entry(KeyCode.RIGHT, 0x27),
            Map.entry(KeyCode.DOWN, 0x28),
            Map.entry(KeyCode.HOME, 0x24),
            Map.entry(KeyCode.END, 0x23),
            Map.entry(KeyCode.PAGE_UP, 0x21),
            Map.entry(KeyCode.PAGE_DOWN, 0x22));

    private static final int VK_LALT = 0xA4;
    private static final int VK_LWIN = 0x5B;

    private final User32 user32 = User32.INSTANCE;
    private final int inputStructSize = new WinUser.INPUT().size();

    private final Set<KeyCode> pressedKeys = ConcurrentHashMap.newKeySet();
    private final Set<MouseButton> pressedButtons = ConcurrentHashMap.newKeySet();

    @Override
    public void moveMouse(double deltaX, double deltaY) {
        send(mouseInput(
                (int) Math.round(deltaX), (int) Math.round(deltaY),
                0, MOUSEEVENTF_MOVE));
    }

    @Override
    public void mouseButton(MouseButton button, boolean pressed) {
        int flags = switch (button) {
            case LEFT -> pressed ? MOUSEEVENTF_LEFTDOWN : MOUSEEVENTF_LEFTUP;
            case RIGHT -> pressed ? MOUSEEVENTF_RIGHTDOWN : MOUSEEVENTF_RIGHTUP;
            case MIDDLE -> pressed ? MOUSEEVENTF_MIDDLEDOWN : MOUSEEVENTF_MIDDLEUP;
        };
        if (pressed) {
            pressedButtons.add(button);
        } else {
            pressedButtons.remove(button);
        }
        send(mouseInput(0, 0, 0, flags));
    }

    @Override
    public void key(KeyCode key, boolean pressed) {
        switch (key) {
            case ALT_TAB -> sendChord(VK_LALT, 0x09);
            case WIN_TAB -> sendChord(VK_LWIN, 0x09);
            default -> sendKey(key, pressed);
        }
    }

    private void sendKey(KeyCode key, boolean pressed) {
        Integer vk = VK_CODES.get(key);
        if (vk == null) {
            log.warn("KeyCode {} has no VK mapping, ignoring", key);
            return;
        }
        int flags = pressed ? 0 : KEYEVENTF_KEYUP;
        if (pressed) {
            pressedKeys.add(key);
        } else {
            pressedKeys.remove(key);
        }
        send(keyInput(vk, flags));
    }

    /** Sends modifier down, key tap, modifier up (e.g. Alt+Tab, Win+Tab). */
    private void sendChord(int modifierVk, int keyVk) {
        send(keyInput(modifierVk, 0));
        send(keyInput(keyVk, 0));
        send(keyInput(keyVk, KEYEVENTF_KEYUP));
        send(keyInput(modifierVk, KEYEVENTF_KEYUP));
    }

    @Override
    public void scroll(double deltaX, double deltaY) {
        if (deltaY != 0) {
            send(mouseInput(0, 0, (int) Math.round(deltaY * 120), MOUSEEVENTF_WHEEL));
        }
        if (deltaX != 0) {
            send(mouseInput(0, 0, (int) Math.round(deltaX * 120), MOUSEEVENTF_HWHEEL));
        }
    }

    @Override
    public void releaseAll() {
        for (MouseButton button : pressedButtons) {
            try {
                mouseButton(button, false);
            } catch (RuntimeException e) {
                log.warn("Failed to release mouse button {}", button, e);
            }
        }
        pressedButtons.clear();
        for (KeyCode key : pressedKeys) {
            try {
                sendKey(key, false);
            } catch (RuntimeException e) {
                log.warn("Failed to release key {}", key, e);
            }
        }
        pressedKeys.clear();
    }

    private WinUser.INPUT mouseInput(int dx, int dy, int mouseData, int flags) {
        WinUser.INPUT input = new WinUser.INPUT();
        input.type = new WinDef.DWORD(WinUser.INPUT.INPUT_MOUSE);
        input.input = new WinUser.INPUT.INPUT_UNION();
        input.input.mi = new WinUser.MOUSEINPUT();
        input.input.mi.dx = new WinDef.LONG(dx);
        input.input.mi.dy = new WinDef.LONG(dy);
        input.input.mi.mouseData = new WinDef.DWORD(mouseData);
        input.input.mi.dwFlags = new WinDef.DWORD(flags);
        input.input.mi.time = new WinDef.DWORD(0);
        input.input.mi.dwExtraInfo = new BaseTSD.ULONG_PTR(0);
        return input;
    }

    private WinUser.INPUT keyInput(int vk, int flags) {
        WinUser.INPUT input = new WinUser.INPUT();
        input.type = new WinDef.DWORD(WinUser.INPUT.INPUT_KEYBOARD);
        input.input = new WinUser.INPUT.INPUT_UNION();
        input.input.ki = new WinUser.KEYBDINPUT();
        input.input.ki.wVk = new WinDef.WORD(vk);
        input.input.ki.wScan = new WinDef.WORD(0);
        input.input.ki.dwFlags = new WinDef.DWORD(flags);
        input.input.ki.time = new WinDef.DWORD(0);
        input.input.ki.dwExtraInfo = new BaseTSD.ULONG_PTR(0);
        return input;
    }

    private void send(WinUser.INPUT input) {
        WinDef.DWORD sent = user32.SendInput(
                new WinDef.DWORD(1), new WinUser.INPUT[]{input}, inputStructSize);
        if (sent.intValue() != 1) {
            log.warn("SendInput returned {} (expected 1); input may be blocked by UIPI or focus",
                    sent.intValue());
        }
    }
}
