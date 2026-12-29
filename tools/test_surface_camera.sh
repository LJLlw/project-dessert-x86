#!/bin/bash
[ -n "${BASH_VERSION:-}" ] || exec bash "$0" "$@"
# usb/surface/surface-camera.sh on a made-up Surface: folders instead of /sys, /dev and /data, and scripts instead of the commands.
#   tools/test_surface_camera.sh          (SHELL_UNDER_TEST=mksh for Android's kind of shell)
set -u
HERE=$(cd "$(dirname "$0")/.." && pwd)
SCRIPT=$HERE/usb/surface/surface-camera.sh
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
failed=0
is() { if [ "$2" = "$3" ]; then echo "PASS $1"; else echo "FAIL $1: '$2' instead of '$3'"; failed=1; fi; }

R=$T/root
D=$R/postinstall/dessert
V=$R/sys/devices/virtual/video4linux/video42
mkdir -p "$T/bin"; export T R
for name in insmod mount killall chown chcon nohup; do printf '#!/bin/sh\necho "%s $*" >> $T/calls\n' $name > "$T/bin/$name"; done
echo '[ -e $T/no-module ] || : > $R/dev/video42' >> "$T/bin/insmod"
printf '#!/bin/sh\n[ -e $T/running ]\n' > "$T/bin/pidof"
printf '#!/bin/sh\n:\n' > "$T/bin/sleep"
chmod +x "$T"/bin/*; export PATH=$T/bin:$PATH
new() { # new MODEL
  rm -rf "$R" "$T/calls" "$T/no-module" "$T/running"; : > "$T/calls"
  mkdir -p "$R"/{dev,proc,sys/class/dmi/id,data/local/tmp} "$D"/{surface,kmod,installer/bin} "$V"
  echo "$1" > "$R/sys/class/dmi/id/product_name"; : > "$R/proc/mounts"; : > "$D/dessert.cfg"
  : > "$R/dev/media0"; : > "$R/dev/video0"; : > "$R/dev/v4l-subdev0"
  echo "Surface Webcam" > "$V/name"; echo 81:42 > "$V/dev"
  cp "$HERE/usb/surface/fake_uvc_desc.bin" "$D/surface/"
}
go() { ROOT=$R ${SHELL_UNDER_TEST:-sh} "$SCRIPT" 7 > "$T/out" 2>&1; }
calls() { cut -d' ' -f1 "$T/calls" | sort -u | xargs; }

new "Latitude 7400"; go; is "another laptop: nothing happens" "$?$(cat "$T/calls" "$T/out")" 0
new "Surface Laptop, 7th Edition"; rm "$R/dev/media0"; go; is "no camera interface: nothing happens" "$?$(cat "$T/calls" "$T/out")" 0
new "Surface Pro 8"; go; is "Surface Pro 8: left to its own program, which is off" "$?$(cat "$T/calls" "$T/out")" 0
# /system/bin/sh is not here, so the shell that tries to start the program fails with 127 and names it
new "Latitude 7320 Detachable"; go; is "Latitude 7320: its own program starts" "$? $(cat "$T/calls") $(grep -c 'exec: /system/bin/sh' "$T/out")" "127  1"
echo CAMERA_BRIDGE=0 > "$D/dessert.cfg"; go; is "Latitude 7320 with the CAMERA_BRIDGE=0 of every dessert.cfg: starts too" "$?" 127
echo CAMERA=0 > "$D/dessert.cfg"; go; is "Latitude 7320, CAMERA=0: nothing" "$?$(cat "$T/calls" "$T/out")" 0

video0() { mkdir -p "$R/sys/devices/$1" "$R/sys/class/video4linux/video0"; ln -s "$R/sys/devices/$1" "$R/sys/class/video4linux/video0/device"; }
new "Surface Laptop Go"; video0 pci0000:00/0000:00:14.0/usb3/3-6/3-6:1.0; go
is "a Surface with an ordinary USB webcam (issue 255): not started" "$? $(calls) $(grep -c 'USB webcam of its own' "$T/out")" "0  1"
new "Surface Laptop, 7th Edition"; video0 pci0000:00/0000:00:14.0/usb3/3-6/3-6:1.0; go
is "Surface Laptop 7 with a USB webcam plugged in: started" "$? $(tail -1 "$T/out")" "0 surface-camera: started"
new "Surface Pro 9"; video0 pci0000:00/0000:00:05.0; go
is "another Surface whose camera is not on USB: started as before" "$? $(tail -1 "$T/out")" "0 surface-camera: started"

new "Surface Laptop, 7th Edition"; go
is "it ends well" "$? $(tail -1 "$T/out")" "0 surface-camera: started"
is "the loopback device" "$(grep insmod "$T/calls")" "insmod $D/kmod/v4l2loopback.ko video_nr=42 card_label=Surface Webcam exclusive_caps=1"
is "the devices belong to the camera service" "$(grep -c '^chown cameraserver:camera' "$T/calls") $(stat -c %a "$R/dev/video42")" "4 666"
set -- $(grep '^mount' "$T/calls"); from=${4:-none}
is "the copy is put over the real folder" "$2 $3 ${5:-}" "-o bind $V"
is "the copy says the same" "$(cat "$from/name" "$from/dev" | xargs)" "Surface Webcam 81:42"
# what Android's service for USB webcams follows: video42/device is the interface, its driver, and the descriptors there and above
is "it looks like a USB webcam" "$(grep DRIVER "$from/device/uevent")" DRIVER=uvcvideo
cmp -s "$from/device/descriptors" "$D/surface/fake_uvc_desc.bin" && cmp -s "$from/device/../descriptors" "$D/surface/fake_uvc_desc.bin"
is "with its descriptors" $? 0
is "the program is started" "$(grep '^nohup' "$T/calls")" "nohup $D/surface/surface-webcam $R/dev/media0 $R/dev/video0 $R/dev/video42"
is "the camera services start again, last" "$(tail -1 "$T/calls")" "killall -9 android.hardware.camera.provider-usb-service.android-desktop cameraserver"

# any other laptop with an IPU7
ipu7() { # ipu7 MODEL FOUND
  new "$1"; mkdir -p "$R/sys/bus/pci/devices/0000:00:05.0"; echo pci:v00008086d0000${3:-645D}sv00001028sd00000CB9bc04sc80i00 > "$R/sys/bus/pci/devices/0000:00:05.0/modalias"
  printf '#!/bin/sh\necho "program $*" >> $T/calls\nexit %s\n' $2 > "$D/surface/surface-webcam"; chmod +x "$D/surface/surface-webcam"
}
started() { grep '^nohup' "$T/calls" | sed "s#$R##g; s#.*/surface-webcam ##"; }
ipu7 "XPS 13 9350" 0; echo CAMERA=1 > "$D/dessert.cfg"; go
is "another laptop with Lunar Lake: the program looks first, then starts" "$? $(head -1 "$T/calls") $(started)" "0 program find auto /dev/video42"
is "and Android gets its webcam" "$(grep -c '^mount' "$T/calls") $(tail -1 "$T/calls" | cut -d' ' -f1)" "1 killall"
ipu7 "Panther Lake laptop" 0 B05D; echo CAMERA_IPU7=turned > "$D/dessert.cfg"; go
is "CAMERA_IPU7=turned" "$(started)" "auto /dev/video42 turned"
ipu7 "XPS 13 9350" 0; echo CAMERA_IPU7=0 > "$D/dessert.cfg"; go; is "CAMERA_IPU7=0: nothing" "$?$(cat "$T/calls" "$T/out")" 0
ipu7 "USB webcam only" 2; go; is "no sensor it knows: it says so, nothing starts" "$? $(calls) $(grep -c 'no camera for this program' "$T/out")" "0 program 1"
ipu7 "XPS 13 9350" 0; rm "$R/dev/media0"; go; is "no camera interface there: nothing" "$?$(cat "$T/calls" "$T/out")" 0
ipu7 "XPS 13 9350" 0; mkdir -p "$D/logs/boot-7"; go
is "the log is with the others of this boot" "$(cat "$T/out")$(tail -1 "$D/logs/boot-7/surface-camera.txt")" "surface-camera: started"

new "Surface Laptop, 7th Edition"; go
echo "x /sys/devices/virtual/video4linux/video42 ext4 rw 0 0" > "$R/proc/mounts"; : > "$T/running"; : > "$T/calls"; go
is "a second time: no second module, mount or program" "$(calls)" "chcon chown killall"

new "Surface Laptop, 7th Edition"; : > "$T/no-module"; go
is "no loopback device: it says so and stops" "$? $(grep -c 'did not load' "$T/out") $(calls)" "1 1 insmod"

[ $failed = 0 ] && echo SURFACE_CAMERA_TEST_PASS || echo SURFACE_CAMERA_TEST_FAIL
exit $failed
