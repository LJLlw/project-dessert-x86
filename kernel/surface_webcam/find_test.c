// SPDX-License-Identifier: GPL-2.0
/* surface-webcam.c on made-up laptops it does not know: "find" and "auto"; run by test.sh. */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

static int fake_open(const char *name, int flags);
static int fake_stat(const char *name, struct stat *file);
static int fake_ioctl(int fd, unsigned long request, void *data);
static void *fake_mmap(void *at, size_t size, int prot, int flags, int fd, off_t offset);
static int fake_poll(struct pollfd *fds, nfds_t count, int ms);
static ssize_t fake_write(int fd, const void *data, size_t size);
static int fake_usleep(unsigned int us);
#define open fake_open
#define stat(name, file) fake_stat(name, file)
#define ioctl fake_ioctl
#define mmap fake_mmap
#define poll fake_poll
#define write fake_write
#define usleep fake_usleep
#define close(fd) ((void)(fd))
#define main webcam_main
#include "surface-webcam.c"
#undef main
#undef write

/*
 * Two media devices: 0 is a USB webcam, 1 the IPU7. There the back camera is on receiver 0 and the front camera on receiver 2, with a chip
 * between them. Parts 1..8, each with the device number (81, id); subdevs and videos are numbered the wrong way round.
 */
enum { BACK = 1, FRONT, GUARD, PORT0, PORT2, CAPTURE0, CAPTURE2A, CAPTURE2B, LAST = CAPTURE2B };
enum { USB = 100, IPU, LOOPBACK, PART = 200 };
static const char *const files[] = { [BACK] = "/dev/v4l-subdev4", [FRONT] = "/dev/v4l-subdev3", [GUARD] = "/dev/v4l-subdev2",
	[PORT0] = "/dev/v4l-subdev1", [PORT2] = "/dev/v4l-subdev0", [CAPTURE0] = "/dev/video9", [CAPTURE2A] = "/dev/video5", [CAPTURE2B] = "/dev/video6" };
static const struct { int from, out, to, in; uint32_t flags; } links[] = {
	{ BACK, 0, PORT0, 0, MEDIA_LNK_FL_ENABLED | MEDIA_LNK_FL_IMMUTABLE }, { FRONT, 0, GUARD, 0, MEDIA_LNK_FL_ENABLED | MEDIA_LNK_FL_IMMUTABLE },
	{ GUARD, 1, PORT2, 0, MEDIA_LNK_FL_ENABLED | MEDIA_LNK_FL_IMMUTABLE }, { PORT0, 1, CAPTURE0, 0, 0 },
	{ PORT2, 1, CAPTURE2A, 0, 0 }, { PORT2, 2, CAPTURE2B, 0, 0 },
};

static struct laptop {
	const char *what;
	int sizes[4][2];			/* of the front sensor */
	uint32_t bus, format;
	int rotation, facing;			/* -1: the firmware does not say */
	int gain_low, gain_high, exposure_high;
	double scene;				/* how light the room is */
	int want_width, want_height;
} laptop;

static int failed, exposure, gain, digital, pictures, linked, others;
static bool streaming, queued[4], formats[LAST + 1][3];
static uint16_t *memory[4];
static uint8_t last[WIDTH * HEIGHT * 2];

static void expect(bool good, const char *what)
{
	printf("%s %s: %s\n", good ? "PASS" : "FAIL", laptop.what, what);
	failed += !good;
}

static int no(int error)
{
	errno = error;
	return -1;
}

static int fake_open(const char *name, int flags)
{
	(void)flags;
	if (!strcmp(name, "/dev/media0")) return USB;
	if (!strcmp(name, "/dev/media1")) return IPU;
	if (!strcmp(name, "/dev/video50")) return LOOPBACK;
	for (int i = 1; i <= LAST; i++)
		if (!strcmp(name, files[i])) return PART + i;
	return no(ENOENT);
}

static int fake_stat(const char *name, struct stat *file)
{
	for (int i = 1; i <= LAST; i++) {
		if (strcmp(name, files[i])) continue;
		file->st_rdev = makedev(81, i);
		return 0;
	}
	return no(ENOENT);
}

/* top left red, top right green, bottom left blue, bottom right white, for somebody who looks at the finished picture */
static void picture(uint16_t *raw, int row)
{
	/* the sensor counts light: exposure, gain, and three times as much in digital as they start with */
	double level = laptop.scene * exposure / 1000.0 * gain / laptop.gain_low * digital / 1024;

	for (int y = 0; y < laptop.want_height; y++) {
		for (int x = 0; x < laptop.want_width; x++) {
			int place = (y & 1) * 2 + (x & 1), colour;
			double right = (x + 0.5) / laptop.want_width, down = (y + 0.5) / laptop.want_height;

			switch (laptop.format) {
			case V4L2_PIX_FMT_SGRBG10: colour = "GRBG"[place]; break;
			case V4L2_PIX_FMT_SRGGB10: colour = "RGGB"[place]; break;
			case V4L2_PIX_FMT_SBGGR10: colour = "BGGR"[place]; break;
			default: colour = "GBRG"[place];
			}
			if (laptop.rotation == 180) right = 1 - right, down = 1 - down;
			bool lit = down < 0.5 ? (right < 0.5 ? colour == 'R' : colour == 'G') : right < 0.5 ? colour == 'B' : true;
			raw[y * row + x] = clamp(BLACK + (lit ? level * (colour == 'G' ? 1 : 0.5) * (WHITE - BLACK) : 0), 0, WHITE);
		}
	}
}

static int part_ioctl(int part, unsigned long request, void *data)
{
	bool is_sensor = part == FRONT || part == BACK;
	struct v4l2_control *c = data;
	struct v4l2_queryctrl *q = data;

	switch (request) {
	case VIDIOC_SUBDEV_ENUM_MBUS_CODE: {
		struct v4l2_subdev_mbus_code_enum *code = data;

		if (!is_sensor || code->index > 1) return no(EINVAL);
		code->code = code->index ? laptop.bus : 0x2001;	/* first one nobody here can use */
		return 0;
	}
	case VIDIOC_SUBDEV_ENUM_FRAME_SIZE: {
		struct v4l2_subdev_frame_size_enum *size = data;

		if (size->index > 3 || size->code != laptop.bus || !laptop.sizes[size->index][0]) return no(EINVAL);
		size->min_width = size->max_width = laptop.sizes[size->index][0];
		size->min_height = size->max_height = laptop.sizes[size->index][1];
		return 0;
	}
	case VIDIOC_SUBDEV_S_FMT: {
		struct v4l2_subdev_format *f = data;

		if (part == BACK || part == PORT0) others++;
		if (f->pad > 2) return no(EINVAL);
		formats[part][f->pad] = (int)f->format.width == laptop.want_width && (int)f->format.height == laptop.want_height && f->format.code == laptop.bus;
		return 0;
	}
	case VIDIOC_QUERYCTRL:
		if (part != FRONT) return no(EINVAL);
		if (q->id == V4L2_CID_EXPOSURE) q->minimum = 4, q->maximum = formats[FRONT][0] ? laptop.exposure_high : 99999;
		else if (q->id == V4L2_CID_ANALOGUE_GAIN) q->minimum = laptop.gain_low, q->maximum = laptop.gain_high;
		else if (q->id == V4L2_CID_DIGITAL_GAIN) q->minimum = 1024, q->maximum = 4095, q->default_value = 2560;
		else return no(EINVAL);
		return 0;
	case VIDIOC_G_CTRL:
		if (c->id == V4L2_CID_CAMERA_ORIENTATION && laptop.facing >= 0 && is_sensor)
			return c->value = part == FRONT ? laptop.facing : V4L2_CAMERA_ORIENTATION_BACK, 0;
		if (c->id == V4L2_CID_CAMERA_SENSOR_ROTATION && laptop.rotation >= 0 && is_sensor) return c->value = laptop.rotation, 0;
		return no(EINVAL);
	case VIDIOC_S_CTRL:
		if (part != FRONT) { others++; return no(EINVAL); }
		if (c->id == V4L2_CID_EXPOSURE) exposure = c->value;
		if (c->id == V4L2_CID_ANALOGUE_GAIN) gain = c->value;
		if (c->id == V4L2_CID_DIGITAL_GAIN) digital = c->value;
		return 0;
	}
	return no(ENOTTY);
}

static int video_ioctl(unsigned long request, void *data)
{
	static int oldest;
	struct v4l2_buffer *b = data;
	struct v4l2_format *f = data;
	int row = (laptop.want_width + 31) & ~31;

	switch (request) {
	case VIDIOC_S_FMT:
		if ((int)f->fmt.pix.width != laptop.want_width || f->fmt.pix.pixelformat != laptop.format) return no(EINVAL);
		f->fmt.pix.bytesperline = row * 2;
		return 0;
	case VIDIOC_REQBUFS: return 0;
	case VIDIOC_QUERYBUF:
		b->length = row * laptop.want_height * 2;
		b->m.offset = b->index;
		return 0;
	case VIDIOC_QBUF: queued[b->index] = true; return 0;
	case VIDIOC_STREAMON:
		streaming = linked == CAPTURE2A && formats[FRONT][0] && formats[GUARD][0] && formats[GUARD][1] && formats[PORT2][0] && formats[PORT2][1];
		return streaming ? 0 : no(EPIPE);
	case VIDIOC_STREAMOFF: streaming = false; return 0;
	case VIDIOC_DQBUF:
		while (!queued[oldest]) oldest = (oldest + 1) % 4;
		b->index = oldest;
		queued[oldest] = false;
		picture(memory[oldest], row);
		return 0;
	}
	return no(ENOTTY);
}

static int fake_ioctl(int fd, unsigned long request, void *data)
{
	if (request == MEDIA_IOC_DEVICE_INFO) {
		strcpy(((struct media_device_info *)data)->driver, fd == USB ? "uvcvideo" : "intel-ipu7");
		return 0;
	}
	if (fd == IPU && request == MEDIA_IOC_ENUM_ENTITIES) {
		struct media_entity_desc *e = data;
		unsigned int id = (e->id & ~MEDIA_ENT_ID_FLAG_NEXT) + 1;

		if (id > LAST) return no(EINVAL);
		*e = (struct media_entity_desc) { .id = id, .dev = { 81, id } };
		snprintf(e->name, sizeof(e->name), "part %u", id);
		e->type = id <= FRONT ? MEDIA_ENT_T_V4L2_SUBDEV_SENSOR : id >= CAPTURE0 ? MEDIA_ENT_T_DEVNODE_V4L : MEDIA_ENT_T_V4L2_SUBDEV;
		for (size_t i = 0; i < sizeof(links) / sizeof(*links); i++) e->links += links[i].from == (int)id;
		return 0;
	}
	if (fd == IPU && request == MEDIA_IOC_ENUM_LINKS) {
		struct media_links_enum *l = data;
		struct media_link_desc *out = l->links;

		for (size_t i = 0; i < sizeof(links) / sizeof(*links); i++) {
			if (links[i].from != (int)l->entity) continue;
			*out++ = (struct media_link_desc) { .source = { .entity = links[i].from, .index = links[i].out },
				.sink = { .entity = links[i].to, .index = links[i].in }, .flags = links[i].flags };
		}
		return 0;
	}
	if (fd == IPU && request == MEDIA_IOC_SETUP_LINK) {
		struct media_link_desc *l = data;

		if (l->source.entity == PORT2 && l->source.index == 1 && l->flags == MEDIA_LNK_FL_ENABLED) linked = l->sink.entity;
		else others++;
		return 0;
	}
	if (fd == PART + CAPTURE2A) return video_ioctl(request, data);
	if (fd > PART && fd <= PART + LAST) return part_ioctl(fd - PART, request, data);
	if (fd == LOOPBACK && request == VIDIOC_G_CTRL) return ((struct v4l2_control *)data)->value = 1, 0;
	if (fd == LOOPBACK && request == VIDIOC_S_FMT) return 0;
	if (fd == LOOPBACK && request == VIDIOC_G_FMT) {
		((struct v4l2_format *)data)->fmt.pix.width = WIDTH;
		((struct v4l2_format *)data)->fmt.pix.height = HEIGHT;
		return 0;
	}
	return no(ENOTTY);
}

static void *fake_mmap(void *at, size_t size, int prot, int flags, int fd, off_t offset)
{
	(void)at, (void)prot, (void)flags, (void)fd;
	return memory[offset] = calloc(1, size);
}

static int fake_poll(struct pollfd *fds, nfds_t count, int ms) { (void)fds, (void)count, (void)ms; return 1; }

static ssize_t fake_write(int fd, const void *data, size_t size)
{
	if (fd == LOOPBACK && streaming && ++pictures == 160) {
		memcpy(last, data, sizeof(last));
		stop = 1;
	}
	return size;
}

static int fake_usleep(unsigned int us) { static int waits; (void)us; if (++waits > 2000) stop = 1; return 0; }

static bool is(double right, double down, int want)
{
	const uint8_t *p = last + ((int)(down * HEIGHT) * WIDTH + ((int)(right * WIDTH) & ~1)) * 2;
	double light = p[0], u = p[1] - 128, v = p[3] - 128, c[3] = { light + 1.402 * v, light - 0.344 * u - 0.714 * v, light + 1.772 * u };

	if (want < 0) return c[0] > 150 && fabs(c[0] - c[1]) < 25 && fabs(c[2] - c[1]) < 25;
	return c[want] > 60 && c[want] > c[(want + 1) % 3] + 40 && c[want] > c[(want + 2) % 3] + 40;
}

static void go(struct laptop this)
{
	static const struct sensor surface = { RAW_WIDTH, RAW_HEIGHT, RAW_FORMAT, RAW_BUS_FORMAT, LEFT, TOP, WIDTH, HEIGHT, true, false, { 1.9, 2.45 }, { 1.7, 2.3 } };
	char *arguments[] = { "surface-webcam", "auto", "/dev/video50", NULL };

	laptop = this;
	sensor = surface;
	stop = pictures = linked = others = streaming = 0;
	memset(formats, 0, sizeof(formats));
	digital = 2560;
	expect(webcam_main(3, arguments) == 0 && pictures == 160, "it finds the camera and gives pictures");
	expect(!strcmp(way.video, "/dev/video5") && !others, "of the camera at the front, and touches no other");
	expect(is(0.25, 0.25, RED) && is(0.75, 0.25, GREEN) && is(0.25, 0.75, BLUE) && is(0.75, 0.75, -1), "the right way up, colours right");
	expect(exposure >= 4 && exposure <= laptop.exposure_high && gain >= laptop.gain_low && gain <= laptop.gain_low * 8, "exposure and gain are within bounds");
	printf("     exposure %d gain %d\n", exposure, gain);
}

int main(void)
{
	char *find[] = { "surface-webcam", "find", NULL };
	struct laptop dell = { "OV02C10", { { 1928, 1092 } }, 0x300a, V4L2_PIX_FMT_SGRBG10, 180, 0, 0x10, 0xf8, 2300, 0.3, 1928, 1092 };
	struct laptop l;

	go(dell);
	l = dell, l.what = "OV02C10 the right way up", l.rotation = 0, go(l);
	l = dell, l.what = "a dark room", l.scene = 0.02, go(l);
	expect(gain > laptop.gain_low * 4 && exposure == laptop.exposure_high, "long exposure first, then gain");
	l = dell, l.what = "sunshine", l.scene = 12, go(l);
	expect(gain == laptop.gain_low && exposure < 200, "short exposure, no gain");
	go((struct laptop) { "large sensor", { { 3856, 2416 }, { 3856, 2176 }, { 1928, 1208 }, { 1928, 1088 } }, 0x300a, V4L2_PIX_FMT_SGRBG10, 0, 0, 0x80, 0x7c0, 2300, 0.3, 1928, 1088 });
	go((struct laptop) { "small sensor", { { 1280, 800 } }, 0x3007, V4L2_PIX_FMT_SBGGR10, 0, 0, 0x100, 0x3fff, 890, 0.5, 1280, 800 });
	go((struct laptop) { "4:3 sensor", { { 4208, 3120 }, { 2104, 1560 } }, 0x300f, V4L2_PIX_FMT_SRGGB10, 180, 0, 0x80, 0x7c0, 3000, 0.3, 2104, 1560 });
	go((struct laptop) { "GBRG sensor", { { 1928, 1088 } }, 0x300e, V4L2_PIX_FMT_SGBRG10, 0, 0, 0x10, 0xf8, 2300, 0.3, 1928, 1088 });

	laptop = dell, laptop.what = "sensor without 10 bit colours", laptop.bus = 0x2008;
	expect(webcam_main(2, find) == 2, "find says there is none");
	laptop = dell, laptop.what = "firmware that does not say where the camera is", laptop.facing = laptop.rotation = -1;
	expect(webcam_main(2, find) == 0 && !sensor.turned, "find takes the first one, upright");
	char *turned[] = { "surface-webcam", "auto", "/dev/video50", "turned", NULL };
	stop = 1;
	webcam_main(4, turned);
	expect(sensor.turned, "the word turned turns it");
	puts(failed ? "SURFACE_WEBCAM_FIND_TEST_FAIL" : "SURFACE_WEBCAM_FIND_TEST_PASS");
	return failed != 0;
}
