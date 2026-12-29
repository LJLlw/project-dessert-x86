package de.robv.android.xposed;
import java.lang.reflect.Member;
public final class XposedBridge {
    private XposedBridge() {}
    /* the return types count: they are part of the name the phone looks for */
    public static void log(String text) {}
    public static void log(Throwable t) {}
    public static XC_MethodHook.Unhook hookMethod(Member method, XC_MethodHook callback) { return null; }
}
