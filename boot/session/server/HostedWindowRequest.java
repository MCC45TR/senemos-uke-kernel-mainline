// SPDX-License-Identifier: MIT
package com.android.server.uke;

import android.content.Context;
import android.os.Binder;
import android.os.FileObserver;
import android.os.Handler;
import android.os.HandlerThread;
import android.os.UserHandle;
import android.system.ErrnoException;
import android.system.Os;
import android.system.OsConstants;
import android.system.StructStat;
import android.system.UnixSocketAddress;

import java.io.File;
import java.io.FileDescriptor;
import java.io.IOException;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.util.concurrent.atomic.AtomicBoolean;
import java.util.function.Function;

// Only the supervisor may mount or update this per-ROM notification inode.
// Ignore existing contents at boot. The client must present the same fresh
// ticket on a different, live socket before any window binding can start.
final class HostedWindowRequest extends FileObserver {
    private static final File REQUEST = new File("/dev/uke-host/request");
    private static final String READY = "/dev/uke-host/ready";
    private final HostedWindowManager manager;
    private final Function<UserHandle, Context> profiles;
    private final AtomicBoolean busy = new AtomicBoolean();
    private final AtomicBoolean announced = new AtomicBoolean();
    private final StructStat source;
    private long previous;

    private HostedWindowRequest(HostedWindowManager manager,
            Function<UserHandle, Context> profiles, StructStat source) {
        super(REQUEST, CLOSE_WRITE | CLOSE_NOWRITE);
        this.manager = manager;
        this.profiles = profiles;
        this.source = source;
    }

    private static boolean allowed(StructStat st) {
        return OsConstants.S_ISREG(st.st_mode) && (st.st_mode & 07777) == 0644 &&
                st.st_uid == 0 && st.st_gid == 0 && st.st_nlink == 1;
    }

    static HostedWindowRequest watch(HostedWindowManager manager, Function<UserHandle, Context> profiles) {
        try {
            StructStat st = Os.lstat(REQUEST.getPath());
            if (!allowed(st)) return null;
            HostedWindowRequest observer = new HostedWindowRequest(manager, profiles, st);
            observer.startWatching();
            // FileObserver does not report a failed watch. Trigger a
            // read-only close and announce only from its actual callback.
            FileDescriptor fd = Os.open(REQUEST.getPath(), OsConstants.O_RDONLY | OsConstants.O_CLOEXEC |
                    OsConstants.O_NOFOLLOW | OsConstants.O_NONBLOCK, 0);
            Os.close(fd);
            return observer;
        } catch (ErrnoException | RuntimeException e) {
            return null;
        }
    }

    private void announce() {
        try {
            StructStat request = Os.lstat(REQUEST.getPath());
            if (!allowed(request) || request.st_dev != source.st_dev || request.st_ino != source.st_ino)
                return;
            StructStat target = Os.lstat(READY);
            if (!OsConstants.S_ISSOCK(target.st_mode) || (target.st_mode & 07777) != 0622 ||
                    target.st_uid != 0 || target.st_gid != 0 || target.st_nlink != 1) return;
            // A connection alone carries the kernel peer identity. Never
            // block the shared observer thread or send application data.
            FileDescriptor fd = Os.socket(OsConstants.AF_UNIX, OsConstants.SOCK_SEQPACKET |
                    OsConstants.SOCK_NONBLOCK | OsConstants.SOCK_CLOEXEC, 0);
            try {
                Os.connect(fd, UnixSocketAddress.createFileSystem(READY));
            } finally { Os.close(fd); }
        } catch (ErrnoException | IOException | RuntimeException ignored) {
            // A missing or retired host cannot grant a hosted session.
        }
    }

    @Override public void onEvent(int event, String path) {
        if ((event & CLOSE_NOWRITE) != 0 && path == null && announced.compareAndSet(false, true))
            announce();
        if ((event & CLOSE_WRITE) == 0 || path != null || !busy.compareAndSet(false, true)) return;
        HandlerThread thread = new HandlerThread("HostedWindowRequest");
        try {
            long epoch = manager.generation();
            thread.start();
            Handler handler = new Handler(thread.getLooper());
            if (handler.post(new Attempt(thread, handler, epoch))) return;
        } catch (RuntimeException ignored) { }
        thread.quitSafely();
        busy.set(false);
    }

    private byte[] read() throws ErrnoException, IOException {
        FileDescriptor fd = Os.open(REQUEST.getPath(), OsConstants.O_RDONLY | OsConstants.O_CLOEXEC |
                OsConstants.O_NOFOLLOW | OsConstants.O_NONBLOCK, 0);
        try {
            StructStat st = Os.fstat(fd);
            byte[] bytes = new byte[16];
            if (!allowed(st) || st.st_dev != source.st_dev || st.st_ino != source.st_ino ||
                    st.st_size != bytes.length || Os.read(fd, bytes, 0, bytes.length) != bytes.length)
                throw new IOException("Invalid window signal");
            return bytes;
        } finally { Os.close(fd); }
    }

    private final class Attempt implements HostedWindowGrant.Listener, Runnable {
        final HandlerThread thread;
        final Handler handler;
        final long epoch;
        private volatile boolean revoked;
        private boolean finished;
        private AutoCloseable lease, lock;
        private final HostedWindowDecisions decisions;

        Attempt(HandlerThread thread, Handler handler, long epoch) {
            this.thread = thread;
            this.handler = handler;
            this.epoch = epoch;
            this.decisions = new HostedWindowDecisions(handler, this::revoke);
        }

        @Override public void run() {
            try {
                byte[] ticket = read();
                ByteBuffer data = ByteBuffer.wrap(ticket).order(ByteOrder.LITTLE_ENDIAN);
                int magic = data.getInt(), id = data.getInt();
                long serial = data.getLong();
                if (magic != 0x34574b55 || id < 0 || serial == 0 || serial == previous)
                    throw new IOException("Unexpected window request");
                previous = serial;
                UserHandle user = UserHandle.of(id);
                Context profile = profiles.apply(user);
                lock = HostedWindowGrant.watch(profile, this::revoke);
                if (revoked) throw new IOException("Window request revoked");
                lease = manager.openFromHost(profile, user, handler, new Binder(), this, ticket, epoch, decisions);
                if (revoked) closeLease();
            } catch (ErrnoException | IOException | RuntimeException | LinkageError failure) {
                ended();
            }
        }

        private void revoke() {
            revoked = true;
            manager.invalidate(epoch, this);
            handler.postAtFrontOfQueue(this::closeLease);
        }

        private void closeLease() {
            if (lease != null) {
                try { lease.close(); } catch (Exception e) { ended(); }
            }
        }

        @Override public void connected() {
            if (revoked || manager.generation() != epoch) closeLease();
        }

        @Override public void confirmClose(int request, int task, HostedWindowGrant.Decision answer) {
            if (revoked || finished || manager.generation() != epoch) answer.answer(false);
            else decisions.ask(request, answer);
        }

        @Override public void withdrawn(int request) {
            decisions.withdrawn(request);
        }

        @Override public void ended() {
            if (finished) return;
            finished = true;
            decisions.close();
            lease = null;
            if (lock != null) {
                try { lock.close(); } catch (Exception | LinkageError ignored) { }
            }
            busy.set(false);
            thread.quitSafely();
        }
    }
}
