#!/bin/sh
# Unit test of hook.sh's dessert_slow_disk against a fake /sys. No root. Prints SLOW_DISK_TEST_PASS.
set -u
U=$(cd "$(dirname "$0")/.." && pwd)/usb
T=$(mktemp -d "${TMPDIR:-/tmp}/slow.XXXXXX"); trap 'rm -rf "$T"' EXIT
fails=0
sed -n '/^# --- slow disk/,/^# --- end slow disk ---/p' "$U/hook.sh" > "$T/b.sh"; [ -s "$T/b.sh" ] || { echo "FAIL: no block"; exit 1; }; . "$T/b.sh"
log() { echo "$*" >> "$T/log"; }
SYSFS=$T/sys
disk() { # NAME ROTATIONAL PARTITION
  mkdir -p "$T/dev/$1/queue" "$T/dev/$1/$3" "$SYSFS/class/block"; echo "$2" > "$T/dev/$1/queue/rotational"; echo none > "$T/dev/$1/queue/scheduler"; echo 1 > "$T/dev/$1/$3/partition"
  ln -s "$T/dev/$1" "$SYSFS/class/block/$1"; ln -s "$T/dev/$1/$3" "$SYSFS/class/block/$3"; }
disk sda 1 sda8; disk nvme0n1 0 nvme0n1p2
is() { SLOW_DISK=${4:-}; echo none > "$T/dev/$3/queue/scheduler"; dessert_slow_disk "$2"
  _g="$(dessert_slow_disk_props) $(cat "$T/dev/$3/queue/scheduler")"
  [ "$_g" = "$5" ] && echo "ok   $1" || { fails=$((fails+1)); echo "FAIL $1: got '$_g', want '$5'"; }; }
Y="ro.hw_timeout_multiplier=3 bfq"; N=" none"
is "hard disk, its partition" /dev/sda8 sda "" "$Y"
is "hard disk without partitions" /dev/sda sda "" "$Y"
is "SSD" /dev/nvme0n1p2 nvme0n1 "" "$N"
is "SSD, SLOW_DISK=1" /dev/nvme0n1p2 nvme0n1 1 "$Y"
is "hard disk, SLOW_DISK=0" /dev/sda8 sda 0 "$N"
is "a device that is not there" /dev/sdz1 sda "" "$N"
is "no device" "" sda 1 "$N"
# the line that finds the device of our volume
_l=$(grep '^dessert_slow_disk "\$(awk' "$U/hook.sh" | sed 's#/proc/mounts#"$T/mounts"#'); dessert_slow_disk() { got=$1; }
G=/dessert/dessert; printf '/dev/loop3 / erofs ro 0 0\n/dev/sda9 /new/data ext4 rw 0 0\n/dev/sda8 /dessert vfat rw 0 0\n' > "$T/mounts"; got=; eval "$_l"
[ "$got" = /dev/sda8 ] && echo "ok   finds the device of our volume" || { fails=$((fails+1)); echo "FAIL finds the device: '$got'"; }
[ $fails = 0 ] && echo SLOW_DISK_TEST_PASS || { echo "$fails failed"; exit 1; }
