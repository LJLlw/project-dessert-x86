#!/bin/sh
# usb/install.sh: which disks can be installed on, in what order, and what the menu makes of an answer. With a made-up /sys, because the wrong
# disk here would be somebody's data. The whole installer runs in kernel/isa_emu_test/run_installer_sata.py.   Prints "INSTALL_DISKS_TEST_PASS".
set -u
cd "$(dirname "$0")/.."
D=$(mktemp -d); trap 'rm -rf "$D"' EXIT      # install.sh uses T
bad=0
is() { [ "$2" = "$3" ] || { echo "FAIL $1: \"$3\" instead of \"$2\""; bad=1; }; }
sed -n '/^disk_kind() {/,/^}/p; /^internal_disks() {/,/^}/p; /^in_gb() {/p; /^choose_disk() {/,/^}/p' "usb/install.sh" | sed "s,/sys/,$D/sys/,g" > "$D/part"
. "$D/part"
say() { echo "$*" >> "$D/screen"; }
die() { echo "die: $*"; exit 1; }
ask() { REPLY=${ANSWERS%%,*}; ANSWERS=${ANSWERS#*,}; }

PCI=devices/pci0000:00/0000:00
plug() { # NAME...: the only disks there are now
  rm -rf "$D/sys"; mkdir -p "$D/sys/block"
  for n; do
    type=
    case $n in
      nvme*) at=$PCI:1d.0/nvme/nvme0/$n ;;
      mmcblk1) at=$PCI:14.5/mmc_host/mmc1/mmc1:aaaa/block/$n type=SD ;;
      mmcblk*) at=$PCI:1a.0/mmc_host/mmc0/mmc0:0001/block/$n type=MMC ;;
      sd[a-j]) at=$PCI:17.0/ata1/host0/target0:0:0/0:0:0:0/block/$n ;;
      sdu) at=$PCI:14.0/usb2/2-1/2-1:1.0/host4/target4:0:0/4:0:0:0/block/$n ;;
      sdr) at=$PCI:1f.0/host9/target9:0:0/9:0:0:0/block/$n ;;                    # a RAID controller
      *) at=devices/virtual/block/$n ;;
    esac
    mkdir -p "$D/sys/$at/device"; echo 1953125000 > "$D/sys/$at/size"; echo "Model of $n" > "$D/sys/$at/device/model"
    [ -z "$type" ] || echo $type > "$D/sys/$at/device/type"
    ln -s "$D/sys/$at" "$D/sys/block/$n"
  done
}
while IFS='|' read -r stick there wanted; do
  plug $there; STICKDISK=$stick
  is "stick $stick, disks: $there" "$wanted" "$(echo $(internal_disks))"
done <<'LIST'
sdu|sdu nvme0n1|nvme0n1
sdu|sdu nvme0n1 nvme0c0n1 sda loop0 ram0 zram0 dm-0|nvme0n1 sda
sdu|sdu sda sdb|sda sdb
sdu|sdu mmcblk0 mmcblk0boot0 mmcblk0boot1 mmcblk0rpmb mmcblk1|mmcblk0
sdu|sdu mmcblk0 nvme0n1 sda|mmcblk0 nvme0n1 sda
sdu|sdu sdr mmcblk1|
sdu|sdu|
sda|sda sdu|sda
sda|sda sdb nvme0n1|nvme0n1 sdb sda
nvme0n1|nvme0n1 sda|sda nvme0n1
mmcblk1|mmcblk1 nvme0n1|nvme0n1
LIST
plug nvme0n1 mmcblk0 sda sdb sdc sdd sde sdf sdg sdh sdi sdj; STICKDISK=
is "kinds" "NVMe eMMC SATA" "$(echo $(disk_kind nvme0n1) $(disk_kind mmcblk0) $(disk_kind sda))"
is "a menu line" "  2) /dev/sda  1000 GB  Model of sda" "$(ANSWERS=1, INSTALL_DISK=; choose_disk nvme0n1 sda; grep 2\) "$D/screen")"

while IFS='|' read -r wanted disks answers setting; do      # each answer ends with a comma; an empty one is only Enter
  : > "$D/screen"
  is "disks $disks, answers \"$answers\", INSTALL_DISK=$setting" "$wanted" \
    "$(ANSWERS=$answers INSTALL_DISK=$setting; choose_disk $disks; [ -s "$D/screen" ] && menu=menu || menu=; echo $T $menu)"
done <<'LIST'
nvme0n1|nvme0n1||
nvme0n1 menu|nvme0n1 sda|,|
nvme0n1 menu|nvme0n1 sda|1,|
sda menu|nvme0n1 sda|2,|
sda menu|nvme0n1 sda|3,0,x,-1,2x,1 2,99,99999999999999999999,02,2,|
sdj menu|sda sdb sdc sdd sde sdf sdg sdh sdi sdj|10,|
sda|nvme0n1 sda||sda
die: dessert.cfg says INSTALL_DISK=sdz, but the disks here are: nvme0n1 sda|nvme0n1 sda||sdz
LIST
[ $bad = 0 ] && echo INSTALL_DISKS_TEST_PASS
exit $bad
