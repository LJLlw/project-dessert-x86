# Helpers for 2-in-1 laptops with Intel's older cameras (IPU3)

These files are copied to the stick, and to the laptop's disk when it is installed, as `dessert/device/`. They were made for the Dell Latitude 5290
2-in-1. Other laptops of its time (6th to 8th gen Intel) with the same kind of camera can work too, if the kernel has a driver for the sensor.

| File | Does |
|---|---|
| `ipu3-camera.sh` | finds the cameras, helps drivers that started in the wrong order, and presents each camera to Android as a USB webcam |
| `ipu3-webcam` | takes the raw frames of one camera and makes the picture. Source: `kernel/ipu3cam`, built by `tools/build_camera_tools.sh` |
| `autorotate.sh`, `dessert-autorotate` | turns the screen with the laptop. Source: `kernel/dessert-autorotate.c` |
| `diag.sh` | writes down the state of cameras, rotation and tablet mode for a report, 75 seconds after the start |

## The cameras

Intel's picture processor in these laptops is not used, so `ipu3-webcam` does its work: colours, white balance, exposure, focus (for a camera with a
moving lens), sharpness and less noise in the dark. How is described in the source: `control.c` decides, `picture.c` calculates, `device.c` talks to the kernel.

- A camera is only on while an app uses it, and about two seconds longer.
- On the 5290 both cameras hang on one power chip, so only one can run at a time. The programs take turns by themselves.

## Settings in `dessert.cfg`

- `CAMERA=0`: no cameras. `CAMERA_FLICKER=50` or `60`: for lamps that flicker in the picture.
- `CAMERA_ROTATE_<sensor>=180`, `CAMERA_MIRROR_<sensor>=1`: for a picture that is upside down or mirrored; the sensor is for example `ov5670`.
- `AUTOROTATE=0`, `tablet` or `always`: when the screen turns. `AUTOROTATE_MAP`: for a screen that turns the wrong way.
- `TABLET_KEYBOARD=0`: no on-screen keyboard in tablet mode.

## When something does not work

Look into `dessert/logs/boot-N/` on the stick, or send a report from the Dessert Toolbox:

- `ipu3-camera.txt`: which cameras were found. None, and "No board-data found" in `kmsg.log`: the kernel does not know how this laptop powers them.
- `camera-front.txt`, `camera-rear.txt`: what each camera does while an app uses it. The `.ppm` files next to them are small sample pictures.
- `autorotate.txt`: why the screen turned, or did not. `tablet.txt`: everything `diag.sh` saw.

`ipu3-webcam --selftest` tests the program on any PC, without a camera.
