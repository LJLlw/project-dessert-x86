# Trying AMD video decoding without an AMD card

What we tested `radeonsi_drv_video.so` with (`VK=amd_video tools/radv-android/build.sh`). The card is pretended: every command is accepted and
nothing is decoded. That shows that the driver opens, that Google's service and it agree on the memory, and that nothing crashes or is
blocked. It does not show a right picture. Only a real card does.

- `pretend_card.patch`: for Mesa's own pretended card (`src/amd/drm-shim`, `-Dtools=drm-shim`), which has no video part. Pick a card with
  `AMDGPU_GPU_ID` and `DESSERT_VCN`: raven2 1.0, renoir 2.2, rembrandt 3.1, phoenix 4.0.
- `decode_test.c`: one H.264 picture into linear NV12 memory of any size, on the PC or in Android.
- `codec_test.c`: plays a file with one of Android's decoders and counts the pictures (`c2.cros-codecs.vaapi.vp9.decoder p.webm`).

In Android (QEMU) the allocator has to act as on AMD too: the kernel's `vkms` built with the driver name `amdgpu` and rows of 256 bytes, and
our `libminigbm_gralloc.amdgpu.so` with its `virtio_gpu` name made unusable. The pretended card is loaded into
`android.hardware.media.c2-cros-codecs-service` with `LD_PRELOAD`.

Found that way: the 16x16 decoder, the VP9 crash and the tiled pictures (`patch_mesa_video.py`), and four system calls (`hook.sh`).
