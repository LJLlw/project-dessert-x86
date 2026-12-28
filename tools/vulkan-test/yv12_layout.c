/* Which layout does Google's allocator (vendor/lib64/libgbm.so, the same code as in its gralloc) give a YV12 video frame on Intel graphics?
 * The answers of the kernel's i915 driver are made up here, so no Intel graphics are needed. Vulkan (yv12_test.cpp) needs a real chip.
 *   yv12_layout LIBGBM PCI_ID...
 */
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <unistd.h>

#define NR(request) ((request) & 0xff)
static int chip, drm = -1, handles;
static uint64_t last_size;

struct version { int major, minor, patch; size_t name_len; char *name; size_t date_len; char *date; size_t desc_len; char *desc; };
struct getparam { int32_t param; int *value; };
struct create { uint64_t size; uint32_t handle, pad; };
struct prime { uint32_t handle, flags; int32_t fd; };

static void text(char *to, size_t *len, const char *from) {
    if (to && *len) memcpy(to, from, *len < strlen(from) ? *len : strlen(from));
    *len = strlen(from);
}

__attribute__((visibility("default"))) int ioctl(int fd, int request, ...) {
    va_list args; va_start(args, request); void *arg = va_arg(args, void *); va_end(args);
    if (fd != drm) return syscall(SYS_ioctl, fd, request, arg);
    switch (NR(request)) {
    case 0x00: { struct version *v = arg; v->major = 1; v->minor = 6; v->patch = 0;
                 text(v->name, &v->name_len, "i915"); text(v->date, &v->date_len, "0"); text(v->desc, &v->desc_len, "Intel"); return 0; }
    case 0x46: { struct getparam *g = arg; *g->value = g->param == 4 ? chip : 1; return 0; }          /* 4 = the chip's PCI id */
    case 0x5b: case 0x7b: { struct create *c = arg; last_size = c->size; c->handle = ++handles; return 0; }  /* GEM_CREATE, _EXT */
    case 0x2d: { struct prime *p = arg; p->fd = open("/dev/null", O_RDWR); return 0; }
    case 0x09: case 0x61: case 0x62: return 0;                                                        /* close, tiling */
    }
    printf("  ioctl %#x: refused\n", NR(request));
    errno = EINVAL;
    return -1;
}

int main(int argc, char **argv) {
    setvbuf(stdout, NULL, _IOLBF, 0);
    void *lib = dlopen(argv[1], RTLD_NOW);
    if (!lib) { printf("FAILED: %s\n", dlerror()); return 1; }
    void *(*open_device)(int) = dlsym(lib, "gbm_create_device");
    void *(*create)(void *, uint32_t, uint32_t, uint32_t, uint32_t) = dlsym(lib, "gbm_bo_create");
    uint32_t (*stride)(void *, size_t) = dlsym(lib, "gbm_bo_get_stride_for_plane");
    uint32_t (*offset)(void *, size_t) = dlsym(lib, "gbm_bo_get_offset");
    int (*planes)(void *) = dlsym(lib, "gbm_bo_get_plane_count");
    if (!open_device || !create || !stride || !offset || !planes) { printf("FAILED: a gbm function is missing\n"); return 1; }
    const uint32_t yv12 = '9' | '9' << 8 | '9' << 16 | (uint32_t)'7' << 24;                            /* DRM_FORMAT_YVU420_ANDROID */
    const uint32_t uses[] = {1 << 5, 1 << 5 | 1 << 4};                                                /* texture, texture + linear */
    const uint32_t size[][2] = {{426, 240}, {640, 480}, {854, 480}, {1280, 720}, {1920, 1080}};
    int bad = 0;
    drm = open("/dev/null", O_RDWR);
    for (int i = 2; i < argc; i++) {
        chip = strtol(argv[i], NULL, 16);
        void *device = open_device(drm);
        if (!device) { printf("%s: no device\n", argv[i]); bad++; continue; }
        for (int u = 0; u < 2; u++) for (int s = 0; s < 5; s++) {
            uint32_t w = size[s][0], h = size[s][1];
            void *bo = create(device, w, h, yv12, uses[u]);
            if (!bo) { printf("%s %ux%u use %#x: refused\n", argv[i], w, h, uses[u]); bad++; continue; }
            uint32_t y = stride(bo, 0), c = stride(bo, 1), c2 = stride(bo, 2);
            /* row lengths as Android wants them, planes inside the buffer and not over each other */
            int ok = planes(bo) == 3 && y >= w && y % 16 == 0 && c == (y / 2 + 15) / 16 * 16 && c2 == c && offset(bo, 1) >= y * h &&
                     offset(bo, 2) >= offset(bo, 1) + c * (h / 2) && offset(bo, 2) + c * (h / 2) <= last_size;
            printf("%s %ux%u use %#x: rows %u %u %u, at %u %u, %llu bytes: %s\n", argv[i], w, h, uses[u], y, c, c2, offset(bo, 1), offset(bo, 2),
                   (unsigned long long)last_size, ok ? "right" : "WRONG");
            bad += !ok;
        }
    }
    printf(bad ? "FAILED: %d\n" : "LAYOUT RIGHT\n", bad);
    return !!bad;
}
