/*
 * sppro_shell.c - `sppro` shell command: the on-target counterpart of the
 * host tools sppro-probe and sppro-dump. Read-only, apart from the login.
 *
 * SPDX-License-Identifier: MIT
 */
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include <zephyr/shell/shell.h>

#include "sppro_zephyr.h"

#define DUMP_WORDS_PER_QUERY 8
#define DUMP_MAX_WORDS       1024

static const char *err_text(int rc)
{
	switch (rc) {
	case SPPRO_OK:          return "ok";
	case SPPRO_ERR_ARG:     return "bad argument";
	case SPPRO_ERR_BUFFER:  return "buffer too small";
	case SPPRO_ERR_LENGTH:  return "wrong reply length";
	case SPPRO_ERR_CRC:     return "CRC error";
	case SPPRO_ERR_ECHO:    return "reply did not echo the request";
	case SPPRO_ERR_IO:      return "no reply";
	case SPPRO_ERR_LOGIN:   return "not logged in";
	case SPPRO_ERR_UNKNOWN: return "unknown register";
	default:                return "error";
	}
}

static struct sppro_zephyr *instance(const struct shell *sh)
{
	struct sppro_zephyr *sp = sppro_zephyr_default();

	if (sp == NULL) {
		shell_error(sh, "no SP PRO instance has been initialised");
	}
	return sp;
}

static int cmd_show(const struct shell *sh, size_t argc, char **argv)
{
	static const char *const link_text[] = {
		[SPPRO_LINK_DOWN] = "not logged in",
		[SPPRO_LINK_UP] = "logged in",
		[SPPRO_LINK_REJECTED] = "password refused",
	};
	struct sppro_zephyr *sp = instance(sh);
	struct sppro_zephyr_status st;

	ARG_UNUSED(argc);
	ARG_UNUSED(argv);
	if (sp == NULL) {
		return -ENODEV;
	}
	sppro_zephyr_get_status(sp, &st);
	shell_print(sh, "link:       %s", link_text[st.link]);
	shell_print(sh, "password:   %s",
		    st.custom_password ? "custom (not shown)" : "default");
	shell_print(sh, "last result: %s (%d)", err_text(st.last_error),
		    st.last_error);
	if (st.ever_ok) {
		shell_print(sh, "last reply: %lld s ago",
			    (k_uptime_get() - st.last_ok_ms) / 1000);
	} else {
		shell_print(sh, "last reply: never");
	}
	shell_print(sh, "queries:    %u, failed %u, logins %u", st.queries,
		    st.failures, st.logins);
	return 0;
}

static int cmd_probe(const struct shell *sh, size_t argc, char **argv)
{
	struct sppro_zephyr *sp = instance(sh);

	ARG_UNUSED(argc);
	ARG_UNUSED(argv);
	if (sp == NULL) {
		return -ENODEV;
	}
	switch (sppro_zephyr_probe(sp)) {
	case SPPRO_PROBE_INVERTER:
		shell_print(sh, "inverter: a valid reply was received");
		return 0;
	case SPPRO_PROBE_LOOPBACK:
		shell_print(sh, "loopback: the request came back unchanged, "
			    "so TX reaches RX");
		return 0;
	case SPPRO_PROBE_GARBLED:
		shell_error(sh, "garbled: bytes arrived that are not a reply. "
			    "Check the baud rate and the ground.");
		return -EIO;
	default:
		shell_error(sh, "silent: nothing was received. Check TX and "
			    "RX are not swapped and the level shifter has "
			    "power.");
		return -EIO;
	}
}

static int do_login(const struct shell *sh, struct sppro_zephyr *sp)
{
	int rc = sppro_zephyr_login(sp);

	if (rc == SPPRO_OK) {
		shell_print(sh, "accepted");
	} else if (rc == SPPRO_ERR_LOGIN) {
		shell_error(sh, "rejected: the inverter refused the password");
	} else {
		shell_error(sh, "login failed: %s (%d)", err_text(rc), rc);
	}
	return rc == SPPRO_OK ? 0 : -EIO;
}

static int cmd_login(const struct shell *sh, size_t argc, char **argv)
{
	struct sppro_zephyr *sp = instance(sh);

	ARG_UNUSED(argc);
	ARG_UNUSED(argv);
	return sp == NULL ? -ENODEV : do_login(sh, sp);
}

/* One argument only, so a password with spaces has to be quoted and a
 * missing quote is reported and not kept as a shortened password. */
static int cmd_password(const struct shell *sh, size_t argc, char **argv)
{
	struct sppro_zephyr *sp = instance(sh);
	const char *pw = argv[1];

	ARG_UNUSED(argc);
	if (sp == NULL) {
		return -ENODEV;
	}
	if (strcmp(pw, "default") == 0) {
		pw = NULL;
	}
	if (sppro_zephyr_set_password(sp, pw) != SPPRO_OK) {
		shell_error(sh, "the password must be 1 to %d characters",
			    SPPRO_PASSWORD_MAX);
		return -EINVAL;
	}
	shell_print(sh, "password set, logging in");
	return do_login(sh, sp);
}

static int cmd_scales(const struct shell *sh, size_t argc, char **argv)
{
	struct sppro_zephyr *sp = instance(sh);
	sppro_scales_t s;
	int rc;

	ARG_UNUSED(argc);
	ARG_UNUSED(argv);
	if (sp == NULL) {
		return -ENODEV;
	}
	rc = sppro_zephyr_get_scales(sp, &s);
	if (rc != SPPRO_OK) {
		shell_error(sh, "%s", err_text(rc));
		return -EIO;
	}
	shell_print(sh, "ac_volts=%u ac_current=%u dc_volts=%u dc_current=%u "
		    "temperature=%u internal_voltages=%u", s.ac_volts,
		    s.ac_current, s.dc_volts, s.dc_current, s.temperature,
		    s.internal_voltages);
	return 0;
}

static int read_one(const struct shell *sh, struct sppro_zephyr *sp,
		    const sppro_reg_t *reg)
{
	double v;
	int rc = sppro_zephyr_read(sp, reg, &v);

	if (rc != SPPRO_OK) {
		shell_error(sh, "%-26s %s (%d)", reg->name, err_text(rc), rc);
		return rc;
	}
	if (isnan(v)) {
		shell_print(sh, "%-26s no sensor", reg->name);
	} else if (reg->conv == SPPRO_C_SHUNT_NAME) {
		shell_print(sh, "%-26s %s", reg->name,
			    sppro_shunt_name((int)v));
	} else {
		shell_print(sh, "%-26s %.2f %s", reg->name, v, reg->units);
	}
	return SPPRO_OK;
}

static int cmd_read(const struct shell *sh, size_t argc, char **argv)
{
	struct sppro_zephyr *sp = instance(sh);
	int rc;

	if (sp == NULL) {
		return -ENODEV;
	}
	rc = sppro_zephyr_ensure(sp);
	if (rc != SPPRO_OK) {
		shell_error(sh, "%s (%d)", err_text(rc), rc);
		return -EIO;
	}
	if (argc == 2) {
		const sppro_reg_t *reg = sppro_reg_by_name(argv[1]);

		if (reg == NULL) {
			shell_error(sh, "unknown register %s", argv[1]);
			return -EINVAL;
		}
		return read_one(sh, sp, reg) == SPPRO_OK ? 0 : -EIO;
	}
	for (size_t i = 0; i < SPPRO_REGISTER_COUNT; i++) {
		/* A register that fails is reported and the rest are still
		 * read, unless the inverter has stopped answering. */
		if (read_one(sh, sp, &SPPRO_REGISTERS[i]) == SPPRO_ERR_IO) {
			return -EIO;
		}
	}
	return 0;
}

static int cmd_dump(const struct shell *sh, size_t argc, char **argv)
{
	struct sppro_zephyr *sp = instance(sh);
	uint8_t data[DUMP_WORDS_PER_QUERY * 2];
	char line[DUMP_WORDS_PER_QUERY * 5 + 1];
	unsigned long addr, count = DUMP_WORDS_PER_QUERY;
	char *end;

	if (sp == NULL) {
		return -ENODEV;
	}
	addr = strtoul(argv[1], &end, 0);
	if (*end != '\0') {
		shell_error(sh, "bad address %s", argv[1]);
		return -EINVAL;
	}
	if (argc == 3) {
		count = strtoul(argv[2], &end, 0);
		if (*end != '\0' || count == 0 || count > DUMP_MAX_WORDS) {
			shell_error(sh, "the word count must be 1 to %d",
				    DUMP_MAX_WORDS);
			return -EINVAL;
		}
	}
	while (count > 0) {
		int words = MIN(count, DUMP_WORDS_PER_QUERY);
		int rc = sppro_zephyr_query(sp, (uint32_t)addr, words, data,
					    sizeof(data));
		int pos = 0;

		for (int i = 0; i < words; i++) {
			if (rc < 0) {
				pos += snprintk(line + pos, sizeof(line) - pos,
						" ----");
			} else {
				pos += snprintk(line + pos, sizeof(line) - pos,
						" %04x",
						sppro_u16(data + 2 * i));
			}
		}
		shell_print(sh, "0x%06lx:%s", addr, line);
		addr += words;
		count -= words;
	}
	return 0;
}

/* An extensible set, so an application can add its own subcommands with
 * SHELL_SUBCMD_ADD((sppro), ...). */
SHELL_SUBCMD_SET_CREATE(sppro_cmds, (sppro));

SHELL_SUBCMD_ADD((sppro), show, NULL, "Link state and counters", cmd_show, 1,
		 0);
SHELL_SUBCMD_ADD((sppro), probe, NULL,
		 "Check the wiring: silent, loopback or inverter", cmd_probe,
		 1, 0);
SHELL_SUBCMD_ADD((sppro), login, NULL, "Log in with the current password",
		 cmd_login, 1, 0);
SHELL_SUBCMD_ADD((sppro), password, NULL,
		 "Set the serial port password and log in: "
		 "password \"<text>\" | default",
		 cmd_password, 2, 0);
SHELL_SUBCMD_ADD((sppro), scales, NULL, "Scale factors from the last login",
		 cmd_scales, 1, 0);
SHELL_SUBCMD_ADD((sppro), read, NULL,
		 "Read one register, or all: read [name]", cmd_read, 1, 1);
SHELL_SUBCMD_ADD((sppro), dump, NULL,
		 "Raw words in hex: dump <address> [words]", cmd_dump, 2, 1);

SHELL_CMD_REGISTER(sppro, &sppro_cmds, "Selectronic SP PRO (read-only)", NULL);
