// SPDX-License-Identifier: MIT
package com.android.server.uke;

import android.content.ContentProviderClient;
import android.content.Context;
import android.content.pm.ApplicationInfo;
import android.content.pm.PackageManager;
import android.content.pm.ProviderInfo;
import android.os.Binder;
import android.os.Bundle;
import android.os.IBinder;
import android.os.Looper;
import android.os.ParcelFileDescriptor;
import android.os.Process;
import android.os.RemoteException;
import android.os.UserHandle;
import android.os.UserManager;
import android.system.ErrnoException;
import android.system.Os;
import android.system.OsConstants;

import java.io.Closeable;
import java.io.IOException;
import java.util.concurrent.atomic.AtomicBoolean;

// Local system-server API. No published Binder service or incoming intent.
// A trusted owner supplies a fresh lifetime Binder and the already granted
// host socket. Never accept these descriptors from an app launch request.
public final class HostedDocumentGrant implements Closeable {
    private static final String AUTHORITY = "org.senemos.storage.documents";
    private static final String PACKAGE = "com.android.externalstorage";
    private static final String PERMISSION = "android.permission.MANAGE_DOCUMENTS";
    private final Context profile;
    private final UserHandle user;
    private final IBinder lifetime;
    private final IBinder request = new Binder();
    private final AtomicBoolean closed = new AtomicBoolean();
    private final String grant;
    private final ParcelFileDescriptor cutoff;

    private static void worker() {
        if (Process.myUid() != Process.SYSTEM_UID || Binder.getCallingUid() != Process.SYSTEM_UID)
            throw new SecurityException("Local system owner required");
        if (Looper.myLooper() == Looper.getMainLooper())
            throw new IllegalStateException("Use a document worker");
    }

    private void checkRecipient() {
        PackageManager pm = profile.getPackageManager();
        ProviderInfo info = pm.resolveContentProvider(AUTHORITY,
                PackageManager.ComponentInfoFlags.of(PackageManager.MATCH_SYSTEM_ONLY));
        if (info == null || !PACKAGE.equals(info.packageName) ||
                !"org.senemos.storage.SharedDocuments".equals(info.name) ||
                !AUTHORITY.equals(info.authority) || !info.enabled || !info.exported ||
                !info.grantUriPermissions || info.directBootAware ||
                !PERMISSION.equals(info.readPermission) || !PERMISSION.equals(info.writePermission) ||
                (info.applicationInfo.flags & ApplicationInfo.FLAG_SYSTEM) == 0 ||
                !user.equals(UserHandle.getUserHandleForUid(info.applicationInfo.uid)) ||
                pm.checkSignatures("android", PACKAGE) != PackageManager.SIGNATURE_MATCH)
            throw new SecurityException("Unexpected document provider");
    }

    private Bundle call(String operation, String id, Bundle data) throws IOException {
        worker();
        checkRecipient();
        data.putParcelable("user", user);
        data.putBinder("lifetime", lifetime);
        data.putBinder("request", request);
        try (ContentProviderClient provider = profile.getContentResolver()
                .acquireUnstableContentProviderClient(AUTHORITY)) {
            if (provider == null) throw new IOException("Document provider unavailable");
            Bundle reply = provider.call("org.senemos.storage." + operation, id, data);
            if (reply == null || !reply.getBoolean("ok")) throw new IOException("Document request failed");
            return reply;
        } catch (RemoteException e) {
            throw new IOException("Document provider disconnected", e);
        }
    }

    private void available() throws IOException {
        UserManager manager = profile.getSystemService(UserManager.class);
        if (closed.get() || !lifetime.isBinderAlive() || !manager.isUserForeground() ||
                !manager.isUserUnlocked()) throw new IOException("Inactive document owner");
    }

    // Closing a duplicate alone leaves the provider's copy usable. Shut
    // down the shared endpoint even when the provider cannot answer Binder.
    private static void disconnect(ParcelFileDescriptor endpoint) throws IOException {
        try (ParcelFileDescriptor fd = endpoint) {
            try { Os.shutdown(fd.getFileDescriptor(), OsConstants.SHUT_RDWR); }
            catch (ErrnoException e) {
                if (e.errno != OsConstants.ENOTCONN) throw new IOException(e);
            }
        }
    }

    // Consumes socket on both success and failure. Use a profile-specific context.
    public HostedDocumentGrant(Context profile, UserHandle user, IBinder lifetime,
                               ParcelFileDescriptor socket) throws IOException {
        this.profile = profile;
        this.user = user;
        this.lifetime = lifetime;
        ParcelFileDescriptor guard = null;
        try (ParcelFileDescriptor input = socket) {
            worker();
            available();
            Bundle data = new Bundle();
            data.putParcelable("socket", input);
            guard = input.dup();
            grant = call("attach", null, data).getString("grant");
            if (grant == null || grant.isEmpty()) throw new IOException("Missing attachment");
            available();
        } catch (IOException | RuntimeException failure) {
            if (guard != null) {
                try { disconnect(guard); }
                catch (IOException cleanup) { failure.addSuppressed(cleanup); }
                // A lost reply can leave an attachment. Match this attempt only.
                try { call("revoke", null, new Bundle()); }
                catch (IOException | RuntimeException cleanup) { failure.addSuppressed(cleanup); }
            }
            throw failure;
        }
        cutoff = guard;
    }

    // The caller retains its source descriptor. The provider reads a duplicate
    // at the shared file offset. Do not retry an ambiguous publication.
    public void saveCopy(String leaf, ParcelFileDescriptor source, long bytes) throws IOException {
        worker();
        available();
        if (bytes < 0 || leaf == null || leaf.isEmpty()) throw new IllegalArgumentException();
        try (ParcelFileDescriptor copy = source.dup()) {
            Bundle data = new Bundle();
            data.putParcelable("source", copy);
            data.putString("name", leaf);
            data.putLong("length", bytes);
            call("save", grant, data);
        }
    }

    @Override public void close() throws IOException {
        worker();
        if (closed.compareAndSet(false, true)) {
            try { disconnect(cutoff); }
            finally { call("revoke", grant, new Bundle()); }
        }
    }
}
