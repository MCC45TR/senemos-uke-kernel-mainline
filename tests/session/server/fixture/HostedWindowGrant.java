// SPDX-License-Identifier: MIT
// Simulated binding for the manager lifecycle only. No package lookup.
package com.android.server.uke;

import android.content.Context;
import android.os.Handler;
import android.os.IBinder;
import android.os.ParcelFileDescriptor;
import android.os.UserHandle;

import java.io.IOException;

final class HostedWindowGrant implements AutoCloseable {
    static AutoCloseable watch(Context profile, Runnable revoke) {
        return () -> stopped.countDown();
    }
    static volatile java.util.concurrent.CountDownLatch opened = new java.util.concurrent.CountDownLatch(1);
    static volatile java.util.concurrent.CountDownLatch stopped = new java.util.concurrent.CountDownLatch(1);
    static Handler handler;
    interface Listener {
        void connected();
        void confirmClose(int request, int task, Decision answer);
        default void withdrawn(int request) { }
        void ended();
    }
    interface Decision { void answer(boolean confirmed); }

    static Runnable duringBind;
    static HostedWindowGrant last;
    static boolean delay;
    final Listener listener;
    private final ParcelFileDescriptor socket;
    ParcelFileDescriptor duplicate() throws IOException { return socket.dup(); }
    boolean closed;

    HostedWindowGrant(Context profile, UserHandle user, Handler worker, IBinder lifetime,
                      ParcelFileDescriptor socket, Listener listener) throws IOException {
        this.socket = socket;
        this.listener = listener;
        last = this;
        handler = worker;
        opened.countDown();
        if (duringBind != null) duringBind.run();
    }

    @Override public void close() {
        if (closed) return;
        closed = true;
        if (!delay) finish();
    }

    void finish() {
        try { socket.close(); } catch (IOException e) { throw new AssertionError(e); }
        listener.ended();
    }
}
