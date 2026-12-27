#!/bin/sh
# Test of hook.sh's "no Bluetooth chip" step against fake sysfs trees: Bluetooth is kept off only where no chip can be there.
#   sh tools/test_no_bluetooth.sh        Prints NO_BLUETOOTH_TEST_PASS.
set -u
HERE=$(cd "$(dirname "$0")" && pwd)
T=$(mktemp -d "${TMPDIR:-/tmp}/nobt.XXXXXX"); trap 'rm -rf "$T"' EXIT
sed -n '/^# --- no Bluetooth chip/,/^# --- end no Bluetooth chip ---/p' "$HERE/../usb/hook.sh" > "$T/block.sh"
[ -s "$T/block.sh" ] || { echo "FAIL block not found in usb/hook.sh"; exit 1; }
. "$T/block.sh"
fails=0; S=$T/sys
log() { echo "$*" >> "$T/log"; }
ck() { [ "$2" = "$3" ] && echo "ok   $1: $2" || { fails=$((fails+1)); echo "FAIL $1: wanted $3, got $2"; }; }
fresh() {
  rm -rf "$S"; mkdir -p "$S/class" "$S/bus/pci/devices" "$S/bus/usb/devices"; : > "$T/log"
  pci 0000:00:02.0 0x030000; pci 0000:01:00.0 0x020000; usbif 1-1:1.0 03 01 02
}
pci() { mkdir -p "$S/bus/pci/devices/$1"; echo "$2" > "$S/bus/pci/devices/$1/class"; }
usbif() { mkdir -p "$S/bus/usb/devices/$1"; echo "$2" > "$S/bus/usb/devices/$1/bInterfaceClass"; echo "$3" > "$S/bus/usb/devices/$1/bInterfaceSubClass"; echo "$4" > "$S/bus/usb/devices/$1/bInterfaceProtocol"; }
want() { ck "$1" "$(dessert_bt_chip "$S")" "$2"; } # name 0|1
fresh; want "OptiPlex 3060 (wired network, mouse, keyboard)" 0
ck "it says so in the log" "$(grep -c 'hook: no Bluetooth chip and' "$T/log")" 1
fresh; mkdir -p "$S/class/bluetooth/hci0"; want "an hci device" 1
fresh; usbif 1-5:1.0 e0 01 01; want "a USB Bluetooth adapter" 1
fresh; usbif 1-5:1.0 ff 01 01; want "a USB chip with a vendor class" 1
fresh; pci 0000:00:14.3 0x028000; want "a Wi-Fi card whose Bluetooth half is switched off" 1
fresh; pci 0000:00:14.7 0x0d1100; want "Bluetooth on PCI (Intel BE200 and newer)" 1
fresh; mkdir -p "$S/bus/serial/devices/serial0-0"; want "Bluetooth on a serial port" 1
fresh; mkdir -p "$S/bus/sdio/devices/mmc1:0001:1"; want "an SDIO card" 1
fresh; BLUETOOTH_CHECK=0; want "BLUETOOTH_CHECK=0" 1; unset BLUETOOTH_CHECK
fresh; rm -rf "$S"; want "no sysfs: nothing is guessed" 1
H=$HERE/../usb/hook.sh
# The feature must stay: without a Bluetooth manager Google's SystemUI crashes when the sound panel opens (report 27e74f68, update 202612261918).
ck "hook.sh does not take the feature away" "$(grep -c '<unavailable-feature name="android.hardware.bluetooth' "$H")" 0
ck "the answer is there before dessert.rc is written" "$(grep -A1 '^  DESSERT_BT_CHIP=$(dessert_bt_chip /sys)$' "$H" | grep -c 'dessert.rc <<RC$')" 1
ck "the service gets it" "$(grep -c '^service dessert_bluetooth_chip .*optimize.sh bluetooth-chip $DESSERT_BT_CHIP$' "$H")" 1

# optimize.sh with stand-ins for Android's commands; pm answers only at the third try, as while Android starts
sed -n '/^# --- Bluetooth without a chip/,/^# --- end Bluetooth without a chip ---/p' "$HERE/../usb/optimize.sh" > "$T/opt.sh"
[ -s "$T/opt.sh" ] || { echo "FAIL block not found in usb/optimize.sh"; exit 1; }
. "$T/opt.sh"
KMSG=$T/kmsg; BT_WAIT=0
getprop() { cat "$T/prop" 2>/dev/null; }
setprop() { echo "$2" > "$T/prop"; }
pm() { echo x >> "$T/n"; [ "$(wc -l < "$T/n")" -ge 3 ] || return 1; echo "$*" >> "$T/pm"; }
run() { rm -f "$T/pm" "$T/n"; dessert_bluetooth_chip "$1"; cat "$T/pm" 2>/dev/null; }
rm -f "$T/prop"
ck "chip, never restricted: nothing is done" "$(run 1)" ""
ck "no chip: restricted" "$(run 0)" "set-user-restriction --user 0 no_bluetooth 1"
ck "and remembered" "$(getprop)" 1
ck "no chip again: set again" "$(run 0)" "set-user-restriction --user 0 no_bluetooth 1"
ck "an adapter was plugged in: taken back" "$(run 1)" "set-user-restriction --user 0 no_bluetooth 0"
ck "next start: nothing is done" "$(run 1)" ""
[ $fails = 0 ] && echo NO_BLUETOOTH_TEST_PASS || { echo "NO_BLUETOOTH_TEST_FAIL ($fails)"; exit 1; }
