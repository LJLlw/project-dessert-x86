/* Decodes one H.264 picture the way Google's video service does (cros-codecs): through VA-API into a buffer from Android's allocator, that is
 * plain (linear) NV12 memory handed over as a dma-buf. Usage: decode_test DEVICE WIDTH HEIGHT PITCH CHROMA_OFFSET */
#define _GNU_SOURCE
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
#include <va/va.h>
#include <va/va_drm.h>
#include <va/va_drmcommon.h>
#define NV12 0x3231564e
#define R8 0x20203852
#define GR88 0x38385247
#define DO(call) do { VAStatus s_ = call; if (s_) { printf("FAIL %s: %s\n", #call, vaErrorStr(s_)); return 1; } } while (0)

static VASurfaceID surface(VADisplay d, int w, int h, int pitch, int chroma, int split) {
  VADRMPRIMESurfaceDescriptor desc = {.fourcc = NV12, .width = w, .height = h, .num_objects = 1, .num_layers = 1};
  int fd = memfd_create("picture", 0);
  desc.objects[0].size = chroma + pitch * ((h + 1) / 2);
  if (ftruncate(fd, desc.objects[0].size)) return VA_INVALID_ID;
  desc.objects[0].fd = fd;
  desc.objects[0].drm_format_modifier = 0;
  desc.layers[0].drm_format = NV12; desc.layers[0].num_planes = 2;
  desc.layers[0].pitch[0] = desc.layers[0].pitch[1] = pitch; desc.layers[0].offset[1] = chroma;
  VASurfaceAttrib a[2] = {
    {VASurfaceAttribMemoryType, VA_SURFACE_ATTRIB_SETTABLE, {VAGenericValueTypeInteger, {.i = VA_SURFACE_ATTRIB_MEM_TYPE_DRM_PRIME_2}}},
    {VASurfaceAttribExternalBufferDescriptor, VA_SURFACE_ATTRIB_SETTABLE, {VAGenericValueTypePointer, {.p = &desc}}}};
  VASurfaceID id;
  VAStatus s = vaCreateSurfaces(d, VA_RT_FORMAT_YUV420, w, h, &id, 1, a, 2);
  close(fd);
  if (s) { printf("FAIL vaCreateSurfaces: %s\n", vaErrorStr(s)); return VA_INVALID_ID; }
  (void)split;
  return id;
}

int main(int c, char **v) {
  if (c < 6) return 2;
  int w = atoi(v[2]), h = atoi(v[3]), pitch = atoi(v[4]), chroma = atoi(v[5]), major, minor;
  VADisplay d = vaGetDisplayDRM(open(v[1], O_RDWR));
  DO(vaInitialize(d, &major, &minor));
  VAConfigID config; VAContextID context;
  VAConfigAttrib rt = {VAConfigAttribRTFormat, VA_RT_FORMAT_YUV420};
  DO(vaCreateConfig(d, VAProfileH264Main, VAEntrypointVLD, &rt, 1, &config));
  VASurfaceID s = surface(d, w, h, pitch, chroma, 0);
  if (s == VA_INVALID_ID) return 1;
  VADRMPRIMESurfaceDescriptor back;
  DO(vaExportSurfaceHandle(d, s, VA_SURFACE_ATTRIB_MEM_TYPE_DRM_PRIME_2, VA_EXPORT_SURFACE_READ_ONLY | VA_EXPORT_SURFACE_SEPARATE_LAYERS, &back));
  printf("surface: modifier %llx, rows of %u and %u bytes, colour at %u\n", (unsigned long long)back.objects[0].drm_format_modifier,
         back.layers[0].pitch[0], back.layers[1].pitch[0], back.layers[1].offset[0]);
  if (back.objects[0].drm_format_modifier || back.layers[0].pitch[0] != (unsigned)pitch || back.layers[1].pitch[0] != (unsigned)pitch ||
      back.layers[1].offset[0] != (unsigned)chroma) { puts("FAIL the driver sees another layout than it was given"); return 1; }
  DO(vaCreateContext(d, config, w, h, VA_PROGRESSIVE, &s, 1, &context));
  VAPictureParameterBufferH264 p; memset(&p, 0, sizeof p);
  p.CurrPic.picture_id = s;
  for (int i = 0; i < 16; i++) { p.ReferenceFrames[i].picture_id = VA_INVALID_SURFACE; p.ReferenceFrames[i].flags = VA_PICTURE_H264_INVALID; }
  p.picture_width_in_mbs_minus1 = (w + 15) / 16 - 1; p.picture_height_in_mbs_minus1 = (h + 15) / 16 - 1;
  p.num_ref_frames = 1; p.seq_fields.bits.chroma_format_idc = 1; p.seq_fields.bits.frame_mbs_only_flag = 1;
  p.seq_fields.bits.direct_8x8_inference_flag = 1; p.pic_fields.bits.reference_pic_flag = 1;
  VAIQMatrixBufferH264 q; memset(&q, 16, sizeof q);
  VASliceParameterBufferH264 sl; memset(&sl, 0, sizeof sl);
  unsigned char data[64] = {0x65, 0x88, 0x84};
  sl.slice_data_size = sizeof data; sl.slice_type = 2;
  VABufferID b[4];
  DO(vaCreateBuffer(d, context, VAPictureParameterBufferType, sizeof p, 1, &p, &b[0]));
  DO(vaCreateBuffer(d, context, VAIQMatrixBufferType, sizeof q, 1, &q, &b[1]));
  DO(vaCreateBuffer(d, context, VASliceParameterBufferType, sizeof sl, 1, &sl, &b[2]));
  DO(vaCreateBuffer(d, context, VASliceDataBufferType, sizeof data, 1, data, &b[3]));
  for (int i = 0; i < 3; i++) {
    DO(vaBeginPicture(d, context, s));
    DO(vaRenderPicture(d, context, b, 4));
    DO(vaEndPicture(d, context));
    DO(vaSyncSurface(d, s));
  }
  DO(vaDestroyContext(d, context)); DO(vaDestroySurfaces(d, &s, 1)); DO(vaTerminate(d));
  puts("PASS decoded into memory from outside");
  return 0;
}
