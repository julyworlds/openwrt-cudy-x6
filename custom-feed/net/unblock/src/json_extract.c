/* SPDX-License-Identifier: GPL-2.0-only */
#include "json_extract.h"

#include <arpa/inet.h>
#include <ctype.h>
#include <stdlib.h>
#include <string.h>

enum {
	S_VALUE,	/* a value, or ']' closing an empty array */
	S_KEY,		/* a key, or '}' closing an empty object */
	S_COLON,
	S_AFTER,	/* ',' or a closing bracket */
	S_STRING,
	S_KEY_STRING,
	S_LITERAL,
};

int jx_path_parse(struct jx_path *path, const char *text)
{
	const char *p = text ? text : "";

	memset(path, 0, sizeof(*path));
	while (*p) {
		struct jx_segment *seg;

		if (path->count == JX_MAX_SEGMENTS)
			return -1;
		seg = &path->seg[path->count];
		if (*p == '.') {
			p++;
			continue;
		}
		if (*p == '[') {
			const char *end = strchr(p, ']');
			char *num_end;

			if (!end)
				return -1;
			if (end - p == 2 && p[1] == '*') {
				seg->type = JX_SEG_ANY;
			} else if (end - p == 3 && p[1] == '-' && p[2] == '1') {
				seg->type = JX_SEG_LAST;
			} else {
				long n = strtol(p + 1, &num_end, 10);

				if (num_end != end || n < 0)
					return -1;
				seg->type = JX_SEG_INDEX;
				seg->index = (int)n;
			}
			path->count++;
			p = end + 1;
			continue;
		}
		{
			size_t n = strcspn(p, ".[");

			if (n == 0 || n >= sizeof(seg->key))
				return -1;
			seg->type = JX_SEG_KEY;
			memcpy(seg->key, p, n);
			seg->key[n] = 0;
			path->count++;
			p += n;
		}
	}
	return 0;
}

int jx_init(struct jx *jx, const char *items, const char *ip, const char *cond,
	    const char *cond_value, jx_item_cb cb, void *ctx)
{
	memset(jx, 0, sizeof(*jx));
	if (jx_path_parse(&jx->items, items) || jx_path_parse(&jx->ip, ip))
		return -1;
	if (cond && *cond) {
		if (jx_path_parse(&jx->cond, cond))
			return -1;
		jx->has_cond = 1;
		strncpy(jx->cond_value, cond_value ? cond_value : "", sizeof(jx->cond_value) - 1);
	}
	jx->cb = cb;
	jx->ctx = ctx;
	jx->items_frame = -1;
	jx->state = S_VALUE;
	return 0;
}

/* Do frames [from, depth) sit at the positions the path names? */
static int path_matches(const struct jx *jx, const struct jx_path *path, int from)
{
	int i;

	if (jx->depth - from != path->count)
		return 0;
	for (i = 0; i < path->count; i++) {
		const struct jx_frame *f = &jx->stack[from + i];
		const struct jx_segment *s = &path->seg[i];

		switch (s->type) {
		case JX_SEG_KEY:
			if (f->type != '{' || strcmp(f->key, s->key))
				return 0;
			break;
		case JX_SEG_INDEX:
			if (f->type != '[' || f->index != s->index)
				return 0;
			break;
		default:
			if (f->type != '[')
				return 0;
		}
	}
	return 1;
}

static int top_is_items(const struct jx *jx)
{
	return jx->items_frame >= 0 && jx->depth - 1 == jx->items_frame;
}

static void begin_value(struct jx *jx)
{
	if (top_is_items(jx)) {
		jx->in_item = 1;
		jx->have_ip = jx->have_cond = 0;
	}
}

static void end_value(struct jx *jx)
{
	if (top_is_items(jx) && jx->in_item) {
		jx->in_item = 0;
		if (jx->have_ip &&
		    (!jx->has_cond || (jx->have_cond && !strcmp(jx->item_cond, jx->cond_value)))) {
			jx->matched++;
			if (jx->cb)
				jx->cb(jx->item_ip, jx->ctx);
		}
	}
	jx->state = S_AFTER;
}

static void scalar(struct jx *jx, int is_string)
{
	jx->token[jx->token_len] = 0;
	if (jx->in_item) {
		int from = jx->items_frame + 1;

		if (is_string && path_matches(jx, &jx->ip, from)) {
			strcpy(jx->item_ip, jx->token);
			jx->have_ip = 1;
		}
		if (jx->has_cond && path_matches(jx, &jx->cond, from)) {
			strcpy(jx->item_cond, jx->token);
			jx->have_cond = 1;
		}
	}
	end_value(jx);
}

static int open_container(struct jx *jx, char type)
{
	struct jx_frame *f;

	begin_value(jx);
	if (jx->depth == JX_MAX_DEPTH)
		return -1;
	f = &jx->stack[jx->depth];
	memset(f, 0, sizeof(*f));
	f->type = type;
	if (type == '[' && jx->items_frame < 0 && path_matches(jx, &jx->items, 0)) {
		f->items = 1;
		jx->items_frame = jx->depth;
	}
	jx->depth++;
	jx->state = type == '{' ? S_KEY : S_VALUE;
	return 0;
}

static int close_container(struct jx *jx, char type)
{
	if (!jx->depth || jx->stack[jx->depth - 1].type != type)
		return -1;
	jx->depth--;
	if (jx->items_frame == jx->depth)
		jx->items_frame = -1;
	end_value(jx);
	return 0;
}

static void append(struct jx *jx, char c)
{
	if (jx->token_len < sizeof(jx->token) - 1)
		jx->token[jx->token_len++] = c;
}

static int is_literal_char(char c)
{
	return isalnum((unsigned char)c) || c == '-' || c == '+' || c == '.';
}

int jx_feed(struct jx *jx, const char *data, size_t len)
{
	size_t i;

	if (jx->error)
		return -1;
	for (i = 0; i < len; i++) {
		char c = data[i];

		switch (jx->state) {
		case S_STRING:
		case S_KEY_STRING:
			if (jx->escape) {
				jx->escape = 0;
				append(jx, c);
			} else if (c == '\\') {
				jx->escape = 1;
			} else if (c == '"') {
				if (jx->state == S_KEY_STRING) {
					struct jx_frame *f = &jx->stack[jx->depth - 1];
					size_t n = jx->token_len < sizeof(f->key) - 1 ? jx->token_len
										       : sizeof(f->key) - 1;

					memcpy(f->key, jx->token, n);
					f->key[n] = 0;
					jx->state = S_COLON;
				} else {
					scalar(jx, 1);
				}
			} else {
				append(jx, c);
			}
			continue;
		case S_LITERAL:
			if (is_literal_char(c)) {
				append(jx, c);
				continue;
			}
			scalar(jx, 0);
			break; /* c still to be handled */
		default:
			break;
		}

		if (isspace((unsigned char)c))
			continue;

		switch (jx->state) {
		case S_VALUE:
			if (c == '{' || c == '[') {
				if (open_container(jx, c))
					goto fail;
			} else if (c == '"') {
				begin_value(jx);
				jx->token_len = 0;
				jx->state = S_STRING;
			} else if (c == ']') {
				if (close_container(jx, '['))
					goto fail;
			} else if (is_literal_char(c)) {
				begin_value(jx);
				jx->token_len = 0;
				append(jx, c);
				jx->state = S_LITERAL;
			} else {
				goto fail;
			}
			break;
		case S_KEY:
			if (c == '"') {
				jx->token_len = 0;
				jx->state = S_KEY_STRING;
			} else if (c == '}') {
				if (close_container(jx, '{'))
					goto fail;
			} else {
				goto fail;
			}
			break;
		case S_COLON:
			if (c != ':')
				goto fail;
			jx->state = S_VALUE;
			break;
		case S_AFTER:
			if (c == ',') {
				struct jx_frame *f;

				if (!jx->depth)
					goto fail;
				f = &jx->stack[jx->depth - 1];
				if (f->type == '[') {
					f->index++;
					jx->state = S_VALUE;
				} else {
					jx->state = S_KEY;
				}
			} else if (c == '}' || c == ']') {
				if (close_container(jx, c == '}' ? '{' : '['))
					goto fail;
			} else {
				goto fail;
			}
			break;
		default:
			goto fail;
		}
	}
	return 0;
fail:
	jx->error = 1;
	return -1;
}

int address_family(const char *text)
{
	char buf[64];
	unsigned char addr[16];
	char *slash, *end;
	int family;
	long prefix;

	if (!text || strlen(text) >= sizeof(buf))
		return 0;
	strcpy(buf, text);
	slash = strchr(buf, '/');
	if (slash)
		*slash = 0;
	if (inet_pton(AF_INET, buf, addr) == 1)
		family = 4;
	else if (inet_pton(AF_INET6, buf, addr) == 1)
		family = 6;
	else
		return 0;
	if (slash) {
		if (!slash[1])
			return 0;
		prefix = strtol(slash + 1, &end, 10);
		if (*end || prefix < 0 || prefix > (family == 4 ? 32 : 128))
			return 0;
	}
	return family;
}

void lines_init(struct lines *l, jx_item_cb cb, void *ctx)
{
	memset(l, 0, sizeof(*l));
	l->cb = cb;
	l->ctx = ctx;
}

static void line_done(struct lines *l)
{
	char *p = l->line, *end;

	l->line[l->len] = 0;
	if (!l->overflow) {
		p[strcspn(p, "#;")] = 0;
		while (isspace((unsigned char)*p))
			p++;
		end = p + strcspn(p, " \t\r,");
		*end = 0;
		if (*p && l->cb)
			l->cb(p, l->ctx);
	}
	l->len = 0;
	l->overflow = 0;
}

void lines_feed(struct lines *l, const char *data, size_t len)
{
	size_t i;

	for (i = 0; i < len; i++) {
		if (data[i] == '\n') {
			line_done(l);
		} else if (l->len < sizeof(l->line) - 1) {
			l->line[l->len++] = data[i];
		} else {
			l->overflow = 1;
		}
	}
}

void lines_finish(struct lines *l)
{
	if (l->len)
		line_done(l);
}
