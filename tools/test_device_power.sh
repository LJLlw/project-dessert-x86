#!/bin/sh
# Unit test of DEVICE_POWER_SAVING: optimize.sh dessert_device_power against a fake /sys. No root, nothing on this machine is touched.
#   sh tools/test_device_power.sh        (also: busybox sh tools/test_device_power.sh)
set -u
U=$(cd "$(dirname "$0")/.." && pwd)/usb
T=$(mktemp -d "${TMPDIR:-/tmp}/devpower.XXXXXX"); trap 'rm -rf "$T"' EXIT
fails=0
is() { if [ "$2" = "$3" ]; then echo "ok   $1"; else fails=$((fails+1)); echo "FAIL $1: got '$2', want '$3'"; fi; }
sed -n '/^# --- device power saving/,/^# --- end device power saving ---/p' "$U/optimize.sh" > "$T/b.sh"; [ -s "$T/b.sh" ] || { echo "FAIL no block"; exit 1; }
. "$T/b.sh"
DEVSYS=$T/sys; KMSG=$T/kmsg
pci() { d=$DEVSYS/bus/pci/devices/$1; mkdir -p "$d/power" "$DEVSYS/drv/$3"; echo "$2" > "$d/class"; echo "${4:-on}" > "$d/power/control"; [ "$3" = - ] || ln -s "../../../../drv/$3" "$d/driver"; }
usb() { d=$DEVSYS/bus/usb/devices/$1; mkdir -p "$d/power"; echo "$2" > "$d/removable"; echo "$3" > "$d/bDeviceClass"; echo on > "$d/power/control"; shift 3
  n=0; for c in "$@"; do mkdir -p "$d/x:1.$n"; echo "$c" > "$d/x:1.$n/bInterfaceClass"; n=$((n+1)); done; }
p() { cat "$DEVSYS/bus/$1/devices/$2/power/control"; }
mkdir -p "$DEVSYS/module/pcie_aspm/parameters"; echo "default performance powersave [powersupersave] " > "$T/after"
pci nvme 0x010802 nvme; pci wifi 0x028000 iwlwifi; pci ath 0x028000 ath11k_pci; pci gpu 0x030000 i915; pci xhci 0x0c0330 xhci_hcd
pci bridge 0x060400 pcieport; pci nodriver 0x118000 -; pci asleep 0x040100 snd auto
usb bt fixed e0 e0 e0; usb camera fixed ef 0e 0e; usb touch fixed 00 03; usb keyscam fixed 00 0e 03; usb disk fixed 00 08; usb hub fixed 09 09
usb mouse removable 00 03; usb stick removable 00 08; usb webcam removable ef 0e; usb unsure unknown ff ff
dessert_device_power
is "disk and Intel Wi-Fi may sleep" "$(p pci nvme) $(p pci wifi)" "auto auto"
is "ath11k Wi-Fi stays awake" "$(p pci ath)" on
is "graphics, USB controller, bridge, no driver: untouched" "$(p pci gpu) $(p pci xhci) $(p pci bridge) $(p pci nodriver)" "on on on on"
is "built-in Bluetooth and camera may sleep" "$(p usb bt) $(p usb camera)" "auto auto"
is "touchscreen, anything with a keyboard part, disk, hub stay awake" "$(p usb touch) $(p usb keyscam) $(p usb disk) $(p usb hub)" "on on on on"
is "what is plugged in, or unclear, stays awake" "$(p usb mouse) $(p usb stick) $(p usb webcam) $(p usb unsure)" "on on on on"
is "the links' policy is asked for" "$(cat "$DEVSYS/module/pcie_aspm/parameters/policy")" powersupersave
is "one line in the kernel log" "$(cat "$KMSG")" "dessert-device-power: PCI Express links: powersupersave; may sleep now: 2 PCI and 2 built-in USB devices"
# as the kernel shows it: every policy, the active one in brackets; and a computer without the switch
is "the active policy is read out of the brackets" "$(sed 's/.*\[\(.*\)\].*/\1/' "$T/after")" powersupersave
rm -r "$DEVSYS/module"; out=$(dessert_device_power 2>&1)
is "no switch for the links: said, no error" "$out/$(cat "$KMSG")" "/dessert-device-power: PCI Express links: no switch; may sleep now: 0 PCI and 0 built-in USB devices"
grep -q '^\[ "$(getprop ro.dessert.device_power_saving)" != 1 \] || dessert_device_power$' "$U/optimize.sh" && grep -q 'DEVICE_POWER_SAVING:-0}" = 1 \] && echo "ro.dessert.device_power_saving=1"' "$U/hook.sh"
is "off unless DEVICE_POWER_SAVING=1" $? 0
[ "$fails" = 0 ] && echo DEVICE_POWER_TEST_PASS || { echo "$fails failed"; exit 1; }
