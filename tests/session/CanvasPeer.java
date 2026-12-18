// SPDX-License-Identifier: MIT
package org.senemos.session;

import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.os.Build;
import android.os.ParcelFileDescriptor;
import android.view.InputDevice;
import android.view.MotionEvent;

import java.io.FileDescriptor;
import java.io.IOException;
import java.nio.ByteBuffer;
import java.util.HashMap;
import java.util.Map;

// PC-only compositor fixture. Render one public picture per configuration.
// The host checks both colors, the channel order and output independence.
public final class CanvasPeer {
    private static void check(boolean ok) {
        if (!ok) throw new AssertionError();
    }

    private static int display(HostedOutputs.Output output) {
        return output.primary ? 0 : 40 + (int) output.view;
    }

    private static final class Contacts implements HostedOutputs.ContactTarget {
        int step;
        long down;
        float x, y;
        boolean repaint;

        @Override public boolean deliver(HostedOutputs.Output output, int displayId, MotionEvent e) {
            check(displayId == display(output) && e.toString().contains("displayId=" + displayId + ","));
            int action = e.getActionMasked();
            if (e.isFromSource(InputDevice.SOURCE_STYLUS)) {
                check(e.getToolType(0) == MotionEvent.TOOL_TYPE_STYLUS);
                if (action == MotionEvent.ACTION_DOWN) {
                    check(e.getX() == 16 && e.getY() == 75 && e.getPressure() == .75f);
                    float tilt = e.getAxisValue(MotionEvent.AXIS_TILT);
                    check(tilt > .26f && tilt < .29f && e.getOrientation() > 0);
                    System.out.println("PEN " + output.view);
                } else {
                    check(action == MotionEvent.ACTION_CANCEL);
                    System.out.println("CANCEL " + output.view);
                }
                return true;
            }
            check(e.isFromSource(InputDevice.SOURCE_TOUCHSCREEN));
            switch (step++) {
                case 0:
                    check(action == MotionEvent.ACTION_DOWN && e.getPointerCount() == 1);
                    check(e.getX() == 42 && e.getY() == 55);
                    down = e.getDownTime();
                    break;
                case 1:
                    check(action == MotionEvent.ACTION_POINTER_DOWN && e.getActionIndex() == 1);
                    check(e.getX(1) == 400 && e.getY(1) == 120 && e.getPointerId(1) == 1);
                    break;
                case 2:
                    check(action == MotionEvent.ACTION_MOVE && e.getPointerCount() == 2);
                    check(e.getX(1) == 410 && e.getY(1) == 123);
                    break;
                case 3:
                    check(action == MotionEvent.ACTION_POINTER_UP && e.getActionIndex() == 0);
                    break;
                case 4:
                    check(action == MotionEvent.ACTION_UP && e.getPointerId(0) == 1);
                    x = e.getX();
                    y = e.getY();
                    check(x == 410 && y == 123);
                    repaint = true;
                    System.out.println("TOUCH " + output.view);
                    break;
                default: throw new AssertionError();
            }
            check(e.getDownTime() == down && e.getEventTime() >= down);
            return true;
        }
    }

    private static void draw(HostedOutputs session, HostedOutputs.Output out, Contacts contacts) throws IOException {
        check(session.ready(out) && out.dpi > 0 && out.refresh > 0);
        Bitmap bitmap = Bitmap.createBitmap(out.width, out.height, Bitmap.Config.ARGB_8888);
        try {
            Canvas canvas = new Canvas(bitmap);
            canvas.drawColor(0xff112337);
            Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
            int color = (out.view & 1) != 0 ? 0xff37acca : 0xffd57b31;
            paint.setColor(color);
            canvas.drawCircle(out.width / 2f, out.height / 2f,
                    Math.min(out.width, out.height) / 4f, paint);
            check(bitmap.getPixel(out.width / 2, out.height / 2) == color);
            if (contacts.repaint) {
                paint.setColor(0xffffffff);
                canvas.drawCircle(contacts.x, contacts.y, 10, paint);
                check(bitmap.getPixel((int) contacts.x, (int) contacts.y) == 0xffffffff);
                contacts.repaint = false;
            }
            ByteBuffer data = ByteBuffer.allocateDirect(bitmap.getByteCount());
            bitmap.copyPixelsToBuffer(data);
            data.flip();
            check(session.submit(out, data, bitmap.getRowBytes()));
            check(!session.submit(out, data, bitmap.getRowBytes()));
        } finally {
            bitmap.recycle();
        }
    }

    public static void run(int fd) throws IOException {
        check(Build.VERSION.SDK_INT == 37 && Build.VERSION.RELEASE.equals("17") &&
                Build.SUPPORTED_ABIS[0].equals("arm64-v8a"));
        int mode = System.in.read();
        if (mode == 'b') {
            com.android.server.uke.WindowLifecycle.boot();
            return;
        }
        if (mode == 'n') {
            com.android.server.uke.WindowLifecycle.refuseTickets();
            return;
        }
        if (mode == 'h') {
            com.android.server.uke.WindowLifecycle.receive(channel -> {
                TaskPeer.run();
                TaskWindows.run(channel, true);
            });
            // FileObserver's shared thread outlives individual watches.
            // This standalone ART fixture has completed all assertions.
            System.exit(0);
            return;
        }
        if (mode == 's' || mode == 'c') {
            BinderPeer.run(mode == 's', fd);
            return;
        }
        if (mode == 'g') {
            WindowPeer.run();
            return;
        }
        if (mode == 't' || mode == 'w') {
            TaskPeer.run();
            TaskWindows.run(fd, mode == 'w');
            return;
        }
        check(mode == 'o');
        Map<Long, HostedOutputs.Output> current = new HashMap<>(), sent = new HashMap<>();
        Map<Long, Contacts> targets = new HashMap<>();
        try (ParcelFileDescriptor control = ParcelFileDescriptor.adoptFd(fd);
             HostedOutputs session = new HostedOutputs(control, FileDescriptor.in)) {
            for (;;) {
                HostedOutputs.Event e = session.next();
                HostedOutputs.Output out = e.output;
                switch (e.change) {
                    case WAKE:
                        check(System.in.read() == 'w');
                        System.out.println("AWAKE");
                        break;
                    case END:
                        for (HostedOutputs.Output old : current.values()) check(!session.ready(old));
                        System.out.println("DONE");
                        return;
                    case RETIRE:
                        check(current.remove(out.view) == out && !session.ready(out));
                        sent.remove(out.view);
                        targets.remove(out.view);
                        System.out.println("RETIRED " + out.view);
                        break;
                    case CONTACT:
                        check(current.get(out.view) == out);
                        if (targets.get(out.view).repaint) sent.remove(out.view);
                        break;
                    case CONFIGURE:
                        HostedOutputs.Output old = current.put(out.view, out);
                        if (old == null) {
                            check(!session.ready(out));
                            Contacts contacts = new Contacts();
                            targets.put(out.view, contacts);
                            if (current.size() > 1) {
                                for (long view : current.keySet()) if (view != out.view) {
                                    try {
                                        session.attach(out, display(current.get(view)), contacts);
                                        throw new AssertionError("display reused");
                                    } catch (IllegalArgumentException expected) { }
                                }
                            }
                            try {
                                session.attach(out, out.primary ? 99 : 0, contacts);
                                throw new AssertionError("wrong display role");
                            } catch (IllegalArgumentException expected) { }
                            session.attach(out, display(out), contacts);
                            check(!session.ready(out));
                            try {
                                session.attach(out);
                                throw new AssertionError("duplicate attach");
                            } catch (IllegalStateException expected) { }
                        } else check(out.primary == old.primary && !session.ready(old));
                        break;
                    case READY:
                        check(current.get(out.view) == out && session.ready(out));
                        if (sent.get(out.view) == out) {
                            System.out.println((out.primary ? "HOME " : "PAINTED ") + out.view);
                            // The raw host probe withdraws this socket between
                            // the ready notification and the next publication.
                            if (out.view == 21) {
                                check(System.in.read() == 'd');
                                int stride = out.width * 4;
                                check(!session.submit(out, ByteBuffer.allocateDirect(stride * out.height),
                                        stride) && !session.ready(out));
                            }
                        }
                        break;
                }
                if (out != null && session.ready(out) && sent.get(out.view) != out) {
                    draw(session, out, targets.get(out.view));
                    sent.put(out.view, out);
                }
            }
        }
    }
}
