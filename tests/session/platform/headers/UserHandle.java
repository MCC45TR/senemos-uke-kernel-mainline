// SPDX-License-Identifier: MIT
// Compile-only signature subset for the Android 17 PC fixture. Never package.
package android.os;

public final class UserHandle {
    public static native UserHandle of(int id);
    public static native UserHandle getUserHandleForUid(int uid);
}
