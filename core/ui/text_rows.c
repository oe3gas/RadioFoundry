// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Wide text in narrow rows (text_rows.h)
#include "config.h"
#if CONFIG_PACKET_TERM
#include <string.h>
#include "ui/text_rows.h"

#define HANG		2u	// a table's entry is moved in by this from its second row on
#define INDENT_MAX	4u	// of an indented paragraph, the rest is given up
#define CONTINUES	8u	// a table's line that starts this far in belongs to the entry before it

// The character at a place, '\0' behind the last one
static char peek(text_rows_t *t, uint32_t at)
{
	if (at < t->from || at >= t->from + t->have) {
		t->from = at;
		t->have = (uint8_t)t->read(at, t->buf, sizeof(t->buf));
		if (t->have == 0) {
			return '\0';
		}
	}
	return t->buf[at - t->from];
}

static uint32_t spaces(text_rows_t *t, uint32_t at)
{
	uint32_t n = 0;
	while (peek(t, at + n) == ' ') {
		n++;
	}
	return n;
}

static bool line_ends(char c)
{
	return c == '\n' || c == '\0';
}

// Whether n spaces after the character c part two columns: not the two some people write after a sentence
static bool is_gap(uint32_t n, char c)
{
	return n > 2u || (n == 2u && c != '.' && c != '!' && c != '?');
}

// The lines from t->at on that belong together, those with columns or an indent, and whether one of them is too wide:
// a table is put together as a whole or not at all, or its short lines would stand apart from the long ones
static void judge(text_rows_t *t)
{
	uint32_t p = t->at;
	t->tight = t->table = false;
	for (bool first = true;; first = false) {
		char c = peek(t, p), before = '\0';
		if (c == '\0' || (!first && (uint8_t)c < ' ')) {	// an empty line, or somebody else's
			break;
		}
		uint32_t start = p;
		bool gap = false, indent = c == ' ';
		p += spaces(t, p);
		while (!line_ends(c = peek(t, p))) {
			if (c == ' ') {
				uint32_t n = spaces(t, p);
				gap = gap || (is_gap(n, before) && !line_ends(peek(t, p + n)));
				p += n;
			} else {
				before = c;
				p++;
			}
		}
		if (!first && !gap && !indent) {	// plain text again
			p = start;
			break;
		}
		t->tight = t->tight || p - start > t->cols;
		t->table = t->table || gap;
		p += c == '\n' ? 1u : 0u;
		if (!gap && !indent) {
			break;
		}
	}
	t->block_end = p;
}

// A line drawn across the page, too long for a row
static bool is_rule(text_rows_t *t)
{
	uint32_t p = t->at;
	char c;
	while (!line_ends(c = peek(t, p))) {
		if (strchr("-=_*#+~ ", c) == NULL) {
			return false;
		}
		p++;
	}
	return p - t->at > t->cols;
}

static void line_start(text_rows_t *t)
{
	char c = peek(t, t->at);
	t->mark = '\0';
	t->gap_seen = false;
	t->hang = 0;
	if (c != '\n' && (uint8_t)c < ' ') {	// a line of its own
		t->mark = c;
		t->at++;
		t->tight = t->table = false;
		t->block_end = t->at;
		return;
	}
	if (t->at >= t->block_end) {
		judge(t);
	}
	if (t->tight) {
		uint32_t n = spaces(t, t->at);
		if (t->table) {
			t->hang = HANG;
			t->at += n;
		} else {
			t->hang = (uint8_t)(n < INDENT_MAX ? n : INDENT_MAX);
			t->at += n - t->hang;
		}
	}
}

// The entry goes on in the next line of a table: where its text starts there, 0: it doesn't
static uint32_t joined(text_rows_t *t, uint32_t at)
{
	if (!t->tight || !t->table || peek(t, at) != '\n' || at + 1u >= t->block_end) {
		return 0;
	}
	uint32_t n = spaces(t, at + 1u);
	return n >= CONTINUES && !line_ends(peek(t, at + 1u + n)) ? at + 1u + n : 0u;
}

void text_rows_start(text_rows_t *t, text_read_t read, uint32_t at, int cols)
{
	memset(t, 0, sizeof(*t));
	t->read = read;
	t->at = t->block_end = at;
	t->cols = (uint8_t)(cols < 8 ? 8 : cols > TEXT_ROW_MAX ? TEXT_ROW_MAX : cols);
}

bool text_rows_next(text_rows_t *t, text_row_t *r)
{
	size_t n = 0, lead = 0;
	r->key = 0;
	if (peek(t, t->at) == '\0') {
		return false;
	}
	if (!t->more) {
		line_start(t);
		if (is_rule(t)) {
			memset(r->text, peek(t, t->at), t->cols);
			r->text[t->cols] = '\0';
			r->mark = t->mark;
			while (!line_ends(peek(t, t->at))) {
				t->at++;
			}
			t->at += peek(t, t->at) == '\n' ? 1u : 0u;
			return true;
		}
	} else {
		lead = n = t->hang;
		memset(r->text, ' ', n);
	}
	t->more = false;
	r->mark = t->mark;
	bool columns = t->tight && t->table;
	uint32_t from = t->at, p = from, go;
	size_t cut = 0;			// the last place in the row to break the line at
	uint32_t cut_at = 0;
	bool cut_gap = false;
	char c, before = '\0';
	for (;;) {
		c = peek(t, p);
		if ((go = joined(t, p)) != 0) {
			cut = n;
			cut_at = go;
			cut_gap = t->gap_seen;
			if (n + 1u > t->cols) {
				break;
			}
			r->text[n++] = ' ';
			p = go;
			continue;
		}
		if (line_ends(c)) {
			break;
		}
		if (c == ' ') {
			uint32_t len = spaces(t, p);
			bool gap = columns && is_gap(len, before);
			uint32_t show = !columns ? len : gap && !t->gap_seen ? 2u : 1u;
			char after = peek(t, p + len);
			if (line_ends(after)) {		// nobody sees these
				p += len;
				continue;
			}
			cut = n;
			cut_at = p + len;
			cut_gap = t->gap_seen || gap;
			if (n + show >= t->cols) {
				n = t->cols;		// no room for anything behind it
				break;
			}
			if (gap && !t->gap_seen) {
				r->key = lead == 0 ? (uint8_t)n : 0u;
				t->gap_seen = true;
			}
			memset(r->text + n, ' ', show);
			n += show;
			p += len;
			continue;
		}
		if (n == t->cols) {
			break;
		}
		before = c;
		r->text[n++] = c;
		p++;
	}
	if (line_ends(c) && joined(t, p) == 0) {
		p += c == '\n' ? 1u : 0u;
	} else {			// too long: at the last space, if that leaves enough of the row
		t->more = true;
		if (cut > lead + (t->cols - lead) / 2u) {
			n = cut;
			p = cut_at;
			if (cut_gap && !t->gap_seen) {
				r->key = lead == 0 ? (uint8_t)n : 0u;
				t->gap_seen = true;
			}
		} else if (c == ' ') {
			n = cut;
			p = cut_at;
			t->gap_seen = cut_gap;
		}
	}
	r->text[n] = '\0';
	t->at = p;
	return true;
}
#endif
