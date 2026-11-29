/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef UNBLOCK_PROBE_H
#define UNBLOCK_PROBE_H

#include <stddef.h>
#include <stdint.h>

/*
 * A connection the router opens itself to an address, through its normal
 * route: the TCP parameters the other end accepted the connection with, and
 * how it answered a TLS ClientHello for a name it can't know.
 */
struct probe_result {
	int connected;
	int first_byte;	 /* first byte of the answer: 0x16 handshake, 0x15 alert, -1 none */
	int peer_wscale; /* window scale the other end announced, -1 unknown */
	int peer_mss;	 /* segment size towards the other end, -1 unknown */
};

/* TLS 1.2/1.3 ClientHello for @sni; returns its length, 0 if it doesn't fit. */
size_t build_client_hello(uint8_t *buf, size_t cap, const char *sni, const uint8_t random[64]);

/* Returns 0 if the probe ran (see @r), -1 on a bad address. */
int probe(const char *ip, int port, const char *sni, int timeout_ms, struct probe_result *r);

/* Checks: how a probe tells a blocked address. */
enum check_type { CHECK_TLS, CHECK_FINGERPRINT };

struct check {
	char id[32];
	enum check_type type;
	int port;
	char sni[128];
	int blocked_on_handshake; /* tls: blocked when it answers with a handshake */
	int wscale, mss;	  /* fingerprint: expected values, -1 any */
	int timeout_ms;
};

enum verdict { VERDICT_UNKNOWN, VERDICT_OPEN, VERDICT_BLOCKED };

enum verdict check_verdict(const struct check *c, const struct probe_result *r);

#endif
