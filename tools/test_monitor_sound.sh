#!/bin/sh
# hook.sh dessert_monitor_sound_overlay (MONITOR_SOUND=1) and its overlay APK. The writable-/vendor case only, like
# test_brightness_floor.sh. Whether Android then really switches: tools/qemu_monitor_sound_test.py. Prints MONITOR_SOUND_TEST_PASS.
set -u
ROOT=$(cd "$(dirname "$0")/.." && pwd)
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
FAILS=0
ok() { echo "ok - $1"; }
bad() { echo "FAIL: $1"; FAILS=$((FAILS + 1)); }
check() { if eval "$2"; then ok "$1"; else bad "$1"; fi; }
APK=dessert-monitor-sound.apk
sed -n '/^dessert_monitor_sound_overlay() {$/,/^}$/p' "$ROOT/usb/hook.sh" > "$T/fn.sh"
check "hook.sh defines and calls dessert_monitor_sound_overlay" "[ -s '$T/fn.sh' ] && grep -qx 'dessert_monitor_sound_overlay' '$ROOT/usb/hook.sh'"
check "it runs after the Settings updater entry (which may replace /vendor/overlay with a tmpfs)" \
  "[ \$(grep -nx 'dessert_monitor_sound_overlay' '$ROOT/usb/hook.sh' | cut -d: -f1) -gt \$(grep -nx 'dessert_settings_updater_entry' '$ROOT/usb/hook.sh' | cut -d: -f1) ]"
run() { ( log() { echo "$*" >> "$T/log"; }; G=$T/g; NEWROOT=$T/new; . "$T/fn.sh"; dessert_monitor_sound_overlay ); }
mkdir -p "$T/g/display" "$T/new/vendor/overlay"
OUT=$T/new/vendor/overlay/$APK
cp "$ROOT/usb/display/$APK" "$T/g/display/"
: > "$T/log"; run
check "off by default: nothing added, nothing logged" "[ ! -e '$OUT' ] && [ ! -s '$T/log' ]"
MONITOR_SOUND=0; : > "$T/log"; run
check "MONITOR_SOUND=0: nothing added" "[ ! -e '$OUT' ]"
MONITOR_SOUND=1; : > "$T/log"; run
check "MONITOR_SOUND=1: overlay copied to /vendor/overlay, 0644, logged" "cmp -s '$ROOT/usb/display/$APK' '$OUT' && [ \"\$(stat -c %a '$OUT')\" = 644 ] && grep -q 'becomes the output' '$T/log'"
rm -f "$OUT" "$T/g/display/$APK"; : > "$T/log"; run
check "the APK is missing: said in the log" "[ ! -e '$OUT' ] && grep -q 'NOT automatic' '$T/log'"
check "the committed overlay matches its sources and is signed" "sh '$ROOT/tools/build_monitor_sound_overlay.sh' --check >/dev/null 2>&1"
check "dessert.cfg offers MONITOR_SOUND, off" "grep -qx '#@option MONITOR_SOUND' '$ROOT/usb/dessert.cfg' && ! grep -q '^MONITOR_SOUND' '$ROOT/usb/dessert.cfg'"
[ $FAILS = 0 ] && { echo MONITOR_SOUND_TEST_PASS; exit 0; }
echo "$FAILS FAILED"; exit 1
