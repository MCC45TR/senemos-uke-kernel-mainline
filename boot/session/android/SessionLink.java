// SPDX-License-Identifier: MIT
package org.senemos.session;

import java.io.IOException;
import java.util.HashMap;
import java.util.HashSet;
import java.util.Map;
import java.util.Set;

// One dedicated handler owns the link. A fresh, inherited socket pair is
// the session boundary. No filesystem or abstract socket is opened.
final class SessionLink {
    static { System.loadLibrary("uke_frames"); }
    private static native boolean send(int fd, int action, long view, int request, int task);
    private static native boolean recv(int fd, long[] data);
    private static native void discard(int fd);
    private static final int WINDOWS = 1, OUTPUTS = 2, OPEN = 3, BOUND = 5, FINISHED = 7;
    static final int OFFER = 4, CLOSE = 6, RETIRED = 8, START = 9;

    static final class Event implements AutoCloseable {
        final int action, request;
        final long view;
        private int guest;
        private Event(long[] data) {
            action = (int) data[0];
            view = data[1];
            request = (int) data[2];
            guest = (int) data[3];
        }
        int detach() {
            if (guest < 0) throw new IllegalStateException("no frame descriptor");
            int fd = guest;
            guest = -1;
            return fd;
        }
        int borrowed() {
            if (guest < 0) throw new IllegalStateException("no frame descriptor");
            return guest;
        }
        @Override public void close() {
            if (guest >= 0) discard(detach());
        }
    }

    private static final class Binding {
        final int request;
        int task = -1;
        boolean started;
        boolean finished;
        Binding(int id) { request = id; }
    }

    private final int fd;
    private final boolean windows;
    private final Set<Integer> pending = new HashSet<>();
    private final Map<Long, Binding> live = new HashMap<>();
    private int next;
    private long newest;

    SessionLink(int control, boolean windowed) throws IOException {
        fd = control;
        windows = windowed;
        write(windows ? WINDOWS : OUTPUTS, 0, 0, 0);
    }

    private void write(int kind, long view, int request, int task) throws IOException {
        if (!send(fd, kind, view, request, task)) throw new IOException("session channel lost");
    }

    int open() throws IOException {
        if (!windows || next == Integer.MAX_VALUE || pending.size() + live.size() >= 16)
            throw new IllegalStateException("no new application window available");
        int id = ++next;
        write(OPEN, 0, id, 0);
        pending.add(id);
        return id;
    }

    Event receive() throws IOException {
        long[] data = new long[4];
        if (!recv(fd, data)) throw new IOException("invalid session command or disconnect");
        Event event = new Event(data);
        if (event.action == OFFER) {
            if (event.view <= newest || live.size() >= 16 ||
                    (windows ? !pending.remove(event.request) : event.request != 0)) {
                event.close();
                throw new IOException("unrequested display");
            }
            newest = event.view;
            live.put(event.view, new Binding(event.request));
        } else {
            Binding binding = live.get(event.view);
            if (binding == null || event.request != binding.request)
                throw new IOException("unknown display");
            if (event.action == START) {
                if (binding.task < 0 || binding.started)
                    throw new IOException("unexpected display activation");
                binding.started = true;
            }
            if (event.action == RETIRED) live.remove(event.view);
        }
        return event;
    }

    void bind(long view, int task) throws IOException {
        Binding binding = live.get(view);
        if (binding == null || binding.finished || binding.task != -1 ||
                (windows ? task <= 0 : task != 0)) throw new IOException("invalid task placement");
        if (windows) {
            for (Binding b : live.values())
                if (b.task == task && !b.finished) throw new IOException("task already bound");
        }
        write(BOUND, view, binding.request, task);
        binding.task = task;
    }

    void finish(long view) throws IOException {
        Binding binding = live.get(view);
        if (binding == null || binding.finished) return;
        binding.finished = true;
        write(FINISHED, view, binding.request, 0);
    }
}
