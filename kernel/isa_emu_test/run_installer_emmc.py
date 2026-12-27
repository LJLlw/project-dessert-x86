#!/usr/bin/env python3
"""run_installer_emmc.py KERNEL [--keep DIR] -- usb/install.sh on a computer whose only disk is eMMC memory, in QEMU.

Install (after a wrong serial number that must change nothing), update, and a start without the stick: the driver for eMMC is a module, so
both the installer and stage0 have to load it first. What is checked is in installer_qemu.py, and what it needs too.
Prints ISA_EMU_INSTALLER_EMMC_PASS, or ISA_EMU_INSTALLER_EMMC_SKIPPED with exit code 77 where QEMU has no eMMC: it came with version 9.1, and
not every build lets the command line add one (Debian's 10.0 does not).
"""
import argparse
import sys

import installer_qemu as pc

parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
parser.add_argument('kernel', help='BOOTX64.EFI, with stage0 inside')
parser.add_argument('--keep', metavar='DIR', help='work in DIR and leave everything there')
args = parser.parse_args()

if not pc.qemu_has_device('emmc'):
    print('ISA_EMU_INSTALLER_EMMC_SKIPPED: this QEMU cannot add an eMMC')
    sys.exit(77)

folder = pc.setup('emmc', args.kernel, args.keep)
image = folder / 'emmc.raw'
BOOT_PARTITION = 256 << 10              # real chips have two small ones in front of the ordinary memory
chip = [*pc.drive('chip', image), 'sdhci-pci', '-device', f'emmc,drive=chip,boot-partition-size={BOOT_PARTITION}']

installed = pc.clean_install_and_update(folder / 'stick.img', image, chip, '/dev/mmcblk0', 'eMMC', bool, 'MODE=install\nLOAD_I915=0\n')
if installed:
    print('== 4. a start without the stick')
    pc.check_boot_alone(chip, '/dev/mmcblk0p2')
pc.finish('ISA_EMU_INSTALLER_EMMC_PASS', args.keep)
