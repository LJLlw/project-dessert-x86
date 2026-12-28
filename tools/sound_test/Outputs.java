import android.content.Context;
import android.media.AudioAttributes;
import android.media.AudioManager;
import android.os.Looper;

import java.util.List;

/** For tools/qemu_monitor_sound_test.py, run with app_process: Outputs {+TYPE|-TYPE|?}... connects or disconnects a pretend output (the
 *  numbers of AudioSystem.DEVICE_OUT_*, in hex: 400 = HDMI, 8 = headphones) as AudioService does for a real one, and prints where music goes. */
public class Outputs {
    public static void main(String[] args) throws Exception {
        android.system.Os.setgid(1000); android.system.Os.setuid(1000);    // as the system: the alarm service refuses root ("does not belong to the calling uid 0")
        Looper.prepareMainLooper();
        Object thread = Class.forName("android.app.ActivityThread").getMethod("systemMain").invoke(null);
        Context context = (Context) thread.getClass().getMethod("getSystemContext").invoke(thread);
        AudioManager audio = context.getSystemService(AudioManager.class);
        Class<?> device = Class.forName("android.media.AudioDeviceAttributes");
        AudioAttributes media = new AudioAttributes.Builder().setUsage(AudioAttributes.USAGE_MEDIA).build();
        long start = System.currentTimeMillis();
        for (String arg : args) {
            if (arg.charAt(0) != '?') {
                Object d = device.getConstructor(int.class, String.class).newInstance(Integer.parseInt(arg.substring(1), 16), "");
                // what WiredAccessoryManager calls; setTestDeviceConnectionState only notes the device and does not tell the sound system
                AudioManager.class.getMethod("setWiredDeviceConnectionState", device, int.class).invoke(audio, d, arg.charAt(0) == '+' ? 1 : 0);
                Thread.sleep(3000);
            }
            // with the monitor disabled for media, Android can name no output for a moment: ask again for up to 10 s and say so
            StringBuilder types = new StringBuilder();
            int empty = 0;
            for (; ; empty++) {
                for (Object d : (List<?>) AudioManager.class.getMethod("getDevicesForAttributes", AudioAttributes.class).invoke(audio, media))
                    types.append(' ').append(Integer.toHexString((Integer) device.getMethod("getInternalType").invoke(d)));
                if (types.length() > 0 || empty == 10) break;
                Thread.sleep(1000);
            }
            if (empty > 0) System.out.println("no output named for " + empty + " s");
            System.out.println((System.currentTimeMillis() - start) / 1000 + " s, after " + arg + " music goes to" + types);
        }
        System.exit(0);
    }
}
