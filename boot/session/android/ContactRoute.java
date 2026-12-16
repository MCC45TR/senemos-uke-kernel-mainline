// SPDX-License-Identifier: MIT
package org.senemos.session;

import android.os.SystemClock;
import android.view.InputDevice;
import android.view.MotionEvent;
import java.io.IOException;

// One ROM-assigned display per route. A borrowed event is valid only
// during delivery. The owner rechecks placement and current authority.
final class ContactRoute {
    interface Target {
        boolean deliver(MotionEvent event);
    }

    private static final int DOWN = 1, MOVE = 2, UP = 3;
    private final int display;
    private final Target target;
    private final Gesture[] gestures = new Gesture[3];
    final int[] sample = new int[84];

    ContactRoute(int display, Target target) {
        if (display < 0 || target == null) throw new IllegalArgumentException("missing display target");
        this.display = display;
        this.target = target;
    }

    private final class Gesture {
        final int tool;
        final int[] ids = new int[16];
        final MotionEvent.PointerProperties[] props = new MotionEvent.PointerProperties[16];
        final MotionEvent.PointerCoords[] coords = new MotionEvent.PointerCoords[16];
        int count;
        long downTime;

        Gesture(int tool) {
            this.tool = tool;
            for (int i = 0; i < 16; i++) {
                props[i] = new MotionEvent.PointerProperties();
                props[i].id = i;
                props[i].toolType = tool == 1 ? MotionEvent.TOOL_TYPE_FINGER :
                        tool == 2 ? MotionEvent.TOOL_TYPE_STYLUS : MotionEvent.TOOL_TYPE_ERASER;
                coords[i] = new MotionEvent.PointerCoords();
            }
        }

        int index(int id) {
            for (int i = 0; i < count; i++) if (ids[i] == id) return i;
            return -1;
        }

        void set(int index, int offset) {
            MotionEvent.PointerCoords c = coords[index];
            c.clear();
            c.x = sample[offset + 2] / 256f;
            c.y = sample[offset + 3] / 256f;
            c.pressure = sample[offset + 1] == UP ? 0f : sample[offset + 4] / 1000f;
            if (tool != 1) {
                double x = Math.tan(Math.toRadians(sample[2] / 100.));
                double y = Math.tan(Math.toRadians(sample[3] / 100.));
                c.setAxisValue(MotionEvent.AXIS_TILT, (float) Math.atan(Math.hypot(x, y)));
                c.orientation = x == 0 && y == 0 ? 0 : (float) Math.atan2(x, -y);
            }
        }

        void emit(int action, long time) throws IOException {
            int source = tool == 1 ? InputDevice.SOURCE_TOUCHSCREEN : InputDevice.SOURCE_STYLUS;
            MotionEvent event = MotionEvent.obtain(downTime, time, action, count, props, coords,
                    0, 0, 1f, 1f, 0, 0, source, display, 0, MotionEvent.CLASSIFICATION_NONE);
            if (event == null) throw new IOException("motion event creation failed");
            try {
                if (!target.deliver(event)) throw new IOException("contact destination withdrawn");
            } finally {
                event.recycle();
            }
        }

        void cancel() throws IOException {
            if (count == 0) return;
            try { emit(MotionEvent.ACTION_CANCEL, SystemClock.uptimeMillis()); }
            finally { count = 0; }
        }

        void remove(int index) {
            // Keep the Android pointer ID stable when indices change.
            MotionEvent.PointerProperties prop = props[index];
            MotionEvent.PointerCoords coord = coords[index];
            int length = --count - index;
            System.arraycopy(ids, index + 1, ids, index, length);
            System.arraycopy(props, index + 1, props, index, length);
            System.arraycopy(coords, index + 1, coords, index, length);
            props[count] = prop;
            coords[count] = coord;
        }

        void accept() throws IOException {
            int n = sample[1];
            if (n == 0) {
                cancel();
                return;
            }
            // Qt sends a snapshot. Validate the entire set before emitting
            // the individual pointer transitions required by Android.
            int previous = 0;
            boolean changed = false;
            for (int i = 0; i < n; i++) {
                int p = 4 + 5 * i;
                boolean exists = index(sample[p]) >= 0;
                if (exists == (sample[p + 1] == DOWN))
                    throw new IOException("invalid contact snapshot");
                if (exists) previous++;
                changed |= sample[p + 1] == MOVE;
            }
            if (previous != count) throw new IOException("contact disappeared");
            long time = SystemClock.uptimeMillis();
            for (int i = 0; i < n; i++) {
                int p = 4 + 5 * i;
                if (sample[p + 1] != DOWN) set(index(sample[p]), p);
            }
            if (changed) emit(MotionEvent.ACTION_MOVE, time);
            for (int i = 0; i < n; i++) {
                int p = 4 + 5 * i;
                if (sample[p + 1] != UP) continue;
                int at = index(sample[p]);
                emit(count == 1 ? MotionEvent.ACTION_UP :
                        MotionEvent.ACTION_POINTER_UP | (at << MotionEvent.ACTION_POINTER_INDEX_SHIFT), time);
                remove(at);
            }
            for (int i = 0; i < n; i++) {
                int p = 4 + 5 * i;
                if (sample[p + 1] != DOWN) continue;
                int at = count++;
                ids[at] = sample[p];
                set(at, p);
                if (at == 0) downTime = time;
                emit(at == 0 ? MotionEvent.ACTION_DOWN :
                        MotionEvent.ACTION_POINTER_DOWN | (at << MotionEvent.ACTION_POINTER_INDEX_SHIFT), time);
            }
        }
    }

    void deliver() throws IOException {
        int index = sample[0] - 1;
        if (gestures[index] == null) gestures[index] = new Gesture(sample[0]);
        gestures[index].accept();
    }

    void cancel() {
        for (Gesture g : gestures) {
            if (g == null) continue;
            try { g.cancel(); } catch (IOException | RuntimeException ignored) { }
        }
    }
}
