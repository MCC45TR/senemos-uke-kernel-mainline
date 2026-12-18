// SPDX-License-Identifier: MIT
package org.senemos.session;

import android.app.ActivityManager;
import android.app.ActivityOptions;
import android.app.KeyguardManager;
import android.content.ActivityNotFoundException;
import android.content.ComponentName;
import android.content.Context;
import android.content.Intent;
import android.content.pm.LauncherActivityInfo;
import android.content.pm.LauncherApps;
import android.content.pm.PackageManager;
import android.graphics.PixelFormat;
import android.graphics.Rect;
import android.hardware.DataSpace;
import android.hardware.HardwareBuffer;
import android.hardware.display.DisplayManager;
import android.hardware.display.VirtualDisplay;
import android.hardware.display.VirtualDisplayConfig;
import android.media.Image;
import android.media.ImageReader;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.os.MessageQueue;
import android.os.ParcelFileDescriptor;
import android.os.Process;
import android.os.UserManager;
import android.view.Display;

import java.io.IOException;

// Construct on a dedicated Android handler thread. Only the owner may attach
// content to this private display. No mirroring, secure output or input grants.
public final class HostedDisplay implements AutoCloseable {
    public interface Listener {
        default void configureLaunch(ActivityOptions options) {}
        default boolean mayPresent() { return true; }
        void onDisplay(Display display);
        void onClosed();
    }

    private final DisplayManager manager;
    private final Handler handler;
    private final MessageQueue queue;
    private final Listener listener;
    private final ParcelFileDescriptor channel;
    private final FrameStream stream;
    private VirtualDisplay display;
    private ImageReader reader;
    private boolean closed;
    private boolean approved;
    private ContactRoute contacts;

    public HostedDisplay(DisplayManager manager, Handler handler,
                         ParcelFileDescriptor channel, Listener listener) {
        this(manager, handler, channel, listener, 0);
    }

    HostedDisplay(DisplayManager manager, Handler handler, ParcelFileDescriptor channel,
                  Listener listener, long expectedView) {
        if (handler.getLooper() != Looper.myLooper() || Looper.myLooper() == Looper.getMainLooper())
            throw new IllegalStateException("expected a dedicated display handler");
        this.manager = manager;
        this.handler = handler;
        this.listener = listener;
        this.channel = channel;
        stream = new FrameStream(channel.getFd(), expectedView);
        approved = expectedView == 0;
        queue = handler.getLooper().getQueue();
        queue.addOnFileDescriptorEventListener(channel.getFileDescriptor(),
                MessageQueue.OnFileDescriptorEventListener.EVENT_INPUT, (fd, events) -> {
                    if (closed) return 0;
                    try {
                        if ((events & MessageQueue.OnFileDescriptorEventListener.EVENT_ERROR) != 0)
                            throw new IOException("display peer lost");
                        int kind = stream.next(contacts == null ? null : contacts.sample);
                        if (kind == FrameStream.CONTACT) {
                            if (!approved || contacts == null || !usable(display.getDisplay()))
                                throw new IOException("inactive display");
                            contacts.deliver();
                        } else if (kind == FrameStream.CONFIGURE) {
                            if (contacts != null) contacts.cancel();
                            configure();
                        } else drain(reader);
                    } catch (IOException | RuntimeException e) {
                        close();
                    }
                    return closed ? 0 : MessageQueue.OnFileDescriptorEventListener.EVENT_INPUT;
                });
    }

    private void configure() throws IOException {
        int w = stream.width(), h = stream.height();
        ImageReader next = ImageReader.newInstance(w, h, PixelFormat.RGBA_8888, 3,
                HardwareBuffer.USAGE_CPU_READ_OFTEN);
        ImageReader old = reader;
        reader = next;
        try {
            next.setOnImageAvailableListener(this::drain, handler);
            if (display == null) {
                VirtualDisplayConfig config = new VirtualDisplayConfig.Builder(
                        "Uke hosted display", w, h, stream.dpi())
                        .setSurface(next.getSurface())
                        .setRequestedRefreshRate(stream.refresh())
                        .setFlags(DisplayManager.VIRTUAL_DISPLAY_FLAG_OWN_CONTENT_ONLY)
                        .build();
                display = manager.createVirtualDisplay(config, handler, new VirtualDisplay.Callback() {
                    @Override public void onStopped() { close(); }
                    @Override public void onPaused() { close(); }
                });
                if (display == null || !usable(display.getDisplay()))
                    throw new IOException("public frame output unavailable");
                listener.onDisplay(display.getDisplay());
            } else {
                display.resize(w, h, stream.dpi());
                display.setSurface(next.getSurface());
            }
        } finally {
            if (old != null) old.close();
        }
    }

    private static boolean usable(Display target) {
        return target != null && target.isValid() && target.getDisplayId() > Display.DEFAULT_DISPLAY &&
                (target.getFlags() & (Display.FLAG_SECURE | Display.FLAG_PRIVATE)) == Display.FLAG_PRIVATE;
    }

    // The Android launcher supplies a fresh, user-selected entry. Success
    // means dispatch only. Confirm task placement with the ROM task owner.
    public boolean requestLaunch(Context context, LauncherActivityInfo selected) {
        return selected != null && request(context, selected, selected.getComponentName(), null);
    }

    boolean requestPicker(Context context, ComponentName component, HostedSession.PickerTicket ticket) {
        if (ticket == null || !context.getPackageName().equals(component.getPackageName()) ||
                !HostedSession.PICKER.equals(component.getClassName())) return false;
        return request(context, null, component, ticket);
    }

    private boolean request(Context context, LauncherActivityInfo selected, ComponentName component,
                            HostedSession.PickerTicket ticket) {
        if (handler.getLooper() != Looper.myLooper())
            throw new IllegalStateException("wrong display thread");
        if (closed || display == null || !usable(display.getDisplay()) ||
                (selected != null && !Process.myUserHandle().equals(selected.getUser())) ||
                !context.getPackageManager().hasSystemFeature(
                        PackageManager.FEATURE_ACTIVITIES_ON_SECONDARY_DISPLAYS)) return false;
        int id = display.getDisplay().getDisplayId();
        UserManager user = context.getSystemService(UserManager.class);
        KeyguardManager lock = context.getSystemService(KeyguardManager.class);
        ActivityManager activities = context.getSystemService(ActivityManager.class);
        LauncherApps launcher = context.getSystemService(LauncherApps.class);
        if (user == null || lock == null || launcher == null || activities == null ||
                !user.isUserUnlocked() || !user.isUserForeground() ||
                lock.isDeviceLocked() || lock.isKeyguardLocked()) return false;
        Intent main;
        if (ticket == null) {
            main = Intent.makeMainActivity(component)
                    .addFlags(Intent.FLAG_ACTIVITY_NEW_TASK | Intent.FLAG_ACTIVITY_RESET_TASK_IF_NEEDED);
        } else {
            if (ticket.display != id) return false;
            Bundle extras = new Bundle();
            extras.putBinder(HostedSession.EXTRA_TICKET, ticket);
            main = new Intent().setComponent(component).putExtras(extras)
                    .addFlags(Intent.FLAG_ACTIVITY_NEW_TASK | Intent.FLAG_ACTIVITY_MULTIPLE_TASK |
                            Intent.FLAG_ACTIVITY_EXCLUDE_FROM_RECENTS);
        }
        try {
            if ((selected != null && !launcher.isActivityEnabled(component, selected.getUser())) ||
                    !activities.isActivityStartAllowedOnDisplay(context, id, main)) return false;
            ActivityOptions options = ActivityOptions.makeBasic();
            listener.configureLaunch(options);
            Bundle args = options.setLaunchDisplayId(id).toBundle();
            if (ticket == null) launcher.startMainActivity(component, selected.getUser(), null, args);
            else context.startActivity(main, args);
            return true;
        } catch (SecurityException | ActivityNotFoundException | IllegalArgumentException e) {
            return false;
        }
    }

    void approve(ContactRoute.Target target) {
        if (handler.getLooper() != Looper.myLooper() || closed || reader == null || approved)
            throw new IllegalStateException("invalid display binding");
        if (target != null) contacts = new ContactRoute(display.getDisplay().getDisplayId(), target);
        approved = true;
        drain(reader);
    }

    private void drain(ImageReader source) {
        if (closed || !approved || source != reader || !stream.ready()) return;
        try (Image image = source.acquireLatestImage()) {
            if (image == null) return;
            if (!listener.mayPresent()) throw new IOException("display owner withdrawn");
            int w = stream.width(), h = stream.height();
            if (image.getFormat() != PixelFormat.RGBA_8888 ||
                    image.getWidth() != w || image.getHeight() != h ||
                    !image.getCropRect().equals(new Rect(0, 0, w, h)) ||
                    (image.getDataSpace() != DataSpace.DATASPACE_SRGB &&
                     image.getDataSpace() != DataSpace.DATASPACE_UNKNOWN))
                throw new IOException("unsupported display format");
            try (HardwareBuffer buffer = image.getHardwareBuffer()) {
                if (buffer == null || buffer.getWidth() != w || buffer.getHeight() != h ||
                        buffer.getFormat() != HardwareBuffer.RGBA_8888 || buffer.getLayers() != 1 ||
                        (buffer.getUsage() & HardwareBuffer.USAGE_PROTECTED_CONTENT) != 0)
                    throw new IOException("display buffer unavailable for public presentation");
                Image.Plane[] planes = image.getPlanes();
                if (planes.length != 1 || planes[0].getPixelStride() != 4)
                    throw new IOException("unexpected pixel layout");
                stream.send(planes[0].getBuffer(), planes[0].getRowStride());
            }
        } catch (IOException | RuntimeException e) {
            close();
        }
    }

    @Override public void close() {
        if (handler.getLooper() != Looper.myLooper())
            throw new IllegalStateException("wrong display thread");
        if (closed) return;
        closed = true;
        if (contacts != null) contacts.cancel();
        queue.removeOnFileDescriptorEventListener(channel.getFileDescriptor());
        try {
            if (display != null) display.release();
        } finally {
            if (reader != null) reader.close();
            try { channel.close(); } catch (IOException ignored) { }
            listener.onClosed();
        }
    }
}
