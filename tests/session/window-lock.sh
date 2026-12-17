#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# PC only. Exercise the registration path without an Android system service.
set -Eeuo pipefail
umask 077
: "${JAVA_HOME:?provide the host JDK}"
src=$(cd -- "$(dirname -- "$0")" && pwd)
tmp=$(mktemp -d)
trap 'find "$tmp" -depth -delete' EXIT
cd "$tmp"
cat >Flags.java <<'EOF'
package android.app;
public final class Flags {
    public static boolean enabled;
    public static boolean deviceUnlockListener() { return enabled; }
}
EOF
cat >KeyguardManager.java <<'EOF'
package android.app;
import java.util.concurrent.Executor;
public final class KeyguardManager {
    public interface KeyguardLockedStateListener { void onKeyguardLockedStateChanged(boolean b); }
    public interface DeviceLockedStateListener { void onDeviceLockedStateChanged(boolean b); }
    public KeyguardLockedStateListener screen;
    public DeviceLockedStateListener device;
    public boolean deny;
    public int calls;
    public void addKeyguardLockedStateListener(Executor e, KeyguardLockedStateListener l) {
        calls++;
        screen = l;
    }
    public void addDeviceLockedStateListener(Executor e, DeviceLockedStateListener l) {
        calls++;
        if (deny) throw new SecurityException();
        if (Flags.deviceUnlockListener()) device = l;
    }
    public void removeDeviceLockedStateListener(DeviceLockedStateListener l) {
        if (device != l) throw new AssertionError();
        device = null;
    }
    public void removeKeyguardLockedStateListener(KeyguardLockedStateListener l) {
        if (screen != l) throw new AssertionError();
        screen = null;
    }
}
EOF
cat >Registration.java <<'EOF'
package org.senemos.session;
import android.app.Flags;
import android.app.KeyguardManager;
public final class Registration {
    public static void main(String[] args) {
        KeyguardManager service = new KeyguardManager();
        WindowLock disabled = new WindowLock(() -> { throw new AssertionError(); });
        try { disabled.start(service); throw new AssertionError(); }
        catch (IllegalStateException expected) { assert disabled.blocked() && service.calls == 0; }
        Flags.enabled = true;
        service.deny = true;
        WindowLock denied = new WindowLock(() -> { throw new AssertionError(); });
        try { denied.start(service); throw new AssertionError(); }
        catch (SecurityException expected) {
            assert denied.blocked() && service.screen == null && service.device == null;
        }
        service.deny = false;
        int[] closes = {0};
        WindowLock active = new WindowLock(() -> closes[0]++);
        active.start(service);
        assert !active.blocked() && service.screen == active && service.device == active;
        service.device.onDeviceLockedStateChanged(true);
        service.screen.onKeyguardLockedStateChanged(true);
        assert active.blocked() && closes[0] == 1;
        active.close();
        active.close();
        assert service.screen == null && service.device == null;
    }
}
EOF
"$JAVA_HOME/bin/javac" --release 17 -Xlint:all -Werror -d . ./*.java \
    "$src/../../boot/session/platform/WindowLock.java"
"$JAVA_HOME/bin/java" -ea -cp . org.senemos.session.Registration
echo "PASS disabled, denied, active and withdrawn Android lock subscriptions"
