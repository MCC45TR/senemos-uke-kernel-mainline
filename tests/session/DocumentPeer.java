// SPDX-License-Identifier: MIT
package org.senemos.storage;

import java.io.ByteArrayInputStream;
import java.io.IOException;
import java.io.InputStream;
import java.util.concurrent.FutureTask;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicInteger;

public final class DocumentPeer {
    private static void check(boolean ok) {
        if (!ok) throw new AssertionError("failed document protocol check");
    }

    private interface Attempt { void run() throws IOException; }

    private static void reject(Attempt operation) throws IOException {
        try { operation.run(); }
        catch (IOException expected) { return; }
        throw new AssertionError("accepted unauthorized operation");
    }

    public static void main(String[] args) throws IOException {
        try (DocumentLink link = new DocumentLink(System.in, System.out, () -> System.in.close())) {
            check(link.items.size() == 2 && link.items.get(0).name.equals("İstanbul 你好.txt"));
            byte[] data = new byte[150000];
            check(link.read(0, 0, data, data.length) == data.length);
            for (int i = 0; i < data.length; i++) check(data[i] == (byte)i);
            check(link.read(0, data.length, data, 20) == 0);
            check(link.items.get(1).size == (5L << 30) + 1);
            check(link.read(1, 5L << 30, data, 10) == 1 && data[0] == 'S');
            data[0] = 0;
            if (args[0].equals("read")) {
                check(!link.canExport);
                reject(() -> link.save("forbidden", System.in, 0, () -> true));
                return;
            }
            check(link.canExport);
            reject(() -> link.save("../other", new ByteArrayInputStream(data), data.length, () -> true));
            reject(() -> link.save("partial", new ByteArrayInputStream(data, 0, 7), 8, () -> true));
            AtomicInteger permit = new AtomicInteger(2);
            reject(() -> link.save("locked", new ByteArrayInputStream(data), data.length,
                    () -> permit.getAndDecrement() > 0));
            // Read via a separate proxy callback while saving through the same grant.
            InputStream proxy = new InputStream() {
                private long offset;
                @Override public int read() { throw new AssertionError(); }
                @Override public int read(byte[] target) throws IOException {
                    FutureTask<Integer> task = new FutureTask<>(
                            () -> link.read(0, offset, target, target.length));
                    new Thread(task).start();
                    try {
                        int n = task.get(3, TimeUnit.SECONDS);
                        offset += n;
                        return n == 0 ? -1 : n;
                    } catch (Exception e) { throw new IOException(e); }
                }
            };
            link.save("kopya.bin", proxy, data.length, () -> true);
            reject(() -> link.save("kopya.bin", new ByteArrayInputStream(new byte[]{42}), 1, () -> true));
            reject(() -> link.save("overflow", new ByteArrayInputStream(data), data.length, () -> true));
            link.save("last", new ByteArrayInputStream(new byte[]{42}), 1, () -> true);
            reject(() -> link.save("exhausted", new ByteArrayInputStream(new byte[0]), 0, () -> true));
            check(link.read(1, 5L << 30, data, 1) == 1);
        }
    }
}
