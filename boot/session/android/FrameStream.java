// SPDX-License-Identifier: MIT
package org.senemos.session;

import java.io.IOException;
import java.nio.ByteBuffer;

// One handler thread owns the stream and the descriptor's lifetime.
final class FrameStream {
    static { System.loadLibrary("uke_frames"); }
    private static native int readPacket(int fd, long[] fields, int[] sample);
    static final int CONFIGURE = 1, CONSUMED = 2, CONTACT = 3;
    private static native boolean write(int fd, long[] route, long serial, ByteBuffer bytes, int stride);

    private final int fd;
    private final long expected;
    private final long[] incoming = new long[7];
    private long[] route;
    private long[] pending;
    private long serial;
    private long contactSerial;
    private boolean drawn;

    FrameStream(int fd) { this(fd, 0); }
    FrameStream(int fd, long expected) { this.fd = fd; this.expected = expected; }
    int width() { return (int) route[3]; }
    int height() { return (int) route[4]; }
    int dpi() { return (int) route[5]; }
    float refresh() { return route[6] / 1000f; }
    boolean ready() { return route != null && pending == null; }

    boolean receive() throws IOException {
        return next(null) == CONFIGURE;
    }

    int next(int[] sample) throws IOException {
        int kind = readPacket(fd, incoming, sample);
        if (kind == 0) throw new IOException("display channel closed or invalid");
        if (expected != 0 && incoming[0] != expected)
            throw new IOException("frame route differs from session offer");
        if (kind == CONTACT) {
            if (!drawn || expected == 0 || route == null || incoming[1] != route[1] ||
                    incoming[2] != contactSerial + 1) throw new IOException("unexpected contact");
            for (int i = 0; i < sample[1]; i++) {
                if (sample[6 + i * 5] >= width() * 256 || sample[7 + i * 5] >= height() * 256)
                    throw new IOException("contact outside display");
            }
            contactSerial++;
            return CONTACT;
        }
        if (kind == CONFIGURE) {
            if (route != null && (incoming[0] != route[0] || incoming[1] <= route[1]))
                throw new IOException("unexpected display configuration");
            route = incoming.clone();
            drawn = false;
            return CONFIGURE;
        }
        if (pending == null || incoming[2] != serial)
            throw new IOException("unexpected frame acknowledgement");
        for (int i = 0; i < incoming.length; i++) {
            if (i != 2 && incoming[i] != pending[i])
                throw new IOException("acknowledgement for another display");
        }
        drawn |= pending[1] == route[1];
        pending = null;
        return CONSUMED;
    }

    void send(ByteBuffer rgba, int rowStride) throws IOException {
        if (!ready() || !rgba.isDirect() || serial == Long.MAX_VALUE ||
                !write(fd, route, serial + 1, rgba.slice(), rowStride))
            throw new IOException("could not publish public display frame");
        serial++;
        pending = route;
    }
}
