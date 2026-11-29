/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef UNBLOCK_JSON_EXTRACT_H
#define UNBLOCK_JSON_EXTRACT_H

#include <stddef.h>

/*
 * Streaming extraction of addresses from a JSON document of any size, without
 * loading it: the items are the elements of the array at @items; of each, the
 * address is the string at @ip and, if @cond is set, the item counts only when
 * the value at @cond equals @cond_value.
 *
 * Paths are dot separated keys with array positions: "data",
 * "stateChanges[-1].state" ([-1] is the last element, [*] any), "" the item
 * itself (an array of strings).
 */

#define JX_MAX_DEPTH 32
#define JX_MAX_SEGMENTS 16
#define JX_TOKEN_MAX 256

enum { JX_SEG_KEY, JX_SEG_INDEX, JX_SEG_LAST, JX_SEG_ANY };

struct jx_segment {
	int type;
	int index;
	char key[64];
};

struct jx_path {
	int count;
	struct jx_segment seg[JX_MAX_SEGMENTS];
};

typedef void (*jx_item_cb)(const char *ip, void *ctx);

struct jx_frame {
	char type; /* '{' or '[' */
	char items; /* this array holds the items */
	int index;
	char key[64];
	int expect_key; /* objects: the next string is a key */
};

struct jx {
	struct jx_path items, ip, cond;
	int has_cond;
	char cond_value[JX_TOKEN_MAX];
	jx_item_cb cb;
	void *ctx;

	/* parser */
	struct jx_frame stack[JX_MAX_DEPTH];
	int depth;
	int skip_depth; /* frames beyond JX_MAX_DEPTH are only counted */
	int state;
	int escape;
	char token[JX_TOKEN_MAX];
	size_t token_len;
	int items_frame; /* depth index of the items array, -1 none */

	/* current item */
	int in_item;
	char item_ip[JX_TOKEN_MAX];
	char item_cond[JX_TOKEN_MAX];
	int have_ip, have_cond;

	int error;
	unsigned long matched;
};

/* Parse a path; returns 0 on success. */
int jx_path_parse(struct jx_path *path, const char *text);

/* Returns 0 on success (bad paths otherwise). @cond may be NULL or "". */
int jx_init(struct jx *jx, const char *items, const char *ip, const char *cond,
	    const char *cond_value, jx_item_cb cb, void *ctx);

/* Feed bytes; returns 0, or -1 on a syntax error (the rest is ignored). */
int jx_feed(struct jx *jx, const char *data, size_t len);

/* Text lists: one address or range per line, '#' and ';' start comments. */
struct lines {
	char line[JX_TOKEN_MAX];
	size_t len;
	int overflow;
	jx_item_cb cb;
	void *ctx;
};

void lines_init(struct lines *l, jx_item_cb cb, void *ctx);
void lines_feed(struct lines *l, const char *data, size_t len);
void lines_finish(struct lines *l);

/* 4 or 6 for an address or CIDR range ("1.2.3.0/24"), 0 otherwise. */
int address_family(const char *text);

#endif
