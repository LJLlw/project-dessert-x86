#!/usr/bin/env python3
"""qemu_sound_test.py: the speaker tuning (SPEAKER_PROFILE, usb/audio/dsp) in the whole system in QEMU, with a sound card whose output is recorded.

    tools/qemu_sound_test.py --usb TREE [--profile balanced bass vocal movie music]

Android plays the same tones in one start each, with SPEAKER_PROFILE=flat and with each PROFILE; the recordings are compared. Quiet tones: 200, 1000 and
3000 Hz must change against each other the way the profile says. Loud ones, nearly full scale: they must stay clean (no overdriving). Prints QEMU_SOUND_TEST_PASS. Needs what qemu_encryption_test.py needs."""
import argparse, math, os, pathlib, re, shutil, struct, subprocess, sys, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import qemu_boot_test as q, qemu_encryption_test as t, qemu_selinux_test as s
SECONDS = 3
QUIET, LOUD = ((200, 1000, 3000), 20), ((210, 1100, 2900), 300)      # Hz, thousandths of full scale for each tone


def player():
    """tools/sound_test/Tones.java as a program for app_process."""
    sdk = pathlib.Path(os.environ.get('ANDROID_HOME', os.path.expanduser('~/Android/Sdk')))
    out = pathlib.Path(q.W, 'player'); shutil.rmtree(out, ignore_errors=True); out.mkdir()
    lib = sdk / 'platforms/android-35/android.jar'
    d8 = max((sdk / 'build-tools').glob('*/d8'), key=lambda p: [int(n) for n in re.findall(r'\d+', p.parent.name)])
    subprocess.run(['javac', '--release', '17', '-nowarn', '-cp', lib, '-d', out, os.path.join(q.HERE, 'sound_test/Tones.java')], check=True)
    subprocess.run([d8, '--min-api', '30', '--lib', lib, '--output', out, *out.glob('*.class')], check=True)
    return (out / 'classes.dex').read_bytes()


def tone(part, rate, f):
    """Amplitude of the tone of F Hz in one second of sound."""
    w = 2 * math.pi * f / rate
    return 2 * math.hypot(sum(v * math.cos(w * n) for n, v in enumerate(part)), sum(v * math.sin(w * n) for n, v in enumerate(part))) / len(part)


def recorded(path, tones):
    """The second in which TONES are the loudest: ({Hz: dB}, highest value, share of everything that is none of the tones), or None."""
    raw = open(path, 'rb').read()
    rate = struct.unpack('<I', raw[24:28])[0]
    left = [v for v, in struct.iter_unpack('<h2x', raw[44:44 + (len(raw) - 44) // 4 * 4])]
    seconds = [left[i:i + rate] for i in range(0, len(left) - rate + 1, rate // 4)]
    best = max(seconds, key=lambda p: tone(p, rate, tones[1]), default=[])
    if max(map(abs, best), default=0) < 20: return None
    size = {f: tone(best, rate, f) for f in tones}
    rest = max(0, sum(v * v for v in best) / len(best) - sum(a * a / 2 for a in size.values()))
    return {f: 20 * math.log10(a + 1e-9) for f, a in size.items()}, max(map(abs, best)), math.sqrt(rest / (sum(v * v for v in best) / len(best)))


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    ap.add_argument('--usb', required=True); ap.add_argument('--profile', nargs='+', default=['balanced', 'bass', 'vocal', 'movie', 'music']); ap.add_argument('--timeout', type=int, default=600)
    a = ap.parse_args()
    q.W = os.path.join(q.ROOT, 'build', 'qemu-sound'); q.NAME = 'dessert-qemu-sound'; os.makedirs(q.W, exist_ok=True)
    result = {}
    for profile in 'flat', *a.profile:
        os.environ['DESSERT_TEST_CFG'] = 'LEGACY_BOOT_SCREEN=0 SPEAKER_PROFILE=' + profile
        disk = os.path.join(q.W, 'run.img')
        subprocess.run(['docker', 'rm', '-f', q.NAME], capture_output=True)
        img = t.build(a.usb, False)
        q.run(['cp', '--sparse=always', img, disk]); shutil.copy(os.path.join(a.usb, 'out', 'BOOTX64.EFI'), os.path.join(q.W, 'BOOTX64.EFI'))
        g = t.Guest(disk, 1, a.timeout, extra=['-audiodev', 'wav,id=snd,path=/q/%s.wav' % profile, '-device', 'ich9-intel-hda', '-device', 'hda-duplex,audiodev=snd'])
        q.check(profile + ': Android starts', g.up)
        if not g.up: break
        print(g.sh('dmesg | grep -a "hook: audio"; cat /proc/asound/cards; ls /vendor/etc/audio/*/'), flush=True)
        s.push(g, player(), '/data/local/tmp/tones.dex')
        g.sh('logcat -c; cmd audio set-volume 3 25 2>&1; cmd media_session volume --stream 3 --set 25 2>&1')
        for hz, level in QUIET, LOUD:
            print(g.sh('CLASSPATH=/data/local/tmp/tones.dex timeout 40 app_process / Tones %d %d %s 2>&1 | tail -5' % (level, SECONDS, ' '.join(map(str, hz))), 60))
        print(g.sh('dumpsys audio 2>/dev/null | grep -iE -A12 "spatial" | head -60; dumpsys media.audio_policy 2>/dev/null | grep -i spatial | head; dumpsys media.audio_flinger | grep -i spatial | head; logcat -d | grep -iE "spatializ" | head -20'), flush=True)
        time.sleep(1); open(os.path.join(q.W, profile + '.log'), 'w').write(g.sh('logcat -d -s dras AudioFlinger'))
        g.off(); subprocess.run(['docker', 'rm', '-f', q.NAME], capture_output=True)
        wav = os.path.join(q.W, profile + '.wav')
        quiet, loud = recorded(wav, QUIET[0]), recorded(wav, LOUD[0])
        print('  ', profile, 'quiet', quiet, '\n  ', profile, 'loud', loud, flush=True)
        q.check(profile + ': the tones are heard', quiet and loud)
        if not (quiet and loud): continue
        result[profile] = quiet[0]
        q.check(profile + ': loud tones stay clean', loud[1] < 32700 and loud[2] < 0.05, str(loud))
    for profile in a.profile if len(result) == 1 + len(a.profile) else ():
        d = {f: (result[profile][f] - result[profile][1000]) - (result['flat'][f] - result['flat'][1000]) for f in QUIET[0]}
        print('  ', profile, 'against 1000 Hz:', {f: round(v, 1) for f, v in d.items()})
        if profile == 'movie':
            up = {f: round(result[profile][f] - result['flat'][f], 1) for f in QUIET[0]}
            q.check('movie: quiet tones are louder', min(up.values()) > 5, str(up)); continue
        if profile == 'music':
            q.check('music: 200 Hz is louder', d[200] > 4, str(d)); continue
        q.check(profile + (': 200 Hz is quieter (speech)' if profile == 'vocal' else ': 200 Hz is louder, 3000 Hz quieter'),
                d[200] < -1 if profile == 'vocal' else d[200] > 2 and d[3000] < -1, str(d))
    print('QEMU_SOUND_TEST_' + ('FAIL' if q.FAIL or len(result) < 1 + len(a.profile) else 'PASS')); q.tidy(not q.FAIL and len(result) >= 1 + len(a.profile)); sys.exit(bool(q.FAIL))


if __name__ == '__main__':
    main()
