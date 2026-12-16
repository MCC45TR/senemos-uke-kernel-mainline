// SPDX-License-Identifier: MIT
package org.senemos.session;

import java.io.IOException;
import java.nio.ByteBuffer;

// Local JVM fixture. Use the production session and frame transports. The
// harness supplies placement and public pixels in place of Android services.
public final class SessionPeer {
    private final int control;
    private final SessionLink link;
    private static void check(boolean ok) { if (!ok) throw new AssertionError(); }
    private static void waitFor(int fd) { check(FramePeer.pending(fd)); }

    private SessionPeer(int fd, boolean windows) throws IOException {
        control = fd;
        link = new SessionLink(control, windows);
    }

    private SessionLink.Event next(int action) throws IOException {
        waitFor(control);
        SessionLink.Event e = link.receive();
        check(e.action == action);
        return e;
    }

    private void expect(int action, SessionLink.Event view) throws IOException {
        try (SessionLink.Event e = next(action)) {
            check(e.view == view.view && e.request == view.request);
        }
    }

    private static FrameStream configure(SessionLink.Event offer) throws IOException {
        FrameStream stream = new FrameStream(offer.borrowed(), offer.view);
        waitFor(offer.borrowed());
        check(stream.receive() && stream.ready());
        return stream;
    }

    private static void submit(FrameStream stream) throws IOException {
        ByteBuffer image = ByteBuffer.allocateDirect(stream.width() * stream.height() * 4);
        image.putInt(0x61a3c8ff);
        // Fill a solid test surface with bulk copies on interpreted ART.
        while (image.hasRemaining()) {
            int length = Math.min(image.position(), image.remaining());
            image.put(image.duplicate().flip().limit(length));
        }
        stream.send(image.flip(), stream.width() * 4);
    }

    private void show(SessionLink.Event offer, FrameStream stream, int task) throws IOException {
        link.bind(offer.view, task);
        expect(SessionLink.START, offer);
        submit(stream);
        for (;;) {
            waitFor(offer.borrowed());
            if (!stream.receive()) break;
        }
        check(stream.ready());
    }

    private void awaitRevoke() throws IOException {
        waitFor(control);
        try {
            link.receive().close();
            throw new AssertionError("unexpected event instead of disconnect");
        } catch (IOException expected) { }
    }

    private void windows() throws IOException {
        int cancelled = link.open();
        try (SessionLink.Event offer = next(SessionLink.OFFER)) {
            check(offer.request == cancelled);
            link.finish(offer.view);
            expect(SessionLink.RETIRED, offer);
        }
        // A frame before the trusted owner acknowledges placement must
        // retire just this route, even if the binding message follows it.
        int first = link.open();
        try (SessionLink.Event early = next(SessionLink.OFFER)) {
            check(early.request == first);
            submit(configure(early));
            link.bind(early.view, 813);
            expect(SessionLink.RETIRED, early);
        }
        int second = link.open();
        try (SessionLink.Event win = next(SessionLink.OFFER)) {
            check(win.request == second);
            FrameStream stream = configure(win);
            System.out.println("WAIT " + win.view);
            check(System.in.read() == 'b');
            show(win, stream, 914);
            System.out.println("BOUND");
            int[] sample = new int[84];
            for (int phase : new int[]{1, 3}) {
                waitFor(win.borrowed());
                check(stream.next(sample) == FrameStream.CONTACT);
                check(sample[0] == 1 && sample[1] == 1 && sample[5] == phase);
                check(sample[6] == 64 * 256 && sample[7] == 80 * 256);
            }
            System.out.println("TAP " + win.view);
            expect(SessionLink.CLOSE, win);
            System.out.println("CLOSING");
            check(System.in.read() == 'c');
            link.finish(win.view);
            expect(SessionLink.RETIRED, win);
        }
        int third = link.open(), fourth = link.open();
        try (SessionLink.Event a = next(SessionLink.OFFER);
             SessionLink.Event b = next(SessionLink.OFFER)) {
            check(a.request == third && b.request == fourth && a.view != b.view);
            show(b, configure(b), 916);
            try {
                link.bind(a.view, 916);
                throw new AssertionError("task bound to two windows");
            } catch (IOException expected) { }
            show(a, configure(a), 915);
            System.out.println("PAIR " + a.view + " " + b.view);
            check(System.in.read() == 'p');
            link.finish(b.view);
            expect(SessionLink.RETIRED, b);
            System.out.println("REVOKE");
            awaitRevoke();
            waitFor(a.borrowed());
        }
    }

    private void outputs() throws IOException {
        try {
            link.open();
            throw new AssertionError("app request in output mode");
        } catch (IllegalStateException expected) { }
        try (SessionLink.Event a = next(SessionLink.OFFER);
             SessionLink.Event b = next(SessionLink.OFFER)) {
            check(a.view != b.view && a.request == 0 && b.request == 0);
            show(a, configure(a), 0);
            show(b, configure(b), 0);
            System.out.println("OUTPUTS " + a.view + " " + b.view);
            awaitRevoke();
        }
    }

    public static void main(String[] args) throws IOException {
        boolean windows = args[1].equals("windows");
        SessionPeer peer = new SessionPeer(Integer.parseInt(args[0]), windows);
        if (windows) peer.windows();
        else peer.outputs();
        System.out.println("DONE");
    }
}
