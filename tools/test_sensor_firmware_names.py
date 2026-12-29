#!/usr/bin/env python3
"""test_sensor_firmware_names.py: does our sensor hub driver find the makers' own firmware in usb/firmware?

The names are made as the driver makes them (drivers/hid/intel-ish-hid/ishtp/loader.c with kernel/stable/0070): checksums of the BIOS's words for the
maker, the product family, the model and its number, the most exact name first. Skipped without usb/firmware or usb/modules.
"""
import pathlib
import sys
import zlib

ROOT = pathlib.Path(__file__).resolve().parent.parent
ISH = ROOT / 'usb/firmware/intel/ish'


def names(chip, *words):
    maker, family, model, number = ('_%08x' % zlib.crc32(word.encode()) for word in words)
    for tail in (maker + family + model + number, maker + family + number, maker + family + model, maker + family,
                 maker + model + number, maker + number, maker + model, maker, ''):
        yield f'ish_{chip}{tail}.bin'


def main():
    drivers = list((ROOT / 'usb/modules').rglob('intel-ishtp.ko'))
    if not ISH.is_dir() or not drivers:
        print('SKIP: no usb/firmware or usb/modules here')
        return
    bad = 0
    for what, chip, words, want in (
            ('ThinkPad X1 Carbon Gen 13', 'lnlm', ('LENOVO', 'ThinkPad X1 Carbon Gen 13', '21NSCTO1WW', 'LENOVO_MT_21NS'), 'ish_lnlm_53c4ffad_ebb27e41.bin'),
            ('ThinkPad X9-14 Gen 1', 'lnlm', ('LENOVO', 'ThinkPad X9-14 Gen 1', '21QA', 'x'), 'ish_lnlm_53c4ffad_a672a235.bin'),
            ('ThinkPad T14s 2-in-1 Gen 2', 'ptl', ('LENOVO', 'ThinkPad T14s 2-in-1 Gen 2', '21', 'x'), 'ish_ptl_53c4ffad_dedf6f76.bin'),
            ('a Dell with Lunar Lake', 'lnlm', ('Dell Inc.', 'XPS', 'XPS 13 9350', '0CDB'), 'ish_lnlm_39ceeaf8.bin'),
            ('an HP with Panther Lake', 'ptl', ('HP', 'x', 'y', 'z'), 'ish_ptl_12128606.bin'),
            ('another Lenovo: the general one', 'lnlm', ('LENOVO', 'Yoga', '83', 'x'), 'ish_lnlm.bin'),
            ('another maker: the general one', 'ptl', ('ASUS', 'x', 'y', 'z'), 'ish_ptl.bin')):
        got = next((name for name in names(chip, *words) if (ISH / name).is_file()), None)
        bad += got != want
        print('ok  ' if got == want else 'FAIL', what, '->', got)
    for driver in drivers:
        # the longest pattern is only there with the family
        good = b'intel/ish/ish_%s_%08x_%08x_%08x_%08x.bin\0' in driver.read_bytes()
        bad += not good
        print('ok  ' if good else 'FAIL', 'the driver looks for the product family:', driver.relative_to(ROOT / 'usb/modules/lib/modules').parts[0])
    print('SENSOR_FIRMWARE_NAMES_PASS' if not bad else f'{bad} failed')
    sys.exit(bool(bad))


if __name__ == '__main__':
    main()
