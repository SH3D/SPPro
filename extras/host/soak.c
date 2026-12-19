/*
 * sppro-soak - long-running logger for the Selectronic SP PRO.
 *
 * Logs in once, then polls a few registers on an interval and prints one
 * CSV line per poll. It is for answering two bench questions: does the login
 * expire, and does the link stay reliable over hours.
 *
 * Every poll also reads the login status word (0x1f0010), so an expired
 * session shows up as that column changing from 1. The tool does not log in
 * again on its own until SOAK_RELOGIN_AFTER polls in a row have failed or
 * shown a status other than 1. It then logs in once and reports the result,
 * so the log also shows whether a new login recovers the session.
 *
 *   make soak
 *   ./build/sppro-soak [-b baud] [-i seconds] /dev/ttyUSB0 [password]
 *
 * Lines starting with '#' are events. The only writes sent to the inverter
 * are login responses.
 */
#define _DEFAULT_SOURCE
#define _POSIX_C_SOURCE 200809L

#include "sppro_core.h"
#include "serial.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define SOAK_RELOGIN_AFTER 5

static int soak_read(void *ctx, uint8_t *buf, size_t len)
{
    return serial_fd_read(*(int *)ctx, buf, len);
}

static int soak_write(void *ctx, const uint8_t *buf, size_t len)
{
    return serial_fd_write(*(int *)ctx, buf, len);
}

/* Registers logged on every poll, in column order. */
static const char *const COLUMNS[] = {
    "BatteryVolts", "BattSocPercent", "DCBatteryPower", "ACGeneratorPower",
    "LoadAcPower", "Shunt1Power", "BatteryTemperature",
};
#define COLUMN_COUNT (sizeof(COLUMNS) / sizeof(COLUMNS[0]))

static void stamp(char *out, size_t cap)
{
    time_t now = time(NULL);
    struct tm tm;
    localtime_r(&now, &tm);
    strftime(out, cap, "%Y-%m-%dT%H:%M:%S", &tm);
}

static void event(const char *text, int rc)
{
    char ts[32];
    stamp(ts, sizeof(ts));
    printf("# %s %s (%d)\n", ts, text, rc);
}

int main(int argc, char **argv)
{
    int baud = 57600, interval = 10, opt, fd, rc;
    const char *path, *password;
    sppro_transport_t t;
    sppro_scales_t scales;
    struct timespec start, now;
    unsigned long polls = 0, bad_polls = 0;
    int bad_run = 0;
    size_t i;

    while ((opt = getopt(argc, argv, "b:i:")) != -1) {
        switch (opt) {
        case 'b': baud = atoi(optarg); break;
        case 'i': interval = atoi(optarg); break;
        default:
            fprintf(stderr, "usage: %s [-b baud] [-i seconds] port [password]\n", argv[0]);
            return 2;
        }
    }
    if (optind >= argc) {
        fprintf(stderr, "usage: %s [-b baud] [-i seconds] port [password]\n", argv[0]);
        return 2;
    }
    if (interval < 1) interval = 1;
    path = argv[optind];
    password = (optind + 1 < argc) ? argv[optind + 1] : getenv("SPPRO_PASSWORD");
    if (!password) password = "";

    setvbuf(stdout, NULL, _IOLBF, 0);  /* one line at a time into a log file */

    fd = serial_open(path, baud);
    if (fd < 0) return 1;
    t.read = soak_read;
    t.write = soak_write;
    t.ctx = &fd;

    rc = sppro_session_login(&t, password);
    event("login", rc);
    if (rc != SPPRO_OK) { close(fd); return 1; }
    rc = sppro_session_read_scales(&t, &scales);
    event("scales", rc);
    if (rc != SPPRO_OK) { close(fd); return 1; }

    printf("time,elapsed_s,login_status");
    for (i = 0; i < COLUMN_COUNT; i++) printf(",%s", COLUMNS[i]);
    printf(",result\n");

    clock_gettime(CLOCK_MONOTONIC, &start);
    for (;;) {
        char ts[32];
        uint8_t status[2] = {0, 0};
        int status_word = -1;
        int poll_rc;

        stamp(ts, sizeof(ts));
        clock_gettime(CLOCK_MONOTONIC, &now);
        printf("%s,%ld", ts, (long)(now.tv_sec - start.tv_sec));

        poll_rc = sppro_session_query(&t, SPPRO_ADDR_LOGIN_STATUS, 1, status, sizeof(status));
        if (poll_rc >= 0) {
            status_word = sppro_u16(status);
            poll_rc = SPPRO_OK;
        }
        printf(",%d", status_word);

        for (i = 0; i < COLUMN_COUNT; i++) {
            const sppro_reg_t *reg = sppro_reg_by_name(COLUMNS[i]);
            double value = NAN;
            /* After one failure skip the rest: each failed read waits out
             * the full reply timeout. */
            if (poll_rc == SPPRO_OK && reg)
                poll_rc = sppro_session_read(&t, reg, &scales, &value);
            if (isnan(value)) printf(",");
            else              printf(",%.2f", value);
        }
        printf(",%d\n", poll_rc);

        polls++;
        if (poll_rc != SPPRO_OK || status_word != 1) {
            bad_polls++;
            bad_run++;
            tcflush(fd, TCIFLUSH);  /* drop any late bytes before the next poll */
        } else {
            bad_run = 0;
        }

        if (bad_run >= SOAK_RELOGIN_AFTER) {
            event("bad polls in a row, logging in again", bad_run);
            rc = sppro_session_login(&t, password);
            event("login", rc);
            bad_run = 0;
        }
        if (polls % 360 == 0) {
            char line[64];
            snprintf(line, sizeof(line), "%lu polls, bad polls so far", polls);
            event(line, (int)bad_polls);
        }
        sleep((unsigned)interval);
    }
}
