/*
 * sppro-console - Linux serial-console dashboard for the Selectronic SP PRO.
 *
 * Opens the SP PRO serial port (57600 8N1), logs in, then polls the key
 * registers on an interval and prints a refreshing table. Demonstrates wiring
 * the portable core (src/sppro_core.c) to a real transport via termios.
 *
 *   make host
 *   ./build/sppro-console /dev/ttyUSB0 [password] [interval_seconds]
 *
 * The password is the SP PRO serial-port password, set with SP LINK. Pass ""
 * (or omit) if no password is configured. It may also be set via SPPRO_PASSWORD.
 */
#define _DEFAULT_SOURCE  /* cfmakeraw, CRTSCTS, sleep() under -std=c99 */

#include "sppro_core.h"

#include "serial.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ----- termios transport -------------------------------------------------- */

static int serial_read(void *ctx, uint8_t *buf, size_t len)
{
    return serial_fd_read(*(int *)ctx, buf, len);
}

static int serial_write(void *ctx, const uint8_t *buf, size_t len)
{
    return serial_fd_write(*(int *)ctx, buf, len);
}

/* ----- dashboard ---------------------------------------------------------- */

/* Registers shown on the dashboard (names must exist in SPPRO_REGISTERS). */
static const char *const DASHBOARD[] = {
    "BatteryVolts", "BattSocPercent", "BatteryTemperature", "DCBatteryPower",
    "LoadAcPower", "CombinedKacoAcPowerHiRes", "ACGeneratorPower",
    "Shunt1Power", "Shunt2Power",
    "DCkWhInToday", "DCkWhOutToday", "ACLoadkWhTotalAcc", "TotalKacokWhTotalAcc",
};

static void print_dashboard(const sppro_transport_t *t, const sppro_scales_t *scales)
{
    size_t i;
    printf("\033[2J\033[H");  /* clear screen, home cursor */
    printf("== Selectronic SP PRO ==\n\n");
    for (i = 0; i < sizeof(DASHBOARD) / sizeof(DASHBOARD[0]); i++) {
        const sppro_reg_t *reg = sppro_reg_by_name(DASHBOARD[i]);
        double value;
        int rc;
        if (!reg) continue;
        rc = sppro_session_read(t, reg, scales, &value);
        if (rc != SPPRO_OK) {
            printf("  %-26s   (read error %d)\n", reg->description, rc);
            continue;
        }
        if (isnan(value))
            printf("  %-26s %12s\n", reg->description, "no sensor");
        else if (reg->conv == SPPRO_C_SHUNT_NAME)
            printf("  %-26s %12s\n", reg->description, sppro_shunt_name((int)value));
        else
            printf("  %-26s %12.2f %-3s\n", reg->description, value, reg->units);
    }
    fflush(stdout);
}

int main(int argc, char **argv)
{
    const char *path = (argc > 1) ? argv[1] : "/dev/ttyUSB0";
    const char *password = (argc > 2) ? argv[2] : getenv("SPPRO_PASSWORD");
    int interval = (argc > 3) ? atoi(argv[3]) : 5;
    int fd, rc;
    sppro_transport_t t;
    sppro_scales_t scales;

    if (!password) password = "";
    if (interval < 1) interval = 1;

    fd = serial_open(path, 57600);
    if (fd < 0) return 1;

    t.read = serial_read;
    t.write = serial_write;
    t.ctx = &fd;

    rc = sppro_session_login(&t, password);
    if (rc != SPPRO_OK) {
        fprintf(stderr, "login failed (%d) - check cabling and serial password\n", rc);
        close(fd);
        return 1;
    }
    rc = sppro_session_read_scales(&t, &scales);
    if (rc != SPPRO_OK) {
        fprintf(stderr, "could not read scale factors (%d)\n", rc);
        close(fd);
        return 1;
    }

    for (;;) {
        print_dashboard(&t, &scales);
        sleep((unsigned)interval);
    }

    close(fd); /* not reached */
    return 0;
}
