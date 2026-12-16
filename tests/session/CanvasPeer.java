// SPDX-License-Identifier: MIT
package org.senemos.session;

import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.os.Build;
import android.os.ParcelFileDescriptor;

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

    private static void draw(HostedOutputs session, HostedOutputs.Output out) throws IOException {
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
        Map<Long, HostedOutputs.Output> current = new HashMap<>(), sent = new HashMap<>();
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
                        System.out.println("RETIRED " + out.view);
                        break;
                    case CONFIGURE:
                        HostedOutputs.Output old = current.put(out.view, out);
                        if (old == null) {
                            check(!session.ready(out));
                            session.attach(out);
                            check(!session.ready(out));
                            try {
                                session.attach(out);
                                throw new AssertionError("duplicate attach");
                            } catch (IllegalStateException expected) { }
                        } else check(!session.ready(old));
                        break;
                    case READY:
                        check(current.get(out.view) == out && session.ready(out));
                        if (sent.get(out.view) == out) {
                            System.out.println("PAINTED " + out.view);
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
                    draw(session, out);
                    sent.put(out.view, out);
                }
            }
        }
    }
}
