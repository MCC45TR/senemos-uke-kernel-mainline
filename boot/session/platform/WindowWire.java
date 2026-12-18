// SPDX-License-Identifier: MIT
package org.senemos.session;

import android.os.Message;
import android.os.Messenger;
import android.os.ParcelFileDescriptor;
import android.os.Process;

import java.util.HashMap;
import java.util.Map;

// The same source is compiled into the hosted SystemUI and system server.
// One fresh reply Binder per grant. No package names or start intents.
public final class WindowWire {
    private WindowWire() {}
    public static final String SERVICE = "org.senemos.session.WindowService";
    public static final int OPEN = 1, READY = 2, CLOSE_REQUEST = 3,
            CONFIRM_CLOSE = 4, KEEP = 5, REMOVED = 6, END = 7;

    public static Message open(ParcelFileDescriptor socket, int target, Messenger owner) {
        Message message = Message.obtain(null, OPEN, 1, target, socket);
        message.replyTo = owner;
        return message;
    }

    static boolean accepts(Message message, Messenger owner, int target) {
        if (message.sendingUid != Process.SYSTEM_UID || message.replyTo == null) return false;
        if (message.what == OPEN) {
            return owner == null && message.obj instanceof ParcelFileDescriptor &&
                    message.arg1 == 1 && message.arg2 == target;
        }
        return message.obj == null && message.replyTo.equals(owner) &&
                (message.what == CONFIRM_CLOSE || message.what == KEEP || message.what == END);
    }

    // Called on the display thread only. A response cannot target an
    // arbitrary task, another grant, or a request withdrawn in the meantime.
    static final class Pending {
        private final Map<Integer, Integer> requests = new HashMap<>();
        boolean offer(int request, int task) {
            return request > 0 && task > 0 && requests.size() < 16 &&
                    requests.putIfAbsent(request, task) == null;
        }
        boolean answer(int request, int task) { return requests.remove(request, task); }
        void remove(int request) { requests.remove(request); }
        void clear() { requests.clear(); }
    }
}
