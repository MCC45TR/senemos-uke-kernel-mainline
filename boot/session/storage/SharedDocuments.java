// SPDX-License-Identifier: MIT
package org.senemos.storage;

import android.app.KeyguardManager;
import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.database.Cursor;
import android.database.MatrixCursor;
import android.os.Binder;
import android.os.Bundle;
import android.os.CancellationSignal;
import android.os.Handler;
import android.os.HandlerThread;
import android.os.IBinder;
import android.os.RemoteException;
import android.os.ParcelFileDescriptor;
import android.os.Process;
import android.os.ProxyFileDescriptorCallback;
import android.os.UserHandle;
import android.os.UserManager;
import android.os.storage.StorageManager;
import android.provider.DocumentsContract;
import android.provider.DocumentsContract.Document;
import android.provider.DocumentsContract.Root;
import android.provider.DocumentsProvider;
import android.system.ErrnoException;
import android.system.Os;
import android.system.OsConstants;
import android.system.StructTimeval;
import android.webkit.MimeTypeMap;

import java.io.FileNotFoundException;
import java.io.IOException;
import java.util.Locale;

// Included only in the hosted ROM's existing ExternalStorageProvider.
public final class SharedDocuments extends DocumentsProvider {
    private static final String AUTHORITY = "org.senemos.storage.documents";
    private static final String PREFIX = "org.senemos.storage.";
    private static final String[] ROOT = {Root.COLUMN_ROOT_ID, Root.COLUMN_DOCUMENT_ID,
            Root.COLUMN_TITLE, Root.COLUMN_FLAGS};
    private static final String[] COLUMNS = {Document.COLUMN_DOCUMENT_ID, Document.COLUMN_DISPLAY_NAME,
            Document.COLUMN_MIME_TYPE, Document.COLUMN_SIZE, Document.COLUMN_FLAGS};
    private final HandlerThread worker = new HandlerThread("SharedDocuments");
    private final DocumentSlot<Grant> slot = new DocumentSlot<>();
    private Handler handler;
    private KeyguardManager lock;
    private UserManager users;

    private final class Grant implements IBinder.DeathRecipient {
        final String id;
        final IBinder request;
        final DocumentLink link;
        final IBinder lifetime;
        Grant(DocumentLink link, IBinder lifetime, IBinder request, String id) {
            this.id = id;
            this.request = request;
            this.link = link;
            this.lifetime = lifetime;
        }
        @Override public void binderDied() {
            // Reject new reads immediately. Never call the resolver on
            // the death recipient thread.
            try { link.close(); } catch (IOException ignored) { }
            handler.post(() -> retire(slot.remove(lifetime, request, id)));
        }
        String child(int n) { return id + "-" + n; }
        int find(String document) throws FileNotFoundException {
            for (int i = 0; i < link.items.size(); ++i) if (child(i).equals(document)) return i;
            throw new FileNotFoundException();
        }
    }

    @Override public boolean onCreate() {
        lock = getContext().getSystemService(KeyguardManager.class);
        users = getContext().getSystemService(UserManager.class);
        worker.start();
        handler = new Handler(worker.getLooper());
        // The host independently closes the stream on desktop lock.
        IntentFilter filter = new IntentFilter(Intent.ACTION_SCREEN_OFF);
        filter.addAction(Intent.ACTION_USER_BACKGROUND);
        getContext().registerReceiver(new BroadcastReceiver() {
            @Override public void onReceive(Context context, Intent intent) {
                retire(slot.clear());
            }
        }, filter, Context.RECEIVER_NOT_EXPORTED);
        return true;
    }

    private boolean unlocked() {
        return users.isUserForeground() && users.isUserUnlocked() && !lock.isDeviceLocked() && !lock.isKeyguardLocked();
    }

    private boolean validForAttach(Grant g) {
        return g.lifetime.isBinderAlive() && g.link.active() && unlocked();
    }

    private boolean valid(Grant g) {
        return g != null && g == slot.current() && validForAttach(g);
    }

    private Grant requireGrant() throws FileNotFoundException {
        Grant g = slot.current();
        if (!valid(g)) throw new FileNotFoundException();
        return g;
    }

    private void notifyRoots() {
        getContext().getContentResolver().notifyChange(DocumentsContract.buildRootsUri(AUTHORITY), null);
    }

    private void retire(Grant old) {
        if (old == null) return;
        try { old.link.close(); } catch (IOException ignored) { }
        old.lifetime.unlinkToDeath(old, 0);
        long token = Binder.clearCallingIdentity();
        try {
            for (int i = 0; i < old.link.items.size(); ++i) revokeDocumentPermission(old.child(i));
            revokeDocumentPermission(old.id);
            notifyRoots();
        } finally {
            Binder.restoreCallingIdentity(token);
        }
    }

    private static DocumentLink connect(ParcelFileDescriptor fd) throws IOException {
        try {
            for (int option : new int[]{OsConstants.SO_RCVTIMEO, OsConstants.SO_SNDTIMEO}) {
                Os.setsockoptTimeval(fd.getFileDescriptor(), OsConstants.SOL_SOCKET,
                        option, StructTimeval.fromMillis(5000));
            }
            ParcelFileDescriptor write = fd.dup();
            return new DocumentLink(new ParcelFileDescriptor.AutoCloseInputStream(fd),
                    new ParcelFileDescriptor.AutoCloseOutputStream(write), () -> {
                synchronized (fd) {
                    if (!fd.getFileDescriptor().valid()) return;
                    try { Os.shutdown(fd.getFileDescriptor(), OsConstants.SHUT_RDWR); }
                    catch (ErrnoException ignored) { }
                    try { write.close(); } finally { fd.close(); }
                }
            });
        } catch (ErrnoException e) {
            fd.close();
            throw new IOException(e);
        } catch (IOException e) {
            fd.close();
            throw e;
        }
    }

    // Only the Android system owner may install a socket or export a copy.
    // Applications receive scoped read URIs through the system picker.
    @Override public Bundle call(String method, String arg, Bundle extras) {
        if (!method.startsWith(PREFIX)) return super.call(method, arg, extras);
        if (Binder.getCallingUid() != Process.SYSTEM_UID || extras == null ||
                !Process.myUserHandle().equals(extras.getParcelable("user", UserHandle.class)))
            throw new SecurityException();
        IBinder lifetime = extras.getBinder("lifetime");
        IBinder request = extras.getBinder("request");
        if (lifetime == null || request == null) throw new SecurityException();
        Bundle result = new Bundle();
        try {
            if (method.equals(PREFIX + "revoke")) {
                retire(slot.remove(lifetime, request, arg));
            } else if (method.equals(PREFIX + "attach")) {
                ParcelFileDescriptor socket = extras.getParcelable("socket", ParcelFileDescriptor.class);
                if (socket == null) throw new IllegalArgumentException();
                DocumentSlot.Ticket ticket = slot.reserve(lifetime, request);
                if (ticket == null) {
                    socket.close();
                    throw new IOException("Document owner already active");
                }
                Grant fresh = null;
                boolean linked = false;
                boolean published = false;
                try {
                    fresh = new Grant(connect(socket), lifetime, request, ticket.id);
                    lifetime.linkToDeath(fresh, 0);
                    linked = true;
                    if (!validForAttach(fresh) || !slot.publish(ticket, fresh))
                        throw new IOException("Inactive document owner");
                    published = true;
                    result.putString("grant", fresh.id);
                    notifyRoots();
                } catch (RemoteException e) {
                    throw new IOException("Cannot bind document owner", e);
                } finally {
                    if (!published) {
                        slot.remove(lifetime, request, ticket.id);
                        if (linked) lifetime.unlinkToDeath(fresh, 0);
                        if (fresh != null) fresh.link.close();
                    }
                }
            } else if (method.equals(PREFIX + "save")) {
                ParcelFileDescriptor copy = extras.getParcelable("source", ParcelFileDescriptor.class);
                if (copy == null) throw new IllegalArgumentException();
                try (ParcelFileDescriptor.AutoCloseInputStream in =
                        new ParcelFileDescriptor.AutoCloseInputStream(copy)) {
                    Grant g = requireGrant();
                    if (g.lifetime != lifetime || g.request != request || !g.id.equals(arg)) throw new SecurityException();
                    String name = extras.getString("name");
                    if (name == null) throw new IllegalArgumentException();
                    g.link.save(name, in, extras.getLong("length", -1), () -> valid(g));
                }
            } else throw new IllegalArgumentException();
            result.putBoolean("ok", true);
        } catch (IOException e) {
            result.putBoolean("ok", false);
        }
        return result;
    }

    @Override public Cursor queryRoots(String[] projection) {
        MatrixCursor rows = new MatrixCursor(projection == null ? ROOT : projection);
        Grant g = slot.current();
        if (valid(g) && !g.link.items.isEmpty()) {
            rows.newRow().add(Root.COLUMN_ROOT_ID, g.id).add(Root.COLUMN_DOCUMENT_ID, g.id)
                    .add(Root.COLUMN_TITLE, "Fedora").add(Root.COLUMN_FLAGS, Root.FLAG_LOCAL_ONLY);
        }
        return rows;
    }

    private static void add(MatrixCursor rows, Grant g, int index) {
        DocumentLink.Item file = g.link.items.get(index);
        int dot = file.name.lastIndexOf('.');
        String type = dot < 0 ? null : MimeTypeMap.getSingleton().getMimeTypeFromExtension(
                file.name.substring(dot + 1).toLowerCase(Locale.ROOT));
        rows.newRow().add(Document.COLUMN_DOCUMENT_ID, g.child(index))
                .add(Document.COLUMN_DISPLAY_NAME, file.name).add(Document.COLUMN_FLAGS, 0)
                .add(Document.COLUMN_MIME_TYPE, type == null ? "application/octet-stream" : type)
                .add(Document.COLUMN_SIZE, file.size);
    }

    @Override public Cursor queryDocument(String id, String[] projection) throws FileNotFoundException {
        Grant g = requireGrant();
        MatrixCursor rows = new MatrixCursor(projection == null ? COLUMNS : projection);
        if (g.id.equals(id)) {
            rows.newRow().add(Document.COLUMN_DOCUMENT_ID, id).add(Document.COLUMN_DISPLAY_NAME, "Fedora")
                    .add(Document.COLUMN_MIME_TYPE, Document.MIME_TYPE_DIR).add(Document.COLUMN_FLAGS, 0);
        } else add(rows, g, g.find(id));
        return rows;
    }

    @Override public Cursor queryChildDocuments(String id, String[] projection, String sort)
            throws FileNotFoundException {
        Grant g = requireGrant();
        if (!g.id.equals(id)) throw new FileNotFoundException();
        MatrixCursor rows = new MatrixCursor(projection == null ? COLUMNS : projection);
        for (int i = 0; i < g.link.items.size(); ++i) add(rows, g, i);
        return rows;
    }

    @Override public ParcelFileDescriptor openDocument(String id, String mode, CancellationSignal signal)
            throws FileNotFoundException {
        if (!"r".equals(mode)) throw new FileNotFoundException();
        if (signal != null) signal.throwIfCanceled();
        Grant g = requireGrant();
        int index = g.find(id);
        ProxyFileDescriptorCallback callback = new ProxyFileDescriptorCallback() {
            private void check() throws ErrnoException {
                if (!valid(g)) throw new ErrnoException("revoked", OsConstants.EACCES);
            }
            @Override public long onGetSize() throws ErrnoException {
                check();
                return g.link.items.get(index).size;
            }
            @Override public int onRead(long offset, int size, byte[] data) throws ErrnoException {
                check();
                try {
                    int n = g.link.read(index, offset, data, size);
                    check();
                    return n;
                } catch (IOException e) {
                    throw new ErrnoException("read", OsConstants.EIO, e);
                }
            }
            @Override public void onRelease() { }
        };
        try {
            return getContext().getSystemService(StorageManager.class).openProxyFileDescriptor(
                    ParcelFileDescriptor.MODE_READ_ONLY, callback, handler);
        } catch (IOException e) {
            throw new FileNotFoundException();
        }
    }
}
