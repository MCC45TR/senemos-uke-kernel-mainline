// SPDX-License-Identifier: MIT
package org.senemos.session;

import android.os.ParcelFileDescriptor;
import android.system.ErrnoException;
import android.system.Os;
import android.system.OsConstants;
import android.system.StructPollfd;
import android.view.MotionEvent;

import java.io.FileDescriptor;
import java.io.IOException;
import java.nio.ByteBuffer;
import java.util.ArrayList;

// Full-display login only. The trusted compositor supplies public RGBA
// buffers and a local wake descriptor for damage, lock and shutdown.
public final class HostedOutputs implements AutoCloseable {
    public static final class Output {
        public final long view;
        public final boolean primary;
        public final int width, height, dpi;
        public final float refresh;

        private Output(long view, boolean primary, FrameStream stream) {
            this.primary = primary;
            this.view = view;
            width = stream.width();
            height = stream.height();
            dpi = stream.dpi();
            refresh = stream.refresh();
        }
    }

    public interface ContactTarget {
        boolean deliver(Output output, int displayId, MotionEvent event);
    }

    public enum Change { CONFIGURE, READY, CONTACT, RETIRE, WAKE, END }
    public static final class Event {
        public final Change change;
        public final Output output;
        private Event(Change change, Output output) {
            this.change = change;
            this.output = output;
        }
    }

    private static StructPollfd watch(FileDescriptor fd) {
        StructPollfd p = new StructPollfd();
        p.fd = fd;
        p.events = (short) OsConstants.POLLIN;
        return p;
    }

    private static final class Route {
        final long view;
        final boolean primary;
        final ParcelFileDescriptor fd;
        final StructPollfd poll;
        final FrameStream stream;
        boolean bound, started;
        Output current;
        int displayId = -1;
        ContactRoute contacts;

        Route(SessionLink.Event offer) {
            primary = offer.primary;
            view = offer.view;
            fd = ParcelFileDescriptor.adoptFd(offer.detach());
            poll = watch(fd.getFileDescriptor());
            stream = new FrameStream(fd.getFd(), view);
        }

        void release() {
            started = false;
            if (contacts != null) contacts.cancel();
            try { fd.close(); } catch (IOException ignored) { }
        }

        // RETIRED travels separately from frame data. Only a confirmed
        // peer hangup can turn a failed send into an ordinary withdrawal.
        boolean hungUp() {
            try {
                return Os.poll(new StructPollfd[]{poll}, 0) > 0 &&
                        (poll.revents & OsConstants.POLLHUP) != 0;
            } catch (ErrnoException e) {
                return false;
            }
        }
    }

    private final Thread owner = Thread.currentThread();
    private final ParcelFileDescriptor control;
    private final StructPollfd session, wake;
    private final SessionLink link;
    private final ArrayList<Route> routes = new ArrayList<>();
    private StructPollfd[] watched;
    private int cursor;
    private boolean closed;

    // Own control after successful construction. Borrow localWake until close.
    public HostedOutputs(ParcelFileDescriptor control, FileDescriptor localWake) throws IOException {
        this.control = control;
        session = watch(control.getFileDescriptor());
        if (!localWake.valid() || localWake == session.fd)
            throw new IllegalArgumentException("expected independent compositor wake source");
        wake = watch(localWake);
        link = new SessionLink(control.getFd(), false, true);
    }

    private void checkThread() {
        if (Thread.currentThread() != owner) throw new IllegalStateException("wrong output thread");
    }

    private Route find(long view) {
        for (Route r : routes) if (r.view == view) return r;
        return null;
    }

    // Bind only after the compositor has reserved a distinct public output.
    // Subsequent configure events replace the token but keep that binding.
    public void attach(Output output) throws IOException {
        attach(output, -1, null);
    }

    public void attach(Output output, int displayId, ContactTarget target) throws IOException {
        checkThread();
        Route r = find(output.view);
        if (r == null || r.current != output || r.bound)
            throw new IllegalStateException("stale or attached output");
        if (target != null) {
            if (displayId < 0 || output.primary != (displayId == android.view.Display.DEFAULT_DISPLAY))
                throw new IllegalArgumentException("wrong Android display role");
            for (Route active : routes) {
                if (active.displayId == displayId)
                    throw new IllegalArgumentException("display already assigned");
            }
            r.contacts = new ContactRoute(displayId, event -> target.deliver(r.current, displayId, event));
            r.displayId = displayId;
        } else if (displayId != -1) throw new IllegalArgumentException("missing contact target");
        try {
            link.bind(r.view, 0);
            r.bound = true;
        } catch (IOException e) {
            close();
            throw e;
        }
    }

    public boolean ready(Output output) {
        checkThread();
        Route r = find(output.view);
        return r != null && r.current == output && r.started && r.stream.ready();
    }

    // A later revision, withdrawal or outstanding frame invalidates a send.
    public boolean submit(Output output, ByteBuffer publicRgba, int rowStride) throws IOException {
        if (!ready(output)) return false;
        Route r = find(output.view);
        try {
            r.stream.send(publicRgba, rowStride);
            return true;
        } catch (IOException e) {
            if (r.hungUp()) {
                r.started = false;
                return false; // The next poll delivers RETIRE or END.
            }
            close();
            throw e;
        }
    }

    private Event retire(Route r) {
        routes.remove(r);
        watched = null;
        r.release();
        return r.current == null ? null : new Event(Change.RETIRE, r.current);
    }

    private Event command() throws IOException {
        try (SessionLink.Event e = link.receive()) {
            if (e.action == SessionLink.OFFER) {
                routes.add(new Route(e));
                watched = null;
                return null;
            }
            Route r = find(e.view);
            // A hangup on a per-output socket can precede RETIRED.
            if (r == null) return null;
            if (e.action == SessionLink.RETIRED) return retire(r);
            if (e.action == SessionLink.CLOSE) return end();
            if (e.action != SessionLink.START || !r.bound)
                throw new IOException("unexpected output command");
            r.started = true;
            return new Event(Change.READY, r.current);
        }
    }

    private Event end() {
        close();
        return new Event(Change.END, null);
    }

    // Block with no refresh timer. Control revocation takes precedence
    // over damage. Rotate the first route examined for fairness.
    public Event next() throws IOException {
        checkThread();
        if (closed) throw new IllegalStateException("closed session");
        try {
            for (;;) {
                if (watched == null) {
                    watched = new StructPollfd[routes.size() + 2];
                    watched[0] = session;
                    watched[1] = wake;
                    for (int i = 0; i < routes.size(); i++) watched[i + 2] = routes.get(i).poll;
                }
                try {
                    Os.poll(watched, -1);
                } catch (ErrnoException e) {
                    if (e.errno == OsConstants.EINTR) continue;
                    throw new IOException("output poll failed", e);
                }
                if ((session.revents & ~session.events) != 0 ||
                        (wake.revents & ~wake.events) != 0) return end();
                if (wake.revents != 0) return new Event(Change.WAKE, null);
                if (session.revents != 0) {
                    Event e = command();
                    if (e != null) return e;
                    continue;
                }
                for (int i = 0; i < routes.size(); i++) {
                    cursor %= routes.size();
                    Route r = routes.get(cursor++);
                    if (r.poll.revents == 0) continue;
                    if ((r.poll.revents & ~r.poll.events) != 0) {
                        Event e = retire(r);
                        if (e != null) return e;
                        break;
                    }
                    int kind = r.stream.next(r.contacts == null ? null : r.contacts.sample);
                    if (kind == FrameStream.CONTACT) {
                        if (!r.started || r.contacts == null) throw new IOException("inactive display");
                        r.contacts.deliver();
                        return new Event(Change.CONTACT, r.current);
                    }
                    if (kind == FrameStream.CONFIGURE) {
                        if (r.contacts != null) r.contacts.cancel();
                        r.current = new Output(r.view, r.primary, r.stream);
                        return new Event(Change.CONFIGURE, r.current);
                    }
                    return new Event(Change.READY, r.current);
                }
            }
        } catch (IOException | RuntimeException e) {
            close();
            throw e;
        }
    }

    @Override public void close() {
        checkThread();
        if (closed) return;
        closed = true;
        try { control.close(); } catch (IOException ignored) { }
        for (Route r : routes) r.release();
        routes.clear();
        watched = null;
    }
}
