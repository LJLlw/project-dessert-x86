#!/bin/sh
# Host test for usb/hook.sh dessert_ignore_input_devices: "Power Button" is taken out of Google's /vendor/etc/excluded-input-devices.xml (a
# copy bind-mounted over it), so Android uses the ACPI button, and IGNORE_INPUT_DEVICES in dessert.cfg adds names to it.
set -eu

ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
T=$(mktemp -d)
trap 'rm -rf "$T"' EXIT HUP INT TERM
fail() { echo "FAIL: $*" >&2; exit 1; }

sed -n '/^dessert_ignore_input_devices() {/,/^}/p' "$ROOT/usb/hook.sh" > "$T/fn.sh"
[ -s "$T/fn.sh" ] || fail "dessert_ignore_input_devices missing from hook.sh"
grep -q '^dessert_ignore_input_devices$' "$ROOT/usb/hook.sh" || fail "dessert_ignore_input_devices not called in hook.sh"
. "$T/fn.sh"

log() { printf '%s\n' "$*" >> "$T/log"; }
# mount --bind SRC DST: record it and copy SRC over DST so the test can read the result where Android would.
mount() {
  [ "$1" = --bind ] || { echo "unexpected mount $*" >> "$T/errors"; return 1; }
  echo "$2 -> $3" >> "$T/mounts"; cat "$2" > "$3"
}

NEWROOT=$T/new
DESSERT_INPUT_IGNORE_DIR=$T/dev-input
mkdir -p "$NEWROOT/vendor/etc"
cat > "$NEWROOT/vendor/etc/excluded-input-devices.xml" <<'EOF'
<!-- Google's comment -->
<devices>
    <device name="Power Button"/>
</devices>
EOF
cp "$NEWROOT/vendor/etc/excluded-input-devices.xml" "$T/google.xml"

# Not set: only Google's entry is gone, the rest of the file is as it was.
X=$NEWROOT/vendor/etc/excluded-input-devices.xml
unset IGNORE_INPUT_DEVICES || true
dessert_ignore_input_devices
grep -q 'Power Button' "$X" && fail "Android still ignores the power button: $(cat "$X")"
grep -q "Google's comment" "$X" && grep -q '^<devices>$' "$X" && grep -q '^</devices>$' "$X" || fail "the file is broken: $(cat "$X")"
grep -q 'ignored by Android: none' "$T/log" || fail "not logged: $(cat "$T/log")"
cp "$T/google.xml" "$X"; rm -f "$T/mounts"

# "Power Button" in the list: Google's behaviour, and the name is there once.
IGNORE_INPUT_DEVICES='Power Button'
dessert_ignore_input_devices
[ "$(grep -c '<device name="Power Button"/>' "$X")" -eq 1 ] || fail "Power Button cannot be ignored again: $(cat "$X")"
cp "$T/google.xml" "$X"; rm -f "$T/mounts"

# Two names (comma-separated, spaces kept, blanks around commas trimmed), one with XML specials.
IGNORE_INPUT_DEVICES='2.4G Receiver , Foo & <Bar> "Baz"'
dessert_ignore_input_devices
[ "$(wc -l < "$T/mounts")" -eq 1 ] || fail "not bind-mounted once: $(cat "$T/mounts")"
grep -q 'Power Button' "$X" && fail "Power Button is still ignored"
grep -q '^    <device name="2.4G Receiver"/>$' "$X" || fail "receiver not added: $(cat "$X")"
grep -qF '<device name="Foo &amp; &lt;Bar&gt; &quot;Baz&quot;"/>' "$X" || fail "XML specials not escaped: $(cat "$X")"
[ "$(grep -c '</devices>' "$X")" -eq 1 ] && tail -n 1 "$X" | grep -q '^</devices>$' || fail "closing tag wrong: $(cat "$X")"
awk '/2.4G Receiver/ { a = NR } /<\/devices>/ { b = NR } END { exit !(a && b && a < b) }' "$X" || fail "entry not inside <devices>"
grep -q 'hook: input devices ignored by Android: "2.4G Receiver", "Foo & <Bar> \\"Baz\\""' "$T/log" || fail "not logged: $(cat "$T/log")"
case "$(cat "$T/mounts")" in "$T/dev-input/excluded-input-devices.xml -> $X") ;; *) fail "bind source not under /dev: $(cat "$T/mounts")" ;; esac

# Google's file missing (another build): log and leave it alone.
rm -f "$X" "$T/mounts" "$T/log"
IGNORE_INPUT_DEVICES='2.4G Receiver'
dessert_ignore_input_devices || fail "missing file made the hook fail"
[ ! -e "$T/mounts" ] && grep -q 'NOT changed' "$T/log" || fail "missing file not reported: $(cat "$T/log" 2>/dev/null)"

[ ! -e "$T/errors" ] || fail "$(cat "$T/errors")"
grep -q '^#IGNORE_INPUT_DEVICES=' "$ROOT/usb/dessert.cfg" || fail "IGNORE_INPUT_DEVICES not documented in usb/dessert.cfg"
sh -n "$ROOT/usb/hook.sh"
echo "INPUT_IGNORE_TEST_PASS"
