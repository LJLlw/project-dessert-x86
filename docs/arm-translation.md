# ARM app translators

Apps built only for ARM run through a translator. `NATIVE_BRIDGE` in `dessert.cfg` (Dessert Toolbox > Boot options > ARM app translator) picks it:

| | default on | notes |
|---|---|---|
| Houdini (Intel) | Intel | with `LIBNB=1` (default) its freezes in ARM64 games are fixed in memory |
| Berberis (Google) | AMD | Houdini does not start there without libnb |

## The missing JNI table

Build 17068098 has Berberis `16.0.0+prebuilt`, and two of its files do not fit together. `libndk_translation.so` attaches its versions of the JNI
functions to a table named `native_bridge_jni_trampolines` (415 places of 8 bytes) in the ARM64 library
`/system/lib64/berberis/arm64/libnative_bridge_vdso.so`. That file does not have the table, so every app with an ARM library that has a `JNI_OnLoad`
stopped: Settings search, Genshin Impact and others (`jni_trampolines.cc:319: CHECK failed: 0 != 0`, issue 117).

`usb/berberis_vdso.so` is a library of our own with the table, written from what the translator asks for; none of it is Google's code
(`tools/berberis-vdso/vdso.S`, `build.sh`). `hook.sh` (`dessert_berberis_vdso`) puts it over Google's while Berberis is the translator, but only
when the translator wants the table and Google's file lacks it. The log then says `Berberis got its missing JNI table`.

`python3 tools/berberis-vdso/test/run.py` starts Google's translator in a virtual computer, loads an ARM library and calls all 229 JNI functions
from it. With `--google` it uses Google's file and must end in the crash above.
`tools/qemu_arm_apps_test.py` does the same with an ARM-only app in the whole system, with and without our file.

## Your own Berberis (optional)

Google's emulator for Android 17 (`x86_64-37.0_r08.zip`) has a Berberis whose files do fit together. With it ARM64 games stopped crashing on an
ASUS ExpertBook P1403CVA (gbOS86 PR #172), and Settings search and ARM64 apps worked on AMD Ryzen. Since we have the table above, you normally do
not need it.

The files belong to Google, so they are never in this repository, in an image or in an update. You can pack them for your own computer, on Linux,
macOS or Windows, with Python 3.8 or newer:

```sh
python3 tools/make_berberis17.py --download                           # more than 1 GB, from Google
python3 tools/make_berberis17.py --input x86_64-37.0_r08.zip          # if you have it already
```

Put the `berberis17.tar.gz` that it writes into the `dessert/` folder of the stick. A live start uses it at once; installing or updating takes it
along. It only counts while Berberis is the translator: on Intel that needs `NATIVE_BRIDGE=ndk`.

What is in it:

```
lib64/libndk_translation.so
lib64/libberberis_exec_region.so
lib64_arm64/*.so                                        (goes to /system/lib64/berberis/arm64)
bin_arm64/app_process64  bin_arm64/linker64             (/system/bin/berberis/arm64 and /system/bin/arm64)
bin/ndk_translation_program_runner_binfmt_misc_arm64
etc/cpuinfo.arm64.txt                                   (its first CPU is repeated for every CPU of the laptop)
```

`hook.sh` (`dessert_berberis_stage`) also sets `ro.berberis.flags=accurate-sigsegv` and `berberis.mode=heavy-optimize`, as that PR does. All or
nothing: if a file is missing or a mount fails, the image's Berberis stays. The log says which: `hook: native bridge: Berberis from
dessert/berberis17.tar.gz ... in place` or `... NOT used (reason)`. To go back, delete the file. It needs up to 768 MB of memory while Android runs.

Tests: `tools/test_native_bridge.sh` and `tools/test_make_berberis17.sh`, both with made-up files.
