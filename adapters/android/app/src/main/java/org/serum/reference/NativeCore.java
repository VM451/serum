package org.serum.reference;

import java.nio.charset.StandardCharsets;

final class NativeCore {
    static final int EVENT_PRESS = 1;
    static final int EVENT_CHANGE = 2;
    static final int EVENT_SUBMIT = 3;
    static final int EVENT_FOCUS = 4;
    static final int EVENT_SELECT = 5;
    static final int EVENT_RANGE = 6;
    static final int EVENT_DISMISS = 7;
    static final int EVENT_ACTION = 8;
    static final int EVENT_BACK = 9;
    static final int EVENT_DEBUG_TRAP = 12;

    static final class CoreTrapException extends IllegalStateException {
        final int trapCode;

        CoreTrapException(String message, int trapCode) {
            super(message);
            this.trapCode = trapCode;
        }
    }

    static {
        System.loadLibrary("serum_android");
    }

    static byte[] utf8(String value) {
        return value == null ? null : value.getBytes(StandardCharsets.UTF_8);
    }

    static native long create(byte[] snapshot, byte[] locale, boolean dark,
                              long textScale, boolean reduceMotion, boolean highContrast);

    static native byte[] dispatch(long session, int kind, byte[] node, byte[] text,
                                  long num1, long num2);

    static native byte[] dispatchToggle(long session, byte[] node, boolean checked);

    static native byte[] dispatchLifecycle(long session, byte[] name,
                                           byte[] extraKey, byte[] extraValue);

    static native byte[] dispatchEffectResult(long session, long requestId, byte[] status,
                                              byte[] value, byte[] message);

    static native byte[] dispatchHttpResult(long session, long requestId, byte[] status,
                                            long httpStatus, long byteCount);

    static native byte[] snapshot(long session);

    static native void destroy(long session);

    private NativeCore() {}
}
