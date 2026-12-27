#!/usr/bin/env python3
"""qemu_test.py [KERNEL] -- the GPS service (modem/) together with Google's own servicemanager and system files, in a virtual computer.

usb/hook.sh declares the service to Android as it does on a laptop. Then a test program asks it for a position, twice:
  pretended   fake_modemd.c takes the place of our modem program and sends recorded NMEA lines: the position has to arrive in Android
  real        dessert_modemd itself, on a computer without a modem: it says so and keeps running
Needs modem/build.sh, docker, and Google's images (tools/android_guest.py). Without them the test is skipped: exit code 77.
"""
import os
import pathlib
import re
import sys
import tempfile

HERE = pathlib.Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent / 'tools'))
import android_guest  # noqa: E402
import guest  # noqa: E402

PROGRAMS = [guest.ROOT / 'usb/modem/dessert_modemd', guest.ROOT / 'usb/modem/dessert_gnss',
            HERE / 'out/fake_modemd', HERE / 'out/gnss_test_client', HERE / 'out/gnss_test_props']

SCRIPT = r'''
report() { echo; echo "BEGIN $1"; cat $2; echo "END"; }       # from files: the kernel's messages would get in between
running() { kill -0 $1 2>/dev/null && echo yes || echo no; }

mkdir -p /dev/binderfs /dev/socket; mount -t binder binder $A/dev/binderfs || give_up "no binder"
for d in binder hwbinder vndbinder; do ln -s /dev/binderfs/$d /dev/$d; done

# the GPS part of hook.sh; /new is $A here
log() { echo "$*"; }
. /files/gps.sh
DESSERT_GPS_RC=yes
features=$A/system/etc/permissions/features.xml
{ grep location.gps $features; dessert_gps_mounts $A; echo "result $?"; grep location.gps $features; } > /declared
report declared /declared

# servicemanager wants Android's SELinux policy: it asks for every service whether it is allowed. Nothing is blocked here.
mount -t selinuxfs selinuxfs $A/sys/fs/selinux
policy=$A/vendor/etc/selinux/precompiled_sepolicy
dd if=$policy of=$A/sys/fs/selinux/load bs=$(stat -c %s $policy) count=1 2>/dev/null || give_up "the policy does not load"
android /mnt/gnss_test_props || give_up "no properties"
start /system/bin/servicemanager &
sleep 2; [ $(running $!) = yes ] || give_up "servicemanager ended"
start /mnt/dessert_gnss &
service=$!

# ask NAME SECONDS PROGRAM...: with PROGRAM as the owner of the modem
ask() {
  name=$1 GNSS_TEST_SECONDS=$2; shift 2; export GNSS_TEST_SECONDS
  rm -f /dev/socket/pc_modemd
  start "$@" > /modem 2>&1 &
  modem=$!; sleep 2
  android /mnt/gnss_test_client > /client 2>&1
  android /mnt/dessert_modemd --report > /found 2>&1      # asks the running one
  sleep 1; echo "running $(running $modem)" >> /modem
  kill $modem; wait $modem 2>/dev/null
  report $name-client /client; report $name-modem /modem
}
ask pretended 6 /mnt/fake_modemd /dev/socket/pc_modemd
ask real 3 /mnt/dessert_modemd
report found /found
echo "running $(running $service)" > /service; report service /service
'''

# what each part has to say, as regular expressions for a line
EXPECTED = {
    'declared': [('Google has it switched off', r' *<unavailable-feature name="android.hardware.location.gps" */>'),
                 ('hook.sh declares the service', 'result 0'),
                 ('hook.sh switches GPS on', r' *<feature name="android.hardware.location.gps" */>')],
    'pretended-client': [('servicemanager knows the service, version 6', 'VERSION 6'),
                         ('it describes itself', 'SYSINFO .*'),
                         ('it says that it begins', 'STATUS 1'),
                         ('the position: the opera house in Sydney, 25.4 m high', r'LOCATION -33\.85760\d 151\.21551\d alt 25\.4 .*'),
                         ('four satellites, one of them GPS number 5 and in use', r'SV 4 .*1/5/38.*\*.*'),
                         ('the lines as the modem sends them', r'NMEA \$GPRMC,123519.*'),
                         ('the client ends properly', 'TEST_DONE')],
    'pretended-modem': [('the modem was switched on', 'FAKE_MODEMD got GPS ON'), ('and off again', 'FAKE_MODEMD got GPS OFF')],
    'real-client': [('without a modem a client is not left hanging', 'TEST_DONE')],
    'real-modem': [('dessert_modemd keeps running without a modem', 'running yes')],
    'found': [('dessert_modemd --report says that there is none', '.*no WWAN modem found.*')],
    'service': [('the service survived all that', 'running yes')],
}


def main():
    kernel = pathlib.Path(sys.argv[1]).resolve() if len(sys.argv) > 1 else guest.KERNEL
    needed = [kernel, guest.BUSYBOX, *PROGRAMS, *(android_guest.PARTS / f'{name}_a.img' for name in android_guest.IMAGES)]
    missing = [str(path) for path in needed if not path.exists()]
    if missing:
        print('SKIPPED, missing:', ', '.join(missing))
        sys.exit(77)
    hook = (guest.ROOT / 'usb/hook.sh').read_text()
    files = {path.name: path.read_bytes() for path in PROGRAMS}
    files['gps.sh'] = re.search(r'^# --- gps service.*?^# --- end gps service ---$', hook, re.M | re.S)[0]
    with tempfile.TemporaryDirectory(prefix='gps-', dir=HERE / 'out') as work:
        text = android_guest.run(work, files, SCRIPT, kernel=kernel, kvm=os.path.exists('/dev/kvm'), memory=2048)
    (HERE / 'out/console.txt').write_text(text)

    check = guest.Checks()
    check('GUEST end' in text, 'the guest came to its end ' + ''.join(re.findall(r'^GUEST (?!end)(.*)', text, re.M)))
    parts = dict(re.findall(r'^BEGIN (\S+)\n(.*?)^END$', text, re.M | re.S))
    for part, lines in EXPECTED.items():
        for what, pattern in lines:
            check(re.search(f'^{pattern}$', parts.get(part, ''), re.M), f'{part}: {what}')
    if check.failed:
        print(text[-5000:])
    check.finish('GNSS_QEMU_TEST')


if __name__ == '__main__':
    main()
