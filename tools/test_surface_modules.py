#!/usr/bin/env python3
"""test_surface_modules.py [KERNEL] -- the drivers for Microsoft Surface, their cameras and their Wi-Fi, and for cameras on Lunar Lake, loaded and taken out one by one on a
virtual computer. No Surface is in there, so this shows only that they load, wait for nothing and leave no kernel warning."""
import pathlib
import re
import shutil
import sys
import tempfile

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
import guest  # noqa: E402

MODULES = '''hid-multitouch hid-surface surface_fan surface_temp soc_button_array dw9719 ov5693 ov7251 mwifiex_pcie surface_aggregator
surface_aggregator_registry surface_platform_profile surfacepro3_button intel_skl_int3472_discrete intel_skl_int3472_tps68470
surface_charger surface_dtx surface_hotplug intel-thc ipts intel-quickspi usbio gpio-usbio i2c-usbio intel-ipu7 intel-ipu7-isys ov02c10 ov02e10 ov08x40'''.split()
SCRIPT = guest.SHELL + '''D=$(ls -d /lib/modules/*)
for m in %s; do
  n=$(echo $m | tr - _); echo "BEGIN $n"
  if grep -q "/$m.ko" $D/modules.builtin || grep -q "/$n.ko" $D/modules.builtin; then echo "RESULT $n builtin"; continue; fi
  timeout 15 modprobe $m; r=$?
  grep -q "^$n " /proc/modules && echo "RESULT $n loaded" || echo "RESULT $n failed $r"
  timeout 15 modprobe -r $m || echo "STAYS $n"
done
echo GUEST_END
poweroff -f
''' % ' '.join(MODULES)
check = guest.Checks() if hasattr(guest, 'Checks') else guest.check
with tempfile.TemporaryDirectory(prefix='surface-modules-') as work:
    tree = pathlib.Path(work) / 'tree'
    tree.mkdir()
    shutil.copytree(guest.ROOT / 'usb/modules/lib', tree / 'lib')
    text = guest.boot(work, sys.argv[1] if len(sys.argv) > 1 else guest.KERNEL, guest.initramfs({'init': SCRIPT}, folder=tree),
                      ['-device', 'qemu-xhci', '-device', 'usb-kbd'], cmdline='loglevel=5', kvm=pathlib.Path('/dev/kvm').exists(),
                      memory=3072, seconds=150)
(guest.ROOT / 'build').mkdir(exist_ok=True)
(guest.ROOT / 'build/surface_modules.log').write_text(text)
for name in MODULES:
    name = name.replace('-', '_')
    result = re.search(rf'^RESULT {name} (.*)', text, re.M)
    check(result and result[1].strip() in ('loaded', 'builtin'), f'{name}: {result[1].strip() if result else "no answer"}')
check('GUEST_END' in text, 'the script came to its end')
bad = [line for line in re.findall(r'.*(?:WARNING:|BUG:|Oops|Unknown symbol|disagrees about|Call Trace).*', text) if 'Spectre' not in line]   # said at every start
check(not bad, 'no kernel warning' + (': ' + bad[0].strip() if bad else ''))
check.finish('SURFACE_MODULES_TEST')
