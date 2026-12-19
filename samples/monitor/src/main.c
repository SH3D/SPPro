/*
 * SP PRO monitor: logs in to a Selectronic SP PRO over a UART, polls the
 * dashboard values, logs them, and shows them on a display if the board has
 * one. The `sppro` shell command is available on the console at the same
 * time. Nothing is written to the inverter apart from the login.
 *
 * The UART is the devicetree alias `sppro-uart`, set in boards/<board>.overlay.
 *
 * SPDX-License-Identifier: MIT
 */
#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>

#include "monitor.h"

LOG_MODULE_REGISTER(monitor, LOG_LEVEL_INF);

#define SPPRO_UART_NODE DT_ALIAS(sppro_uart)
#if !DT_NODE_HAS_STATUS_OKAY(SPPRO_UART_NODE)
#error "Add a sppro-uart alias for an enabled UART in boards/<board>.overlay"
#endif

static struct sppro_zephyr sp;
static struct monitor_values latest;
static K_MUTEX_DEFINE(latest_lock);

void monitor_get(struct monitor_values *out)
{
	k_mutex_lock(&latest_lock, K_FOREVER);
	*out = latest;
	k_mutex_unlock(&latest_lock);
}

static int read_named(const char *name, double *out)
{
	return sppro_zephyr_read(&sp, sppro_reg_by_name(name), out);
}

/* One poll: all five values or none, so the screen never mixes readings
 * taken at different times. */
static int poll_once(struct monitor_values *v)
{
	int rc = sppro_zephyr_ensure(&sp);

	if (rc == SPPRO_OK) {
		rc = read_named("BatteryVolts", &v->batt_v);
	}
	if (rc == SPPRO_OK) {
		rc = read_named("BattSocPercent", &v->soc);
	}
	if (rc == SPPRO_OK) {
		rc = read_named("DCBatteryPower", &v->batt_w);
	}
	if (rc == SPPRO_OK) {
		rc = read_named("ACGeneratorPower", &v->source_w);
	}
	if (rc == SPPRO_OK) {
		rc = read_named("LoadAcPower", &v->load_w);
	}
	return rc;
}

int main(void)
{
	const struct device *uart = DEVICE_DT_GET(SPPRO_UART_NODE);
	int last_rc = 1;

	if (sppro_zephyr_init(&sp, uart) != SPPRO_OK) {
		LOG_ERR("cannot use %s for the inverter link", uart->name);
		return 0;
	}
	LOG_INF("SP PRO monitor on %s, polling every %d s", uart->name,
		CONFIG_MONITOR_POLL_SECONDS);

	for (;;) {
		struct monitor_values v;
		struct sppro_zephyr_status st;
		int rc;

		monitor_get(&v);
		rc = poll_once(&v);
		sppro_zephyr_get_status(&sp, &st);

		k_mutex_lock(&latest_lock, K_FOREVER);
		if (rc == SPPRO_OK) {
			v.valid = true;
			v.at_ms = k_uptime_get();
			latest = v;
		}
		/* After a failed poll the old values stay, and their age
		 * keeps growing on the screen. */
		latest.link = st.link;
		latest.last_error = rc;
		k_mutex_unlock(&latest_lock);

		if (rc == SPPRO_OK) {
			LOG_INF("%.2f V  %.1f %%  battery %.0f W  "
				"source %.0f W  load %.0f W",
				v.batt_v, v.soc, v.batt_w, v.source_w,
				v.load_w);
		} else if (rc != last_rc) {
			/* Logged when the result changes, not on every poll. */
			if (st.link == SPPRO_LINK_REJECTED) {
				LOG_WRN("password refused: set it with "
					"`sppro password \"<text>\"`");
			} else {
				LOG_WRN("no data from the inverter (%d)", rc);
			}
		}
		last_rc = rc;
		k_sleep(K_SECONDS(CONFIG_MONITOR_POLL_SECONDS));
	}
	return 0;
}
