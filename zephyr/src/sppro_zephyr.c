/*
 * sppro_zephyr.c - SP PRO session for Zephyr: UART transport, locking and
 * login bookkeeping around the portable core.
 *
 * SPDX-License-Identifier: MIT
 */
#include <errno.h>
#include <string.h>

#include <zephyr/drivers/uart.h>
#include <zephyr/logging/log.h>

#include "sppro_zephyr.h"

LOG_MODULE_REGISTER(sppro, CONFIG_SPPRO_LOG_LEVEL);

BUILD_ASSERT(sizeof(CONFIG_SPPRO_DEFAULT_PASSWORD) - 1 <= SPPRO_PASSWORD_MAX,
	     "CONFIG_SPPRO_DEFAULT_PASSWORD is longer than 32 characters");

static struct sppro_zephyr *default_instance;

/* ----- UART transport ----------------------------------------------------- */

#ifdef CONFIG_UART_INTERRUPT_DRIVEN

static void uart_isr(const struct device *dev, void *user_data)
{
	struct sppro_zephyr *sp = user_data;
	uint8_t buf[32];
	bool got = false;

	uart_irq_update(dev);
	while (uart_irq_rx_ready(dev) > 0) {
		int n = uart_fifo_read(dev, buf, sizeof(buf));

		if (n <= 0) {
			break;
		}
		/* Bytes that do not fit are dropped. The reply then fails its
		 * length or CRC check and the caller asks again. */
		(void)ring_buf_put(&sp->rx_rb, buf, (uint32_t)n);
		got = true;
	}
	if (got) {
		k_sem_give(&sp->rx_sem);
	}
}

static int uart_read_cb(void *ctx, uint8_t *buf, size_t len)
{
	struct sppro_zephyr *sp = ctx;
	uint32_t n = ring_buf_get(&sp->rx_rb, buf, (uint32_t)len);

	if (n == 0) {
		(void)k_sem_take(&sp->rx_sem,
				 K_MSEC(CONFIG_SPPRO_READ_TIMEOUT_MS));
		n = ring_buf_get(&sp->rx_rb, buf, (uint32_t)len);
	}
	return (int)n;
}

static int uart_write_cb(void *ctx, const uint8_t *buf, size_t len)
{
	struct sppro_zephyr *sp = ctx;

	/* The protocol is one request then one reply, so anything still in
	 * the buffer when a request starts is left over from an exchange that
	 * failed. Dropping it here is what puts the two ends back in step. */
	uart_irq_rx_disable(sp->uart);
	ring_buf_reset(&sp->rx_rb);
	k_sem_reset(&sp->rx_sem);
	uart_irq_rx_enable(sp->uart);

	for (size_t i = 0; i < len; i++) {
		uart_poll_out(sp->uart, buf[i]);
	}
	return (int)len;
}

int sppro_zephyr_init(struct sppro_zephyr *sp, const struct device *uart)
{
	sppro_transport_t t = {
		.read = uart_read_cb,
		.write = uart_write_cb,
		.ctx = sp,
	};
	int rc;

	if (sp == NULL || uart == NULL) {
		return SPPRO_ERR_ARG;
	}
	if (!device_is_ready(uart)) {
		LOG_ERR("UART %s is not ready", uart->name);
		return SPPRO_ERR_IO;
	}
	rc = sppro_zephyr_init_transport(sp, &t);
	if (rc != SPPRO_OK) {
		return rc;
	}
	sp->uart = uart;
	if (uart_irq_callback_user_data_set(uart, uart_isr, sp) != 0) {
		LOG_ERR("UART %s has no interrupt-driven support", uart->name);
		return SPPRO_ERR_IO;
	}
	uart_irq_rx_enable(uart);
	return SPPRO_OK;
}

#else /* !CONFIG_UART_INTERRUPT_DRIVEN */

int sppro_zephyr_init(struct sppro_zephyr *sp, const struct device *uart)
{
	ARG_UNUSED(sp);
	ARG_UNUSED(uart);
	LOG_ERR("the UART transport needs CONFIG_UART_INTERRUPT_DRIVEN");
	return SPPRO_ERR_IO;
}

#endif /* CONFIG_UART_INTERRUPT_DRIVEN */

int sppro_zephyr_init_transport(struct sppro_zephyr *sp,
				const sppro_transport_t *transport)
{
	if (sp == NULL || transport == NULL || transport->read == NULL ||
	    transport->write == NULL) {
		return SPPRO_ERR_ARG;
	}
	memset(sp, 0, sizeof(*sp));
	sp->transport = *transport;
	k_mutex_init(&sp->lock);
	k_sem_init(&sp->rx_sem, 0, 1);
	ring_buf_init(&sp->rx_rb, sizeof(sp->rx_buf), sp->rx_buf);
	strcpy(sp->password, CONFIG_SPPRO_DEFAULT_PASSWORD);
	sp->st.link = SPPRO_LINK_DOWN;
	if (default_instance == NULL) {
		default_instance = sp;
	}
	return SPPRO_OK;
}

struct sppro_zephyr *sppro_zephyr_default(void)
{
	return default_instance;
}

/* ----- session (all called with the lock held) ---------------------------- */

static void note_result(struct sppro_zephyr *sp, int rc)
{
	sp->st.queries++;
	sp->st.last_error = rc < 0 ? rc : SPPRO_OK;
	if (rc >= 0) {
		sp->st.ever_ok = true;
		sp->st.last_ok_ms = k_uptime_get();
		sp->fail_streak = 0;
		return;
	}
	sp->st.failures++;
	if (++sp->fail_streak >= CONFIG_SPPRO_RELOGIN_AFTER &&
	    sp->st.link == SPPRO_LINK_UP) {
		LOG_WRN("%d failed queries in a row, will log in again",
			sp->fail_streak);
		sp->st.link = SPPRO_LINK_DOWN;
	}
}

static int login_locked(struct sppro_zephyr *sp)
{
	int rc = sppro_session_login(&sp->transport, sp->password);

	if (rc == SPPRO_OK) {
		rc = sppro_session_read_scales(&sp->transport, &sp->scales);
	}
	note_result(sp, rc);
	if (rc == SPPRO_OK) {
		sp->st.link = SPPRO_LINK_UP;
		sp->st.logins++;
		LOG_INF("logged in");
	} else if (rc == SPPRO_ERR_LOGIN) {
		sp->st.link = SPPRO_LINK_REJECTED;
		LOG_WRN("the inverter refused the password");
	} else {
		sp->st.link = SPPRO_LINK_DOWN;
		LOG_DBG("login failed: %d", rc);
	}
	return rc;
}

/* ----- public API --------------------------------------------------------- */

int sppro_zephyr_set_password(struct sppro_zephyr *sp, const char *password)
{
	sppro_password_cb_t cb;
	size_t len;

	if (sp == NULL) {
		return SPPRO_ERR_ARG;
	}
	if (password == NULL) {
		password = CONFIG_SPPRO_DEFAULT_PASSWORD;
	}
	len = strlen(password);
	if (len == 0 || len > SPPRO_PASSWORD_MAX) {
		return SPPRO_ERR_ARG;
	}
	k_mutex_lock(&sp->lock, K_FOREVER);
	memcpy(sp->password, password, len + 1);
	sp->st.custom_password =
		strcmp(password, CONFIG_SPPRO_DEFAULT_PASSWORD) != 0;
	sp->st.link = SPPRO_LINK_DOWN;
	cb = sp->password_cb;
	k_mutex_unlock(&sp->lock);
	if (cb != NULL) {
		cb(password);
	}
	return SPPRO_OK;
}

void sppro_zephyr_on_password(struct sppro_zephyr *sp, sppro_password_cb_t cb)
{
	if (sp == NULL) {
		return;
	}
	k_mutex_lock(&sp->lock, K_FOREVER);
	sp->password_cb = cb;
	k_mutex_unlock(&sp->lock);
}

int sppro_zephyr_login(struct sppro_zephyr *sp)
{
	int rc;

	if (sp == NULL) {
		return SPPRO_ERR_ARG;
	}
	k_mutex_lock(&sp->lock, K_FOREVER);
	rc = login_locked(sp);
	k_mutex_unlock(&sp->lock);
	return rc;
}

int sppro_zephyr_ensure(struct sppro_zephyr *sp)
{
	uint8_t status[2];
	int rc;

	if (sp == NULL) {
		return SPPRO_ERR_ARG;
	}
	k_mutex_lock(&sp->lock, K_FOREVER);
	switch (sp->st.link) {
	case SPPRO_LINK_REJECTED:
		rc = SPPRO_ERR_LOGIN;
		break;
	case SPPRO_LINK_UP:
		rc = sppro_session_query(&sp->transport,
					 SPPRO_ADDR_LOGIN_STATUS, 1, status,
					 sizeof(status));
		note_result(sp, rc);
		if (rc < 0) {
			break;
		}
		if (sppro_u16(status) == 1) {
			rc = SPPRO_OK;
			break;
		}
		LOG_INF("the login has lapsed, logging in again");
		rc = login_locked(sp);
		break;
	default:
		rc = login_locked(sp);
		break;
	}
	k_mutex_unlock(&sp->lock);
	return rc;
}

int sppro_zephyr_read(struct sppro_zephyr *sp, const sppro_reg_t *reg,
		      double *value_out)
{
	int rc;

	if (sp == NULL || reg == NULL || value_out == NULL) {
		return SPPRO_ERR_ARG;
	}
	k_mutex_lock(&sp->lock, K_FOREVER);
	if (sp->st.link != SPPRO_LINK_UP) {
		/* Without a login there are no scale factors to apply. */
		rc = SPPRO_ERR_LOGIN;
	} else {
		rc = sppro_session_read(&sp->transport, reg, &sp->scales,
					value_out);
		note_result(sp, rc);
	}
	k_mutex_unlock(&sp->lock);
	return rc;
}

int sppro_zephyr_query(struct sppro_zephyr *sp, uint32_t address, int words,
		       uint8_t *data_out, size_t data_cap)
{
	int rc;

	if (sp == NULL) {
		return SPPRO_ERR_ARG;
	}
	k_mutex_lock(&sp->lock, K_FOREVER);
	rc = sppro_session_query(&sp->transport, address, words, data_out,
				 data_cap);
	note_result(sp, rc);
	k_mutex_unlock(&sp->lock);
	return rc;
}

enum sppro_probe sppro_zephyr_probe(struct sppro_zephyr *sp)
{
	const uint32_t addr = 0xa000;
	uint8_t req[8], resp[12];
	size_t got = 0;
	enum sppro_probe result;

	if (sp == NULL || sppro_build_query(req, sizeof(req), addr, 1) < 0) {
		return SPPRO_PROBE_SILENT;
	}
	k_mutex_lock(&sp->lock, K_FOREVER);
	if (sp->transport.write(sp->transport.ctx, req, sizeof(req)) ==
	    (int)sizeof(req)) {
		/* Same patience as the core: stop after 100 empty reads. */
		for (int empty = 0; got < sizeof(resp) && empty < 100;) {
			int n = sp->transport.read(sp->transport.ctx,
						   resp + got,
						   sizeof(resp) - got);
			if (n < 0) {
				break;
			}
			if (n == 0) {
				empty++;
				continue;
			}
			empty = 0;
			got += (size_t)n;
		}
	}
	k_mutex_unlock(&sp->lock);

	if (got == 0) {
		result = SPPRO_PROBE_SILENT;
	} else if (got == sizeof(resp) &&
		   sppro_parse_query_response(resp, got, addr, 1, NULL,
					      NULL) == SPPRO_OK) {
		result = SPPRO_PROBE_INVERTER;
	} else if (got == sizeof(req) && memcmp(req, resp, got) == 0) {
		result = SPPRO_PROBE_LOOPBACK;
	} else {
		result = SPPRO_PROBE_GARBLED;
	}
	return result;
}

int sppro_zephyr_get_scales(struct sppro_zephyr *sp, sppro_scales_t *out)
{
	int rc = SPPRO_OK;

	if (sp == NULL || out == NULL) {
		return SPPRO_ERR_ARG;
	}
	k_mutex_lock(&sp->lock, K_FOREVER);
	if (sp->st.link == SPPRO_LINK_UP) {
		*out = sp->scales;
	} else {
		rc = SPPRO_ERR_LOGIN;
	}
	k_mutex_unlock(&sp->lock);
	return rc;
}

void sppro_zephyr_get_status(struct sppro_zephyr *sp,
			     struct sppro_zephyr_status *out)
{
	if (sp == NULL || out == NULL) {
		return;
	}
	k_mutex_lock(&sp->lock, K_FOREVER);
	*out = sp->st;
	k_mutex_unlock(&sp->lock);
}
