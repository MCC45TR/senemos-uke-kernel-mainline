// SPDX-License-Identifier: GPL-2.0-only
/* Synthetic input and PCM checks for the isolated ARM64 guest only. */
#include <alsa/asoundlib.h>
#include <fcntl.h>
#include <linux/input.h>
#include <linux/joystick.h>
#include <linux/uhid.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>
#include "pc-guest.h"

static const uint8_t pressure[] = {
	0x06, 0x00, 0xff, 0x09, 0x01, 0xa1, 0x01, 0x85, 0x05,
	0x09, 0x01, 0x15, 0x00, 0x26, 0xff, 0x00, 0x75, 0x08,
	0x95, 0x02, 0x81, 0x02, 0xc0,
};
static const uint8_t gamepad[] = {
	0x05, 0x01, 0x09, 0x05, 0xa1, 0x01, 0x85, 0x01,
	0x09, 0x30, 0x09, 0x31, 0x15, 0x81, 0x25, 0x7f,
	0x75, 0x08, 0x95, 0x02, 0x81, 0x02, 0x05, 0x09,
	0x19, 0x01, 0x29, 0x08, 0x15, 0x00, 0x25, 0x01,
	0x75, 0x01, 0x95, 0x08, 0x81, 0x02, 0xc0,
};

static int create_hid(const uint8_t *rd, size_t len, int vendor, int product)
{
	struct uhid_event ev = { .type = UHID_CREATE2 };
	struct uhid_create2_req *dev = &ev.u.create2;
	int fd = open("/dev/uhid", O_RDWR | O_NONBLOCK);

	VERIFY(fd >= 0 && len <= sizeof(dev->rd_data));
	dev->bus = BUS_BLUETOOTH;
	dev->vendor = vendor;
	dev->product = product;
	dev->rd_size = len;
	memcpy(dev->rd_data, rd, len);
	memcpy(dev->name, "Uke guest", sizeof("Uke guest"));
	VERIFY(write(fd, &ev, sizeof(ev)) == sizeof(ev));
	return fd;
}

static void inject(int fd, const uint8_t *data, size_t length)
{
	struct uhid_event ev = { .type = UHID_INPUT2 };

	VERIFY(length <= sizeof(ev.u.input2.data));
	ev.u.input2.size = length;
	memcpy(ev.u.input2.data, data, length);
	VERIFY(write(fd, &ev, sizeof(ev)) == sizeof(ev));
}

static void destroy_hid(int fd)
{
	struct uhid_event ev = { .type = UHID_DESTROY };

	VERIFY(write(fd, &ev, sizeof(ev)) == sizeof(ev));
	VERIFY(close(fd) == 0);
}

static int input_device(int bus, int vendor, int product, const char *match)
{
	char path[64], name[128];
	struct input_id id;

	for (int retry = 0; retry < 100; retry++) {
		for (int i = 0; i < 32; i++) {
			snprintf(path, sizeof(path), "/dev/input/event%d", i);
			int fd = open(path, O_RDWR | O_NONBLOCK);
			if (fd < 0)
				continue;
			if (!ioctl(fd, EVIOCGID, &id) && id.bustype == bus &&
			    (!vendor || (id.vendor == vendor && id.product == product)) &&
			    ioctl(fd, EVIOCGNAME(sizeof(name)), name) > 0 && strstr(name, match))
				return fd;
			close(fd);
		}
		usleep(20000);
	}
	dprintf(2, "UKE_GUEST_INPUT_MISSING %s\n", match);
	return -1;
}

static int receive(int fd, size_t stride, void *buf, size_t len)
{
	struct pollfd f = { .fd = fd, .events = POLLIN };

	VERIFY(poll(&f, 1, 2000) == 1 && (f.revents & POLLIN));
	ssize_t n = read(fd, buf, len);

	VERIFY(n > 0 && n % stride == 0);
	return n / stride;
}

static void test_pen(void)
{
	static const uint16_t sequence[] = { 1, 257, 257, 8191, 8192, 17, 65535, 11, 0 };
	int hid = create_hid(pressure, sizeof(pressure), 0x22, 0x4d80);
	int fd = input_device(BUS_BLUETOOTH, 0x22, 0x4d80, "Xiaomi Focus Pen pressure");
	struct input_absinfo abs;
	unsigned int last = 0;

	VERIFY(fd >= 0);
	VERIFY(ioctl(fd, EVIOCGABS(ABS_PRESSURE), &abs) == 0);
	VERIFY(!abs.minimum && abs.maximum == 8191 && !abs.value);
	for (size_t i = 0; i < 8192 + sizeof(sequence) / sizeof(sequence[0]); i++) {
		unsigned int n = i < 8192 ? i : sequence[i - 8192];
		unsigned int want = n > 8191 ? 0 : n;
		uint8_t data[] = { 5, n & 255, n >> 8 };
		struct input_event events[8];
		int raw = 0, changed = 0, syncs = 0;

		inject(hid, data, sizeof(data));
		int count = receive(fd, sizeof(events[0]), events, sizeof(events));
		for (int j = 0; j < count; j++) {
			struct input_event *e = &events[j];
			if (e->type == EV_MSC && e->code == MSC_RAW) {
				VERIFY(e->value == (int)n);
				raw++;
			} else if (e->type == EV_ABS && e->code == ABS_PRESSURE) {
				VERIFY(e->value == (int)want);
				changed++;
			} else {
				VERIFY(e->type == EV_SYN && e->code == SYN_REPORT);
				syncs++;
			}
		}
		VERIFY(syncs == 1 && raw == (n <= 8191) && changed == (want != last));
		VERIFY(ioctl(fd, EVIOCGABS(ABS_PRESSURE), &abs) == 0 && abs.value == (int)want);
		last = want;
	}
	uint8_t sample[] = { 5, 99, 0 };

	inject(hid, sample, sizeof(sample));
	VERIFY(ioctl(fd, EVIOCGABS(ABS_PRESSURE), &abs) == 0 && abs.value == 99);
	VERIFY(close(fd) == 0);
	inject(hid, sample, sizeof(sample));
	fd = input_device(BUS_BLUETOOTH, 0x22, 0x4d80, "Xiaomi Focus Pen pressure");
	VERIFY(fd >= 0 && ioctl(fd, EVIOCGABS(ABS_PRESSURE), &abs) == 0 && abs.value == 0);
	destroy_hid(hid);
	VERIFY(ioctl(fd, EVIOCGABS(ABS_PRESSURE), &abs) < 0 && errno == ENODEV);
	VERIFY(close(fd) == 0);
	dprintf(1, "UKE_PEN_OK 8192 levels duplicate range close reopen unplug\n");
}

static void check_rumble(int hid, int strong, int weak)
{
	struct uhid_event ev;

	for (int i = 0; i < 12; i++) {
		receive(hid, 1, &ev, sizeof(ev));
		if (ev.type == UHID_OUTPUT) {
			uint8_t *data = ev.u.output.data;

			VERIFY(ev.u.output.size == 9 && data[0] == 3 && data[1] == 3);
			VERIFY(data[4] == strong && data[5] == weak);
			return;
		}
	}
	VERIFY(0);
}

static void test_gamepad(void)
{
	int hid = create_hid(gamepad, sizeof(gamepad), 0x045e, 0x02fd);
	int fd = input_device(BUS_BLUETOOTH, 0x045e, 0x02fd, "Uke guest");
	int joy = open("/dev/input/js0", O_RDONLY | O_NONBLOCK);
	struct input_event events[16];
	struct ff_effect effect = {
		.type = FF_RUMBLE, .id = -1, .replay.length = 3000,
		.u.rumble = { .strong_magnitude = 65535, .weak_magnitude = 32768 },
	};
	struct input_event play = { .type = EV_FF, .value = 1 };
	uint8_t data[] = { 1, 85, 226, 1 };
	int x = 0, y = 0, press = 0;
	struct js_event js[24];
	uint8_t axes, buttons;

	VERIFY(fd >= 0 && joy >= 0);
	VERIFY(ioctl(joy, JSIOCGAXES, &axes) == 0 && axes == 2);
	VERIFY(ioctl(joy, JSIOCGBUTTONS, &buttons) == 0 && buttons == 8);
	VERIFY(read(joy, js, sizeof(js)) > 0);
	inject(hid, data, sizeof(data));
	int count = receive(fd, sizeof(events[0]), events, sizeof(events));
	for (int i = 0; i < count; i++) {
		if (events[i].type == EV_ABS && events[i].code == ABS_X)
			x = events[i].value;
		if (events[i].type == EV_ABS && events[i].code == ABS_Y)
			y = events[i].value;
		if (events[i].type == EV_KEY && events[i].code == BTN_SOUTH)
			press = events[i].value;
	}
	VERIFY(x == 85 && y == -30 && press == 1);
	VERIFY(receive(joy, sizeof(js[0]), js, sizeof(js)) == 3);
	VERIFY(ioctl(fd, EVIOCSFF, &effect) == 0);
	play.code = effect.id;
	VERIFY(write(fd, &play, sizeof(play)) == sizeof(play));
	check_rumble(hid, 100, 50);
	play.value = 0;
	VERIFY(write(fd, &play, sizeof(play)) == sizeof(play));
	check_rumble(hid, 0, 0);
	VERIFY(ioctl(fd, EVIOCRMFF, effect.id) == 0);
	VERIFY(close(joy) == 0 && close(fd) == 0);
	destroy_hid(hid);
	dprintf(1, "UKE_GAMEPAD_OK evdev joydev axes button rumble start stop\n");
}

static void check_match(const char *proc)
{
	FILE *f = fopen(proc, "r");
	char name[80];
	int matches = 0;

	VERIFY(f);
	while (fgets(name, sizeof(name), f)) {
		if (!strcmp(name, "connbytes\n"))
			matches++;
	}
	VERIFY(feof(f) && matches == 1);
	VERIFY(fclose(f) == 0);
}

void test_peripherals(void)
{
	int keyboard = input_device(BUS_USB, 0, 0, "USB Keyboard");
	int16_t samples[960] = {};
	snd_pcm_t *pcm;

	load_module("/modules/xt_connbytes.ko");
	check_match("/proc/net/ip_tables_matches");
	check_match("/proc/net/ip6_tables_matches");
	dprintf(1, "UKE_CONNBYTES_OK ipv4 ipv6 registration\n");
	VERIFY(keyboard >= 0);
	VERIFY(close(keyboard) == 0);
	dprintf(1, "UKE_USB_HID_OK xhci keyboard\n");
	load_module("/modules/ff-memless.ko");
	load_module("/modules/led-class-multicolor.ko");
	load_module("/modules/joydev.ko");
	load_module("/modules/xpad.ko");
	load_module("/modules/hid-microsoft.ko");
	load_module("/modules/hid-sony.ko");
	load_module("/modules/hid-playstation.ko");
	load_module("/modules/hid-nintendo.ko");
	load_module("/modules/uhid.ko");
	dprintf(1, "UKE_GAME_MODULES_OK xpad microsoft sony playstation nintendo\n");
	test_gamepad();

	load_module("/modules/soundcore.ko");
	load_module("/modules/snd.ko");
	load_module("/modules/snd-timer.ko");
	load_module("/modules/snd-pcm.ko");
	load_module("/modules/snd-seq-device.ko");
	load_module("/modules/snd-rawmidi.ko");
	load_module("/modules/snd-usbmidi-lib.ko");
	load_module("/modules/snd-hwdep.ko");
	load_module("/modules/snd-usb-audio.ko");
	VERIFY(access("/proc/asound/card0/usbid", R_OK) == 0);
	setenv("ALSA_CONFIG_PATH", "/etc/guest-alsa.conf", 1);
	VERIFY(snd_pcm_open(&pcm, "guest", SND_PCM_STREAM_PLAYBACK, 0) == 0);
	VERIFY(snd_pcm_set_params(pcm, SND_PCM_FORMAT_S16_LE, SND_PCM_ACCESS_RW_INTERLEAVED,
				  2, 48000, 0, 200000) == 0);
	for (int i = 0; i < 32; i++)
		VERIFY(snd_pcm_writei(pcm, samples, 480) == 480);
	VERIFY(snd_pcm_drain(pcm) == 0);
	VERIFY(snd_pcm_close(pcm) == 0);
	dprintf(1, "UKE_USB_AUDIO_OK stereo 48000 Hz 15360 frames drain\n");
	test_pen();
}
