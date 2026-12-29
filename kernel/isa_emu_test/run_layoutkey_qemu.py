#!/usr/bin/env python3
"""run_layoutkey_qemu.py KERNEL [MODULE]: starts KERNEL in QEMU with usb/kmod/dessert-layoutkey.ko, presses keys on the emulated keyboard (QMP) and
looks at what the module's own input device sends: KEY_LANGUAGE once for each clean Alt+Shift (then Ctrl+Shift), nothing for any other combination,
and the keyboard itself still sends every key. Needs qemu-system-x86_64. Prints LAYOUTKEY_TEST_PASS."""
import json, os, pathlib, socket, subprocess, sys, tempfile, time
repo = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(repo / 'lapis/qemu'))
from cpio_tree import pack

kernel = pathlib.Path(sys.argv[1]).resolve()
module = pathlib.Path(sys.argv[2] if len(sys.argv) > 2 else repo / 'usb/kmod/dessert-layoutkey.ko').resolve()
LANGUAGE = 368

# (what, keys: +down -up *repeat, layout switches with chord=alt, with chord=ctrl)
CASES = [
    ('Alt then Shift', '+alt +shift -shift -alt', 1, 0),
    ('Shift then Alt, the other order up', '+shift +alt -shift -alt', 1, 0),
    ('Alt and the right Shift', '+alt +shift_r -alt -shift_r', 1, 0),
    ('held long enough to repeat', '+alt +shift *shift *shift *shift -alt -shift', 1, 0),
    ('Shift twice while Alt is held', '+alt +shift -shift +shift -shift -alt', 1, 0),
    ('Alt+Shift+Tab', '+alt +shift +tab -tab -shift -alt', 0, 0),
    ('a letter before the second key', '+alt +a -a +shift -shift -alt', 0, 0),
    ('Alt alone', '+alt -alt', 0, 0),
    ('Alt, then Shift after it', '+alt -alt +shift -shift', 0, 0),
    ('AltGr+Shift', '+alt_r +shift -shift -alt_r', 0, 0),
    ('Ctrl then Shift', '+ctrl +shift -shift -ctrl', 0, 1),
    ('the right Ctrl and Shift', '+ctrl_r +shift_r -ctrl_r -shift_r', 0, 1),
    ('Ctrl+Shift+T', '+ctrl +shift +t -t -shift -ctrl', 0, 0),
    ('Ctrl+Alt+Shift', '+ctrl +alt +shift -shift -alt -ctrl', 0, 0),
    ('Alt+Ctrl+Shift', '+alt +ctrl +shift -shift -ctrl -alt', 0, 0),
    ('the Windows key, then Alt+Shift', '+meta_l +alt +shift -shift -alt -meta_l', 0, 0),
    ('the Windows key, then Ctrl+Shift', '+meta_l +ctrl +shift -shift -ctrl -meta_l', 0, 0),
    ('and a clean one after all that', '+alt +shift -shift -alt', 1, 0),
    ('and one with Ctrl', '+ctrl +shift -shift -ctrl', 0, 1),
]

INIT = r"""#!/bin/busybox sh
/bin/busybox --install -s /bin
mount -t proc proc /proc; mount -t sysfs sysfs /sys; mount -t tmpfs dev /dev; mdev -s
node() { for e in /sys/class/input/event*; do [ "$(cat $e/device/name)" = "$1" ] && echo /dev/input/${e##*/}; done; }
dump() { od -A n -t u2 -w24 -v "$1" | awk '$9 == 1 { printf " %d:%d", $10, $11 }'; echo; }
sleep 1
insmod /m.ko chord=nonsense 2>/dev/null && echo NONSENSE_TAKEN
for c in alt ctrl; do
  insmod /m.ko chord=$c && echo INSMOD_OK; mdev -s
  L=$(node "Project Dessert x86 layout switch"); K=$(node "AT Translated Set 2 keyboard")
  i=0
  while [ $i -lt CASES ]; do
    cat $L > /tmp/l & a=$!; cat $K > /tmp/k & b=$!; sleep 0.2
    echo "READY $c $i"; read x < /dev/ttyS1; sleep 0.2
    kill $a $b; echo "GOT $c $i L$(dump /tmp/l) K$(dump /tmp/k)"; i=$((i + 1))
  done
  rmmod dessert_layoutkey && [ -z "$(node 'Project Dessert x86 layout switch')" ] && echo RMMOD_OK
done
dmesg | grep -E 'BUG:|Oops|WARNING:|lockdep|Call Trace' && echo KERNEL_WARN || echo KERNEL_CLEAN
echo GUEST_DONE
poweroff -f
""".replace('CASES', str(len(CASES)))

fails = []
def check(good, what):
    print(('ok   ' if good else 'FAIL ') + what)
    if not good:
        fails.append(what)

with tempfile.TemporaryDirectory() as tmp:
    t = pathlib.Path(tmp)
    (t / 'root/bin').mkdir(parents=True)
    (t / 'root/bin/busybox').write_bytes((repo / 'kernel/out/busybox').read_bytes()); os.chmod(t / 'root/bin/busybox', 0o755)
    (t / 'root/m.ko').write_bytes(module.read_bytes())
    extra = [('init', 0o100755, INIT.encode(), 0, 0)] + [(d, 0o40755, b'', 0, 0) for d in ('dev', 'proc', 'sys', 'tmp')]
    (t / 'rd.cpio').write_bytes(pack(str(t / 'root'), extra=extra))
    log, qmp, go = t / 'serial', t / 'qmp', t / 'go'
    q = subprocess.Popen(['qemu-system-x86_64', '-machine', 'pc'] + (['-enable-kvm', '-cpu', 'host'] if os.access('/dev/kvm', os.W_OK) else []) + [
        '-m', '1024', '-smp', '2', '-display', 'none', '-no-reboot', '-serial', f'file:{log}', '-serial', f'unix:{go},server,nowait',
        '-qmp', f'unix:{qmp},server,nowait', '-kernel', str(kernel), '-initrd', str(t / 'rd.cpio'),
        '-append', 'console=ttyS0 8250.nr_uarts=2 panic=-1 loglevel=4 rdinit=/init'])
    try:
        deadline, control, line, out, done = time.time() + 240, None, None, '', set()
        while q.poll() is None and time.time() < deadline and 'GUEST_DONE' not in out:
            out = log.read_text(errors='replace') if log.exists() else ''
            for chord in ('alt', 'ctrl'):
                for i, (_, keys, *_) in enumerate(CASES):
                    if (chord, i) in done or f'READY {chord} {i}\n' not in out.replace('\r', ''):
                        continue
                    if not control:
                        s = socket.socket(socket.AF_UNIX); s.connect(str(qmp)); control = s.makefile('rw'); control.readline()
                        control.write('{"execute": "qmp_capabilities"}\n'); control.flush(); control.readline()
                        line = socket.socket(socket.AF_UNIX); line.connect(str(go))
                    for k in keys.split():
                        control.write(json.dumps({'execute': 'input-send-event', 'arguments': {'events': [
                            {'type': 'key', 'data': {'down': k[0] != '-', 'key': {'type': 'qcode', 'data': k[1:]}}}]}}) + '\n')
                        control.flush(); control.readline(); time.sleep(0.03)
                    time.sleep(0.2); line.sendall(b'\n'); done.add((chord, i))
            time.sleep(0.05)
        q.wait(timeout=20)
    except (subprocess.TimeoutExpired, OSError) as error:
        fails.append(str(error)); q.kill()
    finally:
        if q.poll() is None:
            q.kill()
    out = (log.read_text(errors='replace') if log.exists() else '').replace('\r', '')

got = {}
for l in out.splitlines():
    if l.startswith('GOT '):
        _, chord, i, rest = l.split(' ', 3)
        a, _, b = rest.partition(' K')
        got[chord, int(i)] = [[tuple(map(int, e.split(':'))) for e in part.split() if ':' in e] for part in (a, b)]
for n, chord in enumerate(('alt', 'ctrl')):
    for i, (what, keys, *want) in enumerate(CASES):
        sent, keyboard = got.get((chord, i), (None, []))
        check(sent == [(LANGUAGE, 1), (LANGUAGE, 0)] * want[n], f'{chord}: {what}: {want[n]} switch' + ('' if sent is not None else ' (no answer)'))
        presses = sum(k[0] == '+' for k in keys.split())
        if sum(v == 1 for _, v in keyboard) != presses:
            check(False, f'{chord}: {what}: the keyboard sent {keyboard}')
check(out.count('INSMOD_OK') == 2 and out.count('RMMOD_OK') == 2, 'loads and unloads, its device goes away')
check('NONSENSE_TAKEN' not in out, 'an unknown chord is refused')
check('KERNEL_CLEAN' in out, 'no kernel warning')
if fails:
    print('\n'.join(out.splitlines()[-30:])); raise SystemExit(f'{len(fails)} failed')
print('LAYOUTKEY_TEST_PASS')
