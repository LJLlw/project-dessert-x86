#!/usr/bin/env python3
"""make_berberis17.py: pack your own berberis17.tar.gz from Google's Android 17 emulator (what it is for: docs/arm-translation.md).

  make_berberis17.py --download              fetch the emulator's system image from Google (more than 1 GB), then pack
  make_berberis17.py --input FILE            FILE: that .zip, its system.img, or an ext4 image of the system partition
  make_berberis17.py --dry-run               only say what would be read and packed

Needs nothing but Python 3.8. The files are Google's: the archive is for your own computer, not for passing on.
"""
import argparse
import gzip
import hashlib
import io
import os
import shutil
import struct
import sys
import tarfile
import tempfile
import urllib.request
import zipfile
from collections import namedtuple

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import android_image  # noqa: E402

EMULATOR = 'https://dl.google.com/android/repository/sys-img/google_apis/x86_64-37.0_r08.zip'
PC, ARM = 62, 183           # the processor an ELF file is for (e_machine)
FOLDER, FILE = 0x4000, 0x8000

# What goes in: name in the archive, places in Google's system where it may be, processor (None: a text), may be started.
# usb/hook.sh (dessert_berberis_stage) unpacks it and refuses an archive with a gap.
Item = namedtuple('Item', 'name places cpu program')
RUNNER = 'ndk_translation_program_runner_binfmt_misc_arm64'
ITEMS = [
    Item('lib64/libndk_translation.so', ['system/lib64/libndk_translation.so'], PC, False),
    Item('lib64/libberberis_exec_region.so', ['system/lib64/libberberis_exec_region.so'], PC, False),
    Item('bin/' + RUNNER, ['system/bin/' + RUNNER], PC, True),
    Item('bin_arm64/app_process64', ['system/bin/arm64/app_process64'], ARM, True),
    Item('bin_arm64/linker64', ['system/bin/arm64/linker64'], ARM, True),
    Item('etc/cpuinfo.arm64.txt', ['system/etc/berberis/cpuinfo.arm64.txt', 'system/etc/cpuinfo.arm64.txt'], None, False),
]
# and every ARM library of this folder; without these two nothing starts
LIBRARIES = ['system/lib64/arm64', 'system/lib64/berberis/arm64']
NEEDED = ['libc.so', 'libnative_bridge_vdso.so']


class Problem(Exception):
    pass


class Pieces:
    """A partition that lies in the file `f` in pieces (android_image.Extent), read as if it were in one."""

    def __init__(self, f, extents):
        self.f, self.extents = f, extents

    def read(self, at, size):
        out = b''
        for piece in self.extents:
            if at < piece.size and size:
                part = min(size, piece.size - at)
                if piece.offset is None:
                    out += bytes(part)
                else:
                    self.f.seek(piece.offset + at)
                    out += self.f.read(part)
                size -= part
                at = piece.size
            at -= piece.size
        if size:
            raise Problem('the image ends too early')
        return out


class Ext4:
    """Reads files and folders of an ext2, ext3 or ext4 volume. Layout: Documentation/filesystems/ext4 in the Linux kernel."""
    Node = namedtuple('Node', 'kind size flags map')
    EXTENTS, INLINE = 0x80000, 0x10000000

    def __init__(self, volume):
        self.volume = volume
        head = volume.read(1024, 1024)
        number = lambda form, at: struct.unpack_from('<' + form, head, at)[0]
        if number('H', 56) != 0xEF53:
            raise Problem('the system partition is not ext4')
        self.block = 1024 << number('I', 24)
        self.per_group = number('I', 40)
        self.node_size = number('H', 88) if number('I', 76) else 128        # fixed in the first revision
        self.wide = number('I', 96) & 0x80 and number('H', 254) >= 64       # 64-bit block numbers
        self.group_size = number('H', 254) if number('I', 96) & 0x80 else 32
        self.groups = (number('I', 20) + 1) * self.block                    # right behind the superblock's own block

    def node(self, number):
        group, place = divmod(number - 1, self.per_group)
        entry = self.volume.read(self.groups + group * self.group_size, self.group_size)
        table = struct.unpack_from('<I', entry, 8)[0]
        if self.wide:
            table += struct.unpack_from('<I', entry, 40)[0] << 32
        raw = self.volume.read(table * self.block + place * self.node_size, 128)
        mode, _, low = struct.unpack_from('<HHI', raw)
        kind = mode & 0xF000
        high = struct.unpack_from('<I', raw, 108)[0] if kind == FILE else 0
        return self.Node(kind, low + (high << 32), struct.unpack_from('<I', raw, 32)[0], raw[40:100])

    def _runs(self, tree):
        """(first block in the file, blocks, first block on the volume) of an extent tree; what is not named reads as zeros."""
        magic, count, _, depth = struct.unpack_from('<4H', tree)
        if magic != 0xF30A:
            raise Problem('damaged file system (extent tree)')
        for at in range(12, 12 + 12 * count, 12):
            if depth:
                _, low, high = struct.unpack_from('<IIH', tree, at)
                yield from self._runs(self.volume.read((low + (high << 32)) * self.block, self.block))
            else:
                first, blocks, high, low = struct.unpack_from('<IHHI', tree, at)
                if blocks <= 32768:         # more: set aside, but never written
                    yield first, blocks, low + (high << 32)

    def _old_runs(self, table):
        """The same for the older block table: 12 blocks, then tables of blocks, one, two and three deep."""
        span = self.block // 4

        def walk(block, depth, first):
            if not block:
                return
            if not depth:
                yield first, 1, block
                return
            for i, below in enumerate(struct.unpack('<%dI' % span, self.volume.read(block * self.block, self.block))):
                yield from walk(below, depth - 1, first + i * span ** (depth - 1))

        first = 0
        for i, block in enumerate(struct.unpack('<15I', table)):
            depth = max(0, i - 11)
            yield from walk(block, depth, first)
            first += span ** depth

    def content(self, node):
        if node.flags & self.INLINE:
            raise Problem('files inside inodes (inline_data) are not supported')
        data = bytearray(node.size)
        for first, blocks, block in (self._runs if node.flags & self.EXTENTS else self._old_runs)(node.map):
            at = first * self.block
            size = min(blocks * self.block, node.size - at)
            if size > 0:
                data[at:at + size] = self.volume.read(block * self.block, size)
        return bytes(data)

    def folder(self, node):
        """{name: inode number}"""
        data, at, found = self.content(node), 0, {}
        while at < len(data):
            number, step, length = struct.unpack_from('<IHB', data, at)
            if step < 8:
                raise Problem('damaged file system (folder)')
            if number:
                found[data[at + 8:at + 8 + length].decode('utf-8', 'surrogateescape')] = number
            at += step
        return found

    def find(self, path, kind):
        """The node of that path, or None if there is no such thing, or it is something else (a link, too)."""
        node = self.node(2)
        for name in path.split('/'):
            number = self.folder(node).get(name) if node.kind == FOLDER else None
            if number is None:
                return None
            node = self.node(number)
        return node if node.kind == kind else None


def check(data, cpu, what):
    if cpu is None:
        good = b'processor' in data
    else:
        good = data[:5] == b'\x7fELF\x02' and data[18:20] == struct.pack('<H', cpu)
    if not good:
        raise Problem('%s is not what it should be (%s)' % (what, {PC: 'a 64-bit PC program', ARM: 'a 64-bit ARM program'}.get(cpu, 'a list of processors')))


def collect(system):
    """[(name in the archive, content, may be started)], all of it there and checked."""
    def first(places, kind):
        for path in places:
            node = system.find(path, kind)
            if node:
                return path, node
        raise Problem('not in this image: ' + ' or '.join(places))

    files = []
    for item in ITEMS:
        path, node = first(item.places, FILE)
        data = system.content(node)
        check(data, item.cpu, path)
        files.append((item.name, data, item.program))
    path, node = first(LIBRARIES, FOLDER)
    for name, number in sorted(system.folder(node).items()):
        library = system.node(number)
        if library.kind == FILE and library.size:
            data = system.content(library)
            if name in NEEDED:
                check(data, ARM, path + '/' + name)
            files.append(('lib64_arm64/' + name, data, False))
    for name in NEEDED:
        if 'lib64_arm64/' + name not in [f[0] for f in files]:
            raise Problem('not in this image: %s/%s' % (path, name))
    return files


def pack(files, output):
    """No dates and no names of users in it: the same files give the same archive. A half-written one never gets the real name."""
    part = output + '.part'
    try:
        with open(part, 'wb') as raw, gzip.GzipFile('', 'wb', 9, raw, mtime=0) as packed, \
                tarfile.open(fileobj=packed, mode='w', format=tarfile.USTAR_FORMAT) as tar:
            for name, data, program in files:
                entry = tarfile.TarInfo(name)
                entry.size, entry.mode = len(data), 0o755 if program else 0o644
                entry.uname = entry.gname = 'root'
                tar.addfile(entry, io.BytesIO(data))
        os.replace(part, output)
    finally:
        if os.path.exists(part):
            os.remove(part)


def read_system(f):
    """The Ext4 of an open image: a whole disk with a "super" partition, or the system partition alone."""
    f.seek(512)
    if f.read(8) != b'EFI PART':
        return Ext4(Pieces(f, [android_image.Extent(0, f.seek(0, os.SEEK_END))]))
    partitions = android_image.open_super(f).partitions
    for name in ('system', 'system_a'):
        if partitions.get(name):
            return Ext4(Pieces(f, partitions[name]))
    raise Problem('no system partition on this disk image')


def download(url, path):
    print('downloading ' + url)
    with urllib.request.urlopen(url) as source, open(path, 'wb') as out:
        size, done, told = int(source.headers.get('Content-Length') or 0), 0, 0
        for data in iter(lambda: source.read(4 << 20), b''):
            out.write(data)
            done += len(data)
            if size and done * 10 // size > told:
                told = done * 10 // size
                print('  %d of %d MB' % (done // 10**6, size // 10**6), flush=True)
    if size and done != size:
        raise Problem('the download broke off')


def unzip_system(path, folder):
    with zipfile.ZipFile(path) as archive:
        images = [name for name in archive.namelist() if name.split('/')[-1] == 'system.img']
        if not images:
            raise Problem('no system.img in ' + path)
        print('unpacking ' + images[0], flush=True)
        image = os.path.join(folder, 'system.img')
        with archive.open(images[0]) as source, open(image, 'wb') as out:
            shutil.copyfileobj(source, out, 4 << 20)
    return image


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--download', action='store_true')
    ap.add_argument('--input', metavar='FILE')
    ap.add_argument('--url', default=EMULATOR, help='another address for --download')
    ap.add_argument('--output', metavar='FILE', default='berberis17.tar.gz')
    ap.add_argument('--dry-run', action='store_true')
    a = ap.parse_args()
    if a.download and a.input:
        ap.error('--download or --input, not both')
    if a.dry_run:
        print('from %s to %s:' % (a.input or a.url, a.output))
        for item in ITEMS:
            print('  %-60s from %s' % (item.name, ' or '.join(item.places)))
        print('  %-60s from %s' % ('lib64_arm64/*', ' or '.join(LIBRARIES)))
        return
    if not (a.download or a.input):
        ap.error('--download or --input FILE?')

    with tempfile.TemporaryDirectory(prefix='berberis17-') as folder:
        image = a.input
        if a.download:
            image = os.path.join(folder, 'emulator.zip')
            download(a.url, image)
        if zipfile.is_zipfile(image):
            image = unzip_system(image, folder)
        with open(image, 'rb') as f:
            files = collect(read_system(f))
    pack(files, a.output)
    with open(a.output, 'rb') as f:
        digest = hashlib.sha256(f.read()).hexdigest()
    print('%s: %d files, %.1f MB, sha256 %s' % (a.output, len(files), os.path.getsize(a.output) / 1e6, digest))
    print('Put it into the dessert folder of the stick, or of the DESSERTSYS partition, and restart.')


if __name__ == '__main__':
    try:
        main()
    except (Problem, android_image.ImageError, OSError) as e:
        raise SystemExit('make_berberis17.py: %s' % e)
