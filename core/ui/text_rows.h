// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Text made for a screen of 80 columns, in the rows of a narrow one (docs/spec/aprs.md 9.3): the packet terminal's and a
// mail's. Only what is too wide is changed, and only on the display. No drawing here
#ifndef RFOUNDRY_TEXT_ROWS_H
#define RFOUNDRY_TEXT_ROWS_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

#define TEXT_ROW_MAX	63

// Gives at most max characters from number at on, and how many; 0 at the end of the text
typedef size_t (*text_read_t)(uint32_t at, char *out, size_t max);

typedef struct {
	char text[TEXT_ROW_MAX + 1];
	char mark;		// the control character its line starts with (who wrote it), 0: none
	uint8_t key;		// characters of the first column, in a table that was put together; 0: no such thing
} text_row_t;

typedef struct {
	text_read_t read;
	uint32_t at;		// the next character to show
	uint32_t block_end;	// of the lines judged together
	uint32_t from;		// the first character in buf
	uint8_t cols, have;
	bool more;		// the line goes on
	bool tight;		// the block has a line too wide
	bool table;		// ... and columns
	bool gap_seen;		// the line's first column has ended
	uint8_t hang;		// what its next rows are moved in by
	char mark;
	char buf[48];
} text_rows_t;

void text_rows_start(text_rows_t *t, text_read_t read, uint32_t at, int cols);
bool text_rows_next(text_rows_t *t, text_row_t *r);	// false: the text is over

#endif
