/*
 * sppro-probe - first-contact bring-up tool for the Selectronic SP PRO.
 *
 * Runs the protocol one step at a time and prints every byte sent and
 * received, so a cabling, baud or password problem can be told apart:
 *
 *   1. listen for unsolicited bytes on the line
 *   2. send one query (1 word at 0xa000) and show the raw reply
 *   3. log in (MD5 challenge/response)
 *   4. read the six scale factors
 *   5. read every register in SPPRO_REGISTERS once, raw and scaled
 *
 *   make probe
 *   ./build/sppro-probe [-b baud] [-q] /dev/ttyUSB0 [password]
 *
 * -b baud   line speed, default 57600 (SP PRO Port 2 defaults to 9600)
 * -q        quiet: do not print the TX/RX hex trace after step 2
 *
 * The password may also be set via SPPRO_PASSWORD. The only write sent to the
 * inverter is the login response.
 */
#define _DEFAULT_SOURCE  /* cfmakeraw, CRTSCTS under -std=c99 */
#define _POSIX_C_SOURCE 200809L

#include "sppro_core.h"
#include "serial.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <time.h>

/* ----- tracing transport --------------------------------------------------- */

typedef struct {
    int fd;
    int trace;
} probe_ctx_t;

static void hexdump(const char *tag, const uint8_t *buf, size_t len)
{
    size_t i;
    printf("    %s", tag);
    for (i = 0; i < len; i++) {
        if (i && i % 16 == 0) printf("\n       ");
        printf(" %02x", buf[i]);
    }
    printf("\n");
}

static int probe_read(void *ctx, uint8_t *buf, size_t len)
{
    probe_ctx_t *p = (probe_ctx_t *)ctx;
    int n = serial_fd_read(p->fd, buf, len);
    if (n > 0 && p->trace) hexdump("RX", buf, (size_t)n);
    return n;
}

static int probe_write(void *ctx, const uint8_t *buf, size_t len)
{
    probe_ctx_t *p = (probe_ctx_t *)ctx;
    int n = serial_fd_write(p->fd, buf, len);
    if (n > 0 && p->trace) hexdump("TX", buf, (size_t)n);
    return n;
}

static const char *status_text(int rc)
{
    switch (rc) {
    case SPPRO_OK:          return "ok";
    case SPPRO_ERR_ARG:     return "bad argument";
    case SPPRO_ERR_BUFFER:  return "buffer too small";
    case SPPRO_ERR_LENGTH:  return "unexpected response length";
    case SPPRO_ERR_CRC:     return "CRC check failed";
    case SPPRO_ERR_ECHO:    return "response did not echo the request";
    case SPPRO_ERR_IO:      return "read/write error or timeout";
    case SPPRO_ERR_LOGIN:   return "login rejected";
    case SPPRO_ERR_UNKNOWN: return "unknown register";
    default:                return "unknown error";
    }
}

static double elapsed_since(const struct timespec *start)
{
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (double)(now.tv_sec - start->tv_sec) +
           (double)(now.tv_nsec - start->tv_nsec) / 1e9;
}

/* Read up to `cap` bytes, stopping when `want` have arrived or `seconds`
 * have passed. Returns the number of bytes read, or -1 on error. */
static int read_for(int fd, uint8_t *buf, size_t cap, size_t want, double seconds)
{
    struct timespec start;
    size_t got = 0;
    clock_gettime(CLOCK_MONOTONIC, &start);
    while (got < want && got < cap && elapsed_since(&start) < seconds) {
        int n = serial_fd_read(fd, buf + got, cap - got);
        if (n < 0) return -1;
        got += (size_t)n;
    }
    return (int)got;
}

/* ----- steps --------------------------------------------------------------- */

static void show_modem_lines(int fd)
{
    int bits = 0;
    if (ioctl(fd, TIOCMGET, &bits) != 0) return;
    printf("    modem lines: DCD=%d DSR=%d CTS=%d RI=%d\n",
           !!(bits & TIOCM_CAR), !!(bits & TIOCM_DSR),
           !!(bits & TIOCM_CTS), !!(bits & TIOCM_RNG));
}

static int step_listen(int fd)
{
    uint8_t buf[256];
    int n;
    printf("[1] Listening for 1 second before sending anything\n");
    show_modem_lines(fd);
    n = read_for(fd, buf, sizeof(buf), sizeof(buf), 1.0);
    if (n < 0) { printf("    read error\n"); return -1; }
    if (n == 0) {
        printf("    line is quiet, as expected\n");
    } else {
        printf("    %d unsolicited byte(s) received:\n", n);
        hexdump("RX", buf, (size_t)n);
        printf("    The SP PRO only answers queries, so something else is\n"
               "    driving this line, or the baud rate is wrong.\n");
    }
    return 0;
}

static int step_first_query(int fd)
{
    uint8_t req[8];
    uint8_t resp[64];
    const uint8_t *data;
    size_t data_len;
    size_t want = sppro_query_response_len(1);
    int n, rc;

    printf("[2] Query 1 word at 0xa000\n");
    sppro_build_query(req, sizeof(req), 0xa000u, 1);
    tcflush(fd, TCIFLUSH);
    hexdump("TX", req, sizeof(req));
    if (serial_fd_write(fd, req, sizeof(req)) != (int)sizeof(req)) {
        printf("    write failed\n");
        return -1;
    }
    n = read_for(fd, resp, sizeof(resp), want, 2.0);
    if (n < 0) { printf("    read error\n"); return -1; }
    if (n == 0) {
        printf("    no reply within 2 seconds\n"
               "    Check: TXD and RXD crossed over (RJ45 pin 3 to adapter RX,\n"
               "    pin 6 to adapter TX), ground on pin 4, the right SP PRO\n"
               "    port, and that port's baud rate (try -b 9600).\n");
        return -1;
    }
    hexdump("RX", resp, (size_t)n);

    rc = sppro_parse_query_response(resp, (size_t)n, 0xa000u, 1, &data, &data_len);
    if (rc == SPPRO_OK) {
        printf("    valid reply, data word = 0x%04x\n", sppro_u16(data));
        return 0;
    }
    if ((size_t)n == sizeof(req) && memcmp(req, resp, sizeof(req)) == 0) {
        printf("    only the 8 request bytes came back, with no data\n"
               "    This is what a loopback (TX wired to RX) looks like. The\n"
               "    adapter works; the SP PRO is not answering.\n");
    } else if ((size_t)n < want) {
        printf("    short reply: %d of %u bytes (%s)\n", n, (unsigned)want,
               status_text(rc));
    } else {
        printf("    reply rejected: %s\n"
               "    Garbled bytes usually mean the wrong baud rate.\n",
               status_text(rc));
    }
    return -1;
}

static int step_login(const sppro_transport_t *t, const char *password)
{
    int rc;
    printf("[3] Login (password %s)\n", password[0] ? "supplied" : "blank");
    rc = sppro_session_login(t, password);
    if (rc != SPPRO_OK) {
        printf("    login failed: %s\n", status_text(rc));
        if (rc == SPPRO_ERR_LOGIN)
            printf("    The handshake completed and the SP PRO said no, so the\n"
                   "    link is good and the serial password is wrong.\n");
        return -1;
    }
    printf("    logged in\n");
    return 0;
}

static int step_scales(const sppro_transport_t *t, sppro_scales_t *scales)
{
    int rc;
    printf("[4] Scale factors at %u\n", (unsigned)SPPRO_ADDR_SCALES);
    rc = sppro_session_read_scales(t, scales);
    if (rc != SPPRO_OK) {
        printf("    failed: %s\n", status_text(rc));
        return -1;
    }
    printf("    ac_volts=%u ac_current=%u dc_volts=%u dc_current=%u "
           "temperature=%u internal_voltages=%u\n",
           scales->ac_volts, scales->ac_current, scales->dc_volts,
           scales->dc_current, scales->temperature, scales->internal_voltages);
    return 0;
}

static int step_registers(const sppro_transport_t *t, const sppro_scales_t *scales)
{
    size_t i;
    int failures = 0;
    printf("[5] Registers\n");
    for (i = 0; i < SPPRO_REGISTER_COUNT; i++) {
        const sppro_reg_t *reg = &SPPRO_REGISTERS[i];
        uint8_t data[4] = {0, 0, 0, 0};
        int words = sppro_type_words(reg->type);
        int rc = sppro_session_query(t, reg->address, words, data, sizeof(data));
        char raw[16];

        if (rc < 0) {
            printf("    %-26s 0x%04x  %s\n", reg->name, (unsigned)reg->address,
                   status_text(rc));
            failures++;
            continue;
        }
        if (words == 2)
            snprintf(raw, sizeof(raw), "0x%08lx", (unsigned long)sppro_u32(data));
        else
            snprintf(raw, sizeof(raw), "0x%04x", sppro_u16(data));

        if (isnan(sppro_decode(reg, data, scales)))
            printf("    %-26s 0x%04x  raw %-10s  %12s\n", reg->name,
                   (unsigned)reg->address, raw, "no sensor");
        else if (reg->conv == SPPRO_C_SHUNT_NAME)
            printf("    %-26s 0x%04x  raw %-10s  %s\n", reg->name,
                   (unsigned)reg->address, raw,
                   sppro_shunt_name((int)sppro_decode(reg, data, scales)));
        else
            printf("    %-26s 0x%04x  raw %-10s  %12.2f %s\n", reg->name,
                   (unsigned)reg->address, raw,
                   sppro_decode(reg, data, scales), reg->units);
    }
    return failures ? -1 : 0;
}

/* ----- main ---------------------------------------------------------------- */

static void usage(const char *argv0)
{
    fprintf(stderr, "usage: %s [-b baud] [-q] port [password]\n", argv0);
}

int main(int argc, char **argv)
{
    int baud = 57600;
    int trace = 1;
    const char *path, *password;
    probe_ctx_t ctx;
    sppro_transport_t t;
    sppro_scales_t scales;
    int opt, rc = 1;

    while ((opt = getopt(argc, argv, "b:q")) != -1) {
        switch (opt) {
        case 'b': baud = atoi(optarg); break;
        case 'q': trace = 0; break;
        default:  usage(argv[0]); return 2;
        }
    }
    if (optind >= argc) { usage(argv[0]); return 2; }
    path = argv[optind];
    password = (optind + 1 < argc) ? argv[optind + 1] : getenv("SPPRO_PASSWORD");
    if (!password) password = "";

    ctx.fd = serial_open(path, baud);
    if (ctx.fd < 0) return 1;
    ctx.trace = trace;
    t.read = probe_read;
    t.write = probe_write;
    t.ctx = &ctx;

    printf("%s at %d 8N1\n", path, baud);
    if (step_listen(ctx.fd) == 0 &&
        step_first_query(ctx.fd) == 0 &&
        step_login(&t, password) == 0 &&
        step_scales(&t, &scales) == 0 &&
        step_registers(&t, &scales) == 0) {
        printf("All steps passed.\n");
        rc = 0;
    }
    close(ctx.fd);
    return rc;
}
