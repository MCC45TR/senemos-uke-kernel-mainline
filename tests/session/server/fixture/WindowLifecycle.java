// SPDX-License-Identifier: MIT
package com.android.server.uke;

import android.os.Handler;
import android.os.Looper;
import android.os.ParcelFileDescriptor;
import android.os.UserHandle;
import android.system.ErrnoException;
import android.system.Os;
import android.system.OsConstants;

import com.android.server.SystemService;
import com.android.server.SystemService.TargetUser;

import java.io.FileDescriptor;
import java.io.IOException;

public final class WindowLifecycle implements HostedWindowGrant.Listener {
    private final HostedWindowManager manager = new HostedWindowManager(null, null);
    private int connected, ended, asked;

    private static void check(boolean ok) { if (!ok) throw new AssertionError(); }
    @Override public void connected() { connected++; }
    @Override public void ended() { ended++; }
    @Override public void confirmClose(int request, int task, HostedWindowGrant.Decision answer) {
        asked++;
    }

    private final class Pair implements AutoCloseable {
        final FileDescriptor host = new FileDescriptor(), guest = new FileDescriptor();
        Pair() throws ErrnoException {
            Os.socketpair(OsConstants.AF_UNIX, OsConstants.SOCK_SEQPACKET | OsConstants.SOCK_NONBLOCK,
                    0, host, guest);
        }
        AutoCloseable open(TargetUser target) throws IOException {
            return manager.open(null, target.getUserHandle(), null, null,
                    ParcelFileDescriptor.dup(guest), WindowLifecycle.this);
        }
        void cutoff() throws Exception {
            // A retained extra guest descriptor must not keep the connection alive.
            check(Os.read(host, new byte[1], 0, 1) == 0);
        }
        void live() throws Exception {
            byte[] packet = new byte[1];
            check(Os.write(guest, new byte[]{17}, 0, 1) == 1);
            check(Os.read(host, packet, 0, 1) == 1 && packet[0] == 17);
        }
        @Override public void close() throws ErrnoException {
            Os.close(guest);
            Os.close(host);
        }
    }

    private void refuse(TargetUser user) throws Exception {
        try (Pair pair = new Pair()) {
            try {
                pair.open(user);
                throw new AssertionError("Unexpected second window session");
            } catch (IOException expected) { pair.cutoff(); }
        }
    }

    private void exercise() throws Exception {
        TargetUser a = new TargetUser(UserHandle.getUserHandleForUid(10002));
        TargetUser b = new TargetUser(UserHandle.getUserHandleForUid(110002));
        manager.onStart();
        check(manager.published());
        manager.onBootPhase(SystemService.PHASE_BOOT_COMPLETED - 1);
        refuse(a);
        manager.onBootPhase(SystemService.PHASE_BOOT_COMPLETED);
        HostedWindowGrant old;
        try (Pair pair = new Pair()) {
            AutoCloseable lease = pair.open(a);
            old = HostedWindowGrant.last;
            old.listener.connected();
            old.listener.confirmClose(1, 9, null);
            check(connected == 1 && asked == 1);
            refuse(a);
            refuse(b);
            manager.onUserStopping(b);
            manager.onUserStopped(b);
            pair.live();
            HostedWindowGrant.delay = true;
            manager.onUserSwitching(a, b);
            pair.cutoff();
            check(old.closed && ended == 0);
            refuse(b);
            old.listener.connected();
            old.listener.confirmClose(2, 10, null);
            check(connected == 1 && asked == 1);
            HostedWindowGrant.delay = false;
            old.finish();
            lease.close();
            check(ended == 1);
        }
        refuse(a);
        HostedWindowGrant.duringBind = () -> manager.onUserSwitching(b, a);
        refuse(b);
        HostedWindowGrant.duringBind = null;
        check(HostedWindowGrant.last.closed && ended == 1);
        try (Pair pair = new Pair()) {
            AutoCloseable lease = pair.open(a);
            old.listener.ended();
            refuse(a);
            pair.live();
            manager.onUserStopping(a);
            pair.cutoff();
            refuse(a);
            manager.onUserStopped(a);
            lease.close();
            check(ended == 2);
        }
        manager.onUserSwitching(a, b);
        try (Pair pair = new Pair()) {
            AutoCloseable lease = pair.open(b);
            pair.live();
            lease.close();
            lease.close();
            pair.cutoff();
            check(ended == 3);
        }
        System.err.println("PASS window manager boot, exclusive profile, switch while binding and cutoff");
    }

    public interface Client { void run(int fd) throws IOException; }

    public static void refuseTickets() throws IOException {
        for (String reason : new String[]{"Invalid window handoff", "Invalid window handoff",
                "Invalid window handoff", "Invalid window handoff", "Invalid window handoff",
                "Invalid window handoff", "Invalid window handoff",
                "Expected a window socket", "Disconnected window endpoint"}) {
            try {
                byte[] ticket = new byte[16];
                ticket[0] = 'U';
                ticket[1] = 'K';
                ticket[2] = 'W';
                ticket[3] = '4';
                ticket[8] = 1;
                HostedWindowSocket.receive(ticket, null).close();
                throw new AssertionError("Accepted invalid ticket");
            } catch (IOException expected) {
                if (!reason.equals(expected.getMessage())) throw expected;
            }
        }
        System.err.println("PASS Android rejected nine transfers including wrong user and serial");
    }

    private void requireStale(UserHandle user, Handler worker, long epoch) {
        try {
            manager.openFromHost(null, user, worker, null, this, new byte[16], epoch, null);
            throw new AssertionError("Unexpected window handoff");
        } catch (IOException expected) {
            check("Hosted window session unavailable".equals(expected.getMessage()));
        }
    }

    public static void receive(Client client) throws IOException {
        WindowLifecycle fixture = new WindowLifecycle();
        fixture.manager.onStart();
        if (Looper.myLooper() == null) Looper.prepare();
        Handler worker = new Handler(Looper.myLooper());
        UserHandle user = UserHandle.getUserHandleForUid(10002);
        fixture.requireStale(user, worker, 0);
        fixture.manager.onBootPhase(SystemService.PHASE_BOOT_COMPLETED);
        TargetUser a = new TargetUser(user);
        TargetUser b = new TargetUser(UserHandle.getUserHandleForUid(110002));
        long before = fixture.manager.generation();
        fixture.manager.onUserSwitching(a, b);
        fixture.manager.onUserSwitching(b, a);
        fixture.requireStale(user, worker, before);
        before = fixture.manager.generation();
        fixture.manager.invalidate(before, fixture);
        fixture.requireStale(user, worker, before);
        System.err.println("PASS return to original profile and lock reject stale window grants");
        android.os.FileObserver observer = new android.os.FileObserver(new java.io.File("/dev/uke-host/request"),
                android.os.FileObserver.CLOSE_WRITE) {
            @Override public void onEvent(int event, String path) { notified.countDown(); }
        };
        observer.startWatching();
        try {
            check(!notified.await(200, java.util.concurrent.TimeUnit.MILLISECONDS));
            System.out.println("WATCHING");
            check(notified.await(8, java.util.concurrent.TimeUnit.SECONDS));
            byte[] ticket = java.nio.file.Files.readAllBytes(java.nio.file.Path.of("/dev/uke-host/request"));
            check(ticket.length == 16);
            try (HostedWindowDecisions decisions = new HostedWindowDecisions(worker, () -> check(false))) {
                AutoCloseable lease = fixture.manager.openFromHost(null, user, worker, null,
                        fixture, ticket, fixture.manager.generation(), decisions);
                try (ParcelFileDescriptor copy = HostedWindowGrant.last.duplicate()) {
                    client.run(copy.getFd());
                } finally {
                    try { lease.close(); } catch (Exception e) { throw new IOException(e); }
                }
            }
        } catch (InterruptedException e) { throw new IOException(e); }
        finally { observer.stopWatching(); }
        check(fixture.ended == 1);
        System.err.println("PASS host endpoint received by Android manager across namespaces");
    }

    private static final java.util.concurrent.CountDownLatch notified = new java.util.concurrent.CountDownLatch(1);
    private static HostedWindowManager owner;

    public static void boot() throws IOException {
        check(Os.getuid() == 1000 && Os.getgid() == 1000);
        owner = new HostedWindowManager(null, selected -> { throw new AssertionError(); });
        owner.onStart();
        owner.onBootPhase(SystemService.PHASE_BOOT_COMPLETED - 1);
        System.out.println("BEFORE_BOOT");
        check(System.in.read() == 'y');
        owner.onBootPhase(SystemService.PHASE_BOOT_COMPLETED);
        owner.onBootPhase(SystemService.PHASE_BOOT_COMPLETED);
        check(System.in.read() == 'q');
    }

    public static ParcelFileDescriptor request(int fd) throws Exception {
        UserHandle user = UserHandle.getUserHandleForUid(1000);
        owner = new HostedWindowManager(null, selected -> {
            check(user.equals(selected));
            return null;
        });
        owner.onStart();
        owner.onBootPhase(SystemService.PHASE_BOOT_COMPLETED);
        check(!HostedWindowGrant.opened.await(200, java.util.concurrent.TimeUnit.MILLISECONDS));
        try (ParcelFileDescriptor ready = ParcelFileDescriptor.adoptFd(fd)) {
            check(Os.write(ready.getFileDescriptor(), new byte[]{2}, 0, 1) == 1);
            check(HostedWindowGrant.opened.await(10, java.util.concurrent.TimeUnit.SECONDS));
            var first = HostedWindowGrant.last;
            Handler worker = HostedWindowGrant.handler;
            try (var copy = first.duplicate()) {
                check(Os.write(copy.getFileDescriptor(), new byte[]{1}, 0, 1) == 1);
            }
            check(worker.post(first::close));
            worker.getLooper().getThread().join(3000);
            check(first.closed && !worker.getLooper().getThread().isAlive() &&
                    HostedWindowGrant.stopped.getCount() == 0);
            HostedWindowGrant.opened = new java.util.concurrent.CountDownLatch(1);
            HostedWindowGrant.stopped = new java.util.concurrent.CountDownLatch(1);
            check(Os.write(ready.getFileDescriptor(), new byte[]{3}, 0, 1) == 1);
            check(HostedWindowGrant.opened.await(10, java.util.concurrent.TimeUnit.SECONDS));
            check(HostedWindowGrant.last != first && HostedWindowGrant.handler != worker);
            System.err.println("PASS second ART grant on the same observer after worker teardown");
        }
        return HostedWindowGrant.last.duplicate();
    }

    public static boolean confirm(int id, int task) throws Exception {
        var answers = new java.util.concurrent.ArrayBlockingQueue<Boolean>(4);
        var listener = HostedWindowGrant.last.listener;
        Handler handler = HostedWindowGrant.handler;
        check(handler.post(() -> {
            listener.confirmClose(5, 95, answers::add);
            listener.confirmClose(7, 97, answers::add);
            listener.withdrawn(5);
            listener.confirmClose(id, task, answers::add);
        }));
        for (int i = 0; i < 3; i++)
            check(Boolean.FALSE.equals(answers.poll(5, java.util.concurrent.TimeUnit.SECONDS)));
        check(handler.post(() -> listener.confirmClose(id, task, answers::add)));
        check(Boolean.TRUE.equals(answers.poll(5, java.util.concurrent.TimeUnit.SECONDS)));
        System.err.println("PASS withdrawal, competing request, stale confirmation, keep and close");
        long start = android.os.SystemClock.uptimeMillis();
        check(handler.post(() -> listener.confirmClose(9, 99, answers::add)));
        check(Boolean.FALSE.equals(answers.poll(36, java.util.concurrent.TimeUnit.SECONDS)));
        check(android.os.SystemClock.uptimeMillis() - start >= 30000);
        System.err.println("PASS Android kept the window after an unanswered close request");
        return true;
    }

    public static void endRequest() throws Exception {
        check(HostedWindowGrant.handler.post(HostedWindowGrant.last::close));
        check(HostedWindowGrant.stopped.await(5, java.util.concurrent.TimeUnit.SECONDS));
        System.err.println("PASS ARM64 system worker received fresh window request and released grant");
    }

    public static void run() throws IOException {
        try { new WindowLifecycle().exercise(); }
        catch (Exception e) { throw new IOException(e); }
    }
}
