/* SPDX-License-Identifier: GPL-2.0-only */
#include "detect.h"
#include "json_extract.h"

#include <string.h>

static int copy_field(const char *start, char *out, size_t out_len)
{
	size_t n = strcspn(start, " \n");

	if (!n || n >= out_len)
		return -1;
	memcpy(out, start, n);
	out[n] = 0;
	return 0;
}

int parse_detection(const char *record, char *detector, size_t detector_len, char *ip,
		    size_t ip_len)
{
	const char *det = strstr(record, "unblock det=");
	const char *src;

	if (!det)
		return -1;
	src = strstr(det, " SRC=");
	if (!src)
		return -1;
	if (copy_field(det + strlen("unblock det="), detector, detector_len) ||
	    copy_field(src + strlen(" SRC="), ip, ip_len))
		return -1;
	return address_family(ip) ? 0 : -1;
}

int next_recheck_interval(int current, int initial, int max)
{
	long next = current > 0 ? (long)current * 2 : initial;

	return next > max ? max : (int)next;
}
