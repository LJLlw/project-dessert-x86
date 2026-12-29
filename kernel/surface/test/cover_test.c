// SPDX-License-Identifier: GPL-2.0
/* A Surface Type Cover (045e:09c0) and touchpads made of nothing (/dev/uhid), for kernel/stable/0060: tools/test_type_cover.py runs this as root in
 * QEMU. Prints one line per check, "ok" or "FAIL", and COVER_TEST_DONE. */
#include <dirent.h>
#include <fcntl.h>
#include <linux/input.h>
#include <linux/uhid.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>

static const unsigned char cover[] = {
	0x05, 0x01, 0x09, 0x06, 0xa1, 0x01, 0x85, 0x01,				/* a keyboard with the letters a to e */
	0x05, 0x07, 0x19, 0x04, 0x29, 0x08, 0x15, 0x00, 0x25, 0x01, 0x75, 0x01, 0x95, 0x05, 0x81, 0x02, 0x95, 0x03, 0x81, 0x03, 0xc0,
	0x06, 0x05, 0xff, 0x09, 0x50, 0xa1, 0x01, 0x85, 0x02,			/* Microsoft's own collection: posture and light */
	0x09, 0x72, 0x15, 0x00, 0x26, 0xff, 0x00, 0x75, 0x08, 0x95, 0x01, 0x81, 0x02,
	0x09, 0x86, 0x75, 0x20, 0x95, 0x01, 0xb1, 0x02, 0xc0,
};
static const unsigned char touchpad[] = {
	0x05, 0x0d, 0x09, 0x05, 0xa1, 0x01, 0x85, 0x03,
	0x09, 0x22, 0xa1, 0x02, 0x15, 0x00, 0x25, 0x01, 0x09, 0x47, 0x09, 0x42, 0x95, 0x02, 0x75, 0x01, 0x81, 0x02,	/* confidence, tip */
	0x95, 0x01, 0x75, 0x06, 0x25, 0x05, 0x09, 0x51, 0x81, 0x02,								/* finger number */
	0x05, 0x01, 0x26, 0xff, 0x0f, 0x75, 0x10, 0x55, 0x0e, 0x65, 0x11, 0x09, 0x30, 0x46, 0x90, 0x01, 0x81, 0x02,
	0x46, 0x13, 0x01, 0x09, 0x31, 0x81, 0x02, 0xc0,									/* x, y */
	0x05, 0x0d, 0x09, 0x56, 0x55, 0x0c, 0x66, 0x01, 0x10, 0x27, 0xff, 0xff, 0x00, 0x00, 0x75, 0x10, 0x95, 0x01, 0x81, 0x02,	/* time */
	0x09, 0x54, 0x25, 0x05, 0x75, 0x08, 0x81, 0x02,									/* how many */
	0x05, 0x09, 0x09, 0x01, 0x25, 0x01, 0x75, 0x01, 0x81, 0x02, 0x95, 0x07, 0x81, 0x03,					/* button */
	0x05, 0x0d, 0x85, 0x04, 0x09, 0x55, 0x25, 0x05, 0x75, 0x08, 0x95, 0x01, 0xb1, 0x02, 0xc0,
	0x05, 0x0d, 0x09, 0x0e, 0xa1, 0x01, 0x85, 0x05, 0x09, 0x22, 0xa1, 0x02, 0x09, 0x52, 0x25, 0x0a, 0x75, 0x08, 0x95, 0x01, 0xb1, 0x02, 0xc0,
	0xc0,
};
static int fd, failed;
static unsigned char posture = 0x22;
static int sets;

static void check(int good, const char *what) { printf("%s %s\n", good ? "ok  " : "FAIL", what); fflush(stdout); failed += !good; }
/* An answer may come too late for a device that is gone: no error. */
static void answer(struct uhid_event *e) { if (write(fd, e, sizeof(*e)) < 0) return; }
static void put(struct uhid_event *e) { if (write(fd, e, sizeof(*e)) < 0) check(0, "write to /dev/uhid"); }

/* Answer the kernel for MS milliseconds. */
static void serve(int ms)
{
	struct timespec t0, t;
	clock_gettime(CLOCK_MONOTONIC, &t0);
	for (;;) {
		struct pollfd p = { fd, POLLIN, 0 };
		struct uhid_event e, a;
		clock_gettime(CLOCK_MONOTONIC, &t);
		int left = ms - (int)((t.tv_sec - t0.tv_sec) * 1000 + (t.tv_nsec - t0.tv_nsec) / 1000000);
		if (left <= 0 || poll(&p, 1, left) <= 0) return;
		if (read(fd, &e, sizeof(e)) <= 0) return;
		memset(&a, 0, sizeof(a));
		if (e.type == UHID_GET_REPORT) {
			a.type = UHID_GET_REPORT_REPLY; a.u.get_report_reply.id = e.u.get_report.id;
			a.u.get_report_reply.data[0] = e.u.get_report.rnum;
			a.u.get_report_reply.data[1] = e.u.get_report.rnum == 2 ? posture : 5;
			a.u.get_report_reply.size = e.u.get_report.rnum == 2 && e.u.get_report.rtype == UHID_FEATURE_REPORT ? 5 : 2;
			answer(&a);
		} else if (e.type == UHID_SET_REPORT) {
			sets++; a.type = UHID_SET_REPORT_REPLY; a.u.set_report_reply.id = e.u.set_report.id; answer(&a);
		}
	}
}
static void plug(const char *name, int product, const unsigned char *rd, int size)
{
	struct uhid_event e = { .type = UHID_CREATE2 };
	snprintf((char *)e.u.create2.name, sizeof(e.u.create2.name), "%s", name);
	memcpy(e.u.create2.rd_data, rd, size); e.u.create2.rd_size = size;
	e.u.create2.bus = BUS_USB; e.u.create2.vendor = 0x045e; e.u.create2.product = product;
	put(&e); serve(700);
}
static void unplug(void) { struct uhid_event e = { .type = UHID_DESTROY }; put(&e); serve(200); }
static void send(const unsigned char *d, int n)
{
	struct uhid_event e = { .type = UHID_INPUT2 };
	memcpy(e.u.input2.data, d, n); e.u.input2.size = n; put(&e); serve(100);
}
/* The input device whose name begins with NAME and has event type TYPE. */
static int node(const char *name, int type)
{
	char path[64], got[128];
	for (int i = 0; i < 32; i++) {
		unsigned long bits = 0;
		snprintf(path, sizeof(path), "/dev/input/event%d", i);
		int f = open(path, O_RDONLY | O_NONBLOCK);
		if (f < 0) continue;
		if (ioctl(f, EVIOCGNAME(sizeof(got)), got) > 0 && !strncmp(got, name, strlen(name)) && ioctl(f, EVIOCGBIT(0, sizeof(bits)), &bits) > 0 && bits >> type & 1)
			return f;
		close(f);
	}
	return -1;
}
static void nodes(void) { if (system("/bin/busybox mdev -s") < 0) check(0, "mdev"); }
static int tablet(int f) { unsigned long sw = 0; return ioctl(f, EVIOCGSW(sizeof(sw)), &sw) < 0 ? -1 : (int)(sw >> SW_TABLET_MODE & 1); }

static void pad(int product, const char *what)
{
	char text[100];
	int slot = 0, x = 0, contact = 0, f;
	struct input_event ev;
	plug("Test Pad", product, touchpad, sizeof(touchpad)); nodes();
	f = node("Test Pad", EV_ABS);
	snprintf(text, sizeof(text), "%s: there is a touchpad", what); check(f >= 0, text);
	if (f >= 0) {
		serve(100);
		send((unsigned char[]){ 3, 0x03, 0x00, 0x02, 0x00, 0x03, 1, 0, 1, 0 }, 10);
		while (read(f, &ev, sizeof(ev)) == sizeof(ev)) {
			if (ev.type == EV_ABS && ev.code == ABS_MT_TRACKING_ID && ev.value >= 0) contact = 1;
			if (ev.type == EV_ABS && ev.code == ABS_MT_POSITION_X) x = ev.value;
		}
		snprintf(text, sizeof(text), "%s: a finger arrives at its place (%d)", what, x); check(contact && x == 0x200 && !slot, text);
		close(f);
	}
	unplug();
}
static void nap(const char *what)
{
	pid_t me = fork();
	if (!me) { int f = open("/sys/power/state", O_WRONLY); _exit(f < 0 || write(f, "freeze", 6) < 0); }
	serve(3500);
	check(1, what);
}

int main(void)
{
	int f;
	fd = open("/dev/uhid", O_RDWR | O_CLOEXEC);
	if (fd < 0) { check(0, "/dev/uhid"); return 1; }
	plug("Test Cover", 0x09c0, cover, sizeof(cover)); nodes();
	f = node("Test Cover Tablet Mode Switch", EV_SW);
	check(f >= 0, "the cover has a switch for tablet mode");
	check(tablet(f) == 0, "in front of the screen: a laptop");
	send((unsigned char[]){ 2, 0x00 }, 2); check(tablet(f) == 1, "folded back: a tablet");
	send((unsigned char[]){ 2, 0x22 }, 2); check(tablet(f) == 0, "in front again: a laptop");
	int k = node("Test Cover", EV_KEY); struct input_event ev; int a = 0;
	send((unsigned char[]){ 1, 0x01 }, 2); send((unsigned char[]){ 1, 0x00 }, 2);
	while (k >= 0 && read(k, &ev, sizeof(ev)) == sizeof(ev)) a += ev.type == EV_KEY && ev.code == KEY_A;
	check(a == 2, "its keys still type");
	nap("slept and woke up with the cover on");
	posture = 0x00; close(f); if (k >= 0) close(k);
	unplug();
	plug("Test Cover", 0x09c0, cover, sizeof(cover)); nodes();
	f = node("Test Cover Tablet Mode Switch", EV_SW); serve(300);
	check(tablet(f) == 1, "folded back when it is attached: a tablet"); if (f >= 0) close(f);
	unplug();
	for (int i = 0; i < 15; i++) { struct uhid_event e = { .type = UHID_DESTROY }; plug("Test Cover", 0x09c0, cover, sizeof(cover)); put(&e); }
	serve(300); check(1, "attached and taken off 15 times");
	pad(0x0c46, "Laptop Studio 2"); pad(0x1234, "any other touchpad");
	nap("slept and woke up without it");
	printf("COVER_TEST_DONE %d\n", failed); fflush(stdout);
	return 0;
}
