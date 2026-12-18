// SPDX-License-Identifier: MIT
// Boot lifecycle fixture, confined to the private test DEX.
package com.android.server;

import android.content.Context;
import android.os.UserHandle;

public abstract class SystemService {
    public static final int PHASE_BOOT_COMPLETED = 1000;
    public static final class TargetUser {
        private final UserHandle handle;
        public TargetUser(UserHandle value) { handle = value; }
        public UserHandle getUserHandle() { return handle; }
    }
    private Object published;
    public SystemService(Context context) {}
    protected final <T> void publishLocalService(Class<T> type, T service) {
        if (published != null || type != getClass() || service != this) throw new AssertionError();
        published = service;
    }
    public final boolean published() { return published != null; }
    public abstract void onStart();
    public void onBootPhase(int phase) {}
    public void onUserSwitching(TargetUser from, TargetUser to) {}
    public void onUserStopping(TargetUser user) {}
    public void onUserStopped(TargetUser user) {}
}
