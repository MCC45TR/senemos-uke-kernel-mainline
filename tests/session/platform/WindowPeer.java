// SPDX-License-Identifier: MIT
package org.senemos.session;

import android.os.Binder;
import android.os.Message;
import android.os.Messenger;
import android.os.Parcel;
import android.os.ParcelFileDescriptor;
import android.os.Process;
import android.system.ErrnoException;
import android.system.Os;
import android.system.OsConstants;

import java.io.FileDescriptor;
import java.io.IOException;
import java.util.Arrays;

// Real Android parcel and kernel socket, without a running ActivityManager.
final class WindowPeer {
    private static void check(boolean ok) { if (!ok) throw new AssertionError(); }

    private static ParcelFileDescriptor roundTrip(FileDescriptor socket) throws IOException {
        Parcel parcel = Parcel.obtain();
        try (ParcelFileDescriptor copy = ParcelFileDescriptor.dup(socket)) {
            Messenger owner = new Messenger(new Binder());
            Message open = Message.obtain(null, WindowWire.OPEN, 1, 10002, copy);
            open.replyTo = owner;
            open.writeToParcel(parcel, 0);
            parcel.setDataPosition(0);
            Message received = Message.CREATOR.createFromParcel(parcel);
            check(received.what == WindowWire.OPEN && received.arg1 == 1 &&
                    received.arg2 == 10002 && owner.equals(received.replyTo));
            // The UID stamp is simulated. There is no remote service in this guest.
            received.sendingUid = 10002;
            check(!WindowWire.accepts(received, null, 10002));
            received.sendingUid = Process.SYSTEM_UID;
            check(WindowWire.accepts(received, null, 10002));
            check(!WindowWire.accepts(received, owner, 10002));
            check(!WindowWire.accepts(received, null, 110002));
            received.arg1 = 0;
            check(!WindowWire.accepts(received, null, 10002));
            Message end = Message.obtain(null, WindowWire.END);
            end.sendingUid = Process.SYSTEM_UID;
            check(!WindowWire.accepts(end, owner, 10002));
            end.replyTo = received.replyTo;
            check(WindowWire.accepts(end, owner, 10002));
            check(!WindowWire.accepts(end, new Messenger(new Binder()), 10002));
            return (ParcelFileDescriptor) received.obj;
        } finally {
            parcel.recycle();
        }
    }

    static void run() throws IOException {
        com.android.server.uke.WindowLifecycle.run();
        WindowWire.Pending pending = new WindowWire.Pending();
        check(!pending.offer(0, 1) && !pending.offer(1, 0));
        check(pending.offer(1, 8) && !pending.offer(1, 9));
        check(!pending.answer(1, 9) && !pending.answer(2, 8));
        check(pending.answer(1, 8) && !pending.answer(1, 8));
        for (int i = 1; i <= 16; ++i) check(pending.offer(i, i));
        check(!pending.offer(17, 17));
        pending.remove(1);
        check(!pending.answer(1, 1) && pending.offer(17, 17));
        pending.clear();
        check(!pending.answer(17, 17));
        FileDescriptor host = new FileDescriptor(), socket = new FileDescriptor();
        try {
            Os.socketpair(OsConstants.AF_UNIX, OsConstants.SOCK_SEQPACKET, 0, host, socket);
            try {
                try (ParcelFileDescriptor received = roundTrip(socket)) {
                    byte[] marker = { 3, 7, 17 }, data = new byte[marker.length];
                    check(Os.write(host, marker, 0, marker.length) == marker.length);
                    check(Os.read(received.getFileDescriptor(), data, 0, data.length) == data.length);
                    check(Arrays.equals(marker, data));
                    Os.shutdown(socket, OsConstants.SHUT_RDWR);
                    check(Os.read(received.getFileDescriptor(), data, 0, data.length) == 0);
                    check(Os.read(host, data, 0, data.length) == 0);
                }
            } finally {
                Os.close(socket);
                Os.close(host);
            }
        } catch (ErrnoException e) { throw new IOException(e); }
        System.err.println("PASS Android window grant parcel, shutdown and close decisions");
    }
}
