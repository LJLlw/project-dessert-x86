#!/usr/bin/env python3
"""run_installer_boot_entry.py KERNEL [--keep DIR] -- the entry usb/install.sh makes in the computer's own boot menu, with real UEFI firmware (OVMF).

  1. next to Windows  -> one entry for EFI/dessert86/BOOTX64.EFI, after everything that was there; only the next start is ours (BootNext)
  2. start, no stick  -> the firmware starts it: stage0 writes its log on the disk; BootNext is used up, the order as it was
  3. whole disk       -> the entry of 1. is gone with its partition, the new one is first
  4. start, no stick  -> as in 2.
Prints INSTALLER_BOOT_ENTRY_PASS. Needs what installer_qemu.py needs, OVMF and virt-fw-vars: the image dessert-secureboot has all of it."""
import json, os, pathlib, re, shutil, struct, subprocess, sys, time
import installer_qemu as t
from installer_qemu import ESP_GUID, GIB, MIB, MSDATA_GUID, check, make_stick, qemu, run

args = sys.argv[1:]; keep = None
if '--keep' in args:
    i = args.index('--keep'); keep = args[i + 1]; del args[i:i + 2]
work = t.setup('boot-entry', args[0], keep)
SERIAL, TITLE = 'NVME-ENTRY-1', 'Googlebook OS (Project Dessert x86)'
OVMF = pathlib.Path('/usr/share/OVMF')
nvram, disk, stick = work / 'vars.fd', work / 'nvme.raw', work / 'stick.img'
shutil.copy(OVMF / 'OVMF_VARS_4M.fd', nvram)
machine = ['-drive', f'if=pflash,format=raw,unit=0,readonly=on,file={OVMF}/OVMF_CODE_4M.fd', '-drive', f'if=pflash,format=raw,unit=1,file={nvram}',
           *t.nvme(disk, SERIAL)]

def menu():
    """(order [number], next number or None, {number: (title, file, partition id)}) from the firmware's memory."""
    out = work / 'vars.json'; out.unlink(missing_ok=True)
    r = run(['virt-fw-vars', '-i', str(nvram), '--output-json', str(out)])
    if not out.exists(): sys.exit('virt-fw-vars: ' + r.stderr)
    data = {v['name']: bytes.fromhex(v['data']) for v in json.loads(out.read_text())['variables']}
    numbers = lambda b: [f'{n:04X}' for n, in struct.iter_unpack('<H', b)]
    entries = {}
    for name, b in data.items():
        if not re.fullmatch('Boot[0-9A-F]{4}', name): continue
        end = 6
        while b[end:end + 2] != b'\0\0': end += 2
        path, file, part = b[end + 2:end + 2 + struct.unpack_from('<H', b, 4)[0]], '', ''
        while len(path) >= 4:
            kind, sub, size = struct.unpack_from('<BBH', path)
            if size < 4: break
            if (kind, sub) == (4, 1): part = path[24:40].hex()
            if (kind, sub) == (4, 4): file = path[4:size].decode('utf-16-le').rstrip('\0')
            path = path[size:]
        entries[name[4:]] = b[6:end].decode('utf-16-le'), file, part
    return numbers(data.get('BootOrder', b'')), (numbers(data['BootNext'])[0] if data.get('BootNext') else None), entries

def ours(entries): return [n for n, e in entries.items() if e[0] == TITLE]

def windows_disk():
    folder, image = work / 'windows', work / 'esp.fat'
    os.makedirs(folder / 'EFI/Microsoft/Boot', exist_ok=True)
    (folder / 'EFI/Microsoft/Boot/bootmgfw.efi').write_bytes(os.urandom(9000))
    t.make_fat('SYSTEM', 200, folder, image)
    data, free = 201 * MIB, 201 * MIB + GIB
    disk.write_bytes(b''); os.truncate(disk, 32 * GIB)
    with open(disk, 'r+b') as f:
        f.seek(MIB); f.write(image.read_bytes())
        t.write_gpt(f, 32 * GIB, [(ESP_GUID, 'EFI system partition', MIB // 512, data // 512 - 1), (MSDATA_GUID, 'Basic data partition', data // 512, free // 512 - 1)])

def logs():
    at = {p[0]: p[1] for p in t.gpt(disk) or []}.get('DESSERTSYS')
    return set(re.findall(r'boot-\d+', run(['mdir', '-b', '-i', f'{disk}@@{at}', '::dessert/logs']).stdout)) if at else set()

def start_alone(what):
    """The computer as it is, no stick and no kernel given to QEMU: what starts is what the firmware chooses."""
    before, until = logs(), time.time() + 150
    computer = subprocess.Popen(['qemu-system-x86_64', '-machine', 'q35,accel=kvm:tcg', '-cpu', 'Skylake-Client', '-m', '2048', '-smp', '2', '-display', 'none',
                                 '-no-reboot', '-nic', 'none', *machine], stdin=subprocess.DEVNULL)
    while time.time() < until and computer.poll() is None and not logs() - before: time.sleep(2)
    new = logs() - before
    time.sleep(3); computer.terminate(); computer.wait()
    check(bool(new), f'{what}: the firmware starts it from the disk ({" ".join(new) or "no log on the disk"})')

def install(cfg, label):
    make_stick(stick, 'MODE=install\nLOAD_I915=0\n' + cfg)
    txt, ok = qemu(stick, machine, SERIAL, r'Restarting\. Remove the USB stick', 1500, label, [disk])
    check(ok and "Added to the computer's boot menu" in txt, f'{label}: installed, and says that it is in the boot menu')
    check('run Setup-Boot-Menu.bat' not in txt, f'{label}: does not send anybody to Setup-Boot-Menu.bat')

print('== 1. next to Windows', flush=True)
windows_disk()
install('DESSERT_INSTALL_MODE=dualboot\n', 'dualboot')
order, following, entries = menu()
print('   ', order, 'next', following, {n: e[:2] for n, e in entries.items()}, flush=True)
mine = ours(entries)
check(len(mine) == 1 and entries[mine[0]][1] == r'\EFI\dessert86\BOOTX64.EFI', f'one entry of ours, for EFI/dessert86: {mine}')
check(len(order) > 1 and order[-1:] == mine, 'the others stay in front of it')
check([following] == mine, 'the next start is ours')

print('== 2. start without the stick', flush=True)
start_alone('next to Windows')
after = menu()
check(after[1] is None, 'only that one start: BootNext is gone')
check(ours(after[2]) == mine and after[0][:1] != mine, 'and the first choice is still not ours')

print('== 3. whole disk, over it', flush=True)
install('DESSERT_INSTALL_MODE=clean\nACTION=install\n', 'clean')
order, following, entries = menu()
print('   ', order, 'next', following, {n: e[:2] for n, e in entries.items()}, flush=True)
new = ours(entries)
check(len(new) == 1 and entries[new[0]][1] == r'\EFI\BOOT\BOOTX64.EFI', f'one entry of ours, for EFI/BOOT: {new}')
check(bool(new) and entries[new[0]][2] != after[2].get(mine[0] if mine else '', ('', '', ''))[2], 'for the new partition')
check(order[:1] == new and following is None, 'it is the first choice')

print('== 4. start without the stick', flush=True)
start_alone('whole disk')
t.finish('INSTALLER_BOOT_ENTRY_PASS', keep)
