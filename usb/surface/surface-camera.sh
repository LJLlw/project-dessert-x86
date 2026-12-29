#!/system/bin/sh
# surface-camera.sh -- the front camera of laptops with Lunar or Panther Lake as a USB webcam (service dessert_camera in hook.sh), first made
# for the Surface Laptop 7 (Intel).
#
# surface-webcam develops the sensor's raw pictures and writes them to a v4l2loopback device, /dev/video42. Android's service for USB webcams
# only takes a camera that looks like one in /sys: a "device" of a USB interface with the driver uvcvideo, and the USB descriptors of the
# device, which say what picture sizes there are. A loopback device has neither, so a copy of its folder that has them is put over it.
#
# Tests: tools/test_surface_camera.sh, with ROOT as a made-up /.
DESSERT=${ROOT:-}/postinstall/dessert
LOOPBACK=${ROOT:-}/dev/video42
PROGRAM=$DESSERT/surface/surface-webcam
find=                                              # any other laptop: the program has to find the camera itself
model=$(cat ${ROOT:-}/sys/class/dmi/id/product_name 2>/dev/null)
case $model in
  'Latitude 7320 Detachable'|'Surface Pro 8')     # these have a program of their own: on the Latitude unless CAMERA=0, else with CAMERA_BRIDGE=1
    . ${ROOT:-}/postinstall/dessert/dessert.cfg
    # CAMERA_BRIDGE=0 says nothing on the Latitude: every dessert.cfg came with it, and updates keep that file
    case $model in Lat*) CAMERA_BRIDGE=${CAMERA:-1} ;; esac
    [ "${CAMERA_BRIDGE:-0}" = 1 ] && exec /system/bin/sh ${ROOT:-}/postinstall/dessert/installer/bin/ipu6-camera-bridge.sh "$1"
    exit 0;;
  *[Ss][Uu][Rr][Ff][Aa][Cc][Ee]*) ;;
  *)
    cat ${ROOT:-}/sys/bus/pci/devices/*/modalias 2>/dev/null | grep -qE '^pci:v00008086d0000(645D|B05D)' || exit 0
    case $([ -f $DESSERT/dessert.cfg ] && . $DESSERT/dessert.cfg; echo ${CAMERA_IPU7:-auto}) in      # in its own shell: the file has a CAMERA too
      0) exit 0;; turned) find="auto $LOOPBACK turned";; *) find="auto $LOOPBACK";;
    esac;;
esac
[ -d "$DESSERT/logs/boot-$1" ] && exec > "$DESSERT/logs/boot-$1/surface-camera.txt" 2>&1
[ -e ${ROOT:-}/dev/media0 ] || exit 0             # no camera interface, or its driver found no sensor
[ -z "$find" ] || $PROGRAM find || { echo "surface-camera: $model has no camera for this program"; exit 0; }
# Other Surfaces (Laptop Go, issue 255) have an ordinary USB webcam, which is a media device too. There this program would only add a second
# front camera that stays black.
case $find$model in
  auto*|*'7th Edition'*) ;;
  *) case $(readlink -f ${ROOT:-}/sys/class/video4linux/video0/device 2>/dev/null) in
       */usb[0-9]*) echo "surface-camera: $model has a USB webcam of its own, not started"; exit 0;;
     esac;;
esac

echo "surface-camera: $model, $(date)"

[ -e $LOOPBACK ] || insmod $DESSERT/kmod/v4l2loopback.ko video_nr=42 card_label="Surface Webcam" exclusive_caps=1
[ -e $LOOPBACK ] || { echo "surface-camera: no $LOOPBACK, v4l2loopback did not load"; exit 1; }
for device in ${ROOT:-}/dev/video* ${ROOT:-}/dev/media* ${ROOT:-}/dev/v4l-subdev*; do
  [ -e $device ] || continue
  chown cameraserver:camera $device; chmod 666 $device; chcon u:object_r:video_device:s0 $device
done

# usb/                    the USB device: descriptors
# usb/interface/          uevent, descriptors
# usb/interface/video42/  a copy of the real folder; device -> the interface
REAL=${ROOT:-}/sys/devices/virtual/video4linux/video42
USB=${ROOT:-}/data/local/tmp/fake_sys/usb
if [ -d $REAL ] && ! grep -q " /sys/devices/virtual/video4linux/video42 " ${ROOT:-}/proc/mounts; then
  mkdir -p $USB/interface/video42
  for file in $REAL/*; do [ -f $file ] && cat $file > $USB/interface/video42/${file##*/}; done 2>/dev/null
  ln -sfn $USB/interface $USB/interface/video42/device
  cp $DESSERT/surface/fake_uvc_desc.bin $USB/descriptors
  cp $DESSERT/surface/fake_uvc_desc.bin $USB/interface/descriptors
  cat > $USB/interface/uevent <<EOF
DRIVER=uvcvideo
PRODUCT=408/4052/100
TYPE=239/2/1
INTERFACE=14/1/0
MODALIAS=usb:v0408p4052d0100dcEFdsc02dp01ic0Eisc01ip00in00
EOF
  chmod -R a+rX ${USB%/*} ${USB%/fake_sys/*}
  mount -o bind $USB/interface/video42 $REAL || echo "surface-camera: cannot put the USB look over $REAL"
fi

if ! pidof surface-webcam > /dev/null; then
  nohup $PROGRAM ${find:-${ROOT:-}/dev/media0 ${ROOT:-}/dev/video0 $LOOPBACK} 2>&1 &
  sleep 1                                         # it has to write a first picture before anybody can read
fi

# Android looked for cameras before this one was there
killall -9 android.hardware.camera.provider-usb-service.android-desktop cameraserver 2>/dev/null
echo "surface-camera: started"
