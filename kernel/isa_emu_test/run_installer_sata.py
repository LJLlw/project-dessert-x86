#!/usr/bin/env python3
"""run_installer_sata.py KERNEL [--encrypt] [--keep DIR] -- usb/install.sh with a SATA disk, and which disks it offers, in QEMU.

First everything on one SATA disk: a wrong serial number changes nothing, install, update, and a start without the stick (the checks are
in installer_qemu.py, and what it needs too). Then computers with other sets of disks (COMPUTERS below): which one is suggested, what the menu
shows, and that no disk is written to when the serial number is wrong. USB disks and the stick itself must never be offered.
--encrypt: with file encryption. Prints ISA_EMU_INSTALLER_SATA_PASS.
"""
import argparse
import dataclasses
import os
import re

import installer_qemu as pc

SETTINGS = 'MODE=install\nLOAD_I915=0\n'
MENU, CHOSEN = 'Install on which one?', 'This is the disk:'


@dataclasses.dataclass
class Computer:
    name: str
    disks: tuple                # of 'nvme', 'sata', 'sata2', 'usb'
    chosen: str = ''            # the disk the installer must end up with, '' = none
    serial: str = ''
    menu: tuple = ()            # the lines of the menu, () = there must be none
    answer: str = ''            # to the menu; '' = only Enter
    settings: str = ''
    big_stick: bool = False     # 32 GB of free space on the stick: it would be big enough for an installation


COMPUTERS = [
    Computer('NVMe and SATA: NVMe first', ('nvme', 'sata'), '/dev/nvme0n1 (NVMe)', 'NVME-TEST-123', ('1) /dev/nvme0n1 ', '2) /dev/sda ')),
    Computer('NVMe and SATA, INSTALL_DISK=sda: not asked', ('nvme', 'sata'), '/dev/sda (SATA)', 'SATA-TEST-123', settings='INSTALL_DISK=sda\n'),
    Computer('two SATA disks, the second chosen', ('sata', 'sata2'), '/dev/sdb (SATA)', 'SATA-TEST-456', ('1) /dev/sda ', '2) /dev/sdb '), '2'),
    Computer('only a USB disk and a big stick', ('usb',), big_stick=True),
    Computer('NVMe and a big stick: not asked', ('nvme',), '/dev/nvme0n1 (NVMe)', 'NVME-TEST-123', big_stick=True),
]


def plug_in(kind, image):
    """QEMU's options for a disk."""
    if kind == 'nvme':
        return pc.nvme(image)
    if kind == 'usb':
        return [*pc.drive('usbdisk', image), 'usb-storage,drive=usbdisk']
    return pc.sata(image, 'second', 'SATA-TEST-456', 1) if kind == 'sata2' else pc.sata(image)


def first_mb(path):
    with open(path, 'rb') as disk:
        return disk.read(pc.MIB)


def try_computer(number, computer, folder, stick):
    print(f'== {number}. {computer.name}', flush=True)
    images = {kind: folder / f'{kind}.raw' for kind in computer.disks}
    options = []
    for kind, image in images.items():
        pc.fresh_disk(image)
        options += plug_in(kind, image)
    pc.make_stick(stick, SETTINGS + computer.settings)
    if computer.big_stick:
        os.truncate(stick, 32 * pc.GIB)
    stick_before = first_mb(stick)

    # with a disk to install on it asks for the serial number, gets a wrong one and stops; without one it gives up at once
    end = r'Cancelled\. Nothing was written' if computer.chosen else 'INSTALL FAILED|' + re.escape(MENU) + '|' + CHOSEN
    text, ended = pc.qemu(stick, options, 'wrong-serial', end, 300, f'computer{number}', images.values(), computer.answer)
    pc.check(ended, 'the installer stops')
    if computer.chosen:
        pc.check((pc.shown(text, 'Disk'), pc.shown(text, 'Serial')) == (computer.chosen, computer.serial), f'it takes {computer.chosen}, {computer.serial}')
    else:
        pc.check('No internal disk found' in text and CHOSEN not in text, 'it says that there is no disk for it')
    pc.check(all(line in text for line in computer.menu) and (MENU in text) == bool(computer.menu),
             f'its menu has {" and ".join(computer.menu)}' if computer.menu else 'no menu')
    pc.check(all(map(pc.untouched, images.values())) and first_mb(stick) == stick_before, 'nothing was written, on no disk and not on the stick\'s start')


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('kernel', help='BOOTX64.EFI, with stage0 inside')
    parser.add_argument('--encrypt', action='store_true')
    parser.add_argument('--keep', metavar='DIR', help='work in DIR and leave everything there')
    args = parser.parse_args()
    pc.ENCRYPT = args.encrypt
    folder = pc.setup('sata', args.kernel, args.keep)
    stick, image = folder / 'stick.img', folder / 'installed.raw'
    if pc.clean_install_and_update(stick, image, pc.sata(image), '/dev/sda', 'SATA', 'SATA-TEST-123'.__eq__, SETTINGS):
        print('== 4. a start without the stick')
        pc.check_boot_alone(pc.sata(image), '/dev/sda2')
    for number, computer in enumerate(COMPUTERS, 5):
        try_computer(number, computer, folder, stick)
    pc.finish('ISA_EMU_INSTALLER_SATA_PASS', args.keep)


if __name__ == '__main__':
    main()
