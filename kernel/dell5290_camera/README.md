# Cameras of the Dell Latitude 5290 2-in-1: the kernel's part

Without these patches Linux does not find the cameras of this laptop. Its firmware leaves out how they get power, and describes two things wrongly. `kernel/patch_tree.sh`
applies the patches in the order of the file `series`; the options they need are in `kernel/options.txt`.

**Where they come from:** [vitovt/dell-5290-camera-kernel](https://github.com/vitovt/dell-5290-camera-kernel), tried there on a real 5290 with Ubuntu, which builds on Thierry
Chatard's patches for the Latitude 5285. They change the kernel and are under its licence, GPL-2.0. `0105`, `0200` and `0905` are ours. `0001` and `0102` were moved a little,
so that they fit together with the Latitude 7320's changes (`kernel/isa_emu_patch/camera_7320.py`).

The laptop has a front camera (sensor OV5670) and, in some models, a rear one (OV8858, with the lens motor DW9714). One chip, the TPS68470, gives power and clock to both, and the
rear sensor is reached through that chip. This is why only one camera can run at a time.

| Patches | Why |
|---|---|
| `0100` | a wrong entry in the firmware blocks the bus of the rear camera |
| `0101`, `0902` | the firmware does not say that the front camera depends on the power chip: at the start, and again after sleep |
| `0001`, `0102` | which output of the power chip feeds what, and who gets its clock |
| `0103`, `0104`, `0105` | the kernel's camera bridge and driver learn to know the rear sensor, and wait until its connection is described |
| `0200`, `0201` | sleep: the lens motor cannot stop it, and the sensors are really off |
| `0900`, `0901` | the front sensor gets more time after it is switched on, and a second try |
| `0903`, `0904`, `0905` | after sleep the power chip has forgotten its settings: they are written again. Without this the picture is black |

The kernel only delivers raw frames. `kernel/ipu3cam` makes pictures of them, see [`usb/device/README.md`](../../usb/device/README.md).
