#!/usr/bin/env python3
"""test_type_cover.py [KERNEL] -- kernel/surface/test/cover_test.c on a virtual computer: a Surface Type Cover that is folded back, taken off and put
to sleep, and two touchpads, with the kernel's own hid-multitouch (kernel/stable/0060)."""
import pathlib
import subprocess
import sys
import tempfile

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
import guest  # noqa: E402

with tempfile.TemporaryDirectory(prefix='cover-') as work:
    subprocess.run(['docker', 'run', '--rm', '-v', f'{guest.ROOT}/kernel/surface/test:/s:ro', '-v', f'{work}:/w', 'dessert-kbuild', 'sh', '-c',
                    'gcc -O2 -static -Wall -Wextra -o /w/t /s/cover_test.c && chmod 755 /w/t'], check=True)
    program = pathlib.Path(work, 't').read_bytes()
    init = guest.SHELL + '''echo devices > /sys/power/pm_test && echo PM_TEST_ON
/t
dmesg | grep -E 'BUG:|Oops|WARNING:|Call Trace|general protection|list_(add|del) corruption' && echo KERNEL_WARN || echo KERNEL_CLEAN
dmesg | grep -c 'PM: suspend entry' | sed 's/^/NAPS /'
poweroff -f
'''
    text = guest.boot(work, sys.argv[1] if len(sys.argv) > 1 else guest.KERNEL, guest.initramfs({'init': init, 't': program}),
                      cmdline='loglevel=4', seconds=100)
lines = [line.strip() for line in text.splitlines()]
print(*(line for line in lines if line.startswith(('ok ', 'FAIL ', 'note ', 'PM_TEST', 'KERNEL_', 'NAPS ', 'COVER_'))), sep='\n')
good = 'COVER_TEST_DONE 0' in lines and 'KERNEL_CLEAN' in lines and 'NAPS 2' in lines
if not good:
    print(*lines[-40:], sep='\n')
print('TYPE_COVER_TEST_PASS' if good else 'TYPE_COVER_TEST_FAIL')
sys.exit(not good)
