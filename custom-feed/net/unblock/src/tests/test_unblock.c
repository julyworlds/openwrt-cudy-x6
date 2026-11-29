/* SPDX-License-Identifier: GPL-2.0-only */
#include "../detect.h"
#include "../json_extract.h"
#include "../probe.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures, checks;

#define CHECK(cond)                                                              \
	do {                                                                     \
		checks++;                                                        \
		if (!(cond)) {                                                   \
			failures++;                                              \
			fprintf(stderr, "%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #cond); \
		}                                                                \
	} while (0)

struct found {
	char text[1024];
	int n;
};

static void add(const char *ip, void *ctx)
{
	struct found *f = ctx;

	if (f->n)
		strcat(f->text, " ");
	strcat(f->text, ip);
	f->n++;
}

/* Feed in chunks of @chunk bytes (1 = byte by byte). */
static struct found extract(const char *doc, size_t chunk, const char *items, const char *ip,
			    const char *cond, const char *value, int *error)
{
	struct found f = {"", 0};
	struct jx jx;
	size_t i, len = strlen(doc);

	*error = jx_init(&jx, items, ip, cond, value, add, &f);
	for (i = 0; !*error && i < len; i += chunk)
		*error = jx_feed(&jx, doc + i, len - i < chunk ? len - i : chunk);
	return f;
}

static const char *hayahora =
	"{\"lastUpdate\":\"2026-11-29 15:50:51Z\",\"data\":["
	"{\"ip\":\"104.16.93.114\",\"isp\":\"DIGI\",\"description\":\"Cloudflare\","
	"\"stateChanges\":[{\"timestamp\":\"a\",\"state\":true},{\"timestamp\":\"b\",\"state\":false}]},"
	"{\"ip\":\"104.21.0.161\",\"isp\":\"DIGI\",\"description\":\"Cloud, \\\"flare\\\" [x] {y}\","
	"\"stateChanges\":[{\"timestamp\":\"a\",\"state\":false},{\"timestamp\":\"b\",\"state\":true}]},"
	"{\"ip\":\"104.21.0.161\",\"isp\":\"Orange\",\"stateChanges\":[{\"state\":true}]},"
	"{\"ip\":\"2606:4700::6810:1\",\"isp\":\"DIGI\",\"stateChanges\":[{\"state\":true}]},"
	"{\"ip\":\"10.0.0.1\",\"isp\":\"DIGI\",\"stateChanges\":[]},"
	"{\"isp\":\"no ip\",\"stateChanges\":[{\"state\":true}]}"
	"]}";

static void test_json(void)
{
	size_t chunks[] = {1, 2, 3, 7, 64, 100000};
	unsigned int i;
	int error;

	for (i = 0; i < sizeof(chunks) / sizeof(chunks[0]); i++) {
		struct found f = extract(hayahora, chunks[i], "data", "ip",
					 "stateChanges[-1].state", "true", &error);

		CHECK(!error);
		CHECK(!strcmp(f.text, "104.21.0.161 104.21.0.161 2606:4700::6810:1"));
	}

	/* without a condition every item with an address counts */
	{
		struct found f = extract(hayahora, 5, "data", "ip", NULL, NULL, &error);

		CHECK(!error && f.n == 5);
	}
	/* first element instead of the last */
	{
		struct found f = extract(hayahora, 5, "data", "ip", "stateChanges[0].state",
					 "true", &error);

		CHECK(!error && !strcmp(f.text, "104.16.93.114 104.21.0.161 2606:4700::6810:1"));
	}
	/* a plain array of strings, at the root and nested */
	{
		struct found f = extract("[\"1.1.1.1\", \"2.2.2.0/24\"]", 1, "", "", NULL, NULL, &error);

		CHECK(!error && !strcmp(f.text, "1.1.1.1 2.2.2.0/24"));
		f = extract("{\"a\":{\"b\":[\"3.3.3.3\"]},\"c\":[\"4.4.4.4\"]}", 1, "a.b", "", NULL,
			    NULL, &error);
		CHECK(!error && !strcmp(f.text, "3.3.3.3"));
	}
	/* numbers and nested values as conditions */
	{
		struct found f = extract("{\"l\":[{\"ip\":\"5.5.5.5\",\"s\":{\"v\":1}},"
					 "{\"ip\":\"6.6.6.6\",\"s\":{\"v\":2}}]}",
					 3, "l", "ip", "s.v", "2", &error);

		CHECK(!error && !strcmp(f.text, "6.6.6.6"));
	}
	/* syntax errors stop the parse */
	{
		struct found f = extract("{\"data\":[{\"ip\":\"1.1.1.1\"} x]}", 1, "data", "ip", NULL,
					 NULL, &error);

		CHECK(error && f.n == 1);
	}
	/* bad paths */
	{
		struct jx jx;

		CHECK(jx_init(&jx, "a[", "ip", NULL, NULL, NULL, NULL) != 0);
		CHECK(jx_init(&jx, "a[x]", "ip", NULL, NULL, NULL, NULL) != 0);
		CHECK(jx_init(&jx, "a[2].b", "ip", "c[*].d", "x", NULL, NULL) == 0);
	}
}

static void test_lines(void)
{
	struct found f = {"", 0};
	struct lines l;
	const char *text = "# comment\n1.2.3.4\n  5.6.7.0/24  # range\n\n2001:db8::1;x\r\nlast";

	lines_init(&l, add, &f);
	lines_feed(&l, text, 10);
	lines_feed(&l, text + 10, strlen(text) - 10);
	lines_finish(&l);
	CHECK(!strcmp(f.text, "1.2.3.4 5.6.7.0/24 2001:db8::1 last"));
}

static void test_address_family(void)
{
	CHECK(address_family("1.2.3.4") == 4);
	CHECK(address_family("1.2.3.0/24") == 4);
	CHECK(address_family("2606:4700::1") == 6);
	CHECK(address_family("2606:4700::/32") == 6);
	CHECK(address_family("1.2.3.4/33") == 0);
	CHECK(address_family("1.2.3.4/") == 0);
	CHECK(address_family("last") == 0);
	CHECK(address_family("1.2.3") == 0);
	CHECK(address_family("") == 0);
}

static void test_client_hello(void)
{
	uint8_t buf[512], random[64] = {0};
	size_t len = build_client_hello(buf, sizeof(buf), "unblock-probe.invalid", random);
	size_t record, hello, ext, pos;
	int found_sni = 0, found_versions = 0;

	CHECK(len > 100);
	record = (size_t)buf[3] << 8 | buf[4];
	hello = (size_t)buf[6] << 16 | (size_t)buf[7] << 8 | buf[8];
	CHECK(buf[0] == 0x16 && buf[5] == 0x01);
	CHECK(record + 5 == len);
	CHECK(hello + 4 == record);

	/* walk to the extensions and check each length adds up */
	pos = 9 + 2 + 32;
	pos += 1 + buf[pos];
	pos += 2 + ((size_t)buf[pos] << 8 | buf[pos + 1]);
	pos += 1 + buf[pos];
	ext = (size_t)buf[pos] << 8 | buf[pos + 1];
	pos += 2;
	CHECK(pos + ext == len);
	while (pos + 4 <= len) {
		size_t type = (size_t)buf[pos] << 8 | buf[pos + 1];
		size_t n = (size_t)buf[pos + 2] << 8 | buf[pos + 3];

		if (type == 0 && n == 5 + strlen("unblock-probe.invalid") &&
		    !memcmp(buf + pos + 9, "unblock-probe.invalid", n - 5))
			found_sni = 1;
		if (type == 0x2b)
			found_versions = 1;
		pos += 4 + n;
	}
	CHECK(pos == len);
	CHECK(found_sni && found_versions);

	CHECK(build_client_hello(buf, 50, "x", random) == 0);
	/* no name: no server_name extension */
	CHECK(build_client_hello(buf, sizeof(buf), "", random) == len - 9 - strlen("unblock-probe.invalid"));
}

static void test_verdict(void)
{
	struct check tls = {.type = CHECK_TLS, .blocked_on_handshake = 1};
	struct check fp = {.type = CHECK_FINGERPRINT, .wscale = 13, .mss = -1};
	/* measured on a blocked and on a real Cloudflare address */
	struct probe_result blocked = {1, 0x16, 7, 1440};
	struct probe_result real = {1, 0x15, 13, 1388};
	struct probe_result closed = {1, -1, 13, 1388};
	struct probe_result down = {0, -1, -1, -1};

	CHECK(check_verdict(&tls, &blocked) == VERDICT_BLOCKED);
	CHECK(check_verdict(&tls, &real) == VERDICT_OPEN);
	CHECK(check_verdict(&tls, &closed) == VERDICT_OPEN);
	CHECK(check_verdict(&tls, &down) == VERDICT_UNKNOWN);
	CHECK(check_verdict(&fp, &blocked) == VERDICT_BLOCKED);
	CHECK(check_verdict(&fp, &real) == VERDICT_OPEN);
	CHECK(check_verdict(&fp, &down) == VERDICT_UNKNOWN);
	tls.blocked_on_handshake = 0;
	CHECK(check_verdict(&tls, &blocked) == VERDICT_OPEN);
	CHECK(check_verdict(&tls, &real) == VERDICT_BLOCKED);
}

static void test_detection(void)
{
	char det[32], ip[48];

	CHECK(!parse_detection("4,1234,5678,-;unblock det=cloudflare IN=pppoe-wan OUT= "
			       "MAC= SRC=104.21.0.161 DST=100.102.95.173 LEN=60",
			       det, sizeof(det), ip, sizeof(ip)));
	CHECK(!strcmp(det, "cloudflare") && !strcmp(ip, "104.21.0.161"));
	CHECK(!parse_detection("unblock det=v6 IN=wan OUT= SRC=2606:4700::1 DST=2a01::2\n", det,
			       sizeof(det), ip, sizeof(ip)));
	CHECK(!strcmp(det, "v6") && !strcmp(ip, "2606:4700::1"));
	CHECK(parse_detection("6,1,2,-;some other line SRC=1.2.3.4", det, sizeof(det), ip,
			      sizeof(ip)));
	CHECK(parse_detection("unblock det=x IN=wan", det, sizeof(det), ip, sizeof(ip)));
	CHECK(parse_detection("unblock det=x SRC=notanip ", det, sizeof(det), ip, sizeof(ip)));
}

static void test_recheck_interval(void)
{
	CHECK(next_recheck_interval(0, 1800, 43200) == 1800);
	CHECK(next_recheck_interval(1800, 1800, 43200) == 3600);
	CHECK(next_recheck_interval(28800, 1800, 43200) == 43200);
	CHECK(next_recheck_interval(43200, 1800, 43200) == 43200);
}

int main(void)
{
	test_json();
	test_lines();
	test_address_family();
	test_client_hello();
	test_verdict();
	test_detection();
	test_recheck_interval();
	printf("%d checks, %d failed\n", checks, failures);
	return failures ? 1 : 0;
}
