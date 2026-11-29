/* SPDX-License-Identifier: GPL-2.0-only */
#define _GNU_SOURCE
#include "probe.h"

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

static void put16(uint8_t *p, size_t v)
{
	p[0] = (uint8_t)(v >> 8);
	p[1] = (uint8_t)v;
}

size_t build_client_hello(uint8_t *buf, size_t cap, const char *sni, const uint8_t random[64])
{
	static const uint8_t suites[] = {
		0x13, 0x01, 0x13, 0x02, 0x13, 0x03, 0xc0, 0x2b, 0xc0, 0x2f, 0xc0, 0x2c, 0xc0, 0x30,
		0xcc, 0xa9, 0xcc, 0xa8, 0xc0, 0x13, 0xc0, 0x14, 0x00, 0x9c, 0x00, 0x9d, 0x00, 0x2f,
		0x00, 0x35,
	};
	static const uint8_t fixed_ext[] = {
		/* supported_groups: x25519, secp256r1, secp384r1 */
		0x00, 0x0a, 0x00, 0x08, 0x00, 0x06, 0x00, 0x1d, 0x00, 0x17, 0x00, 0x18,
		/* ec_point_formats: uncompressed */
		0x00, 0x0b, 0x00, 0x02, 0x01, 0x00,
		/* signature_algorithms */
		0x00, 0x0d, 0x00, 0x14, 0x00, 0x12, 0x04, 0x03, 0x08, 0x04, 0x04, 0x01, 0x05, 0x03,
		0x08, 0x05, 0x05, 0x01, 0x08, 0x06, 0x06, 0x01, 0x02, 0x01,
		/* supported_versions: TLS 1.3, 1.2 */
		0x00, 0x2b, 0x00, 0x05, 0x04, 0x03, 0x04, 0x03, 0x03,
		/* psk_key_exchange_modes: psk_dhe_ke */
		0x00, 0x2d, 0x00, 0x02, 0x01, 0x01,
	};
	size_t name_len = strlen(sni);
	size_t sni_ext = name_len ? 9 + name_len : 0;
	size_t key_share_ext = 4 + 2 + 4 + 32;
	size_t ext_len = sni_ext + sizeof(fixed_ext) + key_share_ext;
	size_t hello_len = 2 + 32 + 1 + 32 + 2 + sizeof(suites) + 2 + 2 + ext_len;
	size_t total = 5 + 4 + hello_len;
	uint8_t *p = buf;

	if (total > cap || name_len > 255)
		return 0;

	/* record and handshake headers */
	*p++ = 0x16;
	*p++ = 0x03;
	*p++ = 0x01;
	put16(p, 4 + hello_len);
	p += 2;
	*p++ = 0x01;
	*p++ = 0;
	put16(p, hello_len);
	p += 2;

	*p++ = 0x03;
	*p++ = 0x03;
	memcpy(p, random, 32);
	p += 32;
	*p++ = 32; /* legacy session id */
	memcpy(p, random + 32, 32);
	p += 32;
	put16(p, sizeof(suites));
	p += 2;
	memcpy(p, suites, sizeof(suites));
	p += sizeof(suites);
	*p++ = 1; /* compression: null */
	*p++ = 0;
	put16(p, ext_len);
	p += 2;

	if (name_len) {
		put16(p, 0x0000);
		put16(p + 2, 5 + name_len);
		put16(p + 4, 3 + name_len);
		p[6] = 0; /* host_name */
		put16(p + 7, name_len);
		memcpy(p + 9, sni, name_len);
		p += sni_ext;
	}
	memcpy(p, fixed_ext, sizeof(fixed_ext));
	p += sizeof(fixed_ext);

	/* key_share: an x25519 share (any 32 bytes are a valid public key) */
	put16(p, 0x0033);
	put16(p + 2, 2 + 4 + 32);
	put16(p + 4, 4 + 32);
	put16(p + 6, 0x001d);
	put16(p + 8, 32);
	memcpy(p + 10, random, 32);
	p += key_share_ext;

	return (size_t)(p - buf);
}

static long ms_since(const struct timespec *start)
{
	struct timespec now;

	clock_gettime(CLOCK_MONOTONIC, &now);
	return (now.tv_sec - start->tv_sec) * 1000 + (now.tv_nsec - start->tv_nsec) / 1000000;
}

static void fill_random(uint8_t *buf, size_t len)
{
	int fd = open("/dev/urandom", O_RDONLY | O_CLOEXEC);
	ssize_t got = fd >= 0 ? read(fd, buf, len) : -1;

	if (got != (ssize_t)len) {
		size_t i;

		for (i = 0; i < len; i++)
			buf[i] = (uint8_t)(i * 151 + 7);
	}
	if (fd >= 0)
		close(fd);
}

int probe(const char *ip, int port, const char *sni, int timeout_ms, struct probe_result *r)
{
	struct sockaddr_storage addr;
	socklen_t addr_len;
	struct timespec start;
	uint8_t hello[512], random[64], answer[8];
	size_t hello_len;
	int fd, err = 0;
	socklen_t err_len = sizeof(err);
	struct pollfd pfd;

	memset(r, 0, sizeof(*r));
	r->first_byte = r->peer_wscale = r->peer_mss = -1;

	memset(&addr, 0, sizeof(addr));
	if (inet_pton(AF_INET, ip, &((struct sockaddr_in *)&addr)->sin_addr) == 1) {
		((struct sockaddr_in *)&addr)->sin_family = AF_INET;
		((struct sockaddr_in *)&addr)->sin_port = htons((uint16_t)port);
		addr_len = sizeof(struct sockaddr_in);
	} else if (inet_pton(AF_INET6, ip, &((struct sockaddr_in6 *)&addr)->sin6_addr) == 1) {
		((struct sockaddr_in6 *)&addr)->sin6_family = AF_INET6;
		((struct sockaddr_in6 *)&addr)->sin6_port = htons((uint16_t)port);
		addr_len = sizeof(struct sockaddr_in6);
	} else {
		return -1;
	}

	fd = socket(addr.ss_family, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
	if (fd < 0)
		return 0;
	clock_gettime(CLOCK_MONOTONIC, &start);
	if (connect(fd, (struct sockaddr *)&addr, addr_len) && errno != EINPROGRESS)
		goto out;
	pfd.fd = fd;
	pfd.events = POLLOUT;
	if (poll(&pfd, 1, timeout_ms) <= 0)
		goto out;
	if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &err_len) || err)
		goto out;
	r->connected = 1;

	{
		struct tcp_info info;
		socklen_t len = sizeof(info);

		memset(&info, 0, sizeof(info));
		if (!getsockopt(fd, IPPROTO_TCP, TCP_INFO, &info, &len)) {
			if (info.tcpi_options & TCPI_OPT_WSCALE)
				r->peer_wscale = info.tcpi_snd_wscale;
			r->peer_mss = (int)info.tcpi_snd_mss;
		}
	}

	fill_random(random, sizeof(random));
	hello_len = build_client_hello(hello, sizeof(hello), sni, random);
	if (!hello_len || send(fd, hello, hello_len, MSG_NOSIGNAL) != (ssize_t)hello_len)
		goto out;

	pfd.events = POLLIN;
	while (1) {
		long left = timeout_ms - ms_since(&start);
		ssize_t got;

		if (left <= 0 || poll(&pfd, 1, (int)left) <= 0)
			break;
		got = recv(fd, answer, sizeof(answer), 0);
		if (got > 0)
			r->first_byte = answer[0];
		if (got >= 0 || (errno != EAGAIN && errno != EINTR))
			break;
	}
out:
	close(fd);
	return 0;
}

enum verdict check_verdict(const struct check *c, const struct probe_result *r)
{
	if (!r->connected)
		return VERDICT_UNKNOWN;
	if (c->type == CHECK_FINGERPRINT) {
		if (c->wscale >= 0 && r->peer_wscale != c->wscale)
			return VERDICT_BLOCKED;
		if (c->mss >= 0 && r->peer_mss != c->mss)
			return VERDICT_BLOCKED;
		return VERDICT_OPEN;
	}
	/* tls: the answer to a name the real server can't know */
	if (r->first_byte == 0x16)
		return c->blocked_on_handshake ? VERDICT_BLOCKED : VERDICT_OPEN;
	if (r->first_byte == 0x15 || r->first_byte == -1)
		return c->blocked_on_handshake ? VERDICT_OPEN : VERDICT_BLOCKED;
	return VERDICT_UNKNOWN;
}
