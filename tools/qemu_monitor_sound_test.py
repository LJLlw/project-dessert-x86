#!/usr/bin/env python3
"""qemu_monitor_sound_test.py: MONITOR_SOUND in the whole system in QEMU: where music goes when a (pretend) monitor and headphones come and go.

    tools/qemu_monitor_sound_test.py --usb TREE

One start with MONITOR_SOUND=0 (Google's way: the monitor is left alone) and one with 1 (the monitor takes over, headphones go before it, and the
speakers come back). QEMU's sound card has no monitor output, so the settings of Google's sound service get one (HDMI1, on the card's only
device) and Android's own services start again. The monitor is then connected with AudioManager.setWiredDeviceConnectionState: the plug itself, and
whether a real monitor makes a sound, are not tested. Prints QEMU_MONITOR_SOUND_TEST_PASS. Needs what qemu_encryption_test.py needs."""
import argparse, os, pathlib, re, shutil, subprocess, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import qemu_boot_test as q, qemu_encryption_test as t, qemu_selinux_test as s
SPEAKER, HEADPHONES, MONITOR = '2', '8', '400'
STEPS = '?', '+' + MONITOR, '+' + HEADPHONES, '-' + HEADPHONES, '-' + MONITOR
WANTED = {0: (SPEAKER, SPEAKER, HEADPHONES, SPEAKER, SPEAKER), 1: (SPEAKER, MONITOR, HEADPHONES, MONITOR, SPEAKER)}

CONFIG = '/vendor/etc/audio/dessert-gen/audio_config.xml'
HDMI = '<HDMI1><PlaybackPCM>hw:Intel,0</PlaybackPCM><JackDev>Power Button</JackDev><PlaybackChannels>2</PlaybackChannels></HDMI1>'


def add_monitor_output(g):
    """Puts HDMI1 into the running system's sound settings and starts the sound services and Android's framework again."""
    print(g.sh("cp %s /data/local/tmp/a.xml; sed -i 's#</HiFi>#%s</HiFi>#' /data/local/tmp/a.xml; chmod 644 /data/local/tmp/a.xml; chcon $(stat -c %%C %s) /data/local/tmp/a.xml; "
               "mount --bind /data/local/tmp/a.xml %s; grep -c HDMI1 %s; stat -c %%C %s" % (CONFIG, HDMI, CONFIG, CONFIG, CONFIG, CONFIG)), flush=True)
    g.sh('P=$(pidof system_server); D=$(logcat -d -s dras | tail -n 1 | while read a b c d; do echo $c; done); logcat -c; stop; kill $D $(pidof audioserver); sleep 3; start; for i in $(seq 60); do sleep 2; N=$(pidof system_server); '
         '[ -n "$N" ] && [ "$N" != "$P" ] && logcat -d -s DesktopAudioVolumeService | grep -q "Added: name" && break; done', 150)
    q.check('the sound service has a monitor output', 'AUDIO_DEVICE_OUT_HDMI' in g.sh('dumpsys media.audio_policy | grep -m 3 OUT_HDMI'))


def program(name):
    """tools/sound_test/NAME.java for app_process."""
    sdk = pathlib.Path(os.environ.get('ANDROID_HOME', os.path.expanduser('~/Android/Sdk')))
    out = pathlib.Path(q.W, name); shutil.rmtree(out, ignore_errors=True); out.mkdir()
    lib = sdk / 'platforms/android-35/android.jar'
    d8 = max((sdk / 'build-tools').glob('*/d8'), key=lambda p: [int(n) for n in re.findall(r'\d+', p.parent.name)])
    subprocess.run(['javac', '--release', '17', '-nowarn', '-cp', lib, '-d', out, os.path.join(q.HERE, 'sound_test', name + '.java')], check=True)
    subprocess.run([d8, '--min-api', '30', '--lib', lib, '--output', out, *out.glob('*.class')], check=True)
    return (out / 'classes.dex').read_bytes()


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    ap.add_argument('--usb', required=True); ap.add_argument('--only', type=int, help='one of the two starts, while working on this'); ap.add_argument('--timeout', type=int, default=600)
    a = ap.parse_args()
    q.W = os.path.join(q.ROOT, 'build', 'qemu-monitor-sound'); q.NAME = 'dessert-qemu-monitor-sound'; os.makedirs(q.W, exist_ok=True)
    dex, done = program('Outputs'), 0
    starts = (0, 1) if a.only is None else (a.only,)
    for on in starts:
        os.environ['DESSERT_TEST_CFG'] = 'LEGACY_BOOT_SCREEN=0 MONITOR_SOUND=%d' % on
        disk = os.path.join(q.W, 'run.img')
        subprocess.run(['docker', 'rm', '-f', q.NAME], capture_output=True)
        q.run(['cp', '--sparse=always', t.build(a.usb, False), disk]); shutil.copy(os.path.join(a.usb, 'out', 'BOOTX64.EFI'), os.path.join(q.W, 'BOOTX64.EFI'))
        g = t.Guest(disk, 1, a.timeout, extra=['-audiodev', 'none,id=snd', '-device', 'ich9-intel-hda', '-device', 'hda-duplex,audiodev=snd'])
        q.check('MONITOR_SOUND=%d: Android starts' % on, g.up)
        if not g.up: break
        print(g.sh('dmesg | grep -aE "hook: (monitor sound|audio)"; cmd overlay list android | grep -i monitor'), flush=True)
        add_monitor_output(g)
        s.push(g, dex, '/data/local/tmp/outputs.dex')
        said = g.sh("CLASSPATH=/data/local/tmp/outputs.dex timeout 170 app_process / Outputs '%s' 2>&1 | tail -20" % "' '".join(STEPS), 190)
        print(said, g.sh('dumpsys media.audio_policy | grep "Device Role"'), flush=True)
        open(os.path.join(q.W, 'on%d.log' % on), 'w').write(g.sh('logcat -d -s dras APM_AudioPolicyManager AudioFlinger AudioSvc.DevInventory AudioSvc.DevBroker DesktopAudioVolumeService tinyalsa AndroidRuntime', 90))
        g.off(); subprocess.run(['docker', 'rm', '-f', q.NAME], capture_output=True)
        went = tuple(re.findall(r'music goes to ?(.*?)\s*$', said, re.M))
        q.check('MONITOR_SOUND=%d: music goes where it should' % on, went == WANTED[on], 'got %s, wanted %s' % (went, WANTED[on])); done += 1
    print('QEMU_MONITOR_SOUND_TEST_' + ('FAIL' if q.FAIL or done < len(starts) else 'PASS')); q.tidy(not q.FAIL and done == len(starts)); sys.exit(bool(q.FAIL or done < len(starts)))


if __name__ == '__main__':
    main()
