// SPDX-License-Identifier: MIT
package org.senemos.session;

import android.app.ActivityManager.RunningTaskInfo;
import android.app.ActivityOptions;
import android.content.ComponentName;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.os.IBinder;
import android.os.ParcelFileDescriptor;
import android.os.UserHandle;
import android.system.ErrnoException;
import android.system.Os;
import android.system.OsConstants;
import android.system.StructPollfd;
import android.view.MotionEvent;

import com.android.wm.shell.ShellTaskOrganizer;

import java.io.IOException;
import java.io.UncheckedIOException;
import java.nio.ByteBuffer;
import java.util.ArrayDeque;

// Two concurrent launches of the same component. The fixture supplies task
// notifications and public pixels in place of system services.
final class TaskWindows {
    private final int fd;
    private final SessionLink link;
    private final ArrayDeque<Runnable> session = new ArrayDeque<>();
    private final ShellTaskOrganizer source = new ShellTaskOrganizer();
    private final ComponentName main = new ComponentName("org.example.draw", "Main");

    private TaskWindows(int fd) throws IOException {
        this.fd = fd;
        link = new SessionLink(fd, true);
    }

    private static void check(boolean ok) {
        if (!ok) throw new AssertionError("task window");
    }

    private void dispatch() {
        while (!session.isEmpty()) session.remove().run();
    }

    private final class Window implements TaskWatch.Target, AutoCloseable {
        final SessionLink.Event offer;
        final FrameStream stream;
        final RunningTaskInfo info = new RunningTaskInfo();
        final TaskWatch watch;
        int taps;

        Window(int id, int display) throws IOException {
            int request = link.open();
            check(FramePeer.pending(fd));
            offer = link.receive();
            check(offer.action == SessionLink.OFFER && offer.request == request);
            stream = new FrameStream(offer.borrowed(), offer.view);
            check(FramePeer.pending(offer.borrowed()) && stream.receive());
            ActivityOptions options = ActivityOptions.makeBasic();
            IBinder cookie = TaskWatch.mark(options);
            ActivityOptions decoded = ActivityOptions.fromBundle(options.setLaunchDisplayId(display).toBundle());
            // The public getter's return type varies across Android 17 builds.
            IBinder observed = decoded.toBundle().getBinder(ActivityOptions.KEY_LAUNCH_COOKIE);
            check(decoded.getLaunchDisplayId() == display && observed == cookie);
            info.taskId = id;
            info.displayId = display;
            info.userId = 10;
            info.effectiveUid = 1010123;
            info.baseActivity = info.topActivity = main;
            info.isRunning = info.isVisible = info.isFocused = true;
            info.addLaunchCookie(observed);
            watch = new TaskWatch(source, Runnable::run, session::add, cookie,
                    UserHandle.of(10), main, display, info.effectiveUid, this);
            watch.start();
        }

        void expect(int action) throws IOException {
            check(FramePeer.pending(fd));
            try (SessionLink.Event e = link.receive()) {
                check(e.action == action && e.view == offer.view && e.request == offer.request);
            }
        }

        @Override public void placed(int task) {
            check(task == info.taskId && watch.current(task, info.displayId, false));
            try {
                link.bind(offer.view, task);
                expect(SessionLink.START);
                Bitmap image = Bitmap.createBitmap(stream.width(), stream.height(), Bitmap.Config.ARGB_8888);
                try {
                    new Canvas(image).drawColor(task == 31 ? 0xff38aabc : 0xffc88137);
                    ByteBuffer pixels = ByteBuffer.allocateDirect(image.getByteCount());
                    image.copyPixelsToBuffer(pixels);
                    stream.send(pixels.flip(), image.getRowBytes());
                } finally {
                    image.recycle();
                }
                do { check(FramePeer.pending(offer.borrowed())); } while (stream.receive());
                check(stream.ready());
            } catch (IOException e) { throw new UncheckedIOException(e); }
        }

        void tap() throws IOException {
            ContactRoute route = new ContactRoute(info.displayId, event -> {
                check(watch.current(info.taskId, info.displayId, true));
                check(event.getX() == 42 && event.getY() == 55);
                check(event.getAction() == (taps++ == 0 ? MotionEvent.ACTION_DOWN : MotionEvent.ACTION_UP));
                TaskWatch.Input forbidden = (motion, mode, uid) -> {
                    throw new AssertionError("input escaped the selected task");
                };
                check(!watch.contact(info.taskId, 0, event, forbidden));
                info.isFocused = false;
                check(!watch.contact(info.taskId, info.displayId, event, forbidden));
                info.isFocused = true;
                info.effectiveUid++;
                check(!watch.contact(info.taskId, info.displayId, event, forbidden));
                info.effectiveUid--;
                MotionEvent wrong = MotionEvent.obtain(event);
                try {
                    wrong.setDisplayId(0);
                    check(!watch.contact(info.taskId, info.displayId, wrong, forbidden));
                    wrong.setDisplayId(info.displayId);
                    wrong.setSource(android.view.InputDevice.SOURCE_MOUSE);
                    check(!watch.contact(info.taskId, info.displayId, wrong, forbidden));
                } finally {
                    wrong.recycle();
                }
                check(!watch.contact(info.taskId, info.displayId, event, (motion, mode, uid) -> {
                    throw new SecurityException("injection denied");
                }));
                check(!watch.contact(info.taskId, info.displayId, event, (motion, mode, uid) -> false));
                TaskWatch.Input sink = (motion, mode, uid) -> {
                    check(motion == event && mode == 1 && uid == 1010123);
                    return true;
                };
                return watch.contact(info.taskId, info.displayId, event, sink);
            });
            while (taps < 2) {
                check(FramePeer.pending(offer.borrowed()) && stream.next(route.sample) == FrameStream.CONTACT);
                route.deliver();
            }
        }

        @Override public void revoke() {
            watch.stop();
            try {
                link.finish(offer.view);
                expect(SessionLink.RETIRED);
            } catch (IOException e) { throw new UncheckedIOException(e); }
        }

        @Override public void close() {
            watch.stop();
            offer.close();
        }
    }

    private static void verifyDisconnect(Window window) throws IOException {
        try (ParcelFileDescriptor copy = ParcelFileDescriptor.fromFd(window.offer.borrowed())) {
            StructPollfd state = new StructPollfd();
            state.fd = copy.getFileDescriptor();
            // Ignore readable data until the kernel confirms peer closure.
            check(Os.poll(new StructPollfd[]{state}, 3000) == 1 &&
                    (state.revents & OsConstants.POLLHUP) != 0);
            byte[] peek = new byte[1];
            int queued = 0;
            while (Os.recvfrom(state.fd, peek, 0, 1, OsConstants.MSG_PEEK, null) > 0) {
                // A resize issued before lock can be queued behind the last
                // acknowledgement. No contacts or later acknowledgements.
                check(window.stream.next(new int[84]) == FrameStream.CONFIGURE);
                queued++;
            }
            System.err.println("Task channel HUP and EOF, queued configurations " + queued);
        } catch (ErrnoException e) { throw new IOException(e); }
    }

    private void run(boolean lockWithBothVisible) throws IOException {
        try (Window a = new Window(31, 6); Window b = new Window(32, 7)) {
            source.update(b.info);
            source.update(a.info);
            dispatch();
            System.out.println("PAIR " + a.offer.view + " " + b.offer.view);
            if (!lockWithBothVisible) {
                check(System.in.read() == 'm');
                b.info.displayId = 8;
                source.update(b.info);
                dispatch();
                check(a.watch.current(31, 6, true) && !b.watch.current(32, 7, true));
                System.out.println("MOVED");
                a.tap();
                source.remove(31);
                dispatch();
                check(source.detached());
                System.out.println("GONE");
            }
            check(FramePeer.pending(fd));
            try {
                link.receive().close();
                throw new AssertionError("expected logout");
            } catch (IOException expected) { }
            if (lockWithBothVisible) {
                verifyDisconnect(a);
                verifyDisconnect(b);
            }
            System.out.println("DONE");
        }
    }

    static void run(int fd, boolean lockWithBothVisible) throws IOException {
        new TaskWindows(fd).run(lockWithBothVisible);
    }
}
