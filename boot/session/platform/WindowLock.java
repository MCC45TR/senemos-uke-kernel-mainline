// SPDX-License-Identifier: MIT
package org.senemos.session;

import android.app.Flags;
import android.app.KeyguardManager;

import java.util.concurrent.atomic.AtomicBoolean;

// Application windows only. The full Android login must present its own keyguard.
public final class WindowLock implements KeyguardManager.KeyguardLockedStateListener,
        KeyguardManager.DeviceLockedStateListener, AutoCloseable {
    private final AtomicBoolean blocked = new AtomicBoolean();
    private final Runnable requestClose;
    private KeyguardManager manager;

    public WindowLock(Runnable requestClose) {
        this.requestClose = requestClose;
    }

    // Subscribe before HostedSession checks the initial state. Listener threads
    // set the flag directly and leave all window operations on the display handler.
    public void start(KeyguardManager service) {
        if (service == null || manager != null || blocked.get())
            throw new IllegalStateException("keyguard unavailable");
        // Android 17 silently ignores registration when this flag is off.
        if (!Flags.deviceUnlockListener()) {
            blocked.set(true);
            throw new IllegalStateException("device lock listener disabled");
        }
        service.addKeyguardLockedStateListener(Runnable::run, this);
        try {
            service.addDeviceLockedStateListener(Runnable::run, this);
            manager = service;
        } catch (RuntimeException | LinkageError e) {
            blocked.set(true);
            service.removeKeyguardLockedStateListener(this);
            throw e;
        }
    }

    boolean blocked() { return blocked.get(); }

    private void changed(boolean locked) {
        if (locked && blocked.compareAndSet(false, true)) requestClose.run();
    }

    @Override public void onKeyguardLockedStateChanged(boolean locked) { changed(locked); }
    @Override public void onDeviceLockedStateChanged(boolean locked) { changed(locked); }

    @Override public void close() {
        blocked.set(true);
        KeyguardManager service = manager;
        manager = null;
        if (service == null) return;
        try {
            service.removeDeviceLockedStateListener(this);
        } finally {
            service.removeKeyguardLockedStateListener(this);
        }
    }
}
