/* SPDX-License-Identifier: LGPL-2.1-or-later */
/*
 * Between the 533c service (gm168sec_hal.h, gm_matcher_*) and the Milan matcher from goodix53x5-libfprint (milan/).
 *
 * This sensor only makes pictures. Milan gets one without a finger ("setup") and one with ("live"), 9504 values of 12 bits each, and the
 * stored fingers. It tells whether one of them matches and makes a new template of the picture. Everything is decided by Milan; there is no
 * threshold in here. What it makes is stored as it is.
 */
#ifndef _DEFAULT_SOURCE
#define _DEFAULT_SOURCE 1
#endif
#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif
#ifdef __ANDROID__
void dessert_fp_log(int prio, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
#define GOODIX_LOGI(...) dessert_fp_log(4, __VA_ARGS__)
#define GOODIX_LOGW(...) dessert_fp_log(5, __VA_ARGS__)
#define GOODIX_LOGE(...) dessert_fp_log(6, __VA_ARGS__)
#endif
#include "gm168sec_hal.h"
#include "milan/match/match.h"
#include "milan/runtime.h"

_Static_assert(GOODIX_MILAN_SENSOR_PIXELS == GM168SEC_SENSOR_PIXELS, "Milan and the sensor disagree about the size of a picture");
#define SENSOR_SUBTYPE 12       /* what Milan calls this sensor */

/* Kept from one touch to the next, in goodix.milan_state. */
struct matcher {
	GoodixMilanProfileState profile;
	GoodixMilanPreprocessState preprocess;
	uint64_t runs;
	/* while a finger is being enrolled */
	GoodixMilanEnrollmentTransaction *enrollment;
	GPtrArray *known;               /* the fingers there are already ... */
	const char *const *known_uids;  /* ... and their names, which belong to the caller */
};

static struct matcher *matcher_of(struct goodix *s)
{
	if (!s->milan_state)
		s->milan_state = calloc(1, sizeof(struct matcher));
	return s->milan_state;
}

static void free_finger(void *finger)
{
	goodix_milan_runtime_gallery_input_free(finger);
}

/* The stored templates as Milan wants them, numbered as the caller has them. */
static GPtrArray *fingers(const uint8_t *const *tpls, const size_t *lens, int n)
{
	GPtrArray *all = g_ptr_array_new_with_free_func(free_finger);

	for (int i = 0; i < n; i++) {
		GBytes *bytes = g_bytes_new(tpls[i], lens[i]);

		g_ptr_array_add(all, goodix_milan_runtime_gallery_input_new((guint)i, bytes));
		g_bytes_unref(bytes);
	}
	return all;
}

static void end_enrollment(struct matcher *m)
{
	g_clear_pointer(&m->enrollment, goodix_milan_enrollment_transaction_free);
	g_clear_pointer(&m->known, g_ptr_array_unref);
	m->known_uids = NULL;
}

/* Is this picture fit to be a setup picture? Milan changes the one it looks at, so it gets a copy. */
static bool admit(GoodixMilanProfileState *profile, const uint16_t *setup, uint16_t *copy)
{
	gint32 status;

	memcpy(copy, setup, GM168SEC_SENSOR_PIXELS * sizeof(*copy));
	status = goodix_milan_runtime_initialize_setup(profile, copy);
	if (status)
		GOODIX_LOGW("milan: the picture without a finger is not usable (0x%x)", (unsigned)status);
	return status == 0;
}

/* One touch. 0 and *out (to be freed), GOODIX_RETRY or a negative errno. */
static int run(struct goodix *s, struct matcher *m, GoodixMilanPreprocessPurpose purpose, const uint16_t *setup, const uint16_t *live,
	       const GPtrArray *against, GoodixMilanRuntimeOutput **out)
{
	uint16_t admitted[GM168SEC_SENSOR_PIXELS];
	GoodixMilanRuntimeInput *in;

	if (!admit(&m->profile, setup, admitted))
		return GOODIX_RETRY;
	in = goodix_milan_runtime_input_new(m->runs++, 0, purpose, &m->preprocess, &m->profile, admitted, live, s->calib.tcode,
					    s->calib.dac_h, s->calib.dac_l, SENSOR_SUBTYPE,
					    (GoodixMilanRuntimeGalleryInput *const *)against->pdata, against->len);
	if (!in)
		return -ENOMEM;
	*out = goodix_milan_runtime_run(in);
	goodix_milan_runtime_input_free(in);
	return *out ? 0 : -ENOMEM;
}

int gm_matcher_check_setup(struct goodix *s, const uint16_t *setup)
{
	GoodixMilanProfileState fresh = { .setup_refresh_pending = 1 };
	uint16_t copy[GM168SEC_SENSOR_PIXELS];

	(void)s;
	return admit(&fresh, setup, copy) ? 0 : GOODIX_RETRY;
}

int gm_matcher_enroll_begin(struct goodix *s, const char *const *uids, const uint8_t *const *tpls, const size_t *tpl_lens, int n)
{
	struct matcher *m = matcher_of(s);

	if (!m)
		return -ENOMEM;
	end_enrollment(m);      /* one that was given up */
	m->enrollment = goodix_milan_enrollment_transaction_new();
	if (!m->enrollment)
		return -ENOMEM;
	m->known = fingers(tpls, tpl_lens, n);
	m->known_uids = uids;
	m->profile.setup_refresh_pending = 1;   /* a new setup picture comes with it */
	return 0;
}

int gm_matcher_enroll_sample(struct goodix *s, const uint16_t *setup, const uint16_t *live, int *quality, int *coverage, char *dup_uid)
{
	struct matcher *m = s->milan_state;
	GoodixMilanRuntimeOutput *out = NULL;
	GoodixMilanEnrollmentResult detail;
	guint bad_records = 0, bad_in_a_row = 0;
	int r;

	if (!m || !m->enrollment)
		return -EINVAL;
	r = run(s, m, GOODIX_MILAN_PURPOSE_ENROLL, setup, live, m->known, &out);
	if (r)
		return r;
	if (quality)
		*quality = out->quality;
	if (coverage)
		*coverage = out->coverage;

	for (size_t i = 0; r == 0 && out->gallery_results && i < out->gallery_results->len; i++) {
		const GoodixMilanRuntimeGalleryResult *finger = g_ptr_array_index(out->gallery_results, i);

		if (!finger->accepted || finger->gallery_index >= m->known->len)
			continue;
		GOODIX_LOGI("milan: this is stored finger %u", finger->gallery_index);
		if (dup_uid && m->known_uids)
			snprintf(dup_uid, 33, "%s", m->known_uids[finger->gallery_index]);
		r = GOODIX_DUPLICATE;
	}
	if (r == 0 && !goodix_milan_runtime_enrollment_admitted(out)) {
		GOODIX_LOGI("milan: picture not good enough (quality %d, coverage %d)", out->quality, out->coverage);
		r = GOODIX_RETRY;
	}
	if (r == 0)
		switch (goodix_milan_enrollment_transaction_attempt(&m->enrollment, out->probe_template, &bad_records, &bad_in_a_row, &detail)) {
		case GOODIX_MILAN_ENROLLMENT_ACCEPTED:
			break;
		case GOODIX_MILAN_ENROLLMENT_RETRY_CENTER:
		case GOODIX_MILAN_ENROLLMENT_RETRY_REMOVE:
			r = GOODIX_RETRY;
			break;
		default:
			r = -EIO;
		}
	goodix_milan_runtime_output_free(out);
	return r;
}

int gm_matcher_enroll_finish(struct goodix *s, uint8_t **tpl, size_t *tpl_len)
{
	struct matcher *m = s->milan_state;
	GBytes *finger;
	const void *data;
	size_t size;

	if (!m || !m->enrollment)
		return -EINVAL;
	finger = goodix_milan_enrollment_transaction_publish(m->enrollment);
	end_enrollment(m);
	if (!finger)
		return -EIO;
	data = g_bytes_get_data(finger, &size);
	*tpl = g_try_malloc(size);
	if (*tpl) {
		memcpy(*tpl, data, size);
		*tpl_len = size;
		GOODIX_LOGI("milan: the finger is complete, %zu bytes", size);
	}
	g_bytes_unref(finger);
	return *tpl ? 0 : -ENOMEM;
}

int gm_matcher_match(struct goodix *s, const uint16_t *setup, const uint16_t *live, const char *const *uids, const uint8_t *const *tpls,
		     const size_t *tpl_lens, int n, int *winner)
{
	struct matcher *m = matcher_of(s);
	GoodixMilanRuntimeOutput *out = NULL;
	GPtrArray *stored;
	int r;

	(void)uids;
	if (!m)
		return -ENOMEM;
	stored = fingers(tpls, tpl_lens, n);
	m->profile.setup_refresh_pending = 1;
	r = run(s, m, GOODIX_MILAN_PURPOSE_IDENTIFY, setup, live, stored, &out);
	g_ptr_array_unref(stored);
	if (r)
		return r;
	switch (out->status) {
	case GOODIX_MILAN_RUNTIME_MATCH:
		GOODIX_LOGI("milan: stored finger %u, score %d", out->winner_index, (int)out->score);
		if (winner)
			*winner = (int)out->winner_index;
		break;
	case GOODIX_MILAN_RUNTIME_NO_MATCH: r = GOODIX_NOMATCH; break;
	case GOODIX_MILAN_RUNTIME_RETRY: r = GOODIX_RETRY; break;
	default: r = -EIO;
	}
	goodix_milan_runtime_output_free(out);
	return r;
}
