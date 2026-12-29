/* Plays a video file through one of Android's decoders and counts the pictures: codec_test DECODER FILE [screen].
 * "auto": the decoder Android picks. screen: into pictures for the graphics card, as an app does that shows the video. */
#include <dlfcn.h>
#include <fcntl.h>
#include <media/NdkMediaCodec.h>
#include <media/NdkImageReader.h>
#include <media/NdkMediaExtractor.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int shown;
static void picture(void *x, AImageReader *r) {
  AImage *i = 0;
  if (!AImageReader_acquireNextImage(r, &i) && i) { shown++; AImage_delete(i); }
}

int main(int c, char **v) {
  if (c < 3) return 2;
  /* the decoder's answers come over binder, which needs a thread; an app has them, a plain program does not */
  void *binder = dlopen("libbinder_ndk.so", RTLD_NOW);
  void (*threads)(void) = binder ? (void (*)(void))dlsym(binder, "ABinderProcess_startThreadPool") : 0;
  if (threads) threads();
  int fd = open(v[2], O_RDONLY); struct stat st;
  if (fd < 0 || fstat(fd, &st)) { puts("FAIL no file"); return 1; }
  AMediaExtractor *x = AMediaExtractor_new();
  if (AMediaExtractor_setDataSourceFd(x, fd, 0, st.st_size)) { puts("FAIL not a video"); return 1; }
  AMediaFormat *f = AMediaExtractor_getTrackFormat(x, 0);
  const char *mime = "";
  AMediaFormat_getString(f, AMEDIAFORMAT_KEY_MIME, &mime);
  AMediaExtractor_selectTrack(x, 0);
  AMediaCodec *d = strcmp(v[1], "auto") ? AMediaCodec_createCodecByName(v[1]) : AMediaCodec_createDecoderByType(mime);
  if (!d) { printf("FAIL no decoder %s for %s\n", v[1], mime); return 1; }
  char *name = 0; AMediaCodec_getName(d, &name);
  printf("%s: %s\n", mime, name ? name : "?");
  int screen = c > 3 && !strcmp(v[3], "screen"), w = 0, h = 0;
  AImageReader *r = 0; ANativeWindow *window = 0;
  if (screen) {
    AMediaFormat_getInt32(f, AMEDIAFORMAT_KEY_WIDTH, &w); AMediaFormat_getInt32(f, AMEDIAFORMAT_KEY_HEIGHT, &h);
    AImageReader_newWithUsage(w, h, AIMAGE_FORMAT_PRIVATE, AHARDWAREBUFFER_USAGE_GPU_SAMPLED_IMAGE, 4, &r);
    AImageReader_ImageListener l = {0, picture};
    AImageReader_setImageListener(r, &l);
    AImageReader_getWindow(r, &window);
  }
  media_status_t s = AMediaCodec_configure(d, f, window, NULL, 0);
  if (!s) s = AMediaCodec_start(d);
  if (s) { printf("FAIL start: %d\n", s); return 1; }
  int in = 0, out = 0, ended = 0, idle = 0;
  while (idle < 300) {
    if (!ended) {
      ssize_t i = AMediaCodec_dequeueInputBuffer(d, 0);
      if (i >= 0) {
        size_t cap; uint8_t *b = AMediaCodec_getInputBuffer(d, i, &cap);
        ssize_t n = AMediaExtractor_readSampleData(x, b, cap);
        if (n < 0) { ended = 1; AMediaCodec_queueInputBuffer(d, i, 0, 0, 0, AMEDIACODEC_BUFFER_FLAG_END_OF_STREAM); }
        else { AMediaCodec_queueInputBuffer(d, i, 0, n, AMediaExtractor_getSampleTime(x), 0); AMediaExtractor_advance(x); in++; }
      }
    }
    AMediaCodecBufferInfo info;
    ssize_t o = AMediaCodec_dequeueOutputBuffer(d, &info, 10000);
    if (o >= 0) {
      idle = 0;
      if (info.size > 0 || (screen && !(info.flags & AMEDIACODEC_BUFFER_FLAG_END_OF_STREAM))) out++;
      AMediaCodec_releaseOutputBuffer(d, o, screen);
      if (screen) usleep(15000);
      if (info.flags & AMEDIACODEC_BUFFER_FLAG_END_OF_STREAM) break;
    } else if (o == AMEDIACODEC_INFO_OUTPUT_FORMAT_CHANGED) {
      printf("format: %s\n", AMediaFormat_toString(AMediaCodec_getOutputFormat(d)));
    } else if (o != AMEDIACODEC_INFO_TRY_AGAIN_LATER && o != AMEDIACODEC_INFO_OUTPUT_BUFFERS_CHANGED) {
      printf("FAIL decoder error %zd after %d pictures\n", o, out); return 1;
    } else idle++;
  }
  AMediaCodec_stop(d); AMediaCodec_delete(d);
  if (screen) printf("shown: %d\n", shown);
  printf("%s %d of %d pictures\n", in && in == out ? "PLAYED" : "FAIL", out, in);
  return !(in && in == out);
}
