/*
 * screen.c - four lines on the board's display (the zephyr,display chosen
 * node), redrawn once a second so the age of the reading keeps counting
 * between polls.
 *
 *   26.48V  100%      battery volts and state of charge
 *   Chg   30.6A       battery current, from battery power / volts
 *   Batt  -846W       this line steps through battery, AC source and load
 *   ok   age 3s       link state and age of the reading
 *
 * SPDX-License-Identifier: MIT
 */
#include <math.h>
#include <stdio.h>

#include <zephyr/device.h>
#include <zephyr/display/cfb.h>
#include <zephyr/drivers/display.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>

#include "monitor.h"

LOG_MODULE_REGISTER(screen, LOG_LEVEL_INF);

#define LINE_HEIGHT  16
#define LINE_MAX     24
#define POWER_SHOW_S 3

static const struct device *const disp =
	DEVICE_DT_GET(DT_CHOSEN(zephyr_display));

/* On the ESP32-S3 the first I2C transaction after boot can fail, and
 * device_init() runs once only, so a failed first try cannot be repeated.
 * For an SSD1306 or SH1106 on I2C, send one NOP command first to take that
 * failure. */
#if DT_ON_BUS(DT_CHOSEN(zephyr_display), i2c) && \
	(DT_NODE_HAS_COMPAT(DT_CHOSEN(zephyr_display), solomon_ssd1306) || \
	 DT_NODE_HAS_COMPAT(DT_CHOSEN(zephyr_display), sinowealth_sh1106))
#include <zephyr/drivers/i2c.h>

static void first_write(void)
{
	const struct device *bus =
		DEVICE_DT_GET(DT_BUS(DT_CHOSEN(zephyr_display)));
	const uint8_t nop[2] = { 0x00, 0xe3 };

	if (device_is_ready(bus)) {
		(void)i2c_write(bus, nop, sizeof(nop),
				DT_REG_ADDR(DT_CHOSEN(zephyr_display)));
		k_sleep(K_MSEC(10));
	}
}
#else
static void first_write(void) {}
#endif

static int screen_init(void)
{
	uint8_t w, h, best_w = UINT8_MAX;
	int best = -1;
	int rc;

	/* Some panels are marked zephyr,deferred-init because they do not
	 * answer during early boot, and are started here. */
	if (!device_is_ready(disp)) {
		first_write();
		(void)device_init(disp);
	}
	if (!device_is_ready(disp)) {
		LOG_WRN("display %s is not ready", disp->name);
		return -ENODEV;
	}
	rc = cfb_framebuffer_init(disp);
	if (rc != 0) {
		LOG_WRN("cfb_framebuffer_init: %d", rc);
		return rc;
	}
	/* The narrowest 16-pixel font gives four lines of the most text. */
	for (int i = 0; cfb_get_font_size(disp, i, &w, &h) == 0; i++) {
		if (h == LINE_HEIGHT && w < best_w) {
			best = i;
			best_w = w;
		}
	}
	if (best >= 0) {
		(void)cfb_framebuffer_set_font(disp, best);
	}
	(void)cfb_framebuffer_clear(disp, true);
	(void)display_blanking_off(disp);
	return 0;
}

static void format_age(char *out, size_t len, int64_t age_ms)
{
	unsigned int s = (unsigned int)CLAMP(age_ms / 1000, 0, 99 * 3600);

	if (s < 100) {
		snprintf(out, len, "%us", s);
	} else if (s < 6000) {
		snprintf(out, len, "%um", s / 60);
	} else {
		snprintf(out, len, "%uh", s / 3600);
	}
}

static void draw(const struct monitor_values *v, int64_t now_ms)
{
	char l1[LINE_MAX] = "", l2[LINE_MAX] = "", l3[LINE_MAX] = "";
	char l4[LINE_MAX], age[16];
	const char *state;

	if (v->valid) {
		double amps = v->batt_v > 1.0 ? fabs(v->batt_w) / v->batt_v
					      : 0.0;

		snprintf(l1, sizeof(l1), "%5.2fV %4.0f%%", v->batt_v, v->soc);
		snprintf(l2, sizeof(l2), "%s %6.1fA",
			 v->batt_w < 0.0 ? "Chg" : "Dis", amps);
		switch ((now_ms / 1000 / POWER_SHOW_S) % 3) {
		case 0:
			snprintf(l3, sizeof(l3), "Batt %5.0fW", v->batt_w);
			break;
		case 1:
			snprintf(l3, sizeof(l3), "AC   %5.0fW", v->source_w);
			break;
		default:
			snprintf(l3, sizeof(l3), "Load %5.0fW", v->load_w);
			break;
		}
		format_age(age, sizeof(age), now_ms - v->at_ms);
	} else {
		snprintf(l1, sizeof(l1), "SP PRO");
		snprintf(age, sizeof(age), "-");
	}

	if (v->link == SPPRO_LINK_REJECTED) {
		state = "bad pw";
	} else if (v->last_error == SPPRO_OK && v->valid) {
		state = "ok";
	} else if (v->link == SPPRO_LINK_UP) {
		state = "error";
	} else {
		state = "no link";
	}
	snprintf(l4, sizeof(l4), "%-7s %4s", state, age);

	(void)cfb_framebuffer_clear(disp, false);
	(void)cfb_print(disp, l1, 0, 0);
	(void)cfb_print(disp, l2, 0, LINE_HEIGHT);
	(void)cfb_print(disp, l3, 0, 2 * LINE_HEIGHT);
	(void)cfb_print(disp, l4, 0, 3 * LINE_HEIGHT);
	(void)cfb_framebuffer_finalize(disp);
}

static void screen_thread(void *a, void *b, void *c)
{
	struct monitor_values v;

	ARG_UNUSED(a);
	ARG_UNUSED(b);
	ARG_UNUSED(c);

	if (screen_init() != 0) {
		return;
	}
	for (;;) {
		monitor_get(&v);
		draw(&v, k_uptime_get());
		k_sleep(K_SECONDS(1));
	}
}

K_THREAD_DEFINE(screen_tid, 4096, screen_thread, NULL, NULL, NULL, 10, 0, 500);
