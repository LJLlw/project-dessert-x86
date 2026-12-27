#!/bin/sh
# test_fail_screen.sh: when stage0 gives up, the reason is on the screen before the command line opens, in lines that fit.
# Runs its functions with the start system's own busybox when that is there.
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd); T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
ST=$ROOT/usb/stage0_init.sh BB=$ROOT/kernel/out/busybox SH=sh
if [ -x "$BB" ]; then mkdir "$T/bin"; "$BB" --install -s "$T/bin"; SH="env PATH=$T/bin $T/bin/sh"; fi
sed -n '/^why_screen() {/,/^}/p; /^fail() {/,/^}/p' "$ST" | sed "s#/dev/tty1#$T/tty#" > "$T/f"
grep -q '^fail() {' "$T/f" && grep -q '^why_screen() {' "$T/f" || { echo "FAIL: functions not found"; exit 1; }
n=0
bad() { echo "FAIL: $*"; cat "$T/tty"; exit 1; }
ok() { echo "ok   $1"; n=$((n+1)); }
run() { rm -f "$T/tty" "$T/log"; $SH -c 'chvt() { :; }; log() { echo "$*" >> "$0/log"; }; shell() { [ -s "$0/tty" ] && log "shell after the text"; }; . "$0/f"; fail "$@"; echo went on >> "$0/log"' "$T" "$@"; }
run "no volume. Disks and partitions here: nvme0n1 nvme0n1p1 nvme0n1p2 nvme0n1p3 nvme0n1p4 nvme0n1p5 sda sda1 sda2 100% \$HOME" "another USB port"
grep -q 'cannot start' "$T/tty" && grep -q 'Reason: no volume' "$T/tty" || bad "no reason"; ok "the reason is on the screen"
grep -q 'What to try: another USB port' "$T/tty" || bad "no advice"; ok "and what to try"
grep -q '100% \$HOME' "$T/tty" || bad "the reason's text was changed"; ok "signs in the reason stay as they are"
[ "$(sed 's/\x1b\[[?0-9;]*[A-Za-z]//g' "$T/tty" | awk '{ if (length($0) > m) m = length($0) } END { print m }')" -le 80 ] || bad "a line is too long"; ok "no line over 80 signs"
[ "$(wc -l < "$T/tty")" -le 24 ] || bad "more than 24 lines"; ok "it fits on a small screen"
grep -q '^FATAL: no volume' "$T/log" && grep -q 'shell after the text' "$T/log" && grep -q 'went on' "$T/log" || bad "log or order: $(cat "$T/log")"; ok "log first, then the text, then the command line"
run "only a reason"
grep -q 'Reason: only a reason' "$T/tty" && ! grep -q 'What to try' "$T/tty" || bad "one argument (hook.sh)"; ok "a reason alone works (hook.sh calls it so)"
# the longest real text: a computer without the volume and with many partitions
long=$(sed -n '/^\[ -n "\$STICK\$SYS" \] || {/,/^}/p' "$ST"); _w='nvme0n1 nvme0n1p1 nvme0n1p2 nvme0n1p3 nvme0n1p4 nvme0n1p5 nvme0n1p6 nvme0n1p7 sda sda1 sda2'
echo "$long" | grep -q AHCI || bad "stage0's text for a missing volume not found"
printf '%s\n' "$long" | sed "s#_here=.*#_here='$_w'#" > "$T/long"
rm -f "$T/tty"; $SH -c 'chvt() { :; }; log() { :; }; shell() { :; }; STICK= SYS=; . "$0/f"; . "$0/long"' "$T"
[ "$(wc -l < "$T/tty")" -le 24 ] && grep -q 'nvme0n1p7' "$T/tty" || bad "the text for a missing volume does not fit"; ok "the text for a missing volume fits"
_f=$(grep -m1 '_here=' "$ST" | grep -o "grep -vE '[^']*'") || bad "stage0's filter for the disks not found"
[ "$(printf "%s\n" loop0 ram0 ram15 zram0 dm-0 nvme0n1 sda1 mmcblk0 | eval "$_f" | tr "\n" " ")" = "nvme0n1 sda1 mmcblk0 " ] || bad "the list of disks: $_f"; ok "only real disks are listed"
echo "FAIL_SCREEN_TEST_PASS ($n cases)"
