import android.media.AudioAttributes;
import android.media.AudioFormat;
import android.media.AudioTrack;

/** For tools/qemu_sound_test.py, run with app_process: Tones MILLIVOLUME SECONDS HZ... plays these tones together, as music. */
public class Tones {
    public static void main(String[] args) throws Exception {
        final int rate = 48000;
        double level = Integer.parseInt(args[0]) / 1000.0;
        short[] pcm = new short[2 * rate * Integer.parseInt(args[1])];
        for (int i = 0; i < pcm.length; i++) {
            double v = 0;
            for (int k = 2; k < args.length; k++) v += Math.sin(2 * Math.PI * Integer.parseInt(args[k]) * (i / 2) / rate);
            pcm[i] = (short) (32767 * level * v);
        }
        AudioTrack track = new AudioTrack.Builder()
                .setAudioAttributes(new AudioAttributes.Builder().setUsage(AudioAttributes.USAGE_MEDIA).build())
                .setAudioFormat(new AudioFormat.Builder().setEncoding(AudioFormat.ENCODING_PCM_16BIT).setSampleRate(rate)
                        .setChannelMask(AudioFormat.CHANNEL_OUT_STEREO).build())
                .build();
        track.play();
        System.out.println("wrote " + track.write(pcm, 0, pcm.length));
        Thread.sleep(1000);
        track.release();
        System.exit(0);
    }
}
