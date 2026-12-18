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
    private final HostedWindowManager manager = new HostedWindowManager(null);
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
                "Expected a window socket", "Disconnected window endpoint"}) {
            try {
                HostedWindowSocket.receive().close();
                throw new AssertionError("Accepted invalid ticket");
            } catch (IOException expected) {
                if (!reason.equals(expected.getMessage())) throw expected;
            }
        }
        System.err.println("PASS Android rejected seven malformed window transfers");
    }

    public static void receive(Client client) throws IOException {
        WindowLifecycle fixture = new WindowLifecycle();
        fixture.manager.onStart();
        if (Looper.myLooper() == null) Looper.prepare();
        Handler worker = new Handler(Looper.myLooper());
        UserHandle user = UserHandle.getUserHandleForUid(10002);
        try {
            fixture.manager.openFromHost(null, user, worker, null, fixture);
            throw new AssertionError("Window handoff before boot");
        } catch (IOException expected) {
            check("Hosted window session unavailable".equals(expected.getMessage()));
        }
        fixture.manager.onBootPhase(SystemService.PHASE_BOOT_COMPLETED);
        AutoCloseable lease = fixture.manager.openFromHost(null, user, worker, null, fixture);
        try (ParcelFileDescriptor copy = HostedWindowGrant.last.duplicate()) {
            client.run(copy.getFd());
        } finally {
            try { lease.close(); } catch (Exception e) { throw new IOException(e); }
        }
        check(fixture.ended == 1);
        System.err.println("PASS host endpoint received by Android manager across namespaces");
    }

    public static void run() throws IOException {
        try { new WindowLifecycle().exercise(); }
        catch (Exception e) { throw new IOException(e); }
    }
}
