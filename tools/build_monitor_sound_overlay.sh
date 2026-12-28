#!/bin/sh
# Build (or, with --check, verify) usb/display/dessert-monitor-sound.apk, the static overlay of framework-res that lets a monitor with
# sound become the output when it is connected (framework-overlay/monitor-sound), with tools/build_static_rro.py. The APK is
# committed; rebuild it only when the value changes.
#   tools/build_monitor_sound_overlay.sh [OUT.apk]      build (signed with a throwaway key)
#   tools/build_monitor_sound_overlay.sh --check [APK]  verify the signature and that the APK matches the sources
set -eu
ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
PKG=org.dessert86.overlay.monitor.sound
PRIORITY=105
VALUES=$ROOT/framework-overlay/monitor-sound/res/values/config.xml
APK=$ROOT/usb/display/dessert-monitor-sound.apk
if [ "${1:-}" = --check ]; then
  exec python3 -I "$ROOT/tools/build_static_rro.py" verify --package "$PKG" --priority "$PRIORITY" --values "$VALUES" "${2:-$APK}"
fi
exec python3 -I "$ROOT/tools/build_static_rro.py" build --package "$PKG" --priority "$PRIORITY" --values "$VALUES" "${1:-$APK}"
