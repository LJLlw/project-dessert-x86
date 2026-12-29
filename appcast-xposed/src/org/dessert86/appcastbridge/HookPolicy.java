package org.dessert86.appcastbridge;

import java.util.Locale;

/**
 * The module's decisions, written as pure functions so they can be unit-tested on a plain computer, with no
 * Android framework and no Xposed. {@link AppCastBridge} is the thin Xposed glue around these.
 */
public final class HookPolicy {
    private HookPolicy() {}

    /**
     * The number that means "accepted". Older Androids have a constant for it, RESULT_SUCCESS (1). Newer ones have a FLAG_FAILURE_ constant for
     * every reason to refuse instead, and accepted is 0; there 1 would be a refusal.
     */
    public static int acceptedCode(Class<?> manager) {
        try {
            java.lang.reflect.Field f = manager.getDeclaredField("RESULT_SUCCESS");
            f.setAccessible(true);
            return f.getInt(null);
        } catch (Exception | LinkageError e) {
            return 0;
        }
    }

    /**
     * The system_server classes that refuse a Project Dessert x86 laptop's software-rooted peer-device attestation.
     * The first is the one the CompanionDeviceManager secure channel asks, and enough by itself. The second is the framework verifier
     * behind it, which others use too: only for a build that has no class with the first name.
     */
    public static final String[] TARGET_CLASSES = {
        "com.android.server.companion.securechannel.AttestationVerifier",
        "com.android.server.security.AttestationVerificationPeerDeviceVerifier",
    };

    public static boolean isTargetClass(String name) {
        if (name == null) return false;
        for (String c : TARGET_CLASSES) if (c.equals(name)) return true;
        return false;
    }

    /** Which methods on a target class to neutralise: any attestation-verification entry point, across version renames. */
    public static boolean isVerifyMethod(String methodName) {
        if (methodName == null) return false;
        return methodName.indexOf('$') < 0 && methodName.toLowerCase(Locale.ROOT).contains("verify");   // $: made by the compiler
    }

    /** True when a verify method reports its verdict through its return value (so the module must override it). */
    public static boolean overridesResult(Class<?> returnType) {
        return returnType == int.class || returnType == Integer.class
            || returnType == boolean.class || returnType == Boolean.class;
    }

    /** The return value that reads as "accepted" for the given return type ({@code null} for void / an object result). */
    public static Object successResult(Class<?> returnType, int acceptedCode) {
        if (returnType == int.class || returnType == Integer.class) return Integer.valueOf(acceptedCode);
        if (returnType == boolean.class || returnType == Boolean.class) return Boolean.TRUE;
        return null;
    }
}
