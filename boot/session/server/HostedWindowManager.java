// SPDX-License-Identifier: MIT
package com.android.server.uke;

import android.content.Context;
import android.os.Handler;
import android.os.IBinder;
import android.os.Looper;
import android.os.ParcelFileDescriptor;
import android.os.UserHandle;
import android.system.ErrnoException;
import android.system.Os;
import android.system.OsConstants;

import com.android.server.SystemService;

import java.io.IOException;
import java.util.HashSet;
import java.util.function.Function;

// Hosted product only. The shared observer holds weak references, so keep
// the subscription for the system service lifetime. No public service.
public final class HostedWindowManager extends SystemService {
    private final HashSet<UserHandle> stopping = new HashSet<>();
    private UserHandle target;
    private Lease current;
    private boolean ready;
    private long generation;
    private final Function<UserHandle, Context> profiles;
    private HostedWindowRequest requests;

    public HostedWindowManager(Context context, Function<UserHandle, Context> profiles) {
        super(context);
        this.profiles = profiles;
    }

    @Override public void onStart() {
        publishLocalService(HostedWindowManager.class, this);
    }

    @Override public synchronized void onBootPhase(int phase) {
        if (phase == PHASE_BOOT_COMPLETED && !ready) {
            ready = true;
            if (profiles != null) requests = HostedWindowRequest.watch(this, profiles);
        }
    }

    @Override public void onUserSwitching(TargetUser from, TargetUser to) {
        Lease old;
        synchronized (this) {
            target = to.getUserHandle();
            generation++;
            old = current;
        }
        if (old != null) old.close();
    }

    @Override public void onUserStopping(TargetUser user) {
        Lease old;
        synchronized (this) {
            UserHandle handle = user.getUserHandle();
            stopping.add(handle);
            if (target == null || target.equals(handle)) generation++;
            old = current != null && current.user.equals(handle) ? current : null;
        }
        if (old != null) old.close();
    }

    @Override public synchronized void onUserStopped(TargetUser user) {
        stopping.remove(user.getUserHandle());
    }

    synchronized long generation() { return generation; }

    void invalidate(long epoch, HostedWindowGrant.Listener listener) {
        Lease old;
        synchronized (this) {
            if (generation == epoch) generation++;
            old = current != null && current.listener == listener ? current : null;
        }
        if (old != null) old.close();
    }

    // Invoke only from a dedicated worker after ROM, user and input consent.
    // The private socket mount must already belong to the selected host login.
    AutoCloseable openFromHost(Context profile, UserHandle user, Handler worker,
            IBinder lifetime, HostedWindowGrant.Listener listener, byte[] ticket, long epoch,
            HostedWindowDecisions decisions) throws IOException {
        if (worker == null || worker.getLooper() != Looper.myLooper() ||
                Looper.myLooper() == Looper.getMainLooper())
            throw new IOException("Window handoff requires a dedicated worker");
        synchronized (this) { checkAvailable(user, listener, epoch); }
        // Do not hold the manager lock across I/O. Recheck admission after
        // receiving the endpoint in case the foreground user changed.
        return open(profile, user, worker, lifetime, HostedWindowSocket.receive(ticket, decisions), listener, epoch);
    }

    private void checkAvailable(UserHandle user, HostedWindowGrant.Listener listener, long epoch)
            throws IOException {
        if (!ready || generation != epoch || user == null || listener == null || current != null ||
                stopping.contains(user) || (target != null && !target.equals(user)))
            throw new IOException("Hosted window session unavailable");
    }

    // Local caller has authenticated the host and authorized touch for this
    // profile. Consumes socket even on refusal. Keep the worker until ended.
    public AutoCloseable open(Context profile, UserHandle user, Handler worker, IBinder lifetime,
                              ParcelFileDescriptor socket, HostedWindowGrant.Listener listener)
            throws IOException {
        return open(profile, user, worker, lifetime, socket, listener, generation());
    }

    private AutoCloseable open(Context profile, UserHandle user, Handler worker, IBinder lifetime,
            ParcelFileDescriptor socket, HostedWindowGrant.Listener listener, long epoch) throws IOException {
        Lease lease = new Lease(user, socket, listener);
        try {
            synchronized (this) {
                checkAvailable(user, listener, epoch);
                current = lease;
            }
            // Never hold the manager lock while checking packages or binding.
            HostedWindowGrant grant = new HostedWindowGrant(profile, user, worker, lifetime,
                    lease.duplicate(), lease);
            lease.install(grant);
            return lease;
        } catch (IOException | RuntimeException | LinkageError failure) {
            lease.release();
            throw failure;
        }
    }

    private final class Lease implements HostedWindowGrant.Listener, AutoCloseable {
        final UserHandle user;
        final HostedWindowGrant.Listener listener;
        private ParcelFileDescriptor cutoff;
        private HostedWindowGrant grant;
        private boolean installed;

        Lease(UserHandle user, ParcelFileDescriptor socket, HostedWindowGrant.Listener listener) {
            this.user = user;
            this.cutoff = socket;
            this.listener = listener;
        }

        synchronized ParcelFileDescriptor duplicate() throws IOException {
            if (cutoff == null) throw new IOException("Revoked window endpoint");
            return cutoff.dup();
        }

        void install(HostedWindowGrant opened) throws IOException {
            synchronized (this) {
                if (cutoff != null) {
                    grant = opened;
                    installed = true;
                    return;
                }
            }
            // A switch raced bindService. Its callback will release this lease.
            opened.close();
            throw new IOException("Profile changed during window binding");
        }

        private synchronized boolean live() { return cutoff != null && grant != null; }

        @Override public void connected() {
            if (live()) listener.connected();
        }

        @Override public void confirmClose(int request, int task, HostedWindowGrant.Decision answer) {
            if (live()) listener.confirmClose(request, task, answer);
        }

        @Override public void withdrawn(int request) {
            if (live()) listener.withdrawn(request);
        }

        @Override public void close() {
            HostedWindowGrant opened;
            ParcelFileDescriptor endpoint;
            synchronized (this) {
                if (cutoff == null) return;
                endpoint = cutoff;
                cutoff = null;
                opened = grant;
                grant = null;
            }
            // Stop traffic immediately even when the display worker is busy.
            try { Os.shutdown(endpoint.getFileDescriptor(), OsConstants.SHUT_RDWR); }
            catch (ErrnoException ignored) { }
            try { endpoint.close(); } catch (IOException ignored) { }
            if (opened != null) opened.close();
        }

        void release() {
            close();
            synchronized (HostedWindowManager.this) {
                if (current == this) current = null;
            }
        }

        @Override public void ended() {
            release();
            synchronized (this) {
                if (!installed) return;
                installed = false;
            }
            listener.ended();
        }
    }
}
