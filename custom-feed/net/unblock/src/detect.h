/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef UNBLOCK_DETECT_H
#define UNBLOCK_DETECT_H

#include <stddef.h>

/*
 * Kernel log record of a detector rule ("unblock det=<id> IN=... SRC=<ip> ...",
 * possibly after the /dev/kmsg header "6,123,456,-;"): the detector and the
 * address that answered. Returns 0 if it is one.
 */
int parse_detection(const char *record, char *detector, size_t detector_len, char *ip,
		    size_t ip_len);

/* Next wait between rechecks of an address still blocked. */
int next_recheck_interval(int current, int initial, int max);

#endif
