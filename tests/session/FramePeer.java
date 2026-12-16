// SPDX-License-Identifier: MIT
package org.senemos.session;

import java.io.IOException;
import java.nio.ByteBuffer;

// Desktop test only. Exercise the same Java/JNI endpoint with padded rows.
public final class FramePeer {
    static { System.loadLibrary("uke_frames"); }
    private static native boolean pending(int fd);
    private static void check(boolean condition) {
        if (!condition) throw new AssertionError();
    }
    private static void expectRefusal(FrameStream stream, ByteBuffer buffer, int stride) {
        try {
            stream.send(buffer, stride);
            throw new AssertionError("invalid image submitted");
        } catch (IOException expected) { }
    }

    public static void main(String[] args) throws IOException {
        int fd = Integer.parseInt(args[0]);
        int rounds = Integer.parseInt(args[1]);
        FrameStream stream = new FrameStream(fd);
        int sent = 0;
        boolean changed = false;
        while (true) {
            check(pending(fd));
            boolean configured = stream.receive();
            if (!configured && sent == rounds) break;
            changed |= configured;
            if (!stream.ready() || !changed) continue;
            changed = false;
            int stride = stream.width() * 4 + 16;
            int size = stride * (stream.height() - 1) + 4 * stream.width();
            ByteBuffer plane = ByteBuffer.allocateDirect(size + 7);
            plane.position(7);
            for (int y = 0; y < stream.height(); ++y) {
                for (int x = 0; x < stream.width(); ++x) {
                    plane.put((byte) x).put((byte) y).put((byte) 0x47).put((byte) (x == 0 ? 0 : 255));
                }
                if (y + 1 < stream.height())
                    for (int i = 0; i < 16; ++i) plane.put((byte) 0xa6);
            }
            plane.flip().position(7);
            expectRefusal(stream, ByteBuffer.allocate(8), stride);
            expectRefusal(stream, plane, stream.width() * 4 - 1);
            expectRefusal(stream, plane.duplicate().limit(plane.limit() - 1), stride);
            stream.send(plane, stride);
            expectRefusal(stream, plane, stride);
            sent++;
        }
        check(sent == rounds && stream.ready());
        System.out.println("ACK " + sent);
    }
}
