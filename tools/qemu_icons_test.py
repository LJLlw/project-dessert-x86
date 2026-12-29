#!/usr/bin/env python3
"""Icon packs (usb/icons.sh) in the whole system in QEMU, with the small pack of tests/icon-pack.
  tools/qemu_icons_test.py DESSERT_TREE [IMAGE]    a dessert folder (hard links are fine: it is copied to a disk image); IMAGE: one this
                                              test made before (KEEP_DISK=1, or after a failure); then --second for the second start only
Needs what tools/qemu_encryption_test.py needs, and: sh tests/icon-pack/build.sh. Two starts. Prints ICONS_QEMU_TEST_PASS."""
import base64, os, shutil, subprocess, sys, time, zlib, struct
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import qemu_boot_test as q
import qemu_encryption_test as t

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
PACK = 'org.dessert86.testpack'
IC = '/postinstall/busybox sh /postinstall/dessert/icons.sh '
LAUNCHER = 'com.google.android.apps.nexuslauncher'
fails = []


def check(name, ok, detail=''):
    print('%s %s%s' % ('ok  ' if ok else 'FAIL', name, '' if ok else ': ' + str(detail)[-600:]), flush=True)
    if not ok:
        fails.append(name)
    return ok


def purple(g, name):
    """Pixels in the colour of the pack's disc (Chrome and the Toolbox have it) on the screen."""
    g.screen(name)
    d = open(os.path.join(q.W, name + '.png'), 'rb').read()
    p, z = 8, b''
    while p < len(d):
        n, k = struct.unpack('>I4s', d[p:p + 8])
        if k == b'IHDR':
            w, h, _, ct = struct.unpack('>IIBB', d[p + 8:p + 18])
        if k == b'IDAT':
            z += d[p + 8:p + 8 + n]
        p += 12 + n
    r, bpp = zlib.decompress(z), 3 if ct == 2 else 4
    n = 0
    for y in range(h * 9 // 10, h):                    # the taskbar
        row = r[y * (w * bpp + 1) + 1:(y + 1) * (w * bpp + 1)]
        for x in range(0, w * bpp, bpp):
            a, b, c = row[x:x + 3]
            n += b < 60 and abs(a - c) > 25 and max(a, c) > 130 and 80 < min(a, c) < 125
    return n


def value(out, key):
    for l in out.splitlines():
        if l.startswith(key + '='):
            return l[len(key) + 1:].strip()
    return None


def icons(g): return int(g.sh('cmd overlay list --user 10 | grep -c "x. .*dessert_icon_"') or 0)


def install(g, apk):
    b = base64.b64encode(apk).decode()
    g.sh('rm -f /data/local/tmp/t.b64')
    for i in range(0, len(b), 3000):
        g.sh('echo %s >> /data/local/tmp/t.b64' % b[i:i + 3000])
    return g.sh('base64 -d /data/local/tmp/t.b64 > /data/local/tmp/t.apk; pm install -r --user 10 /data/local/tmp/t.apk', 120)


def until(f, limit=60):
    end = time.time() + limit
    while time.time() < end:
        if f():
            return True
        time.sleep(2)
    return False


def main():
    q.W = os.path.join(ROOT, 'build', 'qemu-icons')
    q.NAME = 'dessert-qemu-icons'
    os.makedirs(q.W, exist_ok=True)
    os.environ.setdefault('DESSERT_TEST_CFG', '')
    tree = os.path.join(q.W, 'tree')
    shutil.rmtree(tree, ignore_errors=True)
    shutil.copytree(sys.argv[1], tree, copy_function=os.link, symlinks=True)
    packs = {}
    for v in (1, 2):
        subprocess.run(['sh', os.path.join(ROOT, 'tests/icon-pack/build.sh')], check=True, stdout=subprocess.DEVNULL, env=dict(os.environ, VERSION_CODE=str(v)))
        packs[v] = open(os.path.join(ROOT, 'build/testpack.apk'), 'rb').read()
    img, disk = sys.argv[2] if len(sys.argv) > 2 else t.build(tree, True), os.path.join(q.W, 'run.img')
    if '--second' not in sys.argv:
        q.run(['cp', '--sparse=always', img, disk])
    shutil.copy(os.path.join(tree, 'out', 'BOOTX64.EFI'), os.path.join(q.W, 'BOOTX64.EFI'))
    shutil.rmtree(tree)
    g = t.Guest(disk, 1, 480) if '--second' not in sys.argv else None
    if g and check('first start', g.up):
        g.wait('dumpsys window | grep mCurrentFocus', LAUNCHER, 90)
        check('nothing chosen: the watcher ended by itself', g.sh('getprop init.svc.dessert_icons') == 'stopped', g.sh('getprop init.svc.dessert_icons'))
        # the overlay list of the Toolbox's update service etc. settles in the first minute
        g.wait('pm path --user 10 org.dessert86.updater', 'package:', 120)
        before = purple(g, 'before')
        check('install the pack', 'Success' in install(g, packs[1]))
        pid = g.sh('pidof ' + LAUNCHER)
        out = g.sh(IC + 'set 10 ' + PACK + '; echo exit=$?', 120)
        n = int(value(out, 'icons') or 0)
        check('use it: icons for at least 14 apps', value(out, 'exit') == '0' and n >= 14, out + g.sh('cat /data/misc/dessert86/icons/last.10'))
        check('the watcher runs and is done with its first look', until(lambda: g.sh('getprop init.svc.dessert_icons; sleep 2; ls -d /data/misc/dessert86/icons/lock 2>/dev/null') == 'running'))
        check('its first look changed nothing', value(g.sh('cat /data/misc/dessert86/icons/last.10'), 'changed') == '0', g.sh('cat /data/misc/dessert86/icons/last.10'))
        check('one overlay for each, still', icons(g) == n, icons(g))
        g.sh('setprop ctl.stop dessert_icons; sleep 2; mkdir /data/misc/dessert86/icons/lock; echo old > /data/misc/dessert86/icons/lock/boot; echo 1 > /data/misc/dessert86/icons/lock/pid')
        out = g.sh(IC + 'set 10 ' + PACK, 60)
        check('a lock from before a restart does not stop it', value(out, 'icons') == str(n), out)
        check('one overlay for each', icons(g) == n, icons(g))
        time.sleep(6)
        after = purple(g, 'after')
        check('the taskbar shows the pack (%d -> %d pixels)' % (before, after), before < 200 and after > 500)
        check('the launcher was not restarted', pid and g.sh('pidof ' + LAUNCHER) == pid)
        check('no app was left with a changed part', not g.sh("dumpsys package com.google.android.gm com.android.chrome | grep -A2 enabledComponents | grep -i 'chrome.Main\\|TwaActivity'"))
        check('no pictures left behind', not g.sh('ls -d /data/local/tmp/dessert-icons /data/misc/dessert86/icons/lock 2>/dev/null'))
        check('the watcher runs', g.wait('getprop init.svc.dessert_icons', 'running', 20))
        g.sh('pm uninstall --user 10 org.dessert86.updater')
        check('an app that is removed: its overlay goes', until(lambda: icons(g) == n - 1), icons(g))
        g.sh('pm install-existing --user 10 org.dessert86.updater')
        check('an app that is installed: it gets its icon', until(lambda: icons(g) == n), icons(g))
        old = g.sh('cut -f 2 /data/misc/dessert86/icons/state.10 | sort -u | cut -d. -f 2 | sort -u')
        check('install its next version', 'Success' in install(g, packs[2]))
        check('the pack is updated: all icons again', until(lambda: g.sh('cut -f 2 /data/misc/dessert86/icons/state.10 | sort -u | cut -d. -f 2 | sort -u') not in ('', old) and icons(g) == n), icons(g))
        g.sh('sleep 6')
        crash = g.sh("logcat -d -b crash | grep -i 'FATAL\\|Process:' | tail -5")
        check('SELinux as asked for', g.sh('getenforce') == ('Enforcing' if 'SELINUX_ENFORCE=1' in os.environ['DESSERT_TEST_CFG'] else 'Permissive'), g.sh('getenforce'))
        check('no crash of the launcher or the system', LAUNCHER not in crash and 'system_server' not in crash, crash)
        g.off()
        g = t.Guest(disk, 2, 480)
    if not g:                                          # --second: only the second half, on the disk a failed run left
        g = t.Guest(disk, 2, 480)
        n = int(g.sh("awk -F'\\t' 'NF > 2' /data/misc/dessert86/icons/state.10 | wc -l") or 0)
        check('icons from the first half', n >= 14, n)
    if g.up and not fails:
        if LAUNCHER not in g.sh('dumpsys window | grep mCurrentFocus'):
            check('login page: the watcher waits', g.sh('getprop init.svc.dessert_icons') == 'running', g.sh('getprop init.svc.dessert_icons'))
            until(lambda: g.sh('input tap 640 365; sleep 6; dumpsys window | grep mCurrentFocus').count(LAUNCHER) > 0, 150)   # the only user, no PIN
        check('logged in', g.wait('dumpsys window | grep mCurrentFocus', LAUNCHER, 60))
        time.sleep(15)
        check('second start: every icon is still there', icons(g) == n, icons(g))
        check('and on the screen', purple(g, 'second') > 500)
        check('the watcher found nothing to do', until(lambda: value(g.sh('cat /data/misc/dessert86/icons/last.10'), 'changed') == '0', 90), g.sh('cat /data/misc/dessert86/icons/last.10'))
        left = int(g.sh('ls /data/resource-cache | grep -c "dessert_icon.*frro$"') or 0)
        check('no old pictures pile up (%d files, %d icons)' % (left, n), left == n)
        g.sh('pm uninstall --user 10 ' + PACK)
        check('pack removed: own icons again', until(lambda: icons(g) == 0 and not g.sh('ls /data/misc/dessert86/icons | grep choice'), 90), icons(g))
        time.sleep(6)
        check('and on the screen', purple(g, 'own') < 200)
    g.off()
    subprocess.run(['docker', 'rm', '-f', q.NAME], capture_output=True)
    print('ICONS_QEMU_TEST_PASS' if not fails else 'failed: ' + ', '.join(fails))
    q.tidy(not fails)
    sys.exit(bool(fails))


if __name__ == '__main__':
    main()
