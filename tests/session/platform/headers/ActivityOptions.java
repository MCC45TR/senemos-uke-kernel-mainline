// SPDX-License-Identifier: MIT
// Compile-only signature subset for the Android 17 PC fixture. Never package.
package android.app;

import android.os.Bundle;
import android.os.IBinder;

public class ActivityOptions {
    public static final String KEY_LAUNCH_COOKIE = "android.activity.launchCookie";
    public static native ActivityOptions makeBasic();
    public static native ActivityOptions fromBundle(Bundle options);
    public native Bundle toBundle();
    public native ActivityOptions setLaunchDisplayId(int id);
    public native int getLaunchDisplayId();
    public native void setLaunchCookie(IBinder cookie);
}
