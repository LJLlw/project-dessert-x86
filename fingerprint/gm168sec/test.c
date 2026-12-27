/* SPDX-License-Identifier: LGPL-2.1-or-later */
/*
 * The 533c service without a sensor: what goes over the wire, the encryption (against OpenSSL as the sensor), and the matcher with fingers
 * that are drawn here. A drawn finger is no skin: this shows that the parts work together, not how well real fingers are told apart.
 * Built and run by build.sh. Prints "GM168SEC_TEST_PASS".
 */
#define GM168SEC_DATA_DIR "/nonexistent"
#include "gm168sec_hal.h"
#include <math.h>
#include <openssl/err.h>
#include <openssl/sha.h>
#include <openssl/ssl.h>

static int wrong;
static void is(const char *what, bool right)
{
	if (right)
		return;
	printf("FAIL %s\n", what);
	wrong++;
}

/* ---- messages ---- */
static void messages(void)
{
	/* category 2, command 0, "01 02 03": by hand, 0xaa - (20+04+00+01+02+03) = 0x80 */
	static const uint8_t by_hand[] = { 0x20, 0x04, 0x00, 1, 2, 3, 0x80 }, content[] = { 1, 2, 3 };
	static const uint8_t header[] = { 0xa0, 0x07, 0x00, 0xa7 };
	uint8_t *msg, *pack, big[200], cell[64], category, command;
	const uint8_t *got;
	size_t len = 0, at, n;
	struct gm_rx rx = { 0 };

	msg = gm_proto_build_message(2, 0, content, sizeof(content), true, &len);
	is("a message as worked out by hand", msg && len == sizeof(by_hand) && !memcmp(msg, by_hand, len));
	is("its checksum", gm_proto_validate_checksum(by_hand, sizeof(by_hand)));
	msg[4] ^= 0x10;
	is("a damaged message is refused", !gm_proto_validate_checksum(msg, len));
	free(msg);
	msg = gm_proto_build_message(0, 0, NULL, 0, false, &len);
	is("without a checksum it ends in 88", msg && len == 4 && msg[3] == 0x88 && gm_proto_validate_checksum(msg, len));
	free(msg);

	pack = gm_frame_message(by_hand, sizeof(by_hand), &len);
	is("a pack: header, message, zeros up to 64", pack && len == 64 && !memcmp(pack, header, 4) && !memcmp(pack + 4, by_hand, 7) &&
	   !pack[11] && !memcmp(pack + 11, pack + 12, 52));
	is("its header is read", gm_pack_read_header(pack, &n) && n == 7);
	pack[3]++;
	is("a wrong header checksum is refused", !gm_pack_read_header(pack, &n));
	is("an unknown kind is refused", !gm_pack_read_header((const uint8_t[]) { 0x50, 0, 0, 0x50 }, &n));
	free(pack);
	pack = gm_frame_pack(GM_PACK_TLS, content, 3, &len);
	is("an encrypted pack is of kind b0", pack && pack[0] == 0xb0);
	free(pack);

	/* a long one arrives in pieces of 64, each but the first with a byte in front */
	for (n = 0; n < sizeof(big); n++)
		big[n] = (uint8_t)(n * 3);
	msg = gm_proto_build_message(9, 1, big, sizeof(big), true, &len);
	is("the first piece", gm_rx_feed_cell(&rx, msg, 64) && !gm_rx_complete(&rx));
	cell[0] = 0x55;
	is("a piece of another message is refused", !gm_rx_feed_cell(&rx, cell, 64));
	for (at = 64; at < len; at += 63) {
		n = len - at < 63 ? len - at : 63;
		cell[0] = msg[0] | 1;
		memcpy(cell + 1, msg + at, n);
		is("another piece", gm_rx_feed_cell(&rx, cell, n + 1));
	}
	is("the pieces make the message", gm_rx_complete(&rx) && gm_rx_parse(&rx, &category, &command, &got, &n) && category == 9 &&
	   command == 1 && n == sizeof(big) && !memcmp(got, big, n));
	free(rx.buf);
	free(msg);
}

/* ---- pictures and sums ---- */
static void seal(uint8_t *picture)      /* the checksum in the sensor's order of bytes */
{
	uint32_t crc = gm_crc32_mpeg2(picture, GM168SEC_RAW12_BYTES);
	uint8_t *end = picture + GM168SEC_RAW12_BYTES;

	end[0] = (uint8_t)(crc >> 8);
	end[1] = (uint8_t)crc;
	end[2] = (uint8_t)(crc >> 24);
	end[3] = (uint8_t)(crc >> 16);
}

static void pictures(void)
{
	static uint8_t raw[GM168SEC_WRAPPED_IMAGE_LEN] = { 0x12, 0x34, 0x56, 0x78, 0x9a, 0xbc };
	static uint16_t pixels[GM168SEC_SENSOR_PIXELS];
	uint8_t ours[32], theirs[32];

	is("CRC-32/MPEG-2 of 123456789", gm_crc32_mpeg2((const uint8_t *)"123456789", 9) == 0x0376e6e7);
	for (size_t n = 0; n < 200; n++) {
		gm_sha256(raw, n, ours);
		SHA256(raw, n, theirs);
		is("SHA-256 as OpenSSL has it", !memcmp(ours, theirs, 32));
	}
	gm_decode_raw12(raw, pixels);
	is("six bytes are four values", pixels[0] == 0x234 && pixels[1] == 0x781 && pixels[2] == 0xc56 && pixels[3] == 0x9ab);
	seal(raw);
	is("a whole picture", gm_wrapped_image_valid(raw, sizeof(raw)));
	is("a short one is refused", !gm_wrapped_image_valid(raw, sizeof(raw) - 1));
	raw[5000] ^= 4;
	is("a damaged one is refused", !gm_wrapped_image_valid(raw, sizeof(raw)));
}

/* ---- settings ---- */
static int setting(const uint8_t *config, int section, int reg)
{
	const uint8_t *place = config + 1 + 2 * section;

	for (int at = place[0]; at < place[0] + place[1]; at += 4)
		if ((config[at] | config[at + 1] << 8) == reg)
			return config[at + 2] | config[at + 3] << 8;
	return -1;
}

static void settings(void)
{
	uint8_t otp[32] = { [17] = 0x60, [22] = 0x11, [23] = 0x40, [31] = 0x22 }, config[256];
	struct gm168sec_calib c;
	uint16_t sum = 0;

	/* 0x60 >> 1 & 0x1f = 16, and (16 + 5) * 50 / 16 = 65: a third of it is 21 */
	gm_parse_otp(otp, sizeof(otp), &c);
	is("calibration of the sensor", c.tcode == 0x41 && c.dac_from_otp && c.dac_h == 0x11 && c.dac_l == 0x122 && c.delta_down == 21);
	memcpy(config, gm168sec_default_config, sizeof(config));
	gm_patch_config(config, sizeof(config), &c);
	is("it is in the settings", setting(config, 2, 0x5c) == 0x41 && setting(config, 3, 0x5c) == 0x41 && setting(config, 4, 0x5c) == 0x41 &&
	   setting(config, 2, 0x220) == 0x1228 && setting(config, 3, 0x220) == 0x1228 && setting(config, 2, 0x82) == 0x1580);
	is("the first section is as it was", !memcmp(config, gm168sec_default_config, 17 + 0x6c));
	for (int i = 0; i < 256; i += 2)
		sum += (uint16_t)(config[i] | config[i + 1] << 8);
	is("all words together make 5a5b", sum == 0x5a5b);
	gm_parse_otp((const uint8_t[32]) { 0 }, 32, &c);
	is("a sensor without calibration", !c.tcode && !c.dac_from_otp && c.dac_h == 0x97 && c.dac_l == 0xd0 && c.delta_down == 0xd);
}

/* ---- encryption: the sensor is the client ---- */
static unsigned int sensor_key(SSL *ssl, const char *hint, char *name, unsigned int name_room, unsigned char *key, unsigned int key_room)
{
	(void)ssl; (void)hint;
	if (key_room < 32 || (unsigned int)snprintf(name, name_room, "%s", GM_TLS_IDENTITY) >= name_room)
		return 0;
	memset(key, 0, 32);
	return 32;
}

static bool encryption(uint8_t first_key_byte)
{
	uint8_t key[32] = { first_key_byte }, *answer, *plain;
	static uint8_t picture[GM168SEC_WRAPPED_IMAGE_LEN];
	SSL_CTX *ctx = SSL_CTX_new(TLS_client_method());
	BIO *to = BIO_new(BIO_s_mem()), *from = BIO_new(BIO_s_mem());
	struct gm_tls *host = gm_tls_new(key, sizeof(key));
	SSL *sensor;
	char *sent;
	long n;
	int host_state = 0;
	bool ready = false, same = false;
	size_t len;

	SSL_CTX_set_min_proto_version(ctx, TLS1_2_VERSION);
	SSL_CTX_set_max_proto_version(ctx, TLS1_2_VERSION);
	SSL_CTX_set_cipher_list(ctx, GM_TLS_CIPHER);
	SSL_CTX_set_psk_client_callback(ctx, sensor_key);
	sensor = SSL_new(ctx);
	SSL_set_bio(sensor, to, from);
	for (int turn = 0; turn < 10 && host_state >= 0 && !(ready && host_state == 1); turn++) {
		ready = SSL_connect(sensor) == 1;
		n = BIO_get_mem_data(from, &sent);
		if (n <= 0)
			continue;
		answer = NULL;
		len = 0;
		host_state = gm_tls_handshake_step(host, (const uint8_t *)sent, (size_t)n, &answer, &len);
		(void)BIO_reset(from);
		if (len)
			BIO_write(to, answer, (int)len);
		free(answer);
	}
	if (ready && host_state == 1 && gm_tls_established(host)) {
		for (len = 0; len < sizeof(picture); len++)
			picture[len] = (uint8_t)(len * 5);
		seal(picture);
		SSL_write(sensor, picture, sizeof(picture));
		n = BIO_get_mem_data(from, &sent);
		plain = gm_tls_decrypt(host, (const uint8_t *)sent, (size_t)n, &len);
		same = plain && len == sizeof(picture) && !memcmp(plain, picture, len) && gm_wrapped_image_valid(plain, len);
		free(plain);
		(void)BIO_reset(from);
		SSL_write(sensor, picture, 100);
		n = BIO_get_mem_data(from, &sent);
		sent[n / 2] ^= 1;
		plain = gm_tls_decrypt(host, (const uint8_t *)sent, (size_t)n, &len);
		is("a changed record is refused", !plain);
		free(plain);
	}
	SSL_free(sensor);
	SSL_CTX_free(ctx);
	gm_tls_free(host);
	return same;
}

/* ---- the matcher ---- */
#define WIDTH GM168SEC_SENSOR_WIDTH
#define HEIGHT GM168SEC_SENSOR_HEIGHT
static uint32_t dice;
static int throw(int sides)
{
	dice = dice * 1103515245u + 12345u;
	return (int)((dice >> 16) % (unsigned int)sides);
}

static void draw_nothing(uint16_t *picture)
{
	dice = 1;
	for (int i = 0; i < WIDTH * HEIGHT; i++)
		picture[i] = (uint16_t)(3000 + 200 * sin(i % WIDTH / 40.0) + throw(12));
}

/* Ridges around a centre, with fourteen places where one ends or splits. The finger lies at (dx, dy), turned a little. */
static void draw_finger(uint16_t *picture, int finger, double dx, double dy, double turned)
{
	int px[14], py[14];

	draw_nothing(picture);
	dice = (uint32_t)finger * 2654435769u;  /* far apart: neighbouring seeds draw fingers that are alike */
	for (int i = 0; i < 20; i++)
		throw(2);
	for (int i = 0; i < 14; i++) {
		px[i] = throw(140) - 70;
		py[i] = throw(120) - 60;
	}
	for (int i = 0; i < WIDTH * HEIGHT; i++) {
		double x = i % WIDTH - WIDTH / 2, y = i / WIDTH - HEIGHT / 2;
		double u = cos(turned) * x - sin(turned) * y + dx, v = sin(turned) * x + cos(turned) * y + dy;
		double wave = (.7 + .02 * finger) * hypot(u - 20 - finger * 13 % 30, v + 15 + finger * 7 % 25);

		for (int k = 0; k < 14; k++)
			wave += (k % 2 ? 1 : -1) * atan2(v - py[k], u - px[k]);
		picture[i] = (uint16_t)(picture[i] - 550 - 250 * cos(wave) - throw(12));
	}
}

static void matcher(void)
{
	static struct goodix s = { .calib = { .tcode = 0x41, .dac_h = 0x97, .dac_l = 0xd0 } };
	static uint16_t nothing[WIDTH * HEIGHT], touch[WIDTH * HEIGHT], black[WIDTH * HEIGHT];
	const char *const names[2] = { "left thumb", "right thumb" };
	uint8_t *stored[2] = { 0 };
	const uint8_t *const *known = (const uint8_t *const *)stored;
	size_t sizes[2] = { 0 };
	int quality, coverage, who, good, again = 0, right = 0;
	char name[33] = "";

	draw_nothing(nothing);
	is("a picture without a finger is fine", gm_matcher_check_setup(&s, nothing) == 0);
	is("a black one is not", gm_matcher_check_setup(&s, black) == GOODIX_RETRY);
	is("no touch before the beginning", gm_matcher_enroll_sample(&s, nothing, touch, NULL, NULL, NULL) == -EINVAL &&
	   gm_matcher_enroll_finish(&s, &stored[0], &sizes[0]) == -EINVAL);
	for (int f = 0; f < 2; f++) {
		is("begin", gm_matcher_enroll_begin(&s, names, known, sizes, f) == 0);
		is("no finger, no sample", gm_matcher_enroll_sample(&s, nothing, nothing, &quality, &coverage, name) == GOODIX_RETRY);
		good = 0;
		for (int i = 0; i < 12; i++) {
			draw_finger(touch, 2 + f, (i % 4 - 1.5) * 8, (i / 4 - 1) * 8, (i % 3 - 1) * .08);
			good += gm_matcher_enroll_sample(&s, nothing, touch, &quality, &coverage, name) == 0;
			is("quality and coverage", quality >= 25 && quality <= 100 && coverage >= 65 && coverage <= 100);
		}
		is("some samples are taken", good >= 3);
		if (f) {
			for (int i = 0; i < 4; i++) {
				draw_finger(touch, 2, i * 2, 0, 0);
				again += gm_matcher_enroll_sample(&s, nothing, touch, &quality, &coverage, name) == GOODIX_DUPLICATE;
			}
			is("the first finger is known already", again && !strcmp(name, names[0]));
		}
		is("finish", gm_matcher_enroll_finish(&s, &stored[f], &sizes[f]) == 0 && sizes[f] > 1000);
	}
	/* near where they were enrolled, and not the same picture */
	for (int i = 0; i < 18; i++) {
		int finger = 2 + i % 3, spot = i / 3;

		who = -1;
		draw_finger(touch, finger, (spot % 4 - 1.5) * 8 + 1, (spot / 4 - 1) * 8 + 1, (spot % 3 - 1) * .08 + .01);
		good = gm_matcher_match(&s, nothing, touch, names, known, sizes, 2, &who);
		if (getenv("SHOW"))
			printf("finger %d spot %d: %d %d\n", finger, spot, good, who);
		if (finger == 4)
			is("a stranger is no one", good == GOODIX_NOMATCH && who == -1);
		else if (good == 0) {
			is("never the wrong finger", who == finger - 2);
			right++;
		}
	}
	is("the stored fingers are found", right >= 3);
	is("nobody stored, nobody found", gm_matcher_match(&s, nothing, touch, names, known, sizes, 0, &who) == GOODIX_NOMATCH);
	is("no finger there", gm_matcher_match(&s, nothing, nothing, names, known, sizes, 2, &who) == GOODIX_RETRY);
	is("black picture without a finger", gm_matcher_match(&s, black, touch, names, known, sizes, 2, &who) == GOODIX_RETRY);
	memset(stored[0], 7, sizes[0]);
	who = -1;
	draw_finger(touch, 3, 5, -7, .09);
	good = gm_matcher_match(&s, nothing, touch, names, known, sizes, 2, &who);
	is("a damaged template does no harm to the other", good == 0 && who == 1);
	free(stored[0]);
	free(stored[1]);
	free(s.milan_state);
}

int main(void)
{
	messages();
	pictures();
	settings();
	is("encryption: a picture arrives", encryption(0));
	is("encryption: not with another key", !encryption(1));
	matcher();
	if (!wrong)
		puts("GM168SEC_TEST_PASS");
	return wrong != 0;
}
