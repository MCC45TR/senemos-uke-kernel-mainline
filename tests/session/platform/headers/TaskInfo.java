// SPDX-License-Identifier: MIT
// Compile-only signature subset for the Android 17 PC fixture. Never package.
package android.app;

import android.content.ComponentName;
import android.os.IBinder;

public class TaskInfo {
    public ComponentName baseActivity, topActivity;
    public int userId, taskId, displayId, effectiveUid;
    public boolean isFocused, isRunning, isVisible;
    public native int getDisplayId();
    public native boolean isVisible();
    public native void addLaunchCookie(IBinder cookie);
    public native boolean containsLaunchCookie(IBinder cookie);
}
