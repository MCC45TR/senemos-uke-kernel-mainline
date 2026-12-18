// SPDX-License-Identifier: MIT
package com.android.server.uke;

import android.net.Credentials;
import android.net.LocalSocket;
import android.net.LocalSocketAddress;
import android.os.ParcelFileDescriptor;
import android.system.ErrnoException;
import android.system.Os;
import android.system.OsConstants;

import java.io.FileDescriptor;
import java.io.IOException;
import java.util.Arrays;

// One bind mount from the trusted supervisor, scoped to this hosted ROM.
// No property, client-selected path, public Binder method or TCP fallback.
final class HostedWindowSocket {
    private HostedWindowSocket() { }

    static ParcelFileDescriptor receive(byte[] request, HostedWindowDecisions decisions) throws IOException {
        FileDescriptor[] rights = null;
        try {
            try (LocalSocket channel = new LocalSocket(LocalSocket.SOCKET_SEQPACKET)) {
                channel.connect(new LocalSocketAddress("/dev/uke-host/windows",
                        LocalSocketAddress.Namespace.FILESYSTEM));
                // The launcher is outside the guest PID namespace and is
                // mapped to root in the guest's private user namespace.
                Credentials peer = channel.getPeerCredentials();
                if (peer == null || peer.getPid() != 0 || peer.getUid() != 0 || peer.getGid() != 0)
                    throw new IOException("Unexpected window host");
                channel.setSoTimeout(5000);
                // The listener survives individual sessions. Identify this
                // request before Fedora releases any presentation endpoint.
                channel.getOutputStream().write(request);
                byte[] packet = new byte[17]; // leave room to detect oversized tickets
                int length = channel.getInputStream().read(packet);
                rights = channel.getAncillaryFileDescriptors();
                if (length != 16 || !Arrays.equals(request, Arrays.copyOf(packet, 16)) || rights == null ||
                        rights.length != 1 || !rights[0].valid())
                    throw new IOException("Invalid window handoff");
                if (!OsConstants.S_ISSOCK(Os.fstat(rights[0]).st_mode))
                    throw new IOException("Expected a window socket");
                Os.getpeername(rights[0]);
                decisions.attach(channel.getFileDescriptor());
            }
            return ParcelFileDescriptor.dup(rights[0]);
        } catch (ErrnoException e) {
            throw new IOException("Disconnected window endpoint", e);
        } finally {
            if (rights != null) {
                for (FileDescriptor fd : rights) {
                    try { Os.close(fd); } catch (ErrnoException ignored) { }
                }
            }
        }
    }
}
