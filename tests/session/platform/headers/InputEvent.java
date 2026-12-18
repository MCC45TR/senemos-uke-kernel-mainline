// SPDX-License-Identifier: MIT
// Compile-only Android 17 declarations. Never package.
package android.view;

public abstract class InputEvent {
    public abstract int getDisplayId();
    public abstract void setDisplayId(int display);
    public native boolean isFromSource(int source);
}
