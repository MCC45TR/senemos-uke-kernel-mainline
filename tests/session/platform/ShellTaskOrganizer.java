// SPDX-License-Identifier: MIT
package com.android.wm.shell;

import android.app.ActivityManager.RunningTaskInfo;
import android.view.SurfaceControl;

import java.util.ArrayList;
import java.util.HashMap;
import java.util.List;
import java.util.Map;

// Deterministic Shell event source in the isolated test DEX only.
public final class ShellTaskOrganizer {
    public java.util.concurrent.Executor getExecutor() { return Runnable::run; }
    public interface TaskAppearedListener {
        void onTaskAppeared(RunningTaskInfo info, SurfaceControl leash);
    }
    public interface TaskInfoChangedListener {
        void onTaskInfoChanged(RunningTaskInfo info);
    }
    public interface TaskVanishedListener {
        void onTaskVanished(RunningTaskInfo info);
    }

    public final Map<Integer, RunningTaskInfo> tasks = new HashMap<>();
    private final List<TaskAppearedListener> appeared = new ArrayList<>();
    private final List<TaskInfoChangedListener> changed = new ArrayList<>();
    private final List<TaskVanishedListener> vanished = new ArrayList<>();

    public void addTaskAppearedListener(TaskAppearedListener l) { appeared.add(l); }
    public void addTaskInfoChangedListener(TaskInfoChangedListener l) { changed.add(l); }
    public void addTaskVanishedListener(TaskVanishedListener l) { vanished.add(l); }
    public void removeTaskAppearedListener(TaskAppearedListener l) { appeared.remove(l); }
    public void removeTaskInfoChangedListener(TaskInfoChangedListener l) { changed.remove(l); }
    public void removeTaskVanishedListener(TaskVanishedListener l) { vanished.remove(l); }

    public RunningTaskInfo getRunningTaskInfo(int task) { return tasks.get(task); }

    public ArrayList<RunningTaskInfo> getRunningTasks(int display) {
        ArrayList<RunningTaskInfo> result = new ArrayList<>();
        for (RunningTaskInfo info : tasks.values())
            if (info.getDisplayId() == display) result.add(info);
        return result;
    }

    public void update(RunningTaskInfo info) {
        if (tasks.put(info.taskId, info) == null) {
            for (TaskAppearedListener l : appeared) l.onTaskAppeared(info, null);
        } else {
            for (TaskInfoChangedListener l : changed) l.onTaskInfoChanged(info);
        }
    }

    public void remove(int task) {
        RunningTaskInfo info = tasks.remove(task);
        for (TaskVanishedListener l : vanished) l.onTaskVanished(info);
    }

    public boolean detached() {
        return appeared.isEmpty() && changed.isEmpty() && vanished.isEmpty();
    }
}
