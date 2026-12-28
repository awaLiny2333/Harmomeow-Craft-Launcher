package org.lwjgl.glfw;

import java.nio.ByteBuffer;

public final class CallbackBridge {

    public static final int CLIPBOARD_COPY = 2000;
    public static final int CLIPBOARD_PASTE = 2001;

    public static boolean sGamepadDirectEnabled;

    private CallbackBridge() {
    }

    public static void enableGamepadDirectInput() {
        if (!sGamepadDirectEnabled) {
            sGamepadDirectEnabled = nativeEnableGamepadDirectInput();
        }
    }

    public static native boolean nativeSetInputReady(boolean ready);

    public static native String nativeClipboard(int action, byte[] copy);

    public static native void nativeSetGrabbing(boolean grab);

    /**
     * Forward a GLFW fullscreen toggle (glfwSetWindowMonitor) to the launcher.
     * The GLFW stub has no real OS window; the launcher (ArkTS) owns the window and
     * drives it fullscreen/windowed. {@code x/y/width/height} is the rect MC asked for
     * (windowed restore geometry when exiting fullscreen).
     */
    public static native void nativeSetFullscreen(boolean fullscreen, int x, int y, int width, int height);

    /**
     * Window focus state, polled by the GLFW stub from glfwPollEvents():
     * 0 = focused, 1 = unfocused. Fed by the ArkTS windowStageEvent (ACTIVE/INACTIVE);
     * zero means focused so that an older HSP that never writes it keeps the old
     * behaviour. Minecraft only learns about focus loss through
     * glfwSetWindowFocusCallback, which this stub re-dispatches.
     */
    public static native int nativeWindowUnfocused();

    public static native ByteBuffer nativeCreateGamepadButtonBuffer();

    public static native ByteBuffer nativeCreateGamepadAxisBuffer();

    public static native boolean nativeEnableGamepadDirectInput();

    public static native float nativeGetAndroidDPI();

}
