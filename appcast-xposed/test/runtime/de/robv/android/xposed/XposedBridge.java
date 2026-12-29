package de.robv.android.xposed;
import java.lang.reflect.*;
import java.util.*;
/** Stands in for the library on the phone, with the declarations of the real one. The placeholders in xposed-api are what is tested against it. */
public final class XposedBridge {
    public static final List<String> logged = new ArrayList<>();
    public static final Map<Member, XC_MethodHook> hooks = new LinkedHashMap<>();
    public synchronized static void log(String text) { logged.add(text); }
    public synchronized static void log(Throwable t) { logged.add(t.toString()); }
    public static XC_MethodHook.Unhook hookMethod(Member method, XC_MethodHook callback) { hooks.put(method, callback); return null; }
    /** Call a method the way the library does when it is hooked. */
    public static Object call(Object target, String name) throws Throwable {
        for (Method m : target.getClass().getDeclaredMethods()) {
            if (!m.getName().equals(name)) continue;
            m.setAccessible(true);
            XC_MethodHook.MethodHookParam p = new XC_MethodHook.MethodHookParam();
            p.method = m;
            try { p.setResult(m.invoke(target)); } catch (InvocationTargetException e) { p.setThrowable(e.getCause()); }
            if (hooks.containsKey(m)) hooks.get(m).afterHookedMethod(p);
            if (p.getThrowable() != null) throw p.getThrowable();
            return p.getResult();
        }
        throw new NoSuchMethodException(name);
    }
}
