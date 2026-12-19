/*
 * sppro-dump - read-only snapshot of a block of SP PRO memory.
 *
 * Logs in, reads `count` words starting at `start` using query frames, and
 * prints them eight to a line as hex. Two snapshots taken in different
 * inverter states can be compared with diff(1) to find which words hold
 * live measurements.
 *
 *   make dump
 *   ./build/sppro-dump [-b baud] [-c words_per_query] port start count [password]
 *
 * start and count take decimal or 0x hex. A block that cannot be read is
 * printed as "----" and the dump carries on. The only write sent to the
 * inverter is the login response.
 */
#define _DEFAULT_SOURCE
#define _POSIX_C_SOURCE 200809L

#include "sppro_core.h"
#include "serial.h"

#include <stdio.h>
#include <stdlib.h>
#include <time.h>

static int dump_read(void *ctx, uint8_t *buf, size_t len)
{
    return serial_fd_read(*(int *)ctx, buf, len);
}

static int dump_write(void *ctx, const uint8_t *buf, size_t len)
{
    return serial_fd_write(*(int *)ctx, buf, len);
}

static void usage(const char *argv0)
{
    fprintf(stderr, "usage: %s [-b baud] [-c words_per_query] port start count [password]\n",
            argv0);
}

int main(int argc, char **argv)
{
    int baud = 57600, chunk = 8, opt, fd, rc;
    unsigned long start, count, done = 0, failed = 0;
    const char *path, *password;
    sppro_transport_t t;
    char ts[32];
    time_t now;
    struct tm tm;

    while ((opt = getopt(argc, argv, "b:c:")) != -1) {
        switch (opt) {
        case 'b': baud = atoi(optarg); break;
        case 'c': chunk = atoi(optarg); break;
        default:  usage(argv[0]); return 2;
        }
    }
    if (optind + 2 >= argc) { usage(argv[0]); return 2; }
    if (chunk < 1 || chunk > 64) { fprintf(stderr, "words_per_query must be 1..64\n"); return 2; }
    path = argv[optind];
    start = strtoul(argv[optind + 1], NULL, 0);
    count = strtoul(argv[optind + 2], NULL, 0);
    password = (optind + 3 < argc) ? argv[optind + 3] : getenv("SPPRO_PASSWORD");
    if (!password) password = "";
    if (count < 1 || count > 65536) { fprintf(stderr, "count must be 1..65536\n"); return 2; }

    fd = serial_open(path, baud);
    if (fd < 0) return 1;
    t.read = dump_read;
    t.write = dump_write;
    t.ctx = &fd;

    rc = sppro_session_login(&t, password);
    if (rc != SPPRO_OK) {
        fprintf(stderr, "login failed (%d)\n", rc);
        close(fd);
        return 1;
    }

    now = time(NULL);
    localtime_r(&now, &tm);
    strftime(ts, sizeof(ts), "%Y-%m-%dT%H:%M:%S", &tm);
    printf("# sppro-dump %s start=0x%lx count=%lu\n", ts, start, count);

    while (done < count) {
        uint8_t data[128];
        int words = (count - done < (unsigned long)chunk) ? (int)(count - done) : chunk;
        int i;

        rc = sppro_session_query(&t, (uint32_t)(start + done), words, data, sizeof(data));
        if (rc < 0) {
            failed++;
            tcflush(fd, TCIFLUSH);
        }
        for (i = 0; i < words; i++) {
            if (i % 8 == 0) printf("%s0x%06lx:", i ? "\n" : "", start + done + (unsigned long)i);
            if (rc < 0) printf(" ----");
            else        printf(" %04x", sppro_u16(data + 2 * i));
        }
        printf("\n");
        fflush(stdout);
        done += (unsigned long)words;
    }
    if (failed) printf("# %lu block(s) could not be read\n", failed);
    close(fd);
    return failed ? 1 : 0;
}
