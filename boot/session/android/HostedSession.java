// SPDX-License-Identifier: MIT
package org.senemos.session;

import android.app.ActivityOptions;
import android.app.KeyguardManager;
import android.content.BroadcastReceiver;
import android.content.ComponentName;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.content.pm.LauncherActivityInfo;
import android.hardware.display.DisplayManager;
import android.os.Handler;
import android.os.Looper;
import android.os.MessageQueue;
import android.os.ParcelFileDescriptor;
import android.os.Process;
import android.os.UserHandle;
import android.os.UserManager;
import android.view.Display;
import android.view.MotionEvent;

import java.io.IOException;
import java.util.ArrayList;
import java.util.HashMap;
import java.util.Map;

// Application-window mode only. The trusted ROM task owner drives placement
// and removal events on the same dedicated handler as the display readers.
public final class HostedSession implements AutoCloseable {
    public interface Owner {
        void onLaunchRequested(int request, int displayId, ComponentName component);
        void onCloseRequested(int request, int taskId);
        void onRemoved(int request);
        void onEnded();
    }

    public interface ContactOwner extends Owner {
        boolean deliver(int request, int taskId, int displayId, MotionEvent event);
    }

    public interface ObservedOwner extends ContactOwner {
        void configureLaunch(int request, ActivityOptions options);
        boolean mayPresent(int request, int taskId, int displayId);
    }

    private final Context context;
    private final Handler handler;
    private final Owner owner;
    private final ParcelFileDescriptor control;
    private final SessionLink link;
    private final Map<Integer, Window> windows = new HashMap<>();
    private boolean closed;

    private final BroadcastReceiver revoke = new BroadcastReceiver() {
        @Override public void onReceive(Context c, Intent intent) { close(); }
    };

    private final class Window implements HostedDisplay.Listener {
        final int request;
        final int launchUid;
        final LauncherActivityInfo selection;
        long view;
        HostedDisplay surface;
        boolean cancelled;
        int displayId = Display.INVALID_DISPLAY;
        int taskId;

        Window(int request, LauncherActivityInfo selection) {
            this.request = request;
            this.selection = selection;
            launchUid = selection.getApplicationInfo().uid;
        }

        void attach(SessionLink.Event event) throws IOException {
            if (surface != null) throw new IOException("duplicate display");
            view = event.view;
            // The launcher can withdraw a selection while the Wayland
            // compositor is still preparing its first configure.
            if (cancelled) {
                onClosed();
                return;
            }
            ParcelFileDescriptor fd = ParcelFileDescriptor.adoptFd(event.detach());
            try {
                surface = new HostedDisplay(context.getSystemService(DisplayManager.class),
                        handler, fd, this, view);
            } finally {
                if (surface == null) fd.close();
            }
        }

        @Override public void configureLaunch(ActivityOptions options) {
            if (owner instanceof ObservedOwner observer) observer.configureLaunch(request, options);
        }

        @Override public boolean mayPresent() {
            return windows.get(request) == this && taskId > 0 &&
                    (!(owner instanceof ObservedOwner observer) ||
                            observer.mayPresent(request, taskId, displayId));
        }

        @Override public void onDisplay(Display target) {
            displayId = target.getDisplayId();
            if (!active() || !surface.requestLaunch(context, selection)) {
                surface.close();
                return;
            }
            owner.onLaunchRequested(request, displayId, selection.getComponentName());
        }

        @Override public void onClosed() {
            if (closed || !windows.remove(request, this)) return;
            try {
                link.finish(view);
            } catch (IOException e) {
                close();
            } finally {
                owner.onRemoved(request);
            }
        }
    }

    // On successful construction this object owns the passed endpoint.
    public HostedSession(Context context, Handler handler, ParcelFileDescriptor control, Owner owner)
            throws IOException {
        this.handler = handler;
        this.context = context;
        this.owner = owner;
        this.control = control;
        checkThread();
        if (owner == null || Looper.myLooper() == Looper.getMainLooper() || !active())
            throw new IllegalStateException("expected an unlocked foreground user and display thread");
        IntentFilter filter = new IntentFilter(Intent.ACTION_SCREEN_OFF);
        filter.addAction(Intent.ACTION_USER_BACKGROUND);
        filter.addAction(Intent.ACTION_SHUTDOWN);
        context.registerReceiver(revoke, filter, null, handler, Context.RECEIVER_NOT_EXPORTED);
        try {
            link = new SessionLink(control.getFd(), true);
            handler.getLooper().getQueue().addOnFileDescriptorEventListener(control.getFileDescriptor(),
                    MessageQueue.OnFileDescriptorEventListener.EVENT_INPUT, (fd, events) -> {
                        if (closed) return 0;
                        if ((events & MessageQueue.OnFileDescriptorEventListener.EVENT_ERROR) != 0 ||
                                !active()) close();
                        else dispatch();
                        return closed ? 0 : MessageQueue.OnFileDescriptorEventListener.EVENT_INPUT;
                    });
        } catch (IOException | RuntimeException | LinkageError e) {
            context.unregisterReceiver(revoke);
            throw e;
        }
    }

    private boolean active() {
        UserManager user = context.getSystemService(UserManager.class);
        KeyguardManager lock = context.getSystemService(KeyguardManager.class);
        return !closed && user != null && lock != null && user.isUserUnlocked() &&
                user.isUserForeground() && !lock.isDeviceLocked() && !lock.isKeyguardLocked();
    }

    private void checkThread() {
        if (handler.getLooper() != Looper.myLooper())
            throw new IllegalStateException("wrong session thread");
    }

    private void dispatch() {
        try (SessionLink.Event event = link.receive()) {
            Window w = windows.get(event.request);
            if (event.action == SessionLink.OFFER) {
                if (w == null) throw new IOException("unknown launcher request");
                w.attach(event);
            } else if (w != null) {
                if (w.view != event.view) throw new IOException("window mismatch");
                if (event.action == SessionLink.RETIRED || !w.mayPresent()) {
                    w.surface.close();
                } else if (event.action == SessionLink.START) {
                    ContactRoute.Target target = null;
                    if (owner instanceof ContactOwner input) {
                        target = motion -> active() && windows.get(w.request) == w && w.taskId > 0 &&
                                input.deliver(w.request, w.taskId, w.displayId, motion);
                    }
                    w.surface.approve(target);
                } else owner.onCloseRequested(w.request, w.taskId);
            }
        } catch (IOException | RuntimeException e) {
            close();
        }
    }

    // The selection comes from a current local launcher gesture. Component
    // names and user handles are never accepted over the frame channel.
    public int launch(LauncherActivityInfo selection) throws IOException {
        checkThread();
        if (!active()) {
            close();
            throw new IOException("user session inactive");
        }
        if (!Process.myUserHandle().equals(selection.getUser()))
            throw new IllegalArgumentException("different Android user");
        try {
            int request = link.open();
            windows.put(request, new Window(request, selection));
            return request;
        } catch (IOException e) {
            close();
            throw e;
        }
    }

    // This identity comes from the local Android launcher, never the host channel.
    int launchUid(int request) {
        checkThread();
        Window w = windows.get(request);
        if (w == null || w.cancelled || !active()) throw new IllegalStateException("inactive launch");
        return w.launchUid;
    }

    // Call only from the ROM's authoritative task observer. A launch return
    // or an image in the reader is insufficient to identify a task.
    public boolean placed(int request, int task, int display, UserHandle user, ComponentName base) {
        checkThread();
        if (!active()) {
            close();
            return false;
        }
        Window w = windows.get(request);
        if (w == null || w.surface == null) return false;
        if (task <= 0 || display <= Display.DEFAULT_DISPLAY || display != w.displayId ||
                !w.selection.getUser().equals(user) || !w.selection.getComponentName().equals(base) ||
                (w.taskId != 0 && w.taskId != task)) {
            w.surface.close();
            return false;
        }
        if (w.taskId == task) return true;
        try {
            link.bind(w.view, task);
            w.taskId = task;
            return windows.containsKey(request);
        } catch (IOException | RuntimeException e) {
            close();
            return false;
        }
    }

    public void removed(int request) {
        checkThread();
        Window w = windows.get(request);
        if (w == null) return;
        if (w.surface == null) w.cancelled = true;
        else w.surface.close();
    }

    @Override public void close() {
        checkThread();
        if (closed) return;
        closed = true;
        handler.getLooper().getQueue().removeOnFileDescriptorEventListener(control.getFileDescriptor());
        try { control.close(); } catch (IOException ignored) { }
        context.unregisterReceiver(revoke);
        for (Window w : new ArrayList<>(windows.values())) {
            if (w.surface != null) w.surface.close();
        }
        windows.clear();
        owner.onEnded();
    }
}
