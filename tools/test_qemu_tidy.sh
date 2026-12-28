#!/bin/sh
# What the whole-system tests delete after a pass (tidy in tools/qemu_boot_test.py).
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd)
PYTHONDONTWRITEBYTECODE=1 python3 - "$ROOT" <<'P'
import os, sys, tempfile
root = sys.argv[1]; sys.path.insert(0, root + '/tools')
import qemu_boot_test as q

def run(passed, argv=(), keep=None, link=False):
    with tempfile.TemporaryDirectory() as top:
        q.W = os.path.join(top, 'w'); out = os.path.join(top, 'outside'); os.makedirs(q.W + '/usb'); os.makedirs(out); open(out + '/mine', 'w').close()
        if link: os.symlink(out, q.W + '/img')
        else: os.makedirs(q.W + '/img')
        for f in ('run.img', 'serial1.log', 'usb/hook.sh') + (() if link else ('img/a.img',)): open(os.path.join(q.W, f), 'w').close()
        sys.argv = ['t'] + [x.replace('W/', q.W + '/') for x in argv]
        os.environ.pop('KEEP_DISK', None)
        if keep: os.environ['KEEP_DISK'] = keep
        q.tidy(passed)
        assert os.path.exists(out + '/mine'), 'a file outside the folder is gone'
        return sorted(os.listdir(q.W))

ALL = ['img', 'run.img', 'serial1.log', 'usb']
assert run(True) == ['serial1.log']
assert run(False) == ALL
assert run(True, keep='1') == ALL
assert run(True, ['--image', 'W/img/a.img']) == ['img', 'serial1.log']
assert run(True, ['--image=W/img/a.img']) == ['img', 'serial1.log']
assert run(True, link=True) == ['img', 'serial1.log']
P
for t in "$ROOT"/tools/qemu_*_test.py; do
  case $t in *quiet_boot*) continue ;; esac
  if grep -q "run\.img" "$t" && ! grep -q "tidy(not " "$t"; then echo "FAIL: ${t##*/} leaves its disk"; exit 1; fi
done
echo "ok: whole-system tests clean up after a pass"
