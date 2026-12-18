// SPDX-License-Identifier: MIT
package org.senemos.storage;

import java.io.ByteArrayInputStream;
import java.io.Closeable;
import java.io.DataInputStream;
import java.io.DataOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.nio.ByteBuffer;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.Collections;
import java.util.List;

// Private, serialized client of the host-selected document grant.
final class DocumentLink implements Closeable {
    static final int CHUNK = 65536;
    static final class Item {
        final String name;
        final long size;
        Item(String name, long size) { this.name = name; this.size = size; }
    }
    static final class Refusal extends IOException {
        private static final long serialVersionUID = 1L;
        final int code;
        Refusal(int code) { super("Document request refused"); this.code = code; }
    }

    final List<Item> items;
    final boolean canExport;
    private final DataInputStream input;
    private final DataOutputStream output;
    private final Closeable disconnect;
    private final Object writer = new Object();
    private volatile boolean closed;

    DocumentLink(InputStream in, OutputStream out, Closeable disconnect) throws IOException {
        this.disconnect = disconnect;
        input = new DataInputStream(in);
        output = new DataOutputStream(out);
        try {
            DataInputStream catalog = new DataInputStream(new ByteArrayInputStream(reply(CHUNK)));
            if (catalog.readInt() != 0x554b4401) throw new IOException("Incompatible document broker");
            canExport = catalog.readInt() != 0;
            int count = catalog.readInt();
            if (count < 0 || count > 128 || (count == 0 && !canExport)) throw invalid();
            List<Item> selected = new ArrayList<>();
            for (int i = 0; i < count; i++) {
                int length = catalog.readInt();
                if (length < 1 || length > 255) throw invalid();
                byte[] raw = new byte[length];
                catalog.readFully(raw);
                String name = StandardCharsets.UTF_8.newDecoder().decode(ByteBuffer.wrap(raw)).toString();
                long size = catalog.readLong();
                if (name.startsWith(".") || name.contains("/") || name.indexOf(0) >= 0 || size < 0)
                    throw invalid();
                selected.add(new Item(name, size));
            }
            if (catalog.available() != 0) throw invalid();
            items = Collections.unmodifiableList(selected);
        } catch (IOException failure) {
            close();
            throw failure;
        }
    }

    private static IOException invalid() { return new IOException("Invalid document message"); }

    private byte[] reply(int limit) throws IOException {
        int length = input.readInt();
        if (length < 4 || length > limit + 4) throw invalid();
        int error = input.readInt();
        if (error != 0) {
            if (length != 4 || error < 1 || error > 4095) throw invalid();
            throw new Refusal(error);
        }
        byte[] result = new byte[length - 4];
        input.readFully(result);
        return result;
    }

    private synchronized byte[] exchange(int op, byte[] payload, int length, int limit) throws IOException {
        if (closed) throw new IOException("Document grant revoked");
        try {
            output.writeInt(1 + length);
            output.writeByte(op);
            output.write(payload, 0, length);
            output.flush();
            byte[] data = reply(limit);
            if (closed) throw new IOException("Document grant revoked");
            return data;
        } catch (Refusal e) {
            throw e;
        } catch (IOException e) {
            close();
            throw e;
        }
    }

    int read(int index, long offset, byte[] target, int count) throws IOException {
        if (index < 0 || index >= items.size() || offset < 0 || count < 0 || count > target.length)
            throw new IllegalArgumentException();
        int copied = 0;
        while (copied < count) {
            int size = Math.min(CHUNK, count - copied);
            byte[] request = ByteBuffer.allocate(16).putInt(index).putLong(offset).putInt(size).array();
            byte[] result = exchange(1, request, request.length, size);
            if (result.length == 0) break;
            System.arraycopy(result, 0, target, copied, result.length);
            copied += result.length;
            offset = Math.addExact(offset, result.length);
        }
        return copied;
    }

    // Only the trusted owner calls this for a confirmed Save a Copy.
    // EOF is required for publication. Closing a failed stream is not a commit.
    void save(String name, InputStream source, long length,
              java.util.function.BooleanSupplier authorized) throws IOException {
        // An Android source can itself be a proxy whose callback needs read().
        // Only serialize socket exchanges while waiting for that callback.
        synchronized (writer) { writeCopy(name, source, length, authorized); }
    }

    private void writeCopy(String name, InputStream source, long length,
                           java.util.function.BooleanSupplier authorized) throws IOException {
        byte[] leaf = name.getBytes(StandardCharsets.UTF_8);
        if (length < 0 || !authorized.getAsBoolean() || !canExport || leaf.length == 0 || leaf.length > 255 ||
                !name.equals(new String(leaf, StandardCharsets.UTF_8))) throw invalid();
        exchange(2, leaf, leaf.length, 0);
        boolean complete = false;
        try {
            byte[] data = new byte[CHUNK];
            int n;
            while ((n = source.read(data)) != -1) {
                if (n == 0 || n > length || !authorized.getAsBoolean()) throw invalid();
                length -= n;
                exchange(3, data, n, 0);
            }
            if (length != 0 || !authorized.getAsBoolean()) throw invalid();
            exchange(4, data, 0, 0);
            complete = true;
        } finally {
            if (!complete && !closed) exchange(5, leaf, 0, 0);
        }
    }

    boolean active() { return !closed; }

    // May be called from the revocation thread during a blocking read.
    @Override public void close() throws IOException {
        closed = true;
        disconnect.close();
    }
}
