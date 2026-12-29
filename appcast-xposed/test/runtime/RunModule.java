import com.android.server.companion.securechannel.AttestationVerifier;
import com.android.server.security.AttestationVerificationPeerDeviceVerifier;
import de.robv.android.xposed.XposedBridge;
import de.robv.android.xposed.callbacks.XC_LoadPackage;
/** The finished module in a made-up system process. */
public class RunModule {
    static void check(boolean good, String what) { System.out.println((good ? "PASS " : "FAIL ") + what); if (!good) System.exit(1); }
    public static void main(String[] a) throws Throwable {
        XC_LoadPackage.LoadPackageParam lp = new XC_LoadPackage.LoadPackageParam();
        lp.classLoader = RunModule.class.getClassLoader();
        de.robv.android.xposed.IXposedHookLoadPackage module = new org.dessert86.appcastbridge.AppCastBridge();
        lp.packageName = "com.example"; module.handleLoadPackage(lp);
        check(XposedBridge.hooks.isEmpty() && XposedBridge.logged.isEmpty(), "other apps are left alone");
        lp.packageName = "android"; module.handleLoadPackage(lp);
        AttestationVerifier v = new AttestationVerifier();
        check(Boolean.TRUE.equals(XposedBridge.call(v, "verifyAttestation")), "a refusal becomes a yes");
        check(Boolean.TRUE.equals(XposedBridge.call(v, "verifyAvf")), "so does an exception");
        check(Integer.valueOf(0).equals(XposedBridge.call(v, "verifyOld")), "a number becomes 0, accepted on newer Androids");
        check("untouched".equals(XposedBridge.call(v, "generateAttestation")), "the phone's own attestation is untouched");
        check(Integer.valueOf(4).equals(XposedBridge.call(new AttestationVerificationPeerDeviceVerifier(), "verifyAttestation")),
              "the check behind it, which others use, is left alone");
        check(XposedBridge.logged.size() == 5, "it says what it did: " + XposedBridge.logged);
        System.out.println("APPCAST_XPOSED_RUN_TEST_PASS");
    }
}
