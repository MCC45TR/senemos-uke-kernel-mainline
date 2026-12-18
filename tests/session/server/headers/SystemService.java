// SPDX-License-Identifier: MIT
// Compile-only declarations. The ROM supplies SystemService.
package com.android.server;

import android.content.Context;
import android.os.UserHandle;

public abstract class SystemService {
    public static final int PHASE_BOOT_COMPLETED = 1000;
    public static final class TargetUser {
        public native UserHandle getUserHandle();
    }
    public SystemService(Context context) {}
    protected final native <T> void publishLocalService(Class<T> type, T service);
    public abstract void onStart();
    public void onBootPhase(int phase) {}
    public void onUserSwitching(TargetUser from, TargetUser to) {}
    public void onUserStopping(TargetUser user) {}
    public void onUserStopped(TargetUser user) {}
}
