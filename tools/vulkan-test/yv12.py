#!/usr/bin/env python3
"""yv12.py [--kernel BZIMAGE] -- the layout of YV12 video frames from Google's allocator on Intel graphics (yv12_layout.c).

Builds the drawing test (yv12_test.cpp) too, which tools/qemu_selinux_test.py runs in the whole system: build(FOLDER).
Needs docker, Google's images (android_guest.py), and the NDK in the docker volume dessert-swsr (tools/radv-android/build.sh).
"""
import argparse
import pathlib
import subprocess
import sys
import tempfile

HERE = pathlib.Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))
import android_guest  # noqa: E402
import guest  # noqa: E402

# one chip of each start code: Skylake, Kaby Lake, Comet Lake, Ice Lake, Tiger Lake, Alder Lake, Raptor Lake, Meteor Lake
CHIPS = '1916', '5916', '9b41', '8a52', '9a49', '46a6', 'a7a0', '7d55'
BUILD = r'''
export DEBIAN_FRONTEND=noninteractive
apt-get update -qq; apt-get install -y -qq --no-install-recommends glslang-tools > /dev/null
glslangValidator -V /here/yv12.comp -o /out/yv12.spv > /dev/null
set -- /w/android-ndk-r*/toolchains/llvm/prebuilt/linux-x86_64/bin
$1/x86_64-linux-android34-clang++ -std=c++20 -O1 -Wall -Wextra -Wno-missing-field-initializers \
  -s -static-libstdc++ /here/yv12_test.cpp -lvulkan -lnativewindow -o /out/yv12_test
$1/x86_64-linux-android34-clang -O1 -Wall -Wextra -rdynamic /here/yv12_layout.c -o /out/yv12_layout
chown OWNER /out/yv12*
'''


def build(folder):
    folder = pathlib.Path(folder).resolve()
    owner = f'{folder.stat().st_uid}:{folder.stat().st_gid}'
    subprocess.run(['docker', 'run', '--rm', '--platform', 'linux/amd64', '-v', 'dessert-swsr:/w:ro', '-v', f'{HERE}:/here:ro',
                    '-v', f'{folder}:/out', 'debian:trixie-slim', 'sh', '-ec', BUILD.replace('OWNER', owner)], check=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--kernel', type=pathlib.Path, default=guest.KERNEL)
    args = parser.parse_args()
    check = guest.Checks()
    (guest.ROOT / 'build').mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(prefix='yv12-', dir=guest.ROOT / 'build') as work:
        build(work)
        text = android_guest.run(work, {'yv12_layout': (pathlib.Path(work) / 'yv12_layout').read_bytes()},
                                 f'android /mnt/yv12_layout /vendor/lib64/libgbm.so {" ".join(CHIPS)}; echo "result: $?"',
                                 kernel=args.kernel, kvm=True, seconds=200)
    print(text[-9000:])
    check('LAYOUT RIGHT\nresult: 0' in text, "YV12 frames have Android's layout on Intel graphics")
    check.finish('YV12_TEST')


if __name__ == '__main__':
    main()
