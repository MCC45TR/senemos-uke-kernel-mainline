// SPDX-License-Identifier: MIT
package org.senemos.storage;

import java.util.concurrent.CountDownLatch;
import java.util.concurrent.FutureTask;

public final class DocumentSlotTest {
    public static void main(String[] args) throws Exception {
        DocumentSlot<String> slot = new DocumentSlot<>();
        Object first = new Object(), second = new Object();
        Object previous = new Object(), replacement = new Object();
        DocumentSlot.Ticket pending = slot.reserve(first, previous);
        assert pending != null && slot.current() == null;
        assert slot.reserve(second, replacement) == null;

        // Lock while the first owner waits for the catalog. A late read
        // must not publish, even if the next user has already attached.
        CountDownLatch catalog = new CountDownLatch(1);
        FutureTask<Boolean> delayed = new FutureTask<>(() -> {
            catalog.await();
            return slot.publish(pending, "stale");
        });
        new Thread(delayed).start();
        assert slot.clear() == null;
        DocumentSlot.Ticket live = slot.reserve(second, replacement);
        assert live != null && !pending.id.equals(live.id);
        assert slot.publish(live, "active");
        catalog.countDown();
        assert !delayed.get();
        assert !slot.publish(live, "duplicate");
        assert slot.remove(first, previous, pending.id) == null;
        assert slot.remove(second, previous, live.id) == null;
        assert slot.remove(second, replacement, pending.id) == null;
        assert slot.remove(first, replacement, live.id) == null;
        assert "active".equals(slot.current());
        assert "active".equals(slot.remove(second, replacement, live.id));
        assert slot.current() == null;

        // A failed attachment cleans up only its own attempt. A second
        // attempt in the same process is independent of the lost reply.
        DocumentSlot.Ticket failed = slot.reserve(first, previous);
        assert slot.remove(first, previous, null) == null;
        assert !slot.publish(failed, "late");
        live = slot.reserve(first, replacement);
        assert slot.publish(live, "next");
        assert slot.remove(first, previous, null) == null;
        assert "next".equals(slot.clear());
        assert slot.current() == null;
        System.out.println("PASS delayed catalog, lock, owner death, lost reply and fresh document IDs");
    }
}
