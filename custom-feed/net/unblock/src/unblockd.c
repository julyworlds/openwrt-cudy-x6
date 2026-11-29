/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * unblockd: keeps the address sets of the unblock firewall table.
 *
 *  - lists: downloads each source and replaces its set with the addresses it
 *    gives (only when it changed);
 *  - detection: the detector rules log the addresses whose answer doesn't look
 *    as expected; each is probed once and, if blocked, routed through its exit;
 *  - rechecks: the routed addresses (and those of a source that stopped
 *    updating) are probed again, one at a time and ever less often, and
 *    released when no longer blocked.
 */
#define _GNU_SOURCE
#include "detect.h"
#include "json_extract.h"
#include "probe.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <syslog.h>
#include <time.h>
#include <unistd.h>

#define RUN_DIR "/var/run/unblock"
#define TABLE "inet unblock"
#define MAX_SOURCES 16
#define MAX_DETECTORS 16
#define MAX_CHECKS 16
#define MAX_PENDING 256
#define ID_LEN 32

struct source {
	char id[ID_LEN], exit[ID_LEN], check[ID_LEN];
	int interval, stale_after;
	char format[8], items[128], ip[128], cond[128], value[64], url[512];
	long next_fetch, last_try, last_ok;
	char status[16];
	char **ips;
	int nips, cursor;
};

struct detector {
	char id[ID_LEN], exit[ID_LEN], check[ID_LEN];
};

struct routed {
	char ip[48];
	int detector;
	long since, next;
	int interval;
};

struct pending {
	char ip[48];
	int detector;
};

static struct {
	int probe_spacing, recheck_spacing, recheck_initial, recheck_max;
	struct source sources[MAX_SOURCES];
	int nsources;
	struct detector detectors[MAX_DETECTORS];
	int ndetectors;
	struct check checks[MAX_CHECKS];
	int nchecks;
	struct routed *routed;
	int nrouted;
	struct pending pending[MAX_PENDING];
	int npending;
	long last_probe, last_recheck;
	unsigned long probes;
} st;

static volatile sig_atomic_t running = 1;
static int foreground;

static void logmsg(int prio, const char *fmt, ...)
{
	va_list ap;

	va_start(ap, fmt);
	if (foreground) {
		vfprintf(stderr, fmt, ap);
		fputc('\n', stderr);
	} else {
		vsyslog(prio, fmt, ap);
	}
	va_end(ap);
}

static long now_mono(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ts.tv_sec;
}

static const char *dash(const char *s)
{
	return strcmp(s, "-") ? s : "";
}

/* ---- configuration (written by the init script) ---- */

static int load_config(const char *path)
{
	FILE *f = fopen(path, "r");
	char line[1024];

	if (!f)
		return -1;
	st.probe_spacing = 5;
	st.recheck_spacing = 120;
	st.recheck_initial = 1800;
	st.recheck_max = 43200;
	while (fgets(line, sizeof(line), f)) {
		char kind[16];

		if (sscanf(line, "%15s", kind) != 1 || kind[0] == '#')
			continue;
		if (!strcmp(kind, "global")) {
			char key[32];
			int value;

			if (sscanf(line, "%*s %31s %d", key, &value) != 2)
				continue;
			if (!strcmp(key, "probe_spacing"))
				st.probe_spacing = value;
			else if (!strcmp(key, "recheck_spacing"))
				st.recheck_spacing = value;
			else if (!strcmp(key, "recheck_initial"))
				st.recheck_initial = value;
			else if (!strcmp(key, "recheck_max"))
				st.recheck_max = value;
		} else if (!strcmp(kind, "source") && st.nsources < MAX_SOURCES) {
			struct source *s = &st.sources[st.nsources];

			memset(s, 0, sizeof(*s));
			if (sscanf(line, "%*s %31s %31s %31s %d %d %7s %127s %127s %127s %63s %511s",
				   s->id, s->exit, s->check, &s->interval, &s->stale_after,
				   s->format, s->items, s->ip, s->cond, s->value, s->url) != 11)
				continue;
			if (s->interval < 60)
				s->interval = 60;
			strcpy(s->status, "waiting");
			st.nsources++;
		} else if (!strcmp(kind, "detector") && st.ndetectors < MAX_DETECTORS) {
			struct detector *d = &st.detectors[st.ndetectors];

			if (sscanf(line, "%*s %31s %31s %31s", d->id, d->exit, d->check) == 3)
				st.ndetectors++;
		} else if (!strcmp(kind, "check") && st.nchecks < MAX_CHECKS) {
			struct check *c = &st.checks[st.nchecks];
			char type[16];

			memset(c, 0, sizeof(*c));
			if (sscanf(line, "%*s %31s %15s %d %127s %d %d %d %d", c->id, type, &c->port,
				   c->sni, &c->blocked_on_handshake, &c->wscale, &c->mss,
				   &c->timeout_ms) != 8)
				continue;
			c->type = strcmp(type, "fingerprint") ? CHECK_TLS : CHECK_FINGERPRINT;
			if (!strcmp(c->sni, "-"))
				c->sni[0] = 0;
			st.nchecks++;
		}
	}
	fclose(f);
	return 0;
}

static const struct check *find_check(const char *id)
{
	int i;

	for (i = 0; i < st.nchecks; i++)
		if (!strcmp(st.checks[i].id, id))
			return &st.checks[i];
	return NULL;
}

static int find_detector(const char *id)
{
	int i;

	for (i = 0; i < st.ndetectors; i++)
		if (!strcmp(st.detectors[i].id, id))
			return i;
	return -1;
}

/* ---- nftables ---- */

static int nft_run(const char *script)
{
	FILE *p = popen("nft -f -", "w");

	if (!p)
		return -1;
	fputs(script, p);
	return pclose(p) == 0 ? 0 : -1;
}

static void nft_element(const char *op, const char *set_prefix, const char *ip)
{
	char script[256];

	snprintf(script, sizeof(script), "%s element %s %s%d { %s }\n", op, TABLE, set_prefix,
		 address_family(ip), ip);
	if (nft_run(script))
		logmsg(LOG_WARNING, "nft %s %s in %s failed", op, ip, set_prefix);
}

/* ---- status for the web interface ---- */

static void write_status(void)
{
	FILE *f = fopen(RUN_DIR "/status.json.tmp", "w");
	long mono = now_mono(), wall = (long)time(NULL);
	int i;

	if (!f)
		return;
	fprintf(f, "{\"probes\":%lu,\"pending\":%d,\"sources\":[", st.probes, st.npending);
	for (i = 0; i < st.nsources; i++) {
		struct source *s = &st.sources[i];

		fprintf(f,
			"%s{\"id\":\"%s\",\"exit\":\"%s\",\"addresses\":%d,\"status\":\"%s\","
			"\"last_ok\":%ld,\"last_try\":%ld,\"stale\":%s}",
			i ? "," : "", s->id, s->exit, s->nips, s->status,
			s->last_ok ? wall - (mono - s->last_ok) : 0,
			s->last_try ? wall - (mono - s->last_try) : 0,
			s->last_ok && s->stale_after > 0 && mono - s->last_ok > s->stale_after
				? "true"
				: "false");
	}
	fputs("],\"routed\":[", f);
	for (i = 0; i < st.nrouted; i++) {
		struct routed *r = &st.routed[i];

		fprintf(f,
			"%s{\"ip\":\"%s\",\"detector\":\"%s\",\"exit\":\"%s\",\"since\":%ld,"
			"\"next_check\":%ld}",
			i ? "," : "", r->ip, st.detectors[r->detector].id,
			st.detectors[r->detector].exit, wall - (mono - r->since),
			wall + (r->next - mono));
	}
	fputs("]}\n", f);
	fclose(f);
	rename(RUN_DIR "/status.json.tmp", RUN_DIR "/status.json");
}

/* ---- lists ---- */

struct collect {
	char **ips;
	int n, cap;
};

static void collect_ip(const char *ip, void *ctx)
{
	struct collect *c = ctx;

	if (!address_family(ip))
		return;
	if (c->n == c->cap) {
		int cap = c->cap ? c->cap * 2 : 256;
		char **ips = realloc(c->ips, sizeof(*ips) * (size_t)cap);

		if (!ips)
			return;
		c->ips = ips;
		c->cap = cap;
	}
	c->ips[c->n] = strdup(ip);
	if (c->ips[c->n])
		c->n++;
}

static int cmp_str(const void *a, const void *b)
{
	return strcmp(*(char *const *)a, *(char *const *)b);
}

static void free_ips(char **ips, int n)
{
	int i;

	for (i = 0; i < n; i++)
		free(ips[i]);
	free(ips);
}

/* Parse a downloaded body (gzip or not) into addresses. */
static int parse_body(const struct source *s, const char *path, struct collect *out)
{
	unsigned char magic[2] = {0, 0};
	char buf[16384];
	FILE *in;
	int is_gzip, json = !strcmp(s->format, "json"), rc = 0;
	size_t got;
	struct jx jx;
	struct lines lines;

	in = fopen(path, "rb");
	if (!in)
		return -1;
	is_gzip = fread(magic, 1, 2, in) == 2 && magic[0] == 0x1f && magic[1] == 0x8b;
	fclose(in);
	if (is_gzip) {
		char cmd[256];

		snprintf(cmd, sizeof(cmd), "gunzip -c '%s'", path);
		in = popen(cmd, "r");
	} else {
		in = fopen(path, "rb");
	}
	if (!in)
		return -1;

	if (json) {
		if (jx_init(&jx, dash(s->items), dash(s->ip), dash(s->cond), dash(s->value),
			    collect_ip, out)) {
			logmsg(LOG_ERR, "source %s: bad JSON paths", s->id);
			rc = -1;
		}
	} else {
		lines_init(&lines, collect_ip, out);
	}
	while (!rc && (got = fread(buf, 1, sizeof(buf), in)) > 0) {
		if (json) {
			if (jx_feed(&jx, buf, got)) {
				logmsg(LOG_WARNING, "source %s: JSON syntax error", s->id);
				rc = -1;
			}
		} else {
			lines_feed(&lines, buf, got);
		}
	}
	if (!json)
		lines_finish(&lines);
	if (is_gzip)
		pclose(in);
	else
		fclose(in);
	return rc;
}

struct strbuf {
	char *data;
	size_t len, cap;
	int failed;
};

static void sb_add(struct strbuf *b, const char *text)
{
	size_t n = strlen(text);

	if (b->failed)
		return;
	if (b->len + n + 1 > b->cap) {
		size_t cap = b->cap ? b->cap * 2 : 4096;
		char *data;

		while (cap < b->len + n + 1)
			cap *= 2;
		data = realloc(b->data, cap);
		if (!data) {
			b->failed = 1;
			return;
		}
		b->data = data;
		b->cap = cap;
	}
	memcpy(b->data + b->len, text, n + 1);
	b->len += n;
}

/* Replace the set of a source in one transaction. */
static int load_source_set(const struct source *s, char **ips, int n)
{
	struct strbuf b = {0};
	char piece[128];
	int family, i, rc;

	for (family = 4; family <= 6; family += 2) {
		int in_line = 0, count = 0;

		snprintf(piece, sizeof(piece), "flush set %s s_%s%d\n", TABLE, s->id, family);
		sb_add(&b, piece);
		for (i = 0; i < n; i++) {
			if (address_family(ips[i]) != family)
				continue;
			if (!in_line)
				snprintf(piece, sizeof(piece), "add element %s s_%s%d { %s", TABLE,
					 s->id, family, ips[i]);
			else
				snprintf(piece, sizeof(piece), ", %s", ips[i]);
			sb_add(&b, piece);
			in_line = 1;
			if (++count % 200 == 0) {
				sb_add(&b, " }\n");
				in_line = 0;
			}
		}
		if (in_line)
			sb_add(&b, " }\n");
	}
	rc = b.failed ? -1 : nft_run(b.data);
	free(b.data);
	return rc;
}

static void fetch_source(struct source *s, long mono)
{
	char body[128], etag[128], cmd[1024];
	char code[16] = "";
	struct collect c = {0};
	FILE *p;
	int i, n;

	s->last_try = mono;
	s->next_fetch = mono + s->interval;
	if (strchr(s->url, '\'')) {
		strcpy(s->status, "bad url");
		return;
	}
	snprintf(body, sizeof(body), RUN_DIR "/%s.body", s->id);
	snprintf(etag, sizeof(etag), RUN_DIR "/%s.etag", s->id);
	snprintf(cmd, sizeof(cmd),
		 "curl -s -L -m 60 -H 'Accept-Encoding: gzip' --etag-compare '%s' --etag-save "
		 "'%s' -o '%s' -w '%%{http_code}' '%s'",
		 etag, etag, body, s->url);
	p = popen(cmd, "r");
	if (!p || !fgets(code, sizeof(code), p))
		code[0] = 0;
	if (p)
		pclose(p);

	if (!strcmp(code, "304")) {
		s->last_ok = mono;
		strcpy(s->status, "unchanged");
		unlink(body);
		return;
	}
	if (strcmp(code, "200")) {
		snprintf(s->status, sizeof(s->status), "error %.3s", code[0] ? code : "-");
		unlink(body);
		unlink(etag); /* don't keep an ETag of a body that wasn't loaded */
		logmsg(LOG_WARNING, "source %s: download failed (%s)", s->id, s->status);
		return;
	}
	if (parse_body(s, body, &c)) {
		free_ips(c.ips, c.n);
		strcpy(s->status, "bad data");
		unlink(body);
		unlink(etag);
		return;
	}
	unlink(body);

	qsort(c.ips, (size_t)c.n, sizeof(*c.ips), cmp_str);
	for (i = 0, n = 0; i < c.n; i++) {
		if (n && !strcmp(c.ips[n - 1], c.ips[i])) {
			free(c.ips[i]);
			continue;
		}
		c.ips[n++] = c.ips[i];
	}
	if (load_source_set(s, c.ips, n)) {
		free_ips(c.ips, n);
		strcpy(s->status, "nft error");
		unlink(etag);
		logmsg(LOG_ERR, "source %s: loading %d addresses failed", s->id, n);
		return;
	}
	free_ips(s->ips, s->nips);
	s->ips = c.ips;
	s->nips = n;
	s->cursor = 0;
	s->last_ok = mono;
	strcpy(s->status, "updated");
	logmsg(LOG_INFO, "source %s: %d addresses", s->id, n);
}

/* ---- detection and rechecks ---- */

static int source_is_stale(const struct source *s, long mono)
{
	return s->last_ok && s->stale_after > 0 && mono - s->last_ok > s->stale_after &&
	       find_check(s->check) && s->nips;
}

/* When the next recheck is due, -1 if there is nothing to recheck. */
static long next_recheck_time(long mono)
{
	long due = -1;
	int i;

	for (i = 0; i < st.nrouted; i++)
		if (due < 0 || st.routed[i].next < due)
			due = st.routed[i].next;
	for (i = 0; i < st.nsources; i++)
		if (source_is_stale(&st.sources[i], mono))
			due = mono;
	if (due < 0)
		return -1;
	return due > st.last_recheck + st.recheck_spacing ? due
							  : st.last_recheck + st.recheck_spacing;
}


static int routed_index(const char *ip)
{
	int i;

	for (i = 0; i < st.nrouted; i++)
		if (!strcmp(st.routed[i].ip, ip))
			return i;
	return -1;
}

static void detected(const char *detector_id, const char *ip)
{
	int det = find_detector(detector_id), i;

	if (det < 0 || routed_index(ip) >= 0)
		return;
	for (i = 0; i < st.npending; i++)
		if (!strcmp(st.pending[i].ip, ip))
			return;
	if (st.npending == MAX_PENDING)
		return;
	snprintf(st.pending[st.npending].ip, sizeof(st.pending[0].ip), "%s", ip);
	st.pending[st.npending].detector = det;
	st.npending++;
}

static enum verdict run_check(const char *check_id, const char *ip)
{
	const struct check *c = find_check(check_id);
	struct probe_result r;

	if (!c)
		return VERDICT_UNKNOWN;
	st.probes++;
	if (probe(ip, c->port, c->sni, c->timeout_ms, &r))
		return VERDICT_UNKNOWN;
	return check_verdict(c, &r);
}

static void probe_pending(long mono)
{
	struct pending p = st.pending[0];
	struct detector *d = &st.detectors[p.detector];
	enum verdict v;

	memmove(st.pending, st.pending + 1, sizeof(st.pending[0]) * (size_t)--st.npending);
	st.last_probe = mono;
	v = run_check(d->check, p.ip);
	if (v == VERDICT_BLOCKED) {
		struct routed *more =
			realloc(st.routed, sizeof(*st.routed) * (size_t)(st.nrouted + 1));
		char set[ID_LEN + 4];

		if (!more)
			return;
		st.routed = more;
		memset(&st.routed[st.nrouted], 0, sizeof(st.routed[0]));
		snprintf(st.routed[st.nrouted].ip, sizeof(st.routed[0].ip), "%s", p.ip);
		st.routed[st.nrouted].detector = p.detector;
		st.routed[st.nrouted].since = mono;
		st.routed[st.nrouted].interval = st.recheck_initial;
		st.routed[st.nrouted].next = mono + st.recheck_initial;
		st.nrouted++;
		snprintf(set, sizeof(set), "x_%s", d->exit);
		nft_element("add", set, p.ip);
		logmsg(LOG_NOTICE, "%s is blocked (detector %s): routed through %s", p.ip, d->id,
		       d->exit);
	} else if (v == VERDICT_OPEN) {
		nft_element("add", "ok", p.ip);
	}
}

static int recheck_routed(long mono)
{
	int i, due = -1;
	struct routed *r;
	char set[ID_LEN + 4];
	enum verdict v;

	for (i = 0; i < st.nrouted; i++)
		if (st.routed[i].next <= mono && (due < 0 || st.routed[i].next < st.routed[due].next))
			due = i;
	if (due < 0)
		return 0;
	r = &st.routed[due];
	v = run_check(st.detectors[r->detector].check, r->ip);
	if (v == VERDICT_OPEN) {
		snprintf(set, sizeof(set), "x_%s", st.detectors[r->detector].exit);
		nft_element("delete", set, r->ip);
		nft_element("add", "ok", r->ip);
		logmsg(LOG_NOTICE, "%s is no longer blocked: direct again", r->ip);
		st.routed[due] = st.routed[--st.nrouted];
	} else {
		if (v == VERDICT_BLOCKED)
			r->interval =
				next_recheck_interval(r->interval, st.recheck_initial, st.recheck_max);
		r->next = mono + r->interval;
	}
	return 1;
}

/* A source that stopped updating: its addresses are rechecked one by one. */
static int recheck_stale_source(long mono)
{
	int i;

	for (i = 0; i < st.nsources; i++) {
		struct source *s = &st.sources[i];
		char set[ID_LEN + 4], *ip;

		if (!source_is_stale(s, mono))
			continue;
		if (s->cursor >= s->nips)
			s->cursor = 0;
		ip = s->ips[s->cursor];
		if (run_check(s->check, ip) == VERDICT_OPEN) {
			snprintf(set, sizeof(set), "s_%s", s->id);
			nft_element("delete", set, ip);
			logmsg(LOG_NOTICE, "%s (source %s, not updating) is no longer blocked",
			       ip, s->id);
			free(ip);
			s->ips[s->cursor] = s->ips[--s->nips];
		} else {
			s->cursor++;
		}
		return 1;
	}
	return 0;
}

/* ---- main loop ---- */

static void on_signal(int sig)
{
	(void)sig;
	running = 0;
}

static void read_kmsg(int fd)
{
	char record[2048];
	ssize_t got;

	while ((got = read(fd, record, sizeof(record) - 1)) != 0) {
		char det[ID_LEN], ip[48];

		if (got < 0) {
			if (errno == EPIPE) /* overrun: records were lost */
				continue;
			break;
		}
		record[got] = 0;
		if (!parse_detection(record, det, sizeof(det), ip, sizeof(ip)))
			detected(det, ip);
	}
}

static int run(const char *config)
{
	int kmsg, i;
	long mono;

	if (load_config(config)) {
		logmsg(LOG_ERR, "can't read %s", config);
		return 1;
	}
	mkdir(RUN_DIR, 0755);
	/* the sets start empty: download everything again */
	for (i = 0; i < st.nsources; i++) {
		char etag[128];

		snprintf(etag, sizeof(etag), RUN_DIR "/%s.etag", st.sources[i].id);
		unlink(etag);
	}

	kmsg = st.ndetectors ? open("/dev/kmsg", O_RDONLY | O_NONBLOCK | O_CLOEXEC) : -1;
	if (kmsg >= 0)
		lseek(kmsg, 0, SEEK_END);
	else if (st.ndetectors)
		logmsg(LOG_WARNING, "can't read /dev/kmsg: detection off");

	/* addresses routed by an earlier run would never be rechecked */
	for (i = 0; i < st.ndetectors; i++) {
		char script[256];

		snprintf(script, sizeof(script), "flush set %s x_%s4\nflush set %s x_%s6\n", TABLE,
			 st.detectors[i].exit, TABLE, st.detectors[i].exit);
		nft_run(script);
	}

	signal(SIGTERM, on_signal);
	signal(SIGINT, on_signal);
	signal(SIGPIPE, SIG_IGN);
	logmsg(LOG_INFO, "started: %d source(s), %d detector(s)", st.nsources, st.ndetectors);
	write_status();

	while (running) {
		long wake = -1;
		int changed = 0;
		struct pollfd pfd = {kmsg, POLLIN, 0};

		mono = now_mono();
		for (i = 0; i < st.nsources; i++)
			if (wake < 0 || st.sources[i].next_fetch < wake)
				wake = st.sources[i].next_fetch;
		if (st.npending) {
			long t = st.last_probe + st.probe_spacing;

			if (wake < 0 || t < wake)
				wake = t;
		}
		{
			long t = next_recheck_time(mono);

			if (t >= 0 && (wake < 0 || t < wake))
				wake = t;
		}
		{
			long ms = wake < 0 ? -1 : (wake - mono) * 1000;

			if (wake >= 0 && ms < 0)
				ms = 0;
			if (ms > 600000 || ms < 0)
				ms = 600000;
			if (poll(&pfd, kmsg >= 0 ? 1 : 0, (int)ms) > 0 && (pfd.revents & POLLIN))
				read_kmsg(kmsg);
		}
		if (!running)
			break;

		mono = now_mono();
		for (i = 0; i < st.nsources; i++) {
			if (st.sources[i].next_fetch <= mono) {
				fetch_source(&st.sources[i], mono);
				changed = 1;
			}
		}
		mono = now_mono();
		if (st.npending && mono >= st.last_probe + st.probe_spacing) {
			probe_pending(mono);
			changed = 1;
		}
		{
			long t = next_recheck_time(mono);

			if (t >= 0 && t <= mono && (recheck_routed(mono) || recheck_stale_source(mono))) {
				st.last_recheck = mono;
				changed = 1;
			}
		}
		if (changed)
			write_status();
	}
	logmsg(LOG_INFO, "stopped");
	return 0;
}

/* ---- command line ---- */

static void print_ip(const char *ip, void *ctx)
{
	(void)ctx;
	if (address_family(ip))
		puts(ip);
}

static int cmd_extract(int argc, char **argv)
{
	/* extract json <items> <ip> [<cond> <value>]  |  extract lines   (stdin) */
	char buf[16384];
	size_t got;

	if (argc >= 3 && !strcmp(argv[2], "lines")) {
		struct lines l;

		lines_init(&l, print_ip, NULL);
		while ((got = fread(buf, 1, sizeof(buf), stdin)) > 0)
			lines_feed(&l, buf, got);
		lines_finish(&l);
		return 0;
	}
	if (argc >= 5 && !strcmp(argv[2], "json")) {
		struct jx jx;

		if (jx_init(&jx, argv[3], argv[4], argc > 5 ? argv[5] : NULL,
			    argc > 6 ? argv[6] : NULL, print_ip, NULL)) {
			fprintf(stderr, "bad path\n");
			return 2;
		}
		while ((got = fread(buf, 1, sizeof(buf), stdin)) > 0)
			if (jx_feed(&jx, buf, got)) {
				fprintf(stderr, "JSON syntax error\n");
				return 1;
			}
		return 0;
	}
	fprintf(stderr, "usage: unblockd extract lines | json <items> <ip> [<cond> <value>]\n");
	return 2;
}

static int cmd_probe(int argc, char **argv)
{
	/* probe <ip> [port] [sni] */
	struct probe_result r;
	int port = argc > 3 ? atoi(argv[3]) : 443;
	const char *sni = argc > 4 ? argv[4] : "unblock-probe.invalid";

	if (argc < 3 || probe(argv[2], port, sni, 3000, &r)) {
		fprintf(stderr, "usage: unblockd probe <ip> [port] [sni]\n");
		return 2;
	}
	printf("{\"ip\":\"%s\",\"connected\":%s,\"first_byte\":%d,\"wscale\":%d,\"mss\":%d}\n",
	       argv[2], r.connected ? "true" : "false", r.first_byte, r.peer_wscale, r.peer_mss);
	return 0;
}

int main(int argc, char **argv)
{
	if (argc > 1 && !strcmp(argv[1], "extract"))
		return cmd_extract(argc, argv);
	if (argc > 1 && !strcmp(argv[1], "probe"))
		return cmd_probe(argc, argv);
	if (argc > 2 && !strcmp(argv[1], "run")) {
		foreground = argc > 3 && !strcmp(argv[3], "-f");
		openlog("unblockd", LOG_PID, LOG_DAEMON);
		return run(argv[2]);
	}
	fprintf(stderr, "usage: unblockd run <config> [-f] | extract ... | probe <ip> [port] [sni]\n");
	return 2;
}
