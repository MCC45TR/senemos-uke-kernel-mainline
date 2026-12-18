// SPDX-License-Identifier: MIT
package org.senemos.storage;

import java.util.UUID;

// Reserve before reading the catalog. A delayed attach, failed transaction
// or old owner death must never publish or retire a replacement selection.
final class DocumentSlot<T> {
    static final class Ticket {
        final Object owner;
        final Object request;
        final String id = UUID.randomUUID().toString();
        private Ticket(Object owner, Object request) {
            this.owner = owner;
            this.request = request;
        }
    }

    private Ticket ticket;
    private volatile T current;

    synchronized Ticket reserve(Object owner, Object request) {
        if (ticket != null || owner == null || request == null) return null;
        ticket = new Ticket(owner, request);
        return ticket;
    }

    synchronized boolean publish(Ticket proposed, T grant) {
        if (ticket == null || ticket != proposed || current != null || grant == null) return false;
        current = grant;
        return true;
    }

    T current() { return current; }

    synchronized T remove(Object owner, Object request, String id) {
        if (ticket == null || ticket.owner != owner || ticket.request != request ||
                (id != null && !ticket.id.equals(id))) return null;
        return clear();
    }

    synchronized T clear() {
        T previous = current;
        current = null;
        ticket = null;
        return previous;
    }
}
