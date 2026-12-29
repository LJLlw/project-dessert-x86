# For Microsoft Surface computers

This folder is `dessert/surface` on the stick and on an installed computer. `usb/hook.sh` starts three scripts from it at every start; on a
computer that is not meant they end by themselves.

**Touch screen and touchpad.** Many Surfaces send raw pictures of the fingers instead of positions. `iptsd` turns them into touches, and
`iptsd-run.sh` keeps it running with the right settings:

| Settings | For |
|---|---|
| `iptsd-surface-laptop-1.conf` | Laptop 1 |
| `iptsd-surface-laptop-3.conf` | Laptop 3 (Intel), Pro 7 |
| `iptsd-surface-pro-5.conf` | Pro 5, Pro 4 |
| `iptsd-surface-book.conf` | Book, Book 2 (13.5") |
| `iptsd-surface-book-2-15.conf` | Book 2 (15") |
| `iptsd-surface-laptop-studio-2.conf` | touchpad of the Laptop Studio 2 |
| `iptsd-surface-pro-8.conf` | touch screens behind Intel's touch controller that have no line of their own in `iptsd-run.sh` |
| `iptsd.conf` | the touchpad of the Laptop 7 (Intel), the touch screens of the Pro 8 and Pro 9 |

`Vendor_045e_Product_0c9f.idc` tells Android that the Laptop 7's new input device is a touchpad.

**Camera.** `surface-camera.sh` runs `surface-webcam`, which develops the pictures of the Laptop 7's front camera, and presents it to Android as
a USB webcam. It does the same for the front camera of every other laptop with Lunar or Panther Lake (`CAMERA_IPU7` in `dessert.cfg`). The `*fake_uvc_desc*.bin` files are the descriptions such a webcam would give of itself. Those that begin with `latitude` belong to
the Dell Latitude 7320, which uses the same trick.

**Sleep, lid and power profiles.** `sleep-guard.sh`; its first lines say what it does on which model.

## Programs

`tools/build_surface_tools.sh` makes all three. `iptsd`, `iptsd-check-device` and `surface-webcam` are in git, so that every image and update has them.
`surface-webcam` (source: `kernel/surface_webcam/`) is not.

`iptsd` is GPL-2.0-or-later. It comes from linux-surface; we use alex-lentz's version, which knows the Laptop 7. The build script names the exact
commit, and together with the patches in `tools/iptsd/` that is the complete source.

What we know about the Laptop 7's touchpad, its settings and the idea of `LiftGraceMs` come from nierdal
(linux-surface/linux-surface issue 1710).
