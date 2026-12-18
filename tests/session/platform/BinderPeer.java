// SPDX-License-Identifier: MIT
package org.senemos.session;

import android.os.Binder;
import android.os.Handler;
import android.os.HandlerThread;
import android.os.IBinder;
import android.os.Message;
import android.os.Messenger;
import android.os.Parcel;
import android.os.ParcelFileDescriptor;
import android.os.Process;
import android.system.Os;
import android.system.OsConstants;

import java.io.FileDescriptor;
import java.nio.ByteBuffer;
import java.util.concurrent.ArrayBlockingQueue;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.TimeUnit;

// Two real ART processes on a private kernel, no ActivityManager or SystemUI.
final class BinderPeer {
    private static final int UI = 10002;
    private static native boolean publish(IBinder bootstrap);
    private static native IBinder lookup();
    private static native void serve();
    private static native boolean exchange(int control, boolean retire);
    private static native void finish(int status);

    private static void check(boolean value) { if (!value) throw new AssertionError(); }

    private final ArrayBlockingQueue<Message> inbox = new ArrayBlockingQueue<>(4);
    private final Messenger endpoint;

    private BinderPeer() {
        HandlerThread thread = new HandlerThread("TestMessenger");
        thread.start();
        endpoint = new Messenger(new Handler(thread.getLooper(), message -> {
            inbox.add(Message.obtain(message));
            return true;
        }));
    }

    private Message receive(int what, int uid) throws InterruptedException {
        Message result = inbox.poll(30, TimeUnit.SECONDS);
        check(result != null && result.what == what && result.sendingUid == uid);
        return result;
    }

    private void window(int control, Messenger owner) throws Exception {
        SessionLink link = new SessionLink(control, true);
        int request = link.open();
        check(request == 1 && FramePeer.pending(control));
        try (SessionLink.Event offer = link.receive()) {
            check(offer.action == SessionLink.OFFER && offer.request == request);
            FrameStream stream = new FrameStream(offer.borrowed(), offer.view);
            check(FramePeer.pending(offer.borrowed()) && stream.receive() && stream.ready());
            check(stream.width() == 4 && stream.height() == 2);
            link.bind(offer.view, 91);
            check(FramePeer.pending(control));
            try (SessionLink.Event start = link.receive()) {
                check(start.action == SessionLink.START && start.view == offer.view);
            }
            ByteBuffer image = ByteBuffer.allocateDirect(32);
            while (image.hasRemaining()) image.putInt(0x61a3c8ff);
            stream.send(image.flip(), 16);
            check(FramePeer.pending(offer.borrowed()) && !stream.receive() && stream.ready());
            check(FramePeer.pending(control));
            try (SessionLink.Event close = link.receive()) {
                check(close.action == SessionLink.CLOSE && close.view == offer.view);
            }
            WindowWire.Pending pending = new WindowWire.Pending();
            check(pending.offer(request, 91));
            owner.send(Message.obtain(null, WindowWire.CLOSE_REQUEST, request, 91));
            Message answer = receive(WindowWire.CONFIRM_CLOSE, Process.SYSTEM_UID);
            check(WindowWire.accepts(answer, owner, UI) && pending.answer(answer.arg1, answer.arg2));
            link.finish(offer.view);
            check(FramePeer.pending(control));
            try (SessionLink.Event retired = link.receive()) {
                check(retired.action == SessionLink.RETIRED && retired.view == offer.view);
            }
            owner.send(Message.obtain(null, WindowWire.REMOVED, request, 0));
        }
        System.err.println("PASS Binder window offer, sealed frame, confirmation and retirement");
    }

    private void listen(int fd) throws Exception {
        check(Process.myUid() == UI);
        WindowPeer.run();
        check(publish(new Binder() {
            @Override protected boolean onTransact(int code, Parcel data, Parcel reply, int flags) {
                if (code != FIRST_CALL_TRANSACTION || Binder.getCallingUid() != Process.SYSTEM_UID ||
                        reply == null || data.dataAvail() != 0) return false;
                reply.writeStrongBinder(endpoint.getBinder());
                return true;
            }
        }));
        new Thread(BinderPeer::serve, "TestServer").start();
        try (ParcelFileDescriptor ready = ParcelFileDescriptor.adoptFd(fd)) {
            check(Os.write(ready.getFileDescriptor(), new byte[]{1}, 0, 1) == 1);
        }
        Message open = receive(WindowWire.OPEN, Process.SYSTEM_UID);
        check(WindowWire.accepts(open, null, UI));
        Messenger owner = open.replyTo;
        CountDownLatch death = new CountDownLatch(1);
        IBinder.DeathRecipient recipient = death::countDown;
        owner.getBinder().linkToDeath(recipient, 0);
        try (ParcelFileDescriptor socket = (ParcelFileDescriptor) open.obj) {
            byte[] packet = new byte[1];
            owner.send(Message.obtain(null, WindowWire.READY));
            window(socket.getFd(), owner);
            Message end = receive(WindowWire.END, Process.SYSTEM_UID);
            check(WindowWire.accepts(end, owner, UI));
            check(Os.read(socket.getFileDescriptor(), packet, 0, 1) == 0);
            owner.send(Message.obtain(null, WindowWire.END));
            check(death.await(15, TimeUnit.SECONDS));
            check(!owner.getBinder().isBinderAlive());
            java.lang.ref.Reference.reachabilityFence(recipient);
        }
        System.err.println("PASS Android Binder UID, descriptor, shutdown and owner death");
    }

    private Messenger connect() throws Exception {
        IBinder bootstrap = lookup();
        check(bootstrap != null);
        Parcel data = Parcel.obtain(), reply = Parcel.obtain();
        try {
            check(bootstrap.transact(IBinder.FIRST_CALL_TRANSACTION, data, reply, 0));
            return new Messenger(reply.readStrongBinder());
        } finally {
            data.recycle();
            reply.recycle();
        }
    }

    private void send() throws Exception {
        check(Process.myUid() == Process.SYSTEM_UID);
        Messenger service = connect();
        new Thread(BinderPeer::serve, "TestClient").start();
        FileDescriptor host = new FileDescriptor(), socket = new FileDescriptor();
        Os.socketpair(OsConstants.AF_UNIX, OsConstants.SOCK_SEQPACKET, 0, host, socket);
        try {
            try (ParcelFileDescriptor copy = ParcelFileDescriptor.dup(socket)) {
                Message open = WindowWire.open(copy, UI, endpoint);
                check(open.sendingUid != Process.SYSTEM_UID);
                service.send(open);
            }
            receive(WindowWire.READY, UI);
            try (ParcelFileDescriptor control = ParcelFileDescriptor.dup(host)) {
                check(exchange(control.getFd(), false));
                Message request = receive(WindowWire.CLOSE_REQUEST, UI);
                check(request.arg1 == 1 && request.arg2 == 91);
                Message answer = Message.obtain(null, WindowWire.CONFIRM_CLOSE, request.arg1, request.arg2);
                answer.replyTo = endpoint;
                service.send(answer);
                check(exchange(control.getFd(), true));
                check(receive(WindowWire.REMOVED, UI).arg1 == request.arg1);
            }
            Os.shutdown(socket, OsConstants.SHUT_RDWR);
            Message end = Message.obtain(null, WindowWire.END);
            end.replyTo = endpoint;
            service.send(end);
            receive(WindowWire.END, UI);
        } finally {
            Os.close(host);
            Os.close(socket);
        }
        System.err.println("PASS Android Binder reply from second process");
    }

    static void run(boolean server, int fd) {
        try {
            BinderPeer peer = new BinderPeer();
            if (server) peer.listen(fd);
            else peer.send();
            finish(0);
        } catch (Throwable t) {
            t.printStackTrace(System.err);
            finish(1);
        }
    }
}
