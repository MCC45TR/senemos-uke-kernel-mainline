// SPDX-License-Identifier: MIT
package org.senemos.session;

import android.app.ActivityOptions;
import android.app.KeyguardManager;
import android.content.ComponentName;
import android.content.Context;
import android.hardware.input.InputManager;
import android.os.Handler;
import android.os.IBinder;
import android.os.ParcelFileDescriptor;
import android.os.Process;
import android.os.UserHandle;
import android.view.MotionEvent;

import com.android.wm.shell.ShellTaskOrganizer;

import java.io.IOException;
import java.util.HashMap;
import java.util.Map;
import java.util.concurrent.Executor;

// Platform-only adapter for the existing per-user WM Shell process.
public final class ShellWindows implements HostedSession.ObservedOwner {
    public interface Policy {
        default boolean active() { return true; }
        boolean allowContact(int request, int task, int display);
        void onCloseRequested(int request, int task);
        void onRemoved(int request);
        void onEnded();
    }

    private final ShellTaskOrganizer organizer;
    private final Executor shell;
    private final Executor session;
    private final Policy policy;
    private final TaskWatch.Input input;
    private final UserHandle user;
    private final WindowLock lock;
    private final Map<Integer, IBinder> pending = new HashMap<>();
    private final Map<Integer, TaskWatch> watches = new HashMap<>();
    private HostedSession windows;
    private int pickerRequest;
    private int pickerTask;

    private ShellWindows(ShellTaskOrganizer organizer, Executor shell, Handler handler, Policy policy,
                         InputManager manager) {
        if (organizer == null || shell == null || policy == null || manager == null)
            throw new IllegalArgumentException("missing Shell integration");
        this.organizer = organizer;
        this.shell = shell;
        this.policy = policy;
        input = manager::injectInputEvent;
        user = Process.myUserHandle();
        session = callback -> handler.post(callback);
        lock = new WindowLock(() -> handler.postAtFrontOfQueue(() -> {
            if (windows != null) windows.close();
        }));
    }

    public static HostedSession open(Context context, Handler handler, ParcelFileDescriptor control,
                                     ShellTaskOrganizer organizer, Executor shellMain, Policy policy)
            throws IOException {
        return open(context, handler, control, organizer, shellMain, policy, false);
    }

    public static HostedSession openWithPicker(Context context, Handler handler, ParcelFileDescriptor control,
                                               ShellTaskOrganizer organizer, Executor shellMain, Policy policy)
            throws IOException {
        return open(context, handler, control, organizer, shellMain, policy, true);
    }

    private static HostedSession open(Context context, Handler handler, ParcelFileDescriptor control,
                                      ShellTaskOrganizer organizer, Executor shellMain, Policy policy,
                                      boolean picker) throws IOException {
        ShellWindows owner = new ShellWindows(organizer, shellMain, handler, policy,
                context.getSystemService(InputManager.class));
        owner.lock.start(context.getSystemService(KeyguardManager.class));
        try {
            owner.windows = new HostedSession(context, handler, control, owner);
            if (picker) owner.showPicker(handler);
            return owner.windows;
        } catch (IOException | RuntimeException | LinkageError e) {
            if (owner.windows != null) owner.windows.close();
            else owner.lock.close();
            throw e;
        }
    }

    private void showPicker(Handler handler) throws IOException {
        pickerRequest = windows.launchPicker(new AppPicker.Ticket(handler) {
            @Override boolean active(boolean focused) {
                try {
                    if (display <= 0 || !policy.active() || lock.blocked() || !windows.active()) return false;
                } catch (RuntimeException e) {
                    windows.close();
                    return false;
                }
                if (!focused) return true;
                TaskWatch watch = watches.get(pickerRequest);
                return watch != null && pickerTask > 0 && watch.current(pickerTask, display, true);
            }
            @Override void launch(HostedSession.Choice selection) {
                try {
                    windows.launchChoice(selection);
                } catch (IOException e) {
                    windows.close();
                }
            }
        });
    }

    @Override public void configureLaunch(int request, ActivityOptions options) {
        if (lock.blocked()) throw new IllegalStateException("Android session locked");
        if (pending.putIfAbsent(request, TaskWatch.mark(options)) != null)
            throw new IllegalStateException("duplicate launch");
    }

    @Override public void onLaunchRequested(int request, int display, ComponentName component) {
        TaskWatch watch = new TaskWatch(organizer, shell, session, pending.remove(request),
                user, component, display, windows.launchUid(request), new TaskWatch.Target() {
                    @Override public void placed(int task) {
                        if (!windows.placed(request, task, display, user, component)) revoke();
                        else if (request == pickerRequest) pickerTask = task;
                    }
                    @Override public void revoke() { windows.removed(request); }
                });
        if (watches.putIfAbsent(request, watch) != null)
            throw new IllegalStateException("duplicate watch");
        watch.start();
    }

    @Override public boolean mayPresent(int request, int task, int display) {
        TaskWatch watch = watches.get(request);
        return policy.active() && !lock.blocked() && watch != null && watch.current(task, display, false);
    }

    @Override public boolean deliver(int request, int task, int display, MotionEvent event) {
        TaskWatch watch = watches.get(request);
        return !lock.blocked() && watch != null && watch.current(task, display, true) &&
                policy.allowContact(request, task, display) && !lock.blocked() &&
                watch.contact(task, display, event, input);
    }

    @Override public void onCloseRequested(int request, int task) {
        if (!lock.blocked()) policy.onCloseRequested(request, task);
    }

    @Override public void onRemoved(int request) {
        if (request == pickerRequest) pickerTask = 0;
        pending.remove(request);
        TaskWatch watch = watches.remove(request);
        if (watch != null) watch.stop();
        policy.onRemoved(request);
    }

    @Override public void onEnded() {
        pending.clear();
        for (TaskWatch watch : watches.values()) watch.stop();
        watches.clear();
        try {
            lock.close();
        } finally {
            policy.onEnded();
        }
    }
}
