// SPDX-License-Identifier: MIT
// Compile-only Android 17 declarations. Never package.
package android.hardware.input;

import android.view.InputEvent;

public final class InputManager {
    public static final int INJECT_INPUT_EVENT_MODE_WAIT_FOR_RESULT = 1;
    public native boolean injectInputEvent(InputEvent event, int mode, int targetUid);
}
