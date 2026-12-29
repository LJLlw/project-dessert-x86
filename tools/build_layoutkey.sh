#!/bin/sh
# Build kernel/dessert_layoutkey/dessert-layoutkey.c (Alt+Shift or Ctrl+Shift switches the keyboard layout) against the kernel tree in the
# dessert-ksrc docker volume, strip it and sign it with that tree's module key. Rebuild after every kernel build (tools/build_kmods.sh does).
#   tools/build_layoutkey.sh [OUT.ko]      (default usb/kmod/dessert-layoutkey.ko)
set -eu
ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
OUT=${1:-$ROOT/usb/kmod/dessert-layoutkey.ko}
tar -C "$ROOT/kernel/dessert_layoutkey" -cf - dessert-layoutkey.c |
docker run --rm -i --network none -v ${DESSERT_KERNEL_VOLUME:-dessert-ksrc}:/build dessert-kbuild sh -c '
	set -e
	rm -rf /build/layoutkey && mkdir -p /build/layoutkey && cd /build/layoutkey && tar xf -
	echo "obj-m := dessert-layoutkey.o" > Kbuild
	C=$(ls -d /build/inputs/clang-r5849* | head -1)
	export PATH=$C/bin:$PATH LD_LIBRARY_PATH=$C/lib:${LD_LIBRARY_PATH:-}
	make -C /build/src O=/build/out ARCH=x86_64 LLVM=$C/bin/ CC=$C/bin/clang-22 M=/build/layoutkey modules >&2
	cp dessert-layoutkey.ko out.ko
	$C/bin/llvm-strip --strip-debug out.ko
	/build/out/scripts/sign-file sha1 /build/out/certs/signing_key.pem /build/out/certs/signing_key.x509 out.ko
'
docker run --rm -v ${DESSERT_KERNEL_VOLUME:-dessert-ksrc}:/build dessert-kbuild cat /build/layoutkey/out.ko > "$OUT.tmp"
mv "$OUT.tmp" "$OUT"
modinfo "$OUT" | grep -E '^(vermagic|depends|sig_key):' || true
sha256sum "$OUT"
