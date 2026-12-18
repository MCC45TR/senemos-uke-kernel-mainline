// SPDX-License-Identifier: MIT
// Compile-only declaration. ART provides the platform class.
package android.system;

public final class UnixSocketAddress extends java.net.SocketAddress {
    private static final long serialVersionUID = 1L;
    private UnixSocketAddress() {}
    public static native UnixSocketAddress createFileSystem(String path);
}
