#!/usr/bin/env python3
"""Make the patch that keeps Google's screen service running when a monitor comes or goes at the wrong moment (hook.sh dessert_hwc).

  patch_hwc_cleanup.py HWC3-SERVICE.DRM [OUTDIR] [--binary FILE]      (default usb/patched: hwc-cleanup.patch)

After every picture, DrmAtomicStateManager::CleanupPriorFrameResources throws away the objects of the picture before. It insists that there
is one, and ends the whole service otherwise: black screen, and Android's display starts again. On a Surface Laptop 3 whose dock kept
reconnecting that happened twice within a minute (report bf0a9932, "frame_objects_.size() > 1").

With nothing to throw away the rest of the function is still right: count the picture and forget its fence. So the code that reports the
failure becomes a jump there. All other pictures take the same path as before.

A patch is a small text file, not a copy of the program, like the one of tools/patch_vold_ntfs.py: "orig" and "new" are the sha256 before and
after, "at" a place in the file and the bytes for it.
"""
import hashlib
import os
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
# build 17068098. Addresses are places in the file here, the segment is mapped 1:1 (checked in main)
ORIG = '691171eadb61519abbe34c40796a03e8904f399ce66b5c944da04731679fb371'
CHECK = 0x26dbd         # cmpq $1,0xd8(%rbx) ; jbe FAILED        fewer than two pictures?
FAILED = 0x26f02        # the report, 31 bytes, reached only from there
COUNT = 0x26dd8         # incl 0xf4(%rbx)                        frames_tracked_++
FENCE = 0x26e61         # vpxor ... : from here last_present_fence_ is cleared, then the function returns
OLD = {CHECK: '4883bbd8000000010f8637010000', COUNT: 'ff83f4000000', FENCE: 'c5f9efc0', FAILED: '488d3d'}


def patched(data):
    """data with the change, or None when it is not the program this was made for"""
    if any(data[at:at + len(old) // 2].hex() != old for at, old in OLD.items()):
        return None
    count = bytes.fromhex(OLD[COUNT])
    jump = b'\xe9' + (FENCE - (FAILED + len(count) + 5)).to_bytes(4, 'little', signed=True)
    code = count + jump
    return data[:FAILED] + code + data[FAILED + len(code):]


def main():
    args = sys.argv[1:]
    binary = None
    if '--binary' in args:
        at = args.index('--binary')
        binary = args[at + 1]
        del args[at:at + 2]
    if not args:
        sys.exit(__doc__)
    data = open(args[0], 'rb').read()
    name = hashlib.sha256(data).hexdigest()
    new = patched(data)
    if new is None or name != ORIG:
        sys.exit('ERROR: %s is another build (sha256 %s): find the four places again' % (args[0], name))
    code = new[FAILED:FAILED + 11]
    out = args[1] if len(args) > 1 else os.path.join(ROOT, 'usb', 'patched')
    with open(os.path.join(out, 'hwc-cleanup.patch'), 'w', newline='\n') as f:
        f.write('# The screen service goes on when no older picture is left to clean up. Made by tools/patch_hwc_cleanup.py, do not edit. '
                'at OFFSET BYTES (octal)\n')
        f.write('orig %s\nnew %s\n' % (name, hashlib.sha256(new).hexdigest()))
        f.write('at %d %s\n' % (FAILED, ''.join('\\%03o' % byte for byte in code)))
    if binary:
        with open(binary, 'wb') as f:
            f.write(new)


if __name__ == '__main__':
    main()
