#!/bin/sh
# The fingerprint service for Goodix 27c6:533c (XPS 13 9310).
#   build.sh          test it on this computer (needs a C compiler, OpenSSL's and zlib's headers)
#   build.sh android  build ../../usb/dessert_fp_533c (OUTPUT=...). Needs the Android NDK (NDK=..., by default the newest one of the Android
#                     SDK) and, from the Android system that it is for, libbinder_ndk.so and libcrypto.so (LIBS=..., see gatekeeper/README.md):
#                     the NDK's own lack what a system service needs.
set -eu
cd "$(dirname "$0")"
W=$(mktemp -d); trap 'rm -rf "$W"' EXIT
SOURCES="matcher.c $(find milan -name '*.c' ! -name debug-hooks.c | sort)"

compile() { # FILE...: with $CC and $FLAGS, all processors but one
  _all=$(getconf _NPROCESSORS_ONLN); [ "$_all" -lt 2 ] || _all=$((_all - 1))
  # shellcheck disable=SC2086
  printf '%s\n' "$@" | W=$W CC=$CC FLAGS="$FLAGS -Wall -Wextra -Wno-unused-parameter -I. -Iglib" \
    xargs -P "$_all" -I{} sh -c '$CC $FLAGS -c {} -o "$W/$(echo {} | tr / _).o"'
}

if [ "${1:-}" != android ]; then
  CC=${CC:-cc}; FLAGS="-std=gnu11 -O2 -g -DGM168SEC_HOST_TEST -fsanitize=address,undefined -fno-sanitize-recover=undefined"
  # shellcheck disable=SC2086
  compile test.c $SOURCES
  $CC -fsanitize=address,undefined -o "$W/test" "$W"/*.o -lssl -lcrypto -lz -lm
  "$W/test"
  exit
fi

NDK=${NDK:-$(ls -d "${ANDROID_HOME:-$HOME/Android/Sdk}"/ndk/* 2>/dev/null | sort -V | tail -n 1)}
LIBS=${LIBS:-../../gatekeeper/libs}; OUTPUT=${OUTPUT:-../../usb/dessert_fp_533c}
BIN=$NDK/toolchains/llvm/prebuilt/linux-x86_64/bin
[ -x "$BIN/clang" ] || { echo "no Android NDK (NDK=$NDK)" >&2; exit 1; }
for lib in libbinder_ndk.so libcrypto.so; do [ -s "$LIBS/$lib" ] || { echo "missing: $LIBS/$lib" >&2; exit 1; }; done
CC="$BIN/clang --target=x86_64-linux-android35"
FLAGS="-O2 -fPIE -fvisibility=hidden -fstack-protector-strong -ffreestanding -D_DEFAULT_SOURCE -D_POSIX_C_SOURCE=200809L"
# shellcheck disable=SC2086
compile dessert_fp_533c.c $SOURCES
cp "$LIBS/libbinder_ndk.so" "$LIBS/libcrypto.so" "$W/"
# It brings its own _start. compiler-rt has the counting of bits, which milan/ uses.
$CC -pie -nostdlib -Wl,-e,_start -Wl,--no-undefined -Wl,-z,noexecstack,-z,now,-z,relro -Wl,--hash-style=gnu -s -o "$W/service" "$W"/*.o \
  -L"$W" -lbinder_ndk -lcrypto -lc -ldl -llog -lz "$($CC -rtlib=compiler-rt -print-libgcc-file-name)"
"$BIN/llvm-readelf" -h "$W/service" | grep -q 'Type:.*DYN'
cp "$W/service" "$OUTPUT"; ls -l "$OUTPUT"
