#!/bin/sh
# tools/make_berberis17.py on made-up systems. The volumes are made by mke2fs, so that our reader is not only tested against our own idea of
# ext4: with extents, with the old block tables, with small blocks. None of the files is Google's.   Prints MAKE_BERBERIS17_TEST_PASS.
set -u
cd "$(dirname "$0")/.."
PATH=$PATH:/sbin:/usr/sbin
command -v mke2fs > /dev/null || { echo "needs mke2fs (e2fsprogs)"; exit 1; }
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
exec python3 - "$T" <<'PY'
import hashlib, os, random, shutil, struct, subprocess, sys, tarfile, zipfile
sys.path.insert(0, 'tools')
import android_image, imgfs
T = sys.argv[1]; bad = 0; dice = random.Random(17)


def check(text, good):
    global bad
    bad += not good
    print(('ok   ' if good else 'FAIL ') + text)


def program(cpu, size=300):
    return b'\x7fELF\x02\x01\x01' + bytes(9) + struct.pack('<HHI', 3, cpu, 1) + dice.randbytes(size)


RUNNER = 'ndk_translation_program_runner_binfmt_misc_arm64'
# a library with holes, in so many pieces that the volume needs a tree of extents, and one that needs tables of tables
holes = program(183) + b''.join(bytes(8192) + dice.randbytes(4096) for _ in range(700))
want = {                                                    # name in the archive: (place in the system, content, mode)
    'lib64/libndk_translation.so': ('lib64/libndk_translation.so', program(62, 70000), 0o644),
    'lib64/libberberis_exec_region.so': ('lib64/libberberis_exec_region.so', program(62), 0o644),
    'bin/' + RUNNER: ('bin/' + RUNNER, program(62), 0o755),
    'bin_arm64/app_process64': ('bin/arm64/app_process64', program(183), 0o755),
    'bin_arm64/linker64': ('bin/arm64/linker64', program(183), 0o755),
    'etc/cpuinfo.arm64.txt': ('etc/berberis/cpuinfo.arm64.txt', b'processor\t: 0\nCPU part\t: 0x802\n', 0o644),
    'lib64_arm64/libc.so': ('lib64/arm64/libc.so', holes, 0o644),
    'lib64_arm64/libnative_bridge_vdso.so': ('lib64/arm64/libnative_bridge_vdso.so', program(183), 0o644),
    'lib64_arm64/libbig.so': ('lib64/arm64/libbig.so', dice.randbytes(5 << 20), 0o644),
}
for i in range(300):                                        # a folder of more than one block
    want['lib64_arm64/libnumber%03d.so' % i] = ('lib64/arm64/libnumber%03d.so' % i, b'%d' % i, 0o644)


def folder(name, **changes):
    """The system as a folder; changes: {archive name with _ for / and .: new content, or None to leave it out}"""
    root = os.path.join(T, name)
    for key, (place, data, _) in want.items():
        data = changes.get(key, data)
        path = os.path.join(root, 'system', place)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        if data is not None:
            with open(path, 'wb') as f:
                for at in range(0, len(data), 4096):        # holes stay holes
                    piece = data[at:at + 4096]
                    f.seek(at) if piece.count(0) == len(piece) else (f.seek(at), f.write(piece))
                f.truncate(len(data))
    open(os.path.join(root, 'system/lib64/arm64/empty.so'), 'wb').close()
    os.symlink('libc.so', os.path.join(root, 'system/lib64/arm64/link.so'))
    return root


def volume(root, *options):
    path = root + '.img'
    if os.path.exists(path):
        os.remove(path)
    subprocess.run(['mke2fs', '-q', '-t', 'ext4', *options, '-d', root, path, '48M'], check=True)
    return path


def run(*arguments):
    return subprocess.run([sys.executable, 'tools/make_berberis17.py', *arguments], capture_output=True, text=True)


def result(image, out):
    r = run('--input', image, '--output', out)
    if r.returncode:
        print(r.stderr)
        return {}
    with tarfile.open(out) as tar:
        return {m.name: (tar.extractfile(m).read(), m.mode) if m.isfile() and m.uid == m.gid == 0 else None for m in tar}


good = {name: (data, mode) for name, (_, data, mode) in want.items()}
root, out = folder('good'), os.path.join(T, 'out.tar.gz')
for text, options in (('extents', []), ('64-bit block numbers', ['-O', '64bit']), ('32-bit block numbers', ['-O', '^64bit']),
                      ('blocks of 1 KiB', ['-b', '1024']), ('the old block tables, blocks of 1 KiB', ['-O', '^extent,^64bit', '-b', '1024']),
                      ('the old block tables', ['-O', '^extent,^64bit'])):
    check(text + ': every file, right content and mode, nothing else', result(volume(root, *options), out) == good)

system = volume(root)
result(system, out); one = hashlib.sha256(open(out, 'rb').read()).digest()
os.remove(out); result(system, out)
check('the same files give the same archive', one == hashlib.sha256(open(out, 'rb').read()).digest())

# a whole disk with "super", system in two pieces with something else between, as in the emulator's system.img; then in a zip
MiB, size = 1 << 20, os.path.getsize(system)
disk_path = os.path.join(T, 'disk.img')
disk = imgfs.Disk(disk_path, 64 * MiB)
imgfs.write_gpt(disk, [('vbmeta', imgfs.LINUX_FS_TYPE, 2048, 2048), ('super', imgfs.LINUX_FS_TYPE, 4096, 58 * 2048)])
start, cut = 2 * MiB, 17 * MiB + 512
places = [(cut // 512, 0, 2048), ((size - cut) // 512, 0, 2048 + cut // 512 + 1000)]
geometry = bytearray(android_image.GEOMETRY.pack(0x616C4467, 52, bytes(32), 65536, 1, 4096))
geometry[8:40] = hashlib.sha256(geometry).digest()
tables = android_image.PARTITION.pack(b'system', 1, 0, 2, 0) + b''.join(android_image.EXTENT.pack(n, kind, at, 0) for n, kind, at in places)
rows = [(0, 1, 52), (52, 2, 24), (100, 0, 48), (100, 0, 64)]
length = 80 + 48
head = bytearray(android_image.HEADER.pack(0x414C5030, 10, 0, length, bytes(32), len(tables), hashlib.sha256(tables).digest())
                 + b''.join(android_image.TABLE.pack(*row) for row in rows))
head[12:44] = hashlib.sha256(head).digest()
disk.write(start + 4096, bytes(geometry)); disk.write(start + 12288, bytes(head) + tables)
with open(system, 'rb') as f:
    for sectors, _, at in places:
        disk.copy_from(start + at * 512, f, sectors * 512)
disk.close()
check('a whole disk with a super partition, system in two pieces', result(disk_path, out) == good)
with zipfile.ZipFile(os.path.join(T, 'emulator.zip'), 'w', zipfile.ZIP_DEFLATED, compresslevel=1) as archive:
    archive.write(disk_path, 'x86_64/system.img')
check('the same in a zip', result(os.path.join(T, 'emulator.zip'), out) == good)

os.remove(out)
for text, changes, says in (('no libc.so', {'lib64_arm64/libc.so': None}, 'libc.so'),
                            ('no program runner', {'bin/' + RUNNER: None}, RUNNER),
                            ('a PC library where an ARM one belongs', {'lib64_arm64/libc.so': program(62)}, 'libc.so is not'),
                            ('the translator for the wrong processor', {'lib64/libndk_translation.so': program(183)}, 'libndk_translation.so is not'),
                            ('an empty list of processors', {'etc/cpuinfo.arm64.txt': b''}, 'cpuinfo.arm64.txt is not')):
    r = run('--input', volume(folder('bad', **changes)), '--output', out)
    check('refused, and no archive: ' + text, r.returncode != 0 and says in r.stderr and 'Traceback' not in r.stderr
          and not [f for f in os.listdir(T) if f.startswith('out.tar.gz')])
    shutil.rmtree(os.path.join(T, 'bad'))
with open(os.path.join(T, 'junk'), 'wb') as f:
    f.write(dice.randbytes(1 << 16))
for text, image in (('not an image', 'junk'), ('no such file', 'nothing')):
    r = run('--input', os.path.join(T, image), '--output', out)
    check('refused without a crash: ' + text, r.returncode != 0 and 'Traceback' not in r.stderr and not os.path.exists(out))
r = run('--dry-run', '--output', out)
check('--dry-run only talks', r.returncode == 0 and not os.path.exists(out) and all(n in r.stdout for n in list(want)[:6]))
hook = open('usb/hook.sh').read()
check('hook.sh unpacks the same names', all(n.replace(RUNNER, '$_bb_run') in hook for n in list(want)[:7]))
if bad:
    sys.exit('%d failed' % bad)
print('MAKE_BERBERIS17_TEST_PASS')
PY
