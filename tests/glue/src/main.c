/*
 * Tests for the Zephyr session glue against a fake SP PRO that sits behind
 * the transport callbacks. No UART and no hardware.
 *
 * SPDX-License-Identifier: MIT
 */
#include <string.h>

#include <zephyr/ztest.h>

#include "sppro_zephyr.h"

#define REAL_PASSWORD "Selectronic SP PRO"
#define RAW_BATT_VOLTS 8627u /* 27.64 V with a DC volts scale of 1050 */

/* ----- the fake inverter -------------------------------------------------- */

static struct {
	uint8_t reply[64];
	size_t reply_len, reply_pos;
	bool logged_in;
	int requests;        /* frames received                              */
	int writes;          /* 'W' frames received                          */
	int writes_elsewhere;/* 'W' frames to anything but the login address */
	int drop;            /* requests to leave unanswered                 */
	int corrupt;         /* replies to send with a broken CRC            */
	bool loopback;       /* no inverter: the request comes straight back */
} fake;

static const uint8_t seed[16] = {
	0x01, 0x23, 0x45, 0x67, 0x89, 0xab, 0xcd, 0xef,
	0x10, 0x32, 0x54, 0x76, 0x98, 0xba, 0xdc, 0xfe,
};

static void put_word(uint8_t *p, uint16_t v)
{
	p[0] = (uint8_t)v;
	p[1] = (uint8_t)(v >> 8);
}

static uint16_t fake_word(uint32_t addr)
{
	static const uint16_t scales[6] = { 5300, 2200, 1050, 24000, 530, 180 };

	if (addr == SPPRO_ADDR_LOGIN_STATUS) {
		return fake.logged_in ? 1 : 0;
	}
	if (addr >= SPPRO_ADDR_SCALES && addr < SPPRO_ADDR_SCALES + 6) {
		return scales[addr - SPPRO_ADDR_SCALES];
	}
	if (addr == 0xa05c) {
		return RAW_BATT_VOLTS;
	}
	return 0;
}

static int fake_write(void *ctx, const uint8_t *buf, size_t len)
{
	uint32_t addr = sppro_u32(buf + 2);
	int words = buf[1] + 1;

	ARG_UNUSED(ctx);
	fake.requests++;
	fake.reply_len = 0;
	fake.reply_pos = 0;

	if (fake.loopback) {
		memcpy(fake.reply, buf, len);
		fake.reply_len = len;
		return (int)len;
	}
	if (buf[0] == 'W') {
		uint8_t want[16];

		fake.writes++;
		if (addr != SPPRO_ADDR_LOGIN_HASH) {
			fake.writes_elsewhere++;
			return (int)len;
		}
		sppro_login_response(seed, REAL_PASSWORD, want);
		fake.logged_in = memcmp(buf + 8, want, sizeof(want)) == 0;
		/* A write is answered with an echo of the request. */
		memcpy(fake.reply, buf, len);
		fake.reply_len = len;
	} else {
		memcpy(fake.reply, buf, 8);
		for (int i = 0; i < words; i++) {
			if (addr == SPPRO_ADDR_LOGIN_HASH) {
				memcpy(fake.reply + 8 + 2 * i, seed + 2 * i, 2);
			} else {
				put_word(fake.reply + 8 + 2 * i,
					 fake_word(addr + i));
			}
		}
		fake.reply_len = 8 + 2 * words;
		put_word(fake.reply + fake.reply_len,
			 sppro_crc16(fake.reply, fake.reply_len));
		fake.reply_len += 2;
	}

	if (fake.drop > 0) {
		fake.drop--;
		fake.reply_len = 0;
	} else if (fake.corrupt > 0) {
		fake.corrupt--;
		fake.reply[fake.reply_len - 1] ^= 0xff;
	}
	return (int)len;
}

static int fake_read(void *ctx, uint8_t *buf, size_t len)
{
	size_t n = MIN(len, fake.reply_len - fake.reply_pos);

	ARG_UNUSED(ctx);
	memcpy(buf, fake.reply + fake.reply_pos, n);
	fake.reply_pos += n;
	return (int)n;
}

/* ----- fixture ------------------------------------------------------------ */

static struct sppro_zephyr sp;

static void before(void *fixture)
{
	const sppro_transport_t t = { .read = fake_read, .write = fake_write };

	ARG_UNUSED(fixture);
	memset(&fake, 0, sizeof(fake));
	zassert_equal(sppro_zephyr_init_transport(&sp, &t), SPPRO_OK);
}

static enum sppro_link link(void)
{
	struct sppro_zephyr_status st;

	sppro_zephyr_get_status(&sp, &st);
	return st.link;
}

static uint32_t logins(void)
{
	struct sppro_zephyr_status st;

	sppro_zephyr_get_status(&sp, &st);
	return st.logins;
}

static int read_volts(double *v)
{
	return sppro_zephyr_read(&sp, sppro_reg_by_name("BatteryVolts"), v);
}

/* ----- tests -------------------------------------------------------------- */

ZTEST(sppro_glue, test_login_and_read)
{
	double v = 0.0;

	zassert_equal(link(), SPPRO_LINK_DOWN);
	zassert_equal(read_volts(&v), SPPRO_ERR_LOGIN, "read before login");
	zassert_equal(fake.requests, 0, "a read before login sends nothing");

	zassert_equal(sppro_zephyr_ensure(&sp), SPPRO_OK);
	zassert_equal(link(), SPPRO_LINK_UP);
	zassert_equal(read_volts(&v), SPPRO_OK);
	zassert_within(v, 27.644, 0.001, "got %f", v);
	zassert_equal(logins(), 1);
}

ZTEST(sppro_glue, test_default_password_is_the_factory_one)
{
	struct sppro_zephyr_status st;

	zassert_equal(sppro_zephyr_ensure(&sp), SPPRO_OK);
	sppro_zephyr_get_status(&sp, &st);
	zassert_false(st.custom_password);
}

ZTEST(sppro_glue, test_refused_password_is_not_retried)
{
	int sent;

	zassert_equal(sppro_zephyr_set_password(&sp, "wrong"), SPPRO_OK);
	zassert_equal(sppro_zephyr_ensure(&sp), SPPRO_ERR_LOGIN);
	zassert_equal(link(), SPPRO_LINK_REJECTED);

	sent = fake.requests;
	for (int i = 0; i < 10; i++) {
		zassert_equal(sppro_zephyr_ensure(&sp), SPPRO_ERR_LOGIN);
	}
	zassert_equal(fake.requests, sent, "nothing sent after a refusal");

	zassert_equal(sppro_zephyr_set_password(&sp, NULL), SPPRO_OK);
	zassert_equal(sppro_zephyr_ensure(&sp), SPPRO_OK);
	zassert_equal(link(), SPPRO_LINK_UP);
}

ZTEST(sppro_glue, test_password_length_limits)
{
	char too_long[SPPRO_PASSWORD_MAX + 2];

	memset(too_long, 'x', sizeof(too_long) - 1);
	too_long[sizeof(too_long) - 1] = '\0';
	zassert_equal(sppro_zephyr_set_password(&sp, too_long), SPPRO_ERR_ARG);
	zassert_equal(sppro_zephyr_set_password(&sp, ""), SPPRO_ERR_ARG);
	too_long[SPPRO_PASSWORD_MAX] = '\0';
	zassert_equal(sppro_zephyr_set_password(&sp, too_long), SPPRO_OK);
}

ZTEST(sppro_glue, test_bad_crc_then_good_reply)
{
	double v = 0.0;

	zassert_equal(sppro_zephyr_ensure(&sp), SPPRO_OK);
	fake.corrupt = 1;
	zassert_equal(read_volts(&v), SPPRO_ERR_CRC);
	zassert_equal(read_volts(&v), SPPRO_OK);
	zassert_equal(link(), SPPRO_LINK_UP, "one failure keeps the session");
	zassert_equal(logins(), 1);
}

ZTEST(sppro_glue, test_silence_leads_to_one_new_login)
{
	double v = 0.0;

	zassert_equal(sppro_zephyr_ensure(&sp), SPPRO_OK);
	fake.drop = CONFIG_SPPRO_RELOGIN_AFTER;
	for (int i = 0; i < CONFIG_SPPRO_RELOGIN_AFTER; i++) {
		zassert_equal(read_volts(&v), SPPRO_ERR_IO);
	}
	zassert_equal(link(), SPPRO_LINK_DOWN);

	/* The inverter restarted in the meantime and forgot the session. */
	fake.logged_in = false;
	zassert_equal(sppro_zephyr_ensure(&sp), SPPRO_OK);
	zassert_equal(logins(), 2);
	zassert_equal(read_volts(&v), SPPRO_OK);
}

ZTEST(sppro_glue, test_lapsed_login_is_renewed)
{
	zassert_equal(sppro_zephyr_ensure(&sp), SPPRO_OK);
	zassert_equal(sppro_zephyr_ensure(&sp), SPPRO_OK);
	zassert_equal(logins(), 1, "a standing login is left alone");

	fake.logged_in = false;
	zassert_equal(sppro_zephyr_ensure(&sp), SPPRO_OK);
	zassert_equal(logins(), 2);
}

ZTEST(sppro_glue, test_only_the_login_is_written)
{
	double v = 0.0;
	uint8_t raw[16];

	zassert_equal(sppro_zephyr_ensure(&sp), SPPRO_OK);
	zassert_equal(read_volts(&v), SPPRO_OK);
	zassert_equal(sppro_zephyr_query(&sp, 0xa000, 8, raw, sizeof(raw)), 16);
	fake.logged_in = false;
	zassert_equal(sppro_zephyr_ensure(&sp), SPPRO_OK);

	zassert_equal(fake.writes, 2, "one write per login");
	zassert_equal(fake.writes_elsewhere, 0);
}

static const char *cb_password;
static int cb_calls;

static void password_cb(const char *password)
{
	cb_password = password;
	cb_calls++;
}

ZTEST(sppro_glue, test_password_callback)
{
	cb_calls = 0;
	zassert_equal(sppro_zephyr_set_password(&sp, "stored"), SPPRO_OK);
	zassert_equal(cb_calls, 0, "nothing registered yet");

	sppro_zephyr_on_password(&sp, password_cb);
	zassert_equal(sppro_zephyr_set_password(&sp, "site pw"), SPPRO_OK);
	zassert_equal(cb_calls, 1);
	zassert_str_equal(cb_password, "site pw");

	zassert_equal(sppro_zephyr_set_password(&sp, NULL), SPPRO_OK);
	zassert_str_equal(cb_password, REAL_PASSWORD, "NULL means the default");
	zassert_equal(sppro_zephyr_set_password(&sp, ""), SPPRO_ERR_ARG);
	zassert_equal(cb_calls, 2, "a rejected value is not reported");
}

ZTEST(sppro_glue, test_probe_tells_the_three_cases_apart)
{
	zassert_equal(sppro_zephyr_probe(&sp), SPPRO_PROBE_INVERTER);
	fake.drop = 1;
	zassert_equal(sppro_zephyr_probe(&sp), SPPRO_PROBE_SILENT);
	fake.corrupt = 1;
	zassert_equal(sppro_zephyr_probe(&sp), SPPRO_PROBE_GARBLED);
	fake.loopback = true;
	zassert_equal(sppro_zephyr_probe(&sp), SPPRO_PROBE_LOOPBACK);
	zassert_equal(fake.writes, 0, "a probe is a query");
}

ZTEST_SUITE(sppro_glue, NULL, NULL, before, NULL, NULL);
