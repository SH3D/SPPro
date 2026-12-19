/*
 * monitor.h - values the poll loop hands to the screen.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef MONITOR_H
#define MONITOR_H

#include <stdbool.h>
#include <stdint.h>

#include "sppro_zephyr.h"

struct monitor_values {
	bool valid;        /* false until the first complete poll            */
	int64_t at_ms;     /* k_uptime_get() when these values were read     */
	double batt_v;
	double soc;        /* percent                                        */
	double batt_w;     /* negative while the battery is charging         */
	double source_w;   /* negative while importing from the AC source    */
	double load_w;
	enum sppro_link link;
	int last_error;    /* result of the most recent poll                 */
};

/* Copy of the latest values. Safe from any thread. */
void monitor_get(struct monitor_values *out);

#endif /* MONITOR_H */
