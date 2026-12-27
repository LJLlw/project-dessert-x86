#!/bin/sh
# fetch_chromebook_firmware.sh [RECOVERY_ZIP]: usb/firmware/intel/drallion_ish.bin, the program of the sensor chip (Intel ISH) in the
# Dell Latitude 7410 Chromebook. Without it that laptop has no motion sensors: no auto-rotation. linux-firmware does not have the file;
# it is Google's, and comes from Google's own recovery image for this Chromebook (1.88 GB to download, 5 GB of temporary space).
# Never commit it: usb/firmware/intel is ignored by git. Needs curl, python3, sfdisk and debugfs.
set -eu
ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
NAME=chromeos_16868.39.0_drallion_recovery_stable-channel_DrallionMPKeys-v10.bin
ZIP_SHA1=6c66af4f9ae1b2ede1d25234e79d4597e5123a7e    # of the zip, from Google's list (recovery2.json)
FILE_SHA256=2a70cb304fd0abe6f217675858be17edffef2ca24b8912ea299b2eab0a66b98d
PATH=$PATH:/usr/sbin:/sbin
T=$(mktemp -d "${TMPDIR:-/var/tmp}/chromebook.XXXXXX"); trap 'rm -rf "$T"' EXIT
ZIP=${1:-}
if [ -z "$ZIP" ]; then ZIP=$T/r.zip; curl -fL -o "$ZIP" "https://dl.google.com/dl/edgedl/chromeos/recovery/$NAME.zip"; fi
[ "$(sha1sum < "$ZIP" | cut -d' ' -f1)" = "$ZIP_SHA1" ] || { echo "$ZIP is not the recovery image we know (SHA-1)" >&2; exit 1; }
python3 -m zipfile -e "$ZIP" "$T"
# ROOT-A, the system, is partition 3
AT=$(sfdisk -d "$T/$NAME" | sed -n 's/^[^ ]*3 : start= *\([0-9]*\),.*/\1/p')
[ -n "$AT" ] || { echo "no third partition in $NAME" >&2; exit 1; }
debugfs -R "dump /lib/firmware/intel/drallion_ish.bin $T/ish.bin" "$T/$NAME?offset=$((AT * 512))" 2>/dev/null
[ "$(sha256sum < "$T/ish.bin" | cut -d' ' -f1)" = "$FILE_SHA256" ] || { echo "drallion_ish.bin is not the file we know (SHA-256)" >&2; exit 1; }
mkdir -p "$ROOT/usb/firmware/intel"
cp "$T/ish.bin" "$ROOT/usb/firmware/intel/drallion_ish.bin"
echo "usb/firmware/intel/drallion_ish.bin: $(wc -c < "$T/ish.bin") bytes"
