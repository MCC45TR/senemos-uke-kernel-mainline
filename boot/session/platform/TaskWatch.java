// SPDX-License-Identifier: MIT
package org.senemos.session;

import android.app.ActivityManager.RunningTaskInfo;
import android.app.ActivityOptions;
import android.content.ComponentName;
import android.hardware.input.InputManager;
import android.os.Binder;
import android.os.IBinder;
import android.os.UserHandle;
import android.view.InputDevice;
import android.view.InputEvent;
import android.view.MotionEvent;
import android.view.SurfaceControl;

import com.android.wm.shell.ShellTaskOrganizer;

import java.util.concurrent.Executor;

// Compiled inside WM Shell. Never take control of the task or its surface.
final class TaskWatch implements ShellTaskOrganizer.TaskAppearedListener,
        ShellTaskOrganizer.TaskInfoChangedListener, ShellTaskOrganizer.TaskVanishedListener {
    interface Target {
        void placed(int task);
        void revoke();
    }

    interface Input {
        boolean send(InputEvent event, int mode, int targetUid);
    }

    private final ShellTaskOrganizer organizer;
    private final Executor shell;
    private final Executor session;
    private final IBinder cookie;
    private final UserHandle user;
    private final ComponentName component;
    private final int display;
    private final int uid;
    private final Target target;

    // Only Shell writes task and focused. The display handler can withdraw
    // the watch before registration or while placement is queued.
    private volatile boolean stopped;
    private volatile boolean invalid;
    private volatile boolean focused;
    private volatile int task;
    private int candidate;
    private boolean registered;

    static IBinder mark(ActivityOptions options) {
        IBinder cookie = new Binder();
        options.setLaunchCookie(cookie);
        return cookie;
    }

    TaskWatch(ShellTaskOrganizer organizer, Executor shell, Executor session, IBinder cookie,
              UserHandle user, ComponentName component, int display, int uid, Target target) {
        if (cookie == null || user == null || component == null || display <= 0 ||
                uid <= 0 || !user.equals(UserHandle.getUserHandleForUid(uid)))
            throw new IllegalArgumentException("incomplete launch");
        this.organizer = organizer;
        this.shell = shell;
        this.session = session;
        this.cookie = cookie;
        this.user = user;
        this.component = component;
        this.display = display;
        this.uid = uid;
        this.target = target;
    }

    void start() {
        shell.execute(() -> {
            if (stopped || registered) return;
            registered = true;
            organizer.addTaskVanishedListener(this);
            organizer.addTaskInfoChangedListener(this);
            organizer.addTaskAppearedListener(this);
            // Launch may have completed before registration. Enumerate on
            // Shell's own executor and include every task on this display.
            var initial = organizer.getRunningTasks(display);
            if (initial.size() > 1) invalidate();
            else if (!initial.isEmpty()) observe(initial.get(0));
        });
    }

    void stop() {
        if (stopped) return;
        stopped = true;
        shell.execute(() -> {
            if (!registered) return;
            organizer.removeTaskAppearedListener(this);
            organizer.removeTaskInfoChangedListener(this);
            organizer.removeTaskVanishedListener(this);
            registered = false;
        });
    }

    private void invalidate() {
        if (invalid || stopped) return;
        invalid = true;
        session.execute(() -> {
            if (!stopped) target.revoke();
        });
    }

    private boolean matches(RunningTaskInfo info) {
        return info != null && info.taskId > 0 && info.getDisplayId() == display &&
                user.equals(UserHandle.of(info.userId)) && info.containsLaunchCookie(cookie) &&
                info.effectiveUid == uid && info.isRunning && info.isVisible() &&
                component.equals(info.baseActivity) &&
                info.topActivity != null &&
                component.getPackageName().equals(info.topActivity.getPackageName()) &&
                (!"com.android.systemui".equals(component.getPackageName()) ||
                        component.equals(info.topActivity));
    }

    private void observe(RunningTaskInfo info) {
        if (stopped || invalid) return;
        if (info.getDisplayId() != display) {
            if ((candidate > 0 && candidate == info.taskId) || info.containsLaunchCookie(cookie))
                invalidate();
            return;
        }
        if (info.taskId <= 0 || (candidate != 0 && candidate != info.taskId)) {
            invalidate();
            return;
        }
        candidate = info.taskId;
        if (task == 0 && !info.isVisible()) return;
        if (!matches(info)) {
            invalidate();
            return;
        }
        focused = info.isFocused;
        if (task != 0) return;
        task = info.taskId;
        session.execute(() -> {
            if (stopped || invalid) return;
            if (current(task, display, false)) target.placed(task);
            else target.revoke();
        });
    }

    // Called on the session handler. Shell notifications can lag behind
    // launch and removal. Revalidate the cookie before using a task ID.
    boolean current(int id, int screen, boolean input) {
        if (id <= 0 || task != id || screen != display || stopped || invalid ||
                (input && !focused)) return false;
        RunningTaskInfo info = organizer.getRunningTaskInfo(id);
        return matches(info) && info.taskId == id && (!input || info.isFocused) &&
                !stopped && !invalid;
    }

    // InputDispatcher also checks the UID at dispatch time. Never retry
    // against the default display or with an unrestricted target.
    boolean contact(int id, int screen, MotionEvent event, Input input) {
        if (event == null || event.getDisplayId() != display ||
                (event.getSource() != InputDevice.SOURCE_TOUCHSCREEN &&
                 event.getSource() != InputDevice.SOURCE_STYLUS) ||
                !current(id, screen, true)) return false;
        try {
            return input.send(event, InputManager.INJECT_INPUT_EVENT_MODE_WAIT_FOR_RESULT, uid);
        } catch (SecurityException | IllegalArgumentException | IllegalStateException e) {
            return false;
        }
    }

    @Override public void onTaskAppeared(RunningTaskInfo info, SurfaceControl leash) {
        observe(info);
    }

    @Override public void onTaskInfoChanged(RunningTaskInfo info) {
        observe(info);
    }

    @Override public void onTaskVanished(RunningTaskInfo info) {
        if ((candidate > 0 && candidate == info.taskId) || info.containsLaunchCookie(cookie))
            invalidate();
    }
}
