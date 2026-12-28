#!/usr/bin/env python3
"""patch_mesa_video.py: changes Mesa (in /w/mesa) for video decoding on AMD through Google's video service. build.sh runs it.

1. Google's service (cros-codecs, backend/vaapi/decoder.rs) opens a decoder of 16x16 before it knows the video, and one of the right size
   afterwards. Mesa refuses sizes below the smallest the card can do, and the service ends itself ("Could not create initial VAContext").
   Mesa only prepares the card for the first picture, so the placeholder never gets there. A real video that small does not either: Google's
   list (media_codecs_cros_codecs_codec2.xml) starts at 96x96.
2. We build Mesa for video alone, without the part that draws and computes. VP9 crashed there: Mesa clears the compression data of the
   memory for earlier pictures with that missing part. The video hardware is never told about that data, so nothing has to clear it.
3. The same memory is copied with the missing part when a VP9 video grows without a new decoder. Google's service makes a new decoder then,
   so this should not happen; if it does, the picture is refused and the service stays alive.
4. When it starts, the service has the driver make one picture and takes for granted that the pictures of Android's allocator are laid out
   the same way. Those are linear here. Mesa makes linear ones on VCN 1 (Raven, Picasso), and tiled ones on everything newer, where no video
   played at all (vaCreateSurfaces: allocation failed). So the driver makes linear ones everywhere. Its own memory for earlier pictures
   does not come from this function and stays tiled.
"""
import pathlib

GALLIUM = pathlib.Path('/w/mesa/src/gallium')
CHANGES = [
    ('frontends/va/context.c', '''      if (picture_width < min_supported_width || picture_height < min_supported_height ||
          picture_width > max_supported_width || picture_height > max_supported_height)
         return VA_STATUS_ERROR_RESOLUTION_NOT_SUPPORTED;
''', '''      bool placeholder = is_decode && picture_width == 16 && picture_height == 16;
      if (!placeholder &&
          (picture_width < min_supported_width || picture_height < min_supported_height ||
           picture_width > max_supported_width || picture_height > max_supported_height))
         return VA_STATUS_ERROR_RESOLUTION_NOT_SUPPORTED;
'''),
    ('drivers/radeonsi/si_texture.c', '''   /* Execute the clears. */
   if (num_clears) {
''', '''   /* Execute the clears. */
   if (num_clears && (sscreen->has_gfx_compute || !(surface->flags & RADEON_SURF_VIDEO_REFERENCE))) {
'''),
    ('drivers/radeonsi/mm/si_video_dec.c', '''      if (vid->dec->param.max_width < vid->base.width || vid->dec->param.max_height < vid->base.height) {
''', '''      if (vid->dec->param.max_width < vid->base.width || vid->dec->param.max_height < vid->base.height) {
         if (!((struct si_screen *)vid->screen)->has_gfx_compute)
            return -EINVAL;
'''),
    ('drivers/radeonsi/mm/si_video.c', '''   if (pipe->screen->resource_create_with_modifiers && !(vidbuf.bind & PIPE_BIND_LINEAR)) {
''', '''   vidbuf.bind |= PIPE_BIND_LINEAR;
   if (pipe->screen->resource_create_with_modifiers && !(vidbuf.bind & PIPE_BIND_LINEAR)) {
'''),
]
for name, old, new in CHANGES:
    text = (GALLIUM / name).read_text()
    if text.count(old) != 1:
        raise SystemExit(f'{name}: the place to change is not where it was')
    (GALLIUM / name).write_text(text.replace(old, new))
