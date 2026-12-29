// SPDX-License-Identifier: GPL-2.0
/*
 * surface-webcam -- the front camera of laptops with Lunar or Panther Lake for Android, first made for the Surface Laptop 7 (Intel).
 *
 *   surface-webcam [MEDIA [CAMERA [LOOPBACK]]]        /dev/media0 /dev/video0 /dev/video42: the Surface, whose parts are known
 *   surface-webcam find                               any laptop: say which camera is there; 2 = none this program can use
 *   surface-webcam auto LOOPBACK [turned]             any laptop: use it; turned = the picture was upside down without this word
 *
 * The sensor sits on the processor's own camera interface (IPU7), whose driver hands out what the sensor sees: for the Surface's OV02C10
 * 1928x1092 numbers of 10 bits, one colour per pixel. Android's camera service for USB webcams cannot do anything with that. This program develops the pictures
 * and writes them to a v4l2loopback device, which looks like a webcam. The sensor, and with it the camera light, is only on while a program
 * reads from there; our v4l2loopback says so in a control (kernel/v4l2loopback).
 *
 * Tests on a PC: kernel/surface_webcam/test.sh
 */
#include <errno.h>
#include <fcntl.h>
#include <linux/media.h>
#include <linux/v4l2-subdev.h>
#include <linux/videodev2.h>
#include <math.h>
#include <poll.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <unistd.h>

/* What the sensor delivers: rows of G R G R ... and B G B G ... in turn. */
#define RAW_WIDTH 1928
#define RAW_HEIGHT 1092
#define RAW_FORMAT V4L2_PIX_FMT_SGRBG10
#define RAW_BUS_FORMAT 0x300a			/* MEDIA_BUS_FMT_SGRBG10_1X10 */
#define BLACK 64				/* the number for no light */
#define WHITE 1023

/* The picture: the middle of it, so that its size is the usual one. */
#define WIDTH 1920
#define HEIGHT 1080
#define LEFT ((RAW_WIDTH - WIDTH) / 2)
#define TOP ((RAW_HEIGHT - HEIGHT) / 2)

/* A sensor. This is the Surface's; find_camera() fills in another one. */
static struct sensor {
	int width, height;			/* what it delivers */
	uint32_t format, bus_format;
	int left, top, seen_width, seen_height;	/* the 16:9 part of it we show */
	bool turned;				/* mounted upside down */
	bool automatic;				/* found by find_camera(), and its exposure follows the light */
	double red[2], blue[2];			/* the limits of the white balance */
} sensor = {
	RAW_WIDTH, RAW_HEIGHT, RAW_FORMAT, RAW_BUS_FORMAT, LEFT, TOP, WIDTH, HEIGHT, true, false, { 1.9, 2.45 }, { 1.7, 2.3 },
};

/* Where the colours are in a 2x2 square whose rows are ROW numbers apart: red, blue, the green on the left and the green on the right. */
struct square { int red, blue, left, right; };

static struct square colours(int row)
{
	switch (sensor.format) {
	case V4L2_PIX_FMT_SRGGB10: return (struct square) { 0, row + 1, row, 1 };
	case V4L2_PIX_FMT_SBGGR10: return (struct square) { row + 1, 0, row, 1 };
	case V4L2_PIX_FMT_SGBRG10: return (struct square) { row, 1, 0, row + 1 };
	default:                   return (struct square) { 1, row, 0, row + 1 };	/* G R, B G */
	}
}

#define CONTROL_READERS (V4L2_CID_USER_BASE + 0xf004)	/* kernel/v4l2loopback: is anybody reading? */

static int clamp(int value, int low, int high)
{
	return value < low ? low : value > high ? high : value;
}

static double limit(double value, double low, double high)
{
	return value < low ? low : value > high ? high : value;
}

/* ---- developing a picture ---- */

enum { RED, GREEN, BLUE };

/* Brightness and white balance follow the picture slowly, so that nothing flickers. The start and the limits were found with a laptop. */
struct look {
	double exposure;			/* everything times this */
	double balance[3];			/* and each colour times this */
	uint8_t curve[3][WHITE + 1];		/* from the sensor's number to 0-255 */
};

static void make_curves(struct look *look)
{
	for (int colour = RED; colour <= BLUE; colour++) {
		double factor = look->exposure * look->balance[colour] / (WHITE - BLACK);

		for (int raw = 0; raw <= WHITE; raw++)
			look->curve[colour][raw] = lround(255 * pow(limit((raw - BLACK) * factor, 0, 1), 1 / 2.2));
	}
}

static void first_look(struct look *look)
{
	look->exposure = 1.6;
	look->balance[RED] = 2.15;		/* the sensor sees green best */
	look->balance[GREEN] = 1;
	look->balance[BLUE] = 1.9;
	make_curves(look);
}

/*
 * Look at every 16th 2x2 square of the middle, where the face is. ROW is the distance between two rows in numbers. Gives back how bright it is
 * there, as a part of the brightest the sensor knows.
 */
static double adjust_look(struct look *look, const uint16_t *raw, int row)
{
	const struct square at = colours(row);
	double all = 0, sum[3] = {}, exposure;
	int squares = 0, grey = 0;

	for (int y = sensor.height * 15 / 100 & ~1; y < sensor.height * 85 / 100; y += 16) {
		for (int x = sensor.width * 15 / 100 & ~1; x < sensor.width * 85 / 100; x += 16) {
			const uint16_t *square = raw + y * row + x;
			int r = clamp(square[at.red] - BLACK, 0, WHITE), b = clamp(square[at.blue] - BLACK, 0, WHITE);
			int g = (clamp(square[at.left] - BLACK, 0, WHITE) + clamp(square[at.right] - BLACK, 0, WHITE)) / 2;

			all += g;
			squares++;
			/* Something grey gives about half as much red and blue as green. Only that tells the colour of the light. */
			if (g > 30 && abs(2 * r - g) < 0.6 * g && abs(2 * b - g) < 0.6 * g) {
				sum[RED] += r;
				sum[GREEN] += g;
				sum[BLUE] += b;
				grey++;
			}
		}
	}
	if (all == 0)
		return 0;
	/* a face looks right at about a quarter of full brightness, before the curve */
	exposure = limit(0.24 * (WHITE - BLACK) / fmax(all / squares, 15), 0.6, 4.5);
	look->exposure += 0.15 * (exposure - look->exposure);
	if (grey > 30 && sum[RED] > 0 && sum[BLUE] > 0) {
		look->balance[RED] += 0.06 * (limit(sum[GREEN] / sum[RED], sensor.red[0], sensor.red[1]) - look->balance[RED]);
		look->balance[BLUE] += 0.06 * (limit(sum[GREEN] / sum[BLUE], sensor.blue[0], sensor.blue[1]) - look->balance[BLUE]);
	}
	make_curves(look);
	return all / squares / (WHITE - BLACK);
}

/*
 * One picture of WIDTH x HEIGHT pixels in YUYV, from the last pixel to the first when the sensor is upside down. Every 2x2 square of the
 * sensor has all colours and becomes two pixels: both have its red and blue, and one of its greens each. No finer than that, but quick.
 */
static void develop(const struct look *look, const uint16_t *raw, int row, uint8_t *out, int width, int height)
{
	const struct square at = colours(row);
	/* 4:3 pictures are cut out of the middle, otherwise faces would get narrow */
	int seen = fabs((double)width / height - 4.0 / 3) < 0.05 ? sensor.seen_height * 4 / 3 & ~1 : sensor.seen_width;
	int left = sensor.left + ((sensor.seen_width - seen) / 2 & ~1);

	for (int j = 0; j < height; j++) {
		int y = sensor.turned ? height - 1 - j : j;
		const uint16_t *line = raw + (sensor.top + (y * sensor.seen_height / height & ~1)) * row;
		/* full size: the two rows of a square are two rows of the picture, with the other green first */
		bool lower = height == sensor.seen_height && y & 1;

		for (int i = 0; i < width; i += 2, out += 4) {
			int x = sensor.turned ? width - 2 - i : i;
			const uint16_t *square = line + left + ((x + 1) * seen / width & ~1);
			int g0 = look->curve[GREEN][square[at.left] & WHITE], g1 = look->curve[GREEN][square[at.right] & WHITE];
			int r = look->curve[RED][square[at.red] & WHITE], b = look->curve[BLUE][square[at.blue] & WHITE];
			int g = (g0 + g1) / 2, light0, light1, strength;

			/* BT.601, all in 1/256 */
			light0 = (77 * r + 150 * g0 + 29 * b + 128) >> 8;
			light1 = (77 * r + 150 * g1 + 29 * b + 128) >> 8;
			/* colours a little stronger than they are, but not in the dark, where they are only noise */
			strength = 280 * clamp((light0 + light1) / 2, 0, 40) / 40;
			out[0] = lower == sensor.turned ? light0 : light1;
			out[1] = clamp(128 + (((-43 * r - 85 * g + 128 * b) >> 8) * strength >> 8), 0, 255);
			out[2] = lower == sensor.turned ? light1 : light0;
			out[3] = clamp(128 + (((128 * r - 107 * g - 21 * b) >> 8) * strength >> 8), 0, 255);
		}
	}
}

/* ---- the camera ---- */

struct camera {
	const char *media;
	int fd, row;				/* row: numbers, not bytes */
	bool on;
	struct { void *data; size_t size; } buffer[4];
	unsigned int buffers;
};

static bool fail(const char *what, const char *name)
{
	fprintf(stderr, "%s %s: %s\n", what, name, strerror(errno));
	return false;
}

/* Connect the receiver of the sensor's data (CSI2 0) with /dev/video0 (ISYS Capture 0). */
static void connect_receiver(const char *media)
{
	struct media_entity_desc entity = { .id = MEDIA_ENT_ID_FLAG_NEXT };
	struct media_link_desc link = {
		.source = { .index = 1, .flags = MEDIA_PAD_FL_SOURCE },
		.sink = { .index = 0, .flags = MEDIA_PAD_FL_SINK },
		.flags = MEDIA_LNK_FL_ENABLED,
	};
	int fd = open(media, O_RDWR | O_CLOEXEC);

	if (fd < 0) {
		fail("open", media);
		return;
	}
	for (; ioctl(fd, MEDIA_IOC_ENUM_ENTITIES, &entity) == 0; entity.id |= MEDIA_ENT_ID_FLAG_NEXT) {
		if (strstr(entity.name, "CSI2 0"))
			link.source.entity = entity.id;
		else if (strstr(entity.name, "ISYS Capture 0"))
			link.sink.entity = entity.id;
	}
	if (!link.source.entity || !link.sink.entity)
		fprintf(stderr, "%s has no CSI2 0 or no ISYS Capture 0\n", media);
	else if (ioctl(fd, MEDIA_IOC_SETUP_LINK, &link))
		fail("connect the receiver in", media);
	close(fd);
}

/* The same picture size in every part on the way, and the sensor's exposure. A part that does not know a control refuses it, which is fine. */
static void set_up_parts(void)
{
	static const struct v4l2_control controls[] = {
		{ V4L2_CID_EXPOSURE, 1200 },
		{ V4L2_CID_ANALOGUE_GAIN, 48 },
		{ V4L2_CID_DIGITAL_GAIN, 1024 },	/* 1.0 */
		{ V4L2_CID_TEST_PATTERN, 0 },
	};

	for (int i = 0; i < 32; i++) {
		struct v4l2_subdev_format format = { .which = V4L2_SUBDEV_FORMAT_ACTIVE };
		char name[32];
		int fd;

		snprintf(name, sizeof(name), "/dev/v4l-subdev%d", i);
		fd = open(name, O_RDWR | O_CLOEXEC);
		if (fd < 0)
			continue;
		if (!ioctl(fd, VIDIOC_SUBDEV_G_FMT, &format) && format.format.code == RAW_BUS_FORMAT) {
			for (int pad = 0; pad < 2; pad++) {
				format = (struct v4l2_subdev_format) {
					.which = V4L2_SUBDEV_FORMAT_ACTIVE, .pad = pad,
					.format = { .width = RAW_WIDTH, .height = RAW_HEIGHT, .code = RAW_BUS_FORMAT, .field = V4L2_FIELD_NONE },
				};
				ioctl(fd, VIDIOC_SUBDEV_S_FMT, &format);
			}
		}
		for (size_t c = 0; c < sizeof(controls) / sizeof(*controls); c++) {
			struct v4l2_control control = controls[c];

			ioctl(fd, VIDIOC_S_CTRL, &control);
		}
		close(fd);
	}
}

/* ---- finding the camera of any laptop ---- */

#define PARTS 128
#define WAY 4					/* the sensor, perhaps a chip that guards the camera, the receiver */

/* The way of the pictures, from the sensor to the device they are read from. */
static struct {
	char media[32], video[32];
	struct { char device[32]; int in, out; } part[WAY];	/* in: the pad the pictures come in at, -1 at the sensor */
	int parts;
	struct media_link_desc link[WAY];
	/* the sensor's light: exposure in rows, gain in the sensor's own steps */
	int fd, exposure[2], gain[2];
	double light;				/* exposure times gain */
} way = { .fd = -1 };

/* the file in /dev that belongs to a device number */
static bool device_file(const char *kind, uint32_t major, uint32_t minor, char *name, size_t size)
{
	struct stat file;

	for (int i = 0; i < 64; i++) {
		snprintf(name, size, "/dev/%s%d", kind, i);
		if (!stat(name, &file) && file.st_rdev == makedev(major, minor))
			return true;
	}
	return false;
}

static bool control_range(int fd, uint32_t id, struct v4l2_queryctrl *range)
{
	*range = (struct v4l2_queryctrl) { .id = id };
	return !ioctl(fd, VIDIOC_QUERYCTRL, range) && !(range->flags & V4L2_CTRL_FLAG_DISABLED);
}

static int control_value(int fd, uint32_t id, int otherwise)
{
	struct v4l2_control control = { .id = id };

	return ioctl(fd, VIDIOC_G_CTRL, &control) ? otherwise : control.value;
}

static void set_control(int fd, uint32_t id, int value)
{
	struct v4l2_control control = { .id = id, .value = value };

	ioctl(fd, VIDIOC_S_CTRL, &control);
}

/* The smallest picture of the sensor that is large enough for ours, else its largest. False: not a colour sensor with 10 bits. */
static bool choose_size(int fd)
{
	static const struct { uint32_t bus, format; } known[] = {
		{ 0x3007, V4L2_PIX_FMT_SBGGR10 }, { 0x300e, V4L2_PIX_FMT_SGBRG10 }, { 0x300a, V4L2_PIX_FMT_SGRBG10 }, { 0x300f, V4L2_PIX_FMT_SRGGB10 },
	};
	bool found = false, enough = false;

	for (int i = 0; i < 16 && !found; i++) {
		struct v4l2_subdev_mbus_code_enum code = { .index = i, .which = V4L2_SUBDEV_FORMAT_ACTIVE };

		if (ioctl(fd, VIDIOC_SUBDEV_ENUM_MBUS_CODE, &code))
			break;
		for (size_t k = 0; k < sizeof(known) / sizeof(*known); k++) {
			if (known[k].bus == code.code) {
				sensor.bus_format = known[k].bus;
				sensor.format = known[k].format;
				found = true;
			}
		}
	}
	if (!found)
		return false;
	sensor.width = sensor.height = 0;
	for (int i = 0; i < 32; i++) {
		struct v4l2_subdev_frame_size_enum size = { .index = i, .code = sensor.bus_format, .which = V4L2_SUBDEV_FORMAT_ACTIVE };
		bool large;
		int w, h;

		if (ioctl(fd, VIDIOC_SUBDEV_ENUM_FRAME_SIZE, &size))
			break;
		w = size.max_width;
		h = size.max_height;
		large = w >= WIDTH && h >= HEIGHT;
		if (enough ? large && w * h < sensor.width * sensor.height : large || w * h > sensor.width * sensor.height) {
			sensor.width = w;
			sensor.height = h;
			enough = large;
		}
	}
	return sensor.width >= 320 && sensor.height >= 180;
}

/* The middle of the picture, 16:9. Pixel for pixel when it is not much larger than ours. */
static void choose_part(void)
{
	if (sensor.width >= WIDTH && sensor.width < WIDTH * 5 / 4 && sensor.height >= HEIGHT) {
		sensor.seen_width = WIDTH;
		sensor.seen_height = HEIGHT;
	} else {
		sensor.seen_width = (sensor.width < sensor.height * 16 / 9 ? sensor.width : sensor.height * 16 / 9) & ~1;
		sensor.seen_height = sensor.seen_width * 9 / 16 & ~1;
	}
	sensor.left = (sensor.width - sensor.seen_width) / 2 & ~1;
	sensor.top = (sensor.height - sensor.seen_height) / 2 & ~1;
}

static const struct media_entity_desc *part_with(const struct media_entity_desc *parts, int count, uint32_t id)
{
	for (int i = 0; i < count; i++)
		if (parts[i].id == id)
			return &parts[i];
	return NULL;
}

/* Follow the links from a sensor to the first device its pictures can be read from. */
static bool follow(int media, const struct media_entity_desc *parts, int count, const struct media_entity_desc *part)
{
	int in = -1;

	for (way.parts = 0; way.parts < WAY; way.parts++) {
		struct media_link_desc links[64] = {};
		struct media_links_enum list = { .entity = part->id, .links = links };
		const struct media_entity_desc *next = NULL;

		if (part->links > 64 || !device_file("v4l-subdev", part->dev.major, part->dev.minor, way.part[way.parts].device, 32) ||
		    ioctl(media, MEDIA_IOC_ENUM_LINKS, &list))
			return false;
		for (int i = 0; i < part->links && !next; i++) {
			if (links[i].source.entity != part->id)
				continue;
			next = part_with(parts, count, links[i].sink.entity);
			way.link[way.parts] = links[i];
		}
		if (!next)
			return false;
		way.part[way.parts].in = in;
		way.part[way.parts].out = way.link[way.parts].source.index;
		in = way.link[way.parts].sink.index;
		if (next->type == MEDIA_ENT_T_DEVNODE_V4L) {
			way.parts++;
			return device_file("video", next->dev.major, next->dev.minor, way.video, sizeof(way.video));
		}
		part = next;
	}
	return false;
}

/* What the sensor can do about light. The longest exposure depends on the picture size, so this comes after setting that. */
static void light_limits(void)
{
	struct v4l2_queryctrl range;

	way.exposure[0] = way.exposure[1] = way.gain[0] = way.gain[1] = 0;
	if (control_range(way.fd, V4L2_CID_EXPOSURE, &range)) {
		way.exposure[0] = range.minimum > 0 ? range.minimum : 1;
		way.exposure[1] = range.maximum;
	}
	/* the lowest gain is 1 with all sensors of this kind; more than 8 is mostly noise */
	if (control_range(way.fd, V4L2_CID_ANALOGUE_GAIN, &range) && range.minimum > 0) {
		way.gain[0] = range.minimum;
		way.gain[1] = range.maximum < range.minimum * 8 ? range.maximum : range.minimum * 8;
	}
	if (way.light == 0)
		way.light = way.exposure[1] * 2.0;
}

/* A camera on the IPU7: the one that looks at the user, if there are more. */
static bool find_camera(bool turn)
{
	static struct media_entity_desc parts[PARTS];
	struct sensor surface = sensor;

	for (int m = 0; m < 16; m++) {
		struct media_device_info info = {};
		int media, count = 0;

		snprintf(way.media, sizeof(way.media), "/dev/media%d", m);
		media = open(way.media, O_RDWR | O_CLOEXEC);
		if (media < 0)
			continue;
		if (ioctl(media, MEDIA_IOC_DEVICE_INFO, &info) || !strstr(info.driver, "ipu7")) {
			close(media);
			continue;
		}
		for (uint32_t id = 0; count < PARTS; id = parts[count++].id) {
			parts[count] = (struct media_entity_desc) { .id = id | MEDIA_ENT_ID_FLAG_NEXT };
			if (ioctl(media, MEDIA_IOC_ENUM_ENTITIES, &parts[count]))
				break;
		}
		for (int any = 0; any < 2; any++) {
			for (int i = 0; i < count; i++) {
				char *name = way.part[0].device;
				int fd;

				if (parts[i].type != MEDIA_ENT_T_V4L2_SUBDEV_SENSOR || !follow(media, parts, count, &parts[i]))
					continue;
				fd = open(name, O_RDWR | O_CLOEXEC);
				if (fd < 0)
					continue;
				if ((!any && control_value(fd, V4L2_CID_CAMERA_ORIENTATION, -1) != V4L2_CAMERA_ORIENTATION_FRONT) || !choose_size(fd)) {
					close(fd);
					continue;
				}
				choose_part();
				sensor.automatic = true;
				sensor.turned = (control_value(fd, V4L2_CID_CAMERA_SENSOR_ROTATION, 0) == 180) != turn;
				sensor.red[0] = sensor.blue[0] = 1.2;
				sensor.red[1] = sensor.blue[1] = 3.2;
				way.light = 0;
				way.fd = fd;
				printf("camera: %s, %dx%d %.4s, %s, %s\n", parts[i].name, sensor.width, sensor.height,
				       (const char *)&sensor.format, sensor.turned ? "upside down" : "upright", way.video);
				close(media);
				return true;
			}
		}
		close(media);
	}
	sensor = surface;
	return false;
}

/* The sensor's exposure and gain for way.light: first all the exposure there is, then gain. */
static void set_light(void)
{
	double most = way.exposure[1] * (way.gain[0] ? (double)way.gain[1] / way.gain[0] : 1);
	int exposure;

	if (!way.exposure[1])
		return;
	way.light = limit(way.light, way.exposure[0], most);
	exposure = way.light < way.exposure[1] ? way.light : way.exposure[1];
	set_control(way.fd, V4L2_CID_EXPOSURE, exposure);
	if (way.gain[0])
		set_control(way.fd, V4L2_CID_ANALOGUE_GAIN, clamp(lround(way.gain[0] * way.light / exposure), way.gain[0], way.gain[1]));
}

/* The picture is BRIGHT, 0 to 1. In between it is good enough and stays, so that nothing flickers; make_curves() does the rest. */
static void follow_light(double bright)
{
	if (bright > 0.10 && bright < 0.22)
		return;
	way.light *= limit(0.15 / fmax(bright, 0.001), 0.5, 2);
	set_light();
}

/* Connect the parts on the way and give all of them the same picture. */
static void set_up_way(void)
{
	struct v4l2_queryctrl range;
	int media = open(way.media, O_RDWR | O_CLOEXEC);

	for (int i = 0; i < way.parts; i++) {
		int fd = open(way.part[i].device, O_RDWR | O_CLOEXEC);

		if (fd < 0) {
			fail("open", way.part[i].device);
			continue;
		}
		for (int side = 0; side < 2; side++) {
			struct v4l2_subdev_format format = {
				.which = V4L2_SUBDEV_FORMAT_ACTIVE, .pad = side ? way.part[i].out : way.part[i].in,
				.format = { .width = sensor.width, .height = sensor.height, .code = sensor.bus_format, .field = V4L2_FIELD_NONE },
			};

			if ((side || way.part[i].in >= 0) && ioctl(fd, VIDIOC_SUBDEV_S_FMT, &format))
				fail("set the picture format of", way.part[i].device);
		}
		close(fd);
		if (!(way.link[i].flags & MEDIA_LNK_FL_IMMUTABLE)) {
			way.link[i].flags |= MEDIA_LNK_FL_ENABLED;
			if (media < 0 || ioctl(media, MEDIA_IOC_SETUP_LINK, &way.link[i]))
				fail("connect the parts after", way.part[i].device);
		}
	}
	if (media >= 0)
		close(media);
	/* some sensors start with a digital gain of 2.5; that costs bright colours */
	if (control_range(way.fd, V4L2_CID_DIGITAL_GAIN, &range))
		set_control(way.fd, V4L2_CID_DIGITAL_GAIN, range.minimum > 0 ? range.minimum : range.default_value);
	set_control(way.fd, V4L2_CID_TEST_PATTERN, 0);
	light_limits();
	set_light();
}

/* ---- the camera's pictures ---- */

static bool open_camera(struct camera *camera, const char *name)
{
	struct v4l2_format format = {
		.type = V4L2_BUF_TYPE_VIDEO_CAPTURE,
		.fmt.pix = { .width = sensor.width, .height = sensor.height, .pixelformat = sensor.format, .field = V4L2_FIELD_NONE },
	};
	struct v4l2_requestbuffers request = { .count = 4, .type = V4L2_BUF_TYPE_VIDEO_CAPTURE, .memory = V4L2_MEMORY_MMAP };

	camera->fd = open(name, O_RDWR | O_CLOEXEC);
	if (camera->fd < 0)
		return fail("open", name);
	if (ioctl(camera->fd, VIDIOC_S_FMT, &format))
		return fail("set the picture format of", name);
	if ((int)format.fmt.pix.width != sensor.width || (int)format.fmt.pix.height != sensor.height || format.fmt.pix.pixelformat != sensor.format) {
		fprintf(stderr, "%s does not deliver %dx%d raw pictures\n", name, sensor.width, sensor.height);
		return false;
	}
	/* the IPU's rows are longer than the picture: 3904 bytes instead of 3856 */
	camera->row = format.fmt.pix.bytesperline >= (uint32_t)sensor.width * 2 ? (int)format.fmt.pix.bytesperline / 2 : (sensor.width + 31) & ~31;
	if (ioctl(camera->fd, VIDIOC_REQBUFS, &request))
		return fail("get buffers from", name);
	camera->buffers = request.count < 4 ? request.count : 4;
	for (unsigned int i = 0; i < camera->buffers; i++) {
		struct v4l2_buffer buffer = { .index = i, .type = V4L2_BUF_TYPE_VIDEO_CAPTURE, .memory = V4L2_MEMORY_MMAP };

		if (ioctl(camera->fd, VIDIOC_QUERYBUF, &buffer))
			return fail("ask for a buffer of", name);
		if (buffer.length < (size_t)camera->row * sensor.height * 2) {
			fprintf(stderr, "%s: a buffer of %u bytes is too small\n", name, buffer.length);
			return false;
		}
		camera->buffer[i].size = buffer.length;
		camera->buffer[i].data = mmap(NULL, buffer.length, PROT_READ, MAP_SHARED, camera->fd, buffer.m.offset);
		if (camera->buffer[i].data == MAP_FAILED)
			return fail("map a buffer of", name);
	}
	return true;
}

static void set_up(const char *media)
{
	if (sensor.automatic) {
		set_up_way();
	} else {
		connect_receiver(media);
		set_up_parts();
	}
}

static bool camera_on(struct camera *camera)
{
	int type = V4L2_BUF_TYPE_VIDEO_CAPTURE;

	/* the sensor has forgotten its settings since it was off */
	set_up(camera->media);
	for (unsigned int i = 0; i < camera->buffers; i++) {
		struct v4l2_buffer buffer = { .index = i, .type = type, .memory = V4L2_MEMORY_MMAP };

		if (ioctl(camera->fd, VIDIOC_QBUF, &buffer))
			return fail("queue a buffer of", "the camera");
	}
	if (ioctl(camera->fd, VIDIOC_STREAMON, &type)) {
		fail("start", "the camera");
		ioctl(camera->fd, VIDIOC_STREAMOFF, &type);	/* takes the buffers back */
		return false;
	}
	camera->on = true;
	puts("camera on");
	return true;
}

static void camera_off(struct camera *camera)
{
	int type = V4L2_BUF_TYPE_VIDEO_CAPTURE;

	if (!camera->on)
		return;
	ioctl(camera->fd, VIDIOC_STREAMOFF, &type);
	camera->on = false;
	puts("camera off");
}

/* ---- the webcam Android sees ---- */

static int open_loopback(const char *name)
{
	struct v4l2_format format = {
		.type = V4L2_BUF_TYPE_VIDEO_OUTPUT,
		.fmt.pix = { .width = WIDTH, .height = HEIGHT, .pixelformat = V4L2_PIX_FMT_YUYV, .field = V4L2_FIELD_NONE,
			     .bytesperline = WIDTH * 2, .sizeimage = WIDTH * HEIGHT * 2, .colorspace = V4L2_COLORSPACE_SRGB },
	};
	int fd = open(name, O_RDWR | O_CLOEXEC);

	if (fd < 0)
		fail("open", name);
	else if (ioctl(fd, VIDIOC_S_FMT, &format))
		fail("set the picture format of", name);
	return fd;
}

/* A v4l2loopback without the control: always on. */
static bool somebody_watches(int loopback)
{
	struct v4l2_control readers = { .id = CONTROL_READERS };

	return ioctl(loopback, VIDIOC_G_CTRL, &readers) || readers.value;
}

/* The program that reads may have chosen a smaller picture. */
static void wanted_size(int loopback, int *width, int *height)
{
	struct v4l2_format format = { .type = V4L2_BUF_TYPE_VIDEO_OUTPUT };

	*width = WIDTH;
	*height = HEIGHT;
	if (ioctl(loopback, VIDIOC_G_FMT, &format))
		return;
	if (format.fmt.pix.width >= 2 && format.fmt.pix.width <= WIDTH && format.fmt.pix.height && format.fmt.pix.height <= HEIGHT) {
		*width = format.fmt.pix.width & ~1;
		*height = format.fmt.pix.height;
	}
}

static volatile sig_atomic_t stop;

static void on_signal(int number)
{
	(void)number;
	stop = 1;
}

/* Take one picture from the camera and pass it on. False: the camera has to be started again. */
static bool pass_on(struct camera *camera, int loopback, struct look *look, unsigned int number, uint8_t *picture)
{
	struct pollfd ready = { .fd = camera->fd, .events = POLLIN };
	struct v4l2_buffer buffer = { .type = V4L2_BUF_TYPE_VIDEO_CAPTURE, .memory = V4L2_MEMORY_MMAP };
	const uint16_t *raw;
	int width, height;

	if (poll(&ready, 1, 2000) == 0) {
		fprintf(stderr, "no picture for two seconds\n");
		return false;
	}
	if (ioctl(camera->fd, VIDIOC_DQBUF, &buffer))
		return errno == EINTR || errno == EAGAIN || fail("take a picture from", "the camera");
	raw = camera->buffer[buffer.index].data;
	if (number % 8 == 0) {
		double bright = adjust_look(look, raw, camera->row);

		if (sensor.automatic)
			follow_light(bright);
	}
	wanted_size(loopback, &width, &height);
	develop(look, raw, camera->row, picture, width, height);
	if (write(loopback, picture, (size_t)width * height * 2) < 0 && errno != EINTR && errno != EAGAIN)
		fail("write to", "the loopback");
	return !ioctl(camera->fd, VIDIOC_QBUF, &buffer) || fail("give a buffer back to", "the camera");
}

int main(int argc, char **argv)
{
	static uint8_t picture[WIDTH * HEIGHT * 2];
	const char *name = argc > 2 ? argv[2] : "/dev/video0", *webcam = argc > 3 ? argv[3] : "/dev/video42";
	struct camera camera = { .media = argc > 1 ? argv[1] : "/dev/media0" };
	bool only_find = argc > 1 && !strcmp(argv[1], "find"), any = argc > 2 && !strcmp(argv[1], "auto");
	struct look look;
	unsigned int number = 0;
	int loopback;

	setvbuf(stdout, NULL, _IOLBF, 0);
	sigaction(SIGINT, &(struct sigaction) { .sa_handler = on_signal }, NULL);
	sigaction(SIGTERM, &(struct sigaction) { .sa_handler = on_signal }, NULL);
	if (only_find || any) {
		if (!find_camera(argc > 3 && !strcmp(argv[3], "turned"))) {
			puts("camera: none on the IPU7 that this program can use");
			return 2;
		}
		if (only_find)
			return 0;
		webcam = argv[2];
		camera.media = way.media;
		name = way.video;
	}
	first_look(&look);
	set_up(camera.media);
	loopback = open_loopback(webcam);
	if (loopback < 0 || !open_camera(&camera, name))
		return 1;

	/* v4l2loopback refuses readers until something was written: one black picture */
	for (size_t i = 0; i < sizeof(picture); i += 2) {
		picture[i] = 16;
		picture[i + 1] = 128;
	}
	if (write(loopback, picture, sizeof(picture)) < 0)
		fail("write to", "the loopback");
	puts("ready");

	while (!stop) {
		if (!somebody_watches(loopback)) {
			camera_off(&camera);
			usleep(10000);
		} else if (!camera.on) {
			number = 0;
			if (!camera_on(&camera))
				usleep(200000);
		} else if (!pass_on(&camera, loopback, &look, number++, picture)) {
			camera_off(&camera);
			usleep(200000);
		}
	}
	camera_off(&camera);
	return 0;
}
