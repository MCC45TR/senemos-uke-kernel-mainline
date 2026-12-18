// SPDX-License-Identifier: MIT
package com.android.server.uke;

import android.app.KeyguardManager;
import android.content.ComponentName;
import android.content.Context;
import android.content.Intent;
import android.content.ServiceConnection;
import android.content.pm.ApplicationInfo;
import android.content.pm.PackageManager;
import android.content.pm.ServiceInfo;
import android.os.Binder;
import android.os.Handler;
import android.os.IBinder;
import android.os.Looper;
import android.os.Message;
import android.os.Messenger;
import android.os.ParcelFileDescriptor;
import android.os.Process;
import android.os.RemoteException;
import android.os.UserHandle;
import android.os.UserManager;
import android.system.ErrnoException;
import android.system.Os;
import android.system.OsConstants;

import java.io.IOException;
import java.util.HashMap;
import java.util.Map;

import org.senemos.session.WindowWire;
import org.senemos.session.WindowLock;

// Local system_server owner only. Use a fresh grant after lock or user change.
// The caller must authorize both the host and touch input before opening.
public final class HostedWindowGrant implements AutoCloseable, ServiceConnection {
    static AutoCloseable watch(Context profile, Runnable revoke) throws IOException {
        KeyguardManager keyguard = profile.getSystemService(KeyguardManager.class);
        UserManager users = profile.getSystemService(UserManager.class);
        WindowLock lock = new WindowLock(revoke);
        try {
            lock.start(keyguard);
            if (users == null || !users.isUserForeground() || !users.isUserUnlocked() ||
                    keyguard.isKeyguardLocked() || keyguard.isDeviceLocked())
                throw new IOException("Inactive Android profile");
            return lock;
        } catch (IOException | RuntimeException | LinkageError e) {
            lock.close();
            throw e;
        }
    }

    public interface Listener {
        void connected();
        void confirmClose(int request, int task, Decision decision);
        default void withdrawn(int request) { }
        void ended();
    }
    public interface Decision { void answer(boolean confirmed); }

    private static final String PACKAGE = "com.android.systemui";
    private static final ComponentName SERVICE = new ComponentName(PACKAGE, WindowWire.SERVICE);
    private final Context profile;
    private final UserHandle user;
    private final Handler worker;
    private final IBinder lifetime;
    private final Listener listener;
    private final ParcelFileDescriptor socket;
    private final Messenger replies;
    private final Map<Integer, Decision> pending = new HashMap<>();
    private final Runnable timeout = this::close;
    private final IBinder.DeathRecipient died = this::revoke;
    private int uid;
    private Messenger service;
    private boolean bound, linked, ready, closed;
    private volatile boolean revoked;

    // Takes ownership of the endpoint on entry. No Binder API is published.
    HostedWindowGrant(Context profile, UserHandle user, Handler handler, IBinder lifetime,
                             ParcelFileDescriptor socket, Listener listener) throws IOException {
        this.profile = profile;
        this.user = user;
        this.worker = handler;
        this.lifetime = lifetime;
        this.socket = socket;
        this.listener = listener;
        try {
            if (Process.myUid() != Process.SYSTEM_UID || Binder.getCallingUid() != Process.SYSTEM_UID ||
                    Looper.myLooper() == Looper.getMainLooper() || Looper.myLooper() != handler.getLooper() ||
                    listener == null || !active()) throw new SecurityException("Inactive window owner");
            replies = new Messenger(new Handler(handler.getLooper(), this::receive));
            uid = recipient();
            lifetime.linkToDeath(died, 0);
            linked = true;
            boolean accepted = profile.bindService(new Intent().setComponent(SERVICE), Context.BIND_AUTO_CREATE,
                    callback -> worker.post(callback), this);
            bound = true; // Even a refused binding needs to release the ServiceConnection.
            if (!accepted || !worker.postDelayed(timeout, 15000))
                throw new IOException("Cannot bind hosted windows");
        } catch (IOException | RuntimeException | RemoteException | LinkageError e) {
            disconnect();
            throw new IOException("Cannot open hosted windows", e);
        }
    }

    private int recipient() throws IOException {
        PackageManager pm = profile.getPackageManager();
        try {
            ServiceInfo info = pm.getServiceInfo(SERVICE,
                    PackageManager.ComponentInfoFlags.of(PackageManager.MATCH_SYSTEM_ONLY));
            ApplicationInfo app = info.applicationInfo;
            if (PACKAGE.equals(info.packageName) && WindowWire.SERVICE.equals(info.name) &&
                    info.enabled && !info.exported && !info.directBootAware && app.enabled &&
                    (app.flags & ApplicationInfo.FLAG_SYSTEM) != 0 &&
                    app.processName.equals(info.processName) && PACKAGE.equals(app.packageName) &&
                    user.equals(UserHandle.getUserHandleForUid(app.uid)) &&
                    pm.checkSignatures("android", PACKAGE) == PackageManager.SIGNATURE_MATCH)
                return app.uid;
        } catch (PackageManager.NameNotFoundException e) {
            throw new IOException(e);
        }
        throw new IOException("Unexpected SystemUI window owner");
    }

    private boolean active() {
        UserManager manager = profile.getSystemService(UserManager.class);
        KeyguardManager lock = profile.getSystemService(KeyguardManager.class);
        return !closed && !revoked && lifetime.isBinderAlive() && manager != null && manager.isUserUnlocked() &&
                manager.isUserForeground() && lock != null && !lock.isDeviceLocked() && !lock.isKeyguardLocked();
    }

    @Override public void onServiceConnected(ComponentName name, IBinder binder) {
        if (closed) return;
        try {
            if (!SERVICE.equals(name) || service != null || !active() || uid != recipient()) {
                close();
                return;
            }
            service = new Messenger(binder);
            try (ParcelFileDescriptor copy = socket.dup()) {
                service.send(WindowWire.open(copy, uid, replies));
            }
        } catch (IOException | RemoteException | RuntimeException e) {
            close();
        }
    }

    private boolean receive(Message message) {
        if (closed || message.sendingUid != uid || service == null) return true;
        try {
            int request = message.arg1, task = message.arg2;
            if (!active() || message.what == WindowWire.END) close();
            else if (!ready && message.what == WindowWire.READY) {
                worker.removeCallbacks(timeout);
                ready = true;
                listener.connected();
            } else if (ready && message.what == WindowWire.REMOVED) {
                if (pending.remove(request) != null) listener.withdrawn(request);
            }
            else if (ready && message.what == WindowWire.CLOSE_REQUEST &&
                    request > 0 && task > 0 && pending.size() < 16) {
                Decision decision = new Decision() {
                    @Override public void answer(boolean confirmed) {
                        worker.post(() -> {
                            if (!pending.remove(request, this) || closed) return;
                            try {
                                if (!active()) { close(); return; }
                                Message reply = Message.obtain(null, confirmed ? WindowWire.CONFIRM_CLOSE :
                                        WindowWire.KEEP, request, task);
                                reply.replyTo = replies;
                                service.send(reply);
                            } catch (RemoteException | RuntimeException e) { close(); }
                        });
                    }
                };
                if (pending.putIfAbsent(request, decision) != null) close();
                else listener.confirmClose(request, task, decision);
            } else close();
        } catch (RuntimeException e) { close(); }
        return true;
    }

    private void revoke() {
        revoked = true;
        worker.postAtFrontOfQueue(this::close);
    }
    @Override public void onBindingDied(ComponentName name) { close(); }
    @Override public void onNullBinding(ComponentName name) { close(); }
    @Override public void onServiceDisconnected(ComponentName name) { close(); }

    private void disconnect() {
        closed = true;
        pending.clear();
        if (worker != null) worker.removeCallbacks(timeout);
        if (socket != null) {
            try { Os.shutdown(socket.getFileDescriptor(), OsConstants.SHUT_RDWR); }
            catch (ErrnoException ignored) { }
            try { socket.close(); } catch (IOException ignored) { }
        }
        if (linked) {
            try { lifetime.unlinkToDeath(died, 0); }
            catch (java.util.NoSuchElementException ignored) { }
        }
        if (bound) {
            try { profile.unbindService(this); }
            catch (IllegalArgumentException ignored) { } // Already disconnected.
        }
    }

    @Override public void close() {
        if (Looper.myLooper() != worker.getLooper()) { revoke(); return; }
        if (closed) return;
        disconnect();
        listener.ended();
    }
}
