/*
 * sppro_zephyr.h - SP PRO session for Zephyr.
 *
 * Wraps the portable core (sppro_core.h) with a UART transport, a lock so a
 * shell and a polling thread can share the port, and the login bookkeeping.
 * The only write it sends to the inverter is the login response.
 *
 *   static struct sppro_zephyr sp;
 *
 *   sppro_zephyr_init(&sp, DEVICE_DT_GET(DT_ALIAS(sppro_uart)));
 *   for (;;) {
 *       double volts;
 *       if (sppro_zephyr_ensure(&sp) == SPPRO_OK &&
 *           sppro_zephyr_read(&sp, sppro_reg_by_name("BatteryVolts"),
 *                             &volts) == SPPRO_OK) { ... }
 *       k_sleep(K_SECONDS(5));
 *   }
 *
 * Every function returns SPPRO_OK (0) or a negative sppro_status_t, except
 * where noted. All of them may block for the reply timeout (2 s by default)
 * and must not be called from an ISR.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef SPPRO_ZEPHYR_H
#define SPPRO_ZEPHYR_H

#include <stdbool.h>
#include <stdint.h>

#include <zephyr/device.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/ring_buffer.h>

#include "sppro_core.h"

#ifdef __cplusplus
extern "C" {
#endif

#define SPPRO_PASSWORD_MAX 32

enum sppro_link {
	SPPRO_LINK_DOWN,     /* not logged in: never tried, or the last try failed */
	SPPRO_LINK_UP,       /* logged in and the scale factors are known          */
	SPPRO_LINK_REJECTED, /* the inverter refused the password                  */
};

/* What came back from one harmless query, for checking the wiring. */
enum sppro_probe {
	SPPRO_PROBE_SILENT,   /* nothing was received                         */
	SPPRO_PROBE_LOOPBACK, /* only the request came back: TX is tied to RX */
	SPPRO_PROBE_INVERTER, /* a valid reply: an SP PRO is on the line      */
	SPPRO_PROBE_GARBLED,  /* bytes arrived that are neither of the above  */
};

struct sppro_zephyr_status {
	enum sppro_link link;
	int last_error;         /* result of the most recent exchange           */
	bool ever_ok;           /* false until the first good reply             */
	int64_t last_ok_ms;     /* k_uptime_get() at the last good reply        */
	bool custom_password;   /* a password other than the default is in use  */
	uint32_t queries;       /* exchanges attempted                          */
	uint32_t failures;      /* exchanges that failed                        */
	uint32_t logins;        /* logins the inverter accepted                 */
};

/* Called after the password changes, with the password now in use. An
 * application uses it to store the password. */
typedef void (*sppro_password_cb_t)(const char *password);

struct sppro_zephyr {
	const struct device *uart;
	sppro_transport_t transport;
	struct k_mutex lock;
	struct k_sem rx_sem;
	struct ring_buf rx_rb;
	uint8_t rx_buf[CONFIG_SPPRO_RX_BUF_SIZE];
	char password[SPPRO_PASSWORD_MAX + 1];
	sppro_scales_t scales;
	struct sppro_zephyr_status st;
	int fail_streak;
	sppro_password_cb_t password_cb;
};

/* Attach to a UART. The devicetree sets its speed (57600) and pins. */
int sppro_zephyr_init(struct sppro_zephyr *sp, const struct device *uart);

/* Attach to any transport: a test double, or a link that is not a UART.
 * The callbacks are copied. */
int sppro_zephyr_init_transport(struct sppro_zephyr *sp,
				const sppro_transport_t *transport);

/* Set the serial port password (1 to 32 characters), or NULL for the
 * Kconfig default. Clears a rejected state. Does not log in. */
int sppro_zephyr_set_password(struct sppro_zephyr *sp, const char *password);

/* Register the function sppro_zephyr_set_password() calls after each change,
 * or NULL for none. Register it after loading a stored password, so that
 * loading does not store it again. The init functions clear it. */
void sppro_zephyr_on_password(struct sppro_zephyr *sp, sppro_password_cb_t cb);

/* Log in now and read the scale factors. SPPRO_ERR_LOGIN means the inverter
 * answered and refused the password. */
int sppro_zephyr_login(struct sppro_zephyr *sp);

/* Make the session usable: log in if needed, otherwise ask the inverter
 * whether the login still stands and log in again if it does not. Call it
 * at the start of each poll. After a refused password it returns
 * SPPRO_ERR_LOGIN without sending anything, until a password is set or
 * sppro_zephyr_login() is called, so a wrong password is not retried in a
 * loop. */
int sppro_zephyr_ensure(struct sppro_zephyr *sp);

/* Read one register, scaled. Needs a session (sppro_zephyr_ensure()). */
int sppro_zephyr_read(struct sppro_zephyr *sp, const sppro_reg_t *reg,
		      double *value_out);

/* Read `words` raw 16-bit words (little-endian byte pairs) from `address`.
 * Returns the number of data bytes or a negative sppro_status_t. Works
 * without a login, although the inverter then answers for few addresses. */
int sppro_zephyr_query(struct sppro_zephyr *sp, uint32_t address, int words,
		       uint8_t *data_out, size_t data_cap);

/* Send a one-word query for address 0xa000, which the inverter answers
 * without a login, and report what came back. Use it with a jumper across
 * the RS-232 side of the level shifter to prove the path before the inverter
 * is connected. Does not change the session state or the counters. */
enum sppro_probe sppro_zephyr_probe(struct sppro_zephyr *sp);

/* Copy of the scale factors from the last login. */
int sppro_zephyr_get_scales(struct sppro_zephyr *sp, sppro_scales_t *out);

void sppro_zephyr_get_status(struct sppro_zephyr *sp,
			     struct sppro_zephyr_status *out);

/* The first instance initialised, which the shell command acts on. */
struct sppro_zephyr *sppro_zephyr_default(void);

#ifdef __cplusplus
}
#endif

#endif /* SPPRO_ZEPHYR_H */
