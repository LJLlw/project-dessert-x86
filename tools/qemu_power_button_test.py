#!/usr/bin/env python3
"""qemu_power_button_test.py: the ACPI power button wakes Android's screen, with the whole system in QEMU.

    tools/qemu_power_button_test.py --usb TREE [--google] [--image IMG]

TREE is a complete dessert/ folder (as for qemu_encryption_test.py, which this uses). SELinux blocks (SELINUX_ENFORCE=1). Checks:
  - Android uses the input device "Power Button" (Google's list says to ignore it, hook.sh dessert_ignore_input_devices);
  - with the screen off and the PC awake, a press turns the screen on;
  - with the PC asleep (Android suspends it itself, s2idle), a press wakes it and turns the screen on: the kernel's KEY_WAKEUP reaches Android.
--google: IGNORE_INPUT_DEVICES="Power Button", Google's behaviour; then the screen must stay off (only with the PC awake; the test can tell the two apart).
Prints QEMU_POWER_BUTTON_TEST_PASS. Needs docker, /dev/kvm and about 6 GB of free memory.
"""
import argparse, os, shutil, subprocess, sys, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import qemu_boot_test as q, qemu_encryption_test as t


def press():
    subprocess.run(['docker', 'exec', q.NAME, 'perl', '-e',
                    'use IO::Socket::UNIX; my $s = IO::Socket::UNIX->new(Peer => "/q/mon.sock") or die; sleep 1; print $s "system_powerdown\\n"; sleep 1;'],
                   check=True, capture_output=True)


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    ap.add_argument('--usb', required=True); ap.add_argument('--google', action='store_true')
    ap.add_argument('--image'); ap.add_argument('--timeout', type=int, default=600)
    a = ap.parse_args()
    q.W = os.path.join(q.ROOT, 'build', 'qemu-power-button' + ('-google' if a.google else '')); q.NAME = 'dessert-qemu-power-button'
    os.makedirs(q.W, exist_ok=True)
    os.environ['DESSERT_TEST_CFG'] = 'SELINUX_ENFORCE=1'
    if a.google:      # the image builder takes no value with a space: the name goes into the tree's own dessert.cfg
        tree = os.path.join(q.W, 'tree')
        shutil.rmtree(tree, ignore_errors=True)
        q.run(['cp', '-a', a.usb, tree])
        with open(os.path.join(tree, 'dessert.cfg'), 'a') as f:
            f.write('\nIGNORE_INPUT_DEVICES="Power Button"\n')
        a.usb = tree
    img, disk = a.image or t.build(a.usb, True), os.path.join(q.W, 'run.img')
    subprocess.run(['docker', 'rm', '-f', q.NAME], capture_output=True)
    q.run(['cp', '--sparse=always', img, disk]); shutil.copy(os.path.join(a.usb, 'out', 'BOOTX64.EFI'), os.path.join(q.W, 'BOOTX64.EFI'))
    g = t.Guest(disk, 1, a.timeout)
    q.check('Android starts', g.up)
    if g.up:
        time.sleep(30)
        c = g.sh('/system/bin/getenforce'); q.check('SELinux is Enforcing', c == 'Enforcing', c)
        c = g.sh('dumpsys input | grep -c ": Power Button$"; dmesg | grep -a "hook: input device" | tail -1')
        q.check('Android %s the power button' % ('ignores' if a.google else 'uses'), (c[:1] == '0') == a.google, c)
        state = lambda: g.sh('dumpsys power | grep -m1 -o "mWakefulness=[A-Za-z]*"', 30)
        print('  before: %s' % state(), flush=True)
        want = 'stays off' if a.google else 'comes on'
        # light sleep only: QEMU's q35 loses its power button (its ACPI registers) in S3, with every kernel. The lock keeps the PC awake at first.
        g.sh('echo s2idle > /sys/power/mem_sleep; echo dessert-test > /sys/power/wake_lock; /system/bin/svc power stayon false; input keyevent KEYCODE_SLEEP')
        time.sleep(8)
        c = state(); q.check('the PC awake: the screen is off', c and 'Awake' not in c, c)
        press(); time.sleep(6)
        c = state(); q.check('the PC awake: after a press the screen %s' % want, c and ('Awake' in c) != a.google, c)
        if not a.google:       # with Google's list nothing here would wake the PC for good, so that it could answer
            # Android decides when the PC sleeps, and the first start's jobs (Play Store and others) can keep it awake for minutes: try again
            # until it slept. Only a press that ended a real sleep counts.
            for turn in range(1, 7):
                g.sh('echo dessert-test > /sys/power/wake_lock; input keyevent KEYCODE_SLEEP'); time.sleep(5)
                c = state(); off = c and 'Awake' not in c
                n = g.sh('cat /sys/power/suspend_stats/success')
                g.sh('{ (sleep 2; echo dessert-test > /sys/power/wake_unlock; sleep 25; dumpsys power | grep -a _WAKE_LOCK > /data/local/tmp/awake.txt) '
                     '> /dev/null 2>&1 & }')      # now Android puts the PC to sleep itself
                time.sleep(40)
                press(); time.sleep(6)
                c = state()
                m = g.sh('cat /sys/power/suspend_stats/success; dmesg | grep -a "PM: suspend \\|screen left off" | tail -4')
                print('  turn %d, sleeps: %s -> %s' % (turn, n, m), flush=True)
                slept = m.split()[:1] != [n] and m[:1].isdigit() and 'entry (s2idle)' in m
                if slept or not off or 'Awake' not in c:
                    break
                print('  kept awake by:\n' + '\n'.join(l[:140] for l in g.sh('cat /data/local/tmp/awake.txt').splitlines()[:6]), flush=True)
                time.sleep(30)
            q.check('the PC asleep: the screen is off', off, 'turn %d' % turn)
            q.check('the PC asleep: after a press the screen comes on', 'Awake' in c, c or 'no answer: the PC still sleeps')
            q.check('the PC really slept, in s2idle', slept, '%s -> %s' % (n, m))
    subprocess.run(['docker', 'rm', '-f', q.NAME], capture_output=True)
    q.run(['cp', '--sparse=always', img, disk]); shutil.copy(os.path.join(a.usb, 'out', 'BOOTX64.EFI'), os.path.join(q.W, 'BOOTX64.EFI'))
    g = t.Guest(disk, 1, a.timeout)
    q.check('Android starts', g.up)
    if g.up:
        time.sleep(30)
        c = g.sh('/system/bin/getenforce'); q.check('SELinux is Enforcing', c == 'Enforcing', c)
        c = g.sh('dumpsys input | grep -c ": Power Button$"; dmesg | grep -a "hook: input device" | tail -1')
        q.check('Android %s the power button' % ('ignores' if a.google else 'uses'), (c[:1] == '0') == a.google, c)
        state = lambda: g.sh('dumpsys power | grep -m1 -o "mWakefulness=[A-Za-z]*"', 30)
        print('  before: %s' % state(), flush=True)
        want = 'stays off' if a.google else 'comes on'
        # light sleep only: QEMU's q35 loses its power button (its ACPI registers) in S3, with every kernel. The lock keeps the PC awake at first.
        g.sh('echo s2idle > /sys/power/mem_sleep; echo dessert-test > /sys/power/wake_lock; /system/bin/svc power stayon false; input keyevent KEYCODE_SLEEP')
        time.sleep(8)
        c = state(); q.check('the PC awake: the screen is off', c and 'Awake' not in c, c)
        press(); time.sleep(6)
        c = state(); q.check('the PC awake: after a press the screen %s' % want, c and ('Awake' in c) != a.google, c)
        if not a.google:       # with Google's list nothing here would wake the PC for good, so that it could answer
            g.sh('input keyevent KEYCODE_SLEEP'); time.sleep(5)
            c = state(); q.check('the PC asleep: the screen is off', c and 'Awake' not in c, c)
            n = g.sh('cat /sys/power/suspend_stats/success')
            g.sh('{ (sleep 2; echo dessert-test > /sys/power/wake_unlock; sleep 14; (cat /sys/power/wake_lock; dumpsys power | grep -a "_WAKE_LOCK\\|mWakeLockSummary\\|mHoldingWakeLock"; '
                 'cd /sys/class/wakeup; for w in *; do [ "$(cat $w/active_time_ms)" = 0 ] || echo "active: $(cat $w/name)"; done) > /data/local/tmp/awake.txt) > /dev/null 2>&1 & }')      # now Android puts the PC to sleep itself
            time.sleep(25)
            press(); time.sleep(6)
            c = state(); q.check('the PC asleep: after a press the screen comes on', 'Awake' in c, c or 'no answer: the PC still sleeps')
            m = g.sh('cat /sys/power/suspend_stats/success; dmesg | grep -a "PM: suspend \\|screen left off" | tail -4')
            q.check('the PC really slept, in s2idle', m.split()[:1] != [n] and m[:1].isdigit() and 'entry (s2idle)' in m, '%s -> %s' % (n, m))
            print('  sleeps: %s -> %s' % (n, m), flush=True)
            if m.split()[:1] == [n]: print('  what kept it awake:\n' + g.sh('cat /data/local/tmp/awake.txt'), flush=True)
    subprocess.run(['docker', 'rm', '-f', q.NAME], capture_output=True)
    print('QEMU_POWER_BUTTON_TEST_%s' % ('FAIL' if q.FAIL else 'PASS'))
    q.tidy(not q.FAIL)
    return 1 if q.FAIL else 0


if __name__ == '__main__':
    sys.exit(main())
