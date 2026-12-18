// SPDX-License-Identifier: MIT
package org.senemos.session;

import android.app.Service;
import android.content.Intent;
import android.os.Handler;
import android.os.HandlerThread;
import android.os.IBinder;
import android.os.Message;
import android.os.Messenger;
import android.os.ParcelFileDescriptor;
import android.os.Process;
import android.os.RemoteException;

import com.android.wm.shell.ShellTaskOrganizer;

import java.io.IOException;

// Non-exported bound service in SystemUI. The organizer is registered
// by the ROM, never created or registered by this service.
public final class WindowService extends Service implements ShellWindows.Policy {
    private static volatile ShellTaskOrganizer organizer;
    private static WindowService bound;

    public static synchronized void registered(ShellTaskOrganizer source) {
        if (organizer == source) return;
        if (bound != null) bound.stop();
        organizer = source;
    }

    public static synchronized void unregistered(ShellTaskOrganizer source) {
        if (organizer == source) registered(null);
    }

    private final WindowWire.Pending pending = new WindowWire.Pending();
    private final HandlerThread thread = new HandlerThread("HostedAndroidWindows");
    private final IBinder.DeathRecipient death = this::stop;
    private Handler worker;
    private Messenger incoming;
    private volatile Messenger owner;
    private volatile HostedSession windows;
    private volatile ShellTaskOrganizer source;
    private volatile boolean stopped;

    @Override public void onCreate() {
        super.onCreate();
        thread.start();
        worker = new Handler(thread.getLooper(), this::receive);
        incoming = new Messenger(worker);
    }

    @Override public IBinder onBind(Intent intent) {
        synchronized (WindowService.class) {
            if (bound != null || stopped || organizer == null) return null;
            bound = this;
            source = organizer;
            return incoming.getBinder();
        }
    }

    private boolean receive(Message message) {
        ParcelFileDescriptor socket = message.obj instanceof ParcelFileDescriptor fd ? fd : null;
        try {
            // Android's Messenger implementation stamps sendingUid at delivery.
            if (stopped || source == null || source != organizer ||
                    !WindowWire.accepts(message, owner, Process.myUid())) return true;
            if (message.what == WindowWire.OPEN) {
                owner = message.replyTo;
                owner.getBinder().linkToDeath(death, 0);
                windows = ShellWindows.openWithPicker(this, worker, socket, source,
                        source.getExecutor(), this);
                socket = null; // HostedSession owns the descriptor.
                if (!active()) stop();
                else reply(WindowWire.READY, 0, 0);
            } else if (message.what == WindowWire.END || !active()) {
                stop();
            } else if (pending.answer(message.arg1, message.arg2) &&
                    message.what == WindowWire.CONFIRM_CLOSE) {
                windows.removed(message.arg1);
            }
        } catch (IOException | RemoteException | RuntimeException | LinkageError e) {
            stop();
        } finally {
            if (socket != null) try { socket.close(); } catch (IOException ignored) { }
        }
        return true;
    }

    @Override public boolean active() {
        Messenger current = owner;
        HostedSession session = windows;
        return !stopped && source != null && organizer == source && current != null &&
                current.getBinder().isBinderAlive() && session != null && session.active();
    }

    private void reply(int what, int request, int task) {
        if (owner == null) return;
        try { owner.send(Message.obtain(null, what, request, task)); }
        catch (RemoteException e) { stop(); }
    }

    @Override public boolean allowContact(int request, int task, int display) {
        return request > 0 && task > 0 && display > 0 && active();
    }

    @Override public void onCloseRequested(int request, int task) {
        if (active() && pending.offer(request, task)) reply(WindowWire.CLOSE_REQUEST, request, task);
    }

    @Override public void onRemoved(int request) {
        pending.remove(request);
        reply(WindowWire.REMOVED, request, 0);
    }

    @Override public void onEnded() {
        stopped = true;
        windows = null;
        pending.clear();
        if (owner != null) {
            reply(WindowWire.END, 0, 0);
            try { owner.getBinder().unlinkToDeath(death, 0); }
            catch (java.util.NoSuchElementException ignored) { }
            owner = null;
        }
    }

    private void stop() {
        stopped = true;
        worker.postAtFrontOfQueue(() -> {
            if (windows != null) windows.close();
            else onEnded();
        });
    }

    @Override public boolean onUnbind(Intent intent) {
        stop();
        return false;
    }

    @Override public void onDestroy() {
        synchronized (WindowService.class) {
            if (bound == this) bound = null;
        }
        stop();
        thread.quitSafely();
        super.onDestroy();
    }
}
