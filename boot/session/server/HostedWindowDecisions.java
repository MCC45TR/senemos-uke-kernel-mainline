// SPDX-License-Identifier: MIT
package com.android.server.uke;

import android.os.Handler;
import android.os.MessageQueue;
import android.os.ParcelFileDescriptor;
import android.system.ErrnoException;
import android.system.Os;
import android.system.OsConstants;

import java.io.FileDescriptor;
import java.io.IOException;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;

// One outstanding local confirmation. The Android task ID stays in the
// grant. A second request cannot change the target of an open prompt.
final class HostedWindowDecisions implements AutoCloseable {
    private static final int MAGIC = 0x31444b55; // UKD1
    private static final int ASK = 1, WITHDRAW = 2, KEEP = 3, CONFIRM = 4;
    private static final int INPUT = MessageQueue.OnFileDescriptorEventListener.EVENT_INPUT;
    private final Handler worker;
    private final Runnable lost;
    private ParcelFileDescriptor channel;
    private int serial, request;
    private HostedWindowGrant.Decision pending;
    private final Runnable timeout = () -> finish(false, true);

    HostedWindowDecisions(Handler worker, Runnable lost) {
        this.worker = worker;
        this.lost = lost;
    }

    void attach(FileDescriptor source) throws IOException, ErrnoException {
        if (channel != null) throw new IOException("Duplicate window decision channel");
        Os.fcntlInt(source, OsConstants.F_SETFL,
                Os.fcntlInt(source, OsConstants.F_GETFL, 0) | OsConstants.O_NONBLOCK);
        channel = ParcelFileDescriptor.dup(source);
        worker.getLooper().getQueue().addOnFileDescriptorEventListener(channel.getFileDescriptor(),
                INPUT, (fd, events) -> {
                    if (events != INPUT || !read(fd)) {
                        fail();
                        return 0;
                    }
                    return channel == null ? 0 : INPUT;
                });
    }

    private boolean send(int action) {
        if (channel == null) return false;
        byte[] record = ByteBuffer.allocate(16).order(ByteOrder.LITTLE_ENDIAN)
                .putInt(MAGIC).putInt(action).putInt(serial).putInt(request).array();
        try { return Os.write(channel.getFileDescriptor(), record, 0, record.length) == record.length; }
        catch (ErrnoException | IOException e) { return false; }
    }

    private boolean read(FileDescriptor fd) {
        byte[] bytes = new byte[17];
        try {
            if (Os.read(fd, bytes, 0, bytes.length) != 16) return false;
        } catch (ErrnoException | IOException e) { return false; }
        ByteBuffer record = ByteBuffer.wrap(bytes).order(ByteOrder.LITTLE_ENDIAN);
        if (record.getInt() != MAGIC) return false;
        int action = record.getInt(), sequence = record.getInt(), id = record.getInt();
        if ((action != KEEP && action != CONFIRM) || sequence <= 0 || sequence > serial || id <= 0)
            return false;
        // A late answer can cross withdrawal or a new question.
        if (sequence < serial || pending == null) return true;
        if (id != request) return false;
        finish(action == CONFIRM, false);
        return true;
    }

    void ask(int id, HostedWindowGrant.Decision answer) {
        if (pending != null || id <= 0 || channel == null || serial == Integer.MAX_VALUE) {
            answer.answer(false);
            return;
        }
        ++serial;
        request = id;
        pending = answer;
        if (!send(ASK) || !worker.postDelayed(timeout, 30000)) fail();
    }

    void withdrawn(int id) {
        if (pending != null && request == id) finish(false, true);
    }

    private void finish(boolean confirmed, boolean cancel) {
        HostedWindowGrant.Decision answer = pending;
        if (answer == null) return;
        worker.removeCallbacks(timeout);
        pending = null;
        if (cancel && !send(WITHDRAW)) fail();
        answer.answer(confirmed);
    }

    private void fail() {
        close();
        lost.run();
    }

    @Override public void close() {
        if (channel == null) return;
        worker.removeCallbacks(timeout);
        pending = null;
        worker.getLooper().getQueue().removeOnFileDescriptorEventListener(channel.getFileDescriptor());
        try { channel.close(); } catch (IOException ignored) { }
        channel = null;
    }
}
