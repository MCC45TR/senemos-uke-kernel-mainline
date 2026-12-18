// SPDX-License-Identifier: MIT
package org.senemos.session;

import android.app.ActivityManager.RunningTaskInfo;
import android.app.ActivityOptions;
import android.content.ComponentName;
import android.os.IBinder;
import android.os.UserHandle;

import com.android.wm.shell.ShellTaskOrganizer;

import java.util.ArrayDeque;
import java.util.function.Consumer;

// Use framework objects from the ROM. Only the two queues and Shell events are simulated.
final class TaskPeer implements TaskWatch.Target {
    private final ArrayDeque<Runnable> shell = new ArrayDeque<>(), session = new ArrayDeque<>();
    private final ShellTaskOrganizer source = new ShellTaskOrganizer();
    private final ComponentName main = new ComponentName("org.example.draw", "Main");
    private final IBinder cookie = TaskWatch.mark(ActivityOptions.makeBasic());
    private final TaskWatch watch = new TaskWatch(source, shell::add, session::add,
            cookie, UserHandle.of(10), main, 6, 1010123, this);
    private int placed, withdrawn;

    private static void check(boolean value) {
        if (!value) throw new AssertionError("task observation");
    }

    private static void drain(ArrayDeque<Runnable> queue) {
        while (!queue.isEmpty()) queue.remove().run();
    }

    @Override public void placed(int id) {
        check(id == 21 && placed == 0 && withdrawn == 0);
        placed++;
    }

    @Override public void revoke() {
        check(withdrawn++ == 0);
        watch.stop();
    }

    private RunningTaskInfo task(int id, IBinder mark) {
        RunningTaskInfo info = new RunningTaskInfo();
        info.taskId = id;
        info.displayId = 6;
        info.userId = 10;
        info.effectiveUid = 1010123;
        info.baseActivity = main;
        info.topActivity = new ComponentName(main.getPackageName(), "Edit");
        info.isRunning = info.isVisible = info.isFocused = true;
        if (mark != null) info.addLaunchCookie(mark);
        return info;
    }

    private void start() {
        watch.start();
        drain(shell);
    }

    private void end(int expected, int revoked) {
        drain(session);
        check(placed == expected && withdrawn == revoked);
        watch.stop();
        drain(shell);
        check(source.detached() && !watch.current(21, 6, false));
    }

    private static void change(Consumer<RunningTaskInfo> edit) {
        TaskPeer p = new TaskPeer();
        p.start();
        RunningTaskInfo info = p.task(21, p.cookie);
        p.source.update(info);
        drain(p.session);
        check(p.watch.current(21, 6, true));
        edit.accept(info);
        p.source.update(info);
        check(!p.watch.current(21, 6, false));
        p.end(1, 1);
    }

    static void run() {
        TaskPeer p = new TaskPeer();
        for (int uid : new int[]{-1, 0, 10123}) {
            try {
                new TaskWatch(p.source, p.shell::add, p.session::add, p.cookie,
                        UserHandle.of(10), p.main, 6, uid, p);
                throw new AssertionError("accepted invalid or different user's UID");
            } catch (IllegalArgumentException expected) { }
        }
        RunningTaskInfo info = p.task(21, p.cookie);
        p.source.update(info);
        p.start();
        drain(p.session);
        check(p.placed == 1 && !p.watch.current(21, 8, false) && !p.watch.current(22, 6, true));
        info.isFocused = false;
        p.source.update(info);
        check(p.watch.current(21, 6, false) && !p.watch.current(21, 6, true));
        info.isFocused = true;
        p.source.update(info);
        check(p.watch.current(21, 6, true));
        p.source.remove(21);
        check(!p.watch.current(21, 6, true));
        p.end(1, 1);

        p = new TaskPeer();
        p.start();
        info = p.task(21, p.cookie);
        info.isVisible = false;
        p.source.update(info);
        drain(p.session);
        check(p.placed == 0 && p.withdrawn == 0);
        info.isVisible = true;
        p.source.update(info);
        p.source.remove(21);
        p.end(0, 1);

        p = new TaskPeer();
        p.source.update(p.task(21, p.cookie));
        p.source.update(p.task(22, null));
        p.start();
        p.end(0, 1);

        p = new TaskPeer();
        p.start();
        p.source.update(p.task(21, p.cookie));
        drain(p.session);
        p.source.update(p.task(22, null));
        p.end(1, 1);

        p = new TaskPeer();
        p.start();
        p.source.update(p.task(21, p.cookie));
        p.source.tasks.put(21, p.task(21, TaskWatch.mark(ActivityOptions.makeBasic())));
        p.end(0, 1);

        p = new TaskPeer();
        p.start();
        p.source.update(p.task(21, null));
        p.end(0, 1);

        p = new TaskPeer();
        p.start();
        p.source.update(p.task(21, p.cookie));
        p.watch.stop();
        p.end(0, 0);

        p = new TaskPeer();
        p.watch.start();
        p.watch.stop();
        p.end(0, 0);

        change(t -> t.displayId = 7);
        change(t -> t.userId = 0);
        change(t -> t.effectiveUid++);
        change(t -> t.isRunning = false);
        change(t -> t.isVisible = false);
        change(t -> t.topActivity = new ComponentName("org.example.other", "Main"));
        change(t -> t.baseActivity = t.topActivity);
        for (boolean deviceFirst : new boolean[]{false, true}) {
            ArrayDeque<Integer> closes = new ArrayDeque<>();
            WindowLock lock = new WindowLock(() -> closes.add(1));
            lock.onDeviceLockedStateChanged(false);
            lock.onKeyguardLockedStateChanged(false);
            check(!lock.blocked() && closes.isEmpty());
            if (deviceFirst) lock.onDeviceLockedStateChanged(true);
            else lock.onKeyguardLockedStateChanged(true);
            check(lock.blocked() && closes.size() == 1);
            lock.onKeyguardLockedStateChanged(true);
            lock.onDeviceLockedStateChanged(true);
            lock.onKeyguardLockedStateChanged(false);
            lock.onDeviceLockedStateChanged(false);
            lock.close();
            check(lock.blocked() && closes.size() == 1);
            WindowLock stopped = new WindowLock(() -> closes.add(1));
            stopped.close();
            stopped.onDeviceLockedStateChanged(true);
            check(stopped.blocked() && closes.size() == 1);
        }
        System.err.println("PASS Android 17 window lock with simulated keyguard and device callbacks");
        System.err.println("PASS Android 17 task matching with simulated Shell callbacks");
    }
}
