#!/bin/sh
# The firmware's boot menu entry that usb/install.sh makes (its block firmware_entry), with a made-up efibootmgr and sfdisk.
#   tools/test_boot_entry.sh      -> BOOT_ENTRY_TEST_PASS
set -u
ROOT=$(cd "$(dirname "$0")/.." && pwd); T=$(mktemp -d); trap 'rm -rf "$T"' EXIT; fail=0
sed -n '/^# >>> firmware_entry/,/^# <<< firmware_entry/p' "$ROOT/usb/install.sh" | sed "s#/tmp/fw_entries#$T/fw_entries#; s#:-/sys/block}#:-$T/block}#" > "$T/block.sh"
grep -q firmware_entry "$T/block.sh" || { echo "FAIL: no firmware_entry in install.sh"; exit 1; }
is() { if [ "$2" = "$3" ]; then echo "ok   $1"; else echo "FAIL $1: '$2' instead of '$3'"; fail=1; fi; }
A=aaaaaaaa-0000-0000-0000-00000000000a B=bbbbbbbb-0000-0000-0000-00000000000b GONE=cccccccc-0000-0000-0000-00000000000c
TITLE="Googlebook OS (Project Dessert x86)"; L=$T; TD=/dev/nvme0n1 P=/dev/nvme0n1p TARGET_EFI=/dev/nvme0n1p1
mkdir -p "$T/block/nvme0n1" "$T/block/sda" "$T/block/loop0"
line() { printf 'Boot%s* %s\tHD(%s,GPT,%s,0x800,0x100000)/File(%s)\n' "$1" "$2" "$3" "$4" "$5"; }
order() { sed -n 's/^BootOrder: //p' "$T/nv"; }
tool() {
  case "$1 ${2:-}" in
    "sfdisk -d") case $3 in
      /dev/nvme0n1) echo "/dev/nvme0n1p1 : start= 2048, size= 1048576, type=C12A7328-F81F-11D2-BA4B-00A0C93EC93B, uuid=AAAAAAAA-0000-0000-0000-00000000000A, name=\"EFI\"";;
      /dev/sda) echo "/dev/sda1 : start= 2048, size= 1048576, type=C12A7328-F81F-11D2-BA4B-00A0C93EC93B, uuid=BBBBBBBB-0000-0000-0000-00000000000B";;
      *) echo "$3" >> "$T/wrong";; esac;;
    "efibootmgr -v"|"efibootmgr ") [ ! -e "$T/none" ] || return 2; cat "$T/nv";;
    "efibootmgr -q") # -b NR -B
      grep -v "^Boot$(echo $4 | tr a-f A-F)" "$T/nv" | sed "/^BootOrder/{s/$(echo $4 | tr a-f A-F)//;s/,,/,/;s/ ,/ /;s/,\$//;}" > "$T/nv2"; mv "$T/nv2" "$T/nv";;
    "efibootmgr -c") [ "$3" = --index ] || { echo "$3" >> "$T/wrong"; return 1; }; [ ! -e "$T/full" ] || return 5
      _o=$(order | tr ',' '\n' | awk -v at=$4 'NR-1==at{print "00AB"} NF{print} END{if(at>=NR)print "00AB"}' | awk '!s[$0]++' | paste -sd, -)
      sed -i "s/^BootOrder: .*/BootOrder: $_o/" "$T/nv"; echo "${12}" > "$T/loader"; line 00AB "${10}" "$8" $A "${12}" >> "$T/nv";;
    *) echo "unexpected: $*" >> "$T/wrong";;
  esac
}
. "$T/block.sh"
fresh() { rm -f "$T/none" "$T/full" "$T/loader"; { echo "BootCurrent: 0003"; echo "BootOrder: $1"; line 0000 "Windows Boot Manager" 1 $A '\EFI\Microsoft\Boot\bootmgfw.efi'; } > "$T/nv"; }

fresh 0000,0003; KDIR=EFI/dessert86; firmware_entry last; is "next to Windows: made" "$? $FW_NEW" "0 00ab"
is "Windows stays first" "$(order)" "0000,0003,00AB"; is "the loader" "$(cat "$T/loader")" '\EFI\dessert86\BOOTX64.EFI'
fresh 0000,0003; KDIR=EFI/BOOT; firmware_entry first; is "whole disk: first" "$? $(order)" "0 00AB,0000,0003"
is "the loader" "$(cat "$T/loader")" '\EFI\BOOT\BOOTX64.EFI'
fresh 0000,0005,0006,000B; line 0005 "$TITLE" 1 $GONE x >> "$T/nv"; line 0006 "$TITLE" 1 $A x >> "$T/nv"; line 000B "$TITLE" 1 $B x >> "$T/nv"
firmware_entry last; is "old ones of ours go, the one of another disk stays, Windows too" "$? $(order)" "0 0000,000B,00AB"
fresh ""; firmware_entry last; is "an empty order" "$? $(order)" "0 00AB"
fresh 0000; : > "$T/full"; firmware_entry first; is "no room in the firmware: says so, changes nothing" "$? $FW_NEW $(order)" "1  0000"
fresh 0000; : > "$T/none"; firmware_entry first; is "no EFI variables: says so" "$? $FW_NEW" "1 "
is "nothing unexpected was called" "$(cat "$T/wrong" 2>/dev/null)" ""
[ $fail = 0 ] && echo BOOT_ENTRY_TEST_PASS || echo BOOT_ENTRY_TEST_FAIL
exit $fail
