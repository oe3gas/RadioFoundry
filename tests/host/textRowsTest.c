// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Wide text in narrow rows (core/ui/text_rows.c): a mailbox's help, lists and mail as they look on a small display
#include <stdio.h>
#include <string.h>
#include "ui/text_rows.h"

static int failures, checks;
static const char *src;

static size_t reader(uint32_t at, char *out, size_t max)
{
	size_t len = strlen(src), n = at < len ? len - at : 0;
	n = n < max ? n : max;
	memcpy(out, src + at, n);
	return n;
}

// The rows of s, each ended by '\n', with a '|' behind a first column
static const char *rows(const char *s, int cols)
{
	static char out[4000];
	size_t n = 0;
	text_rows_t t;
	text_row_t r;
	src = s;
	text_rows_start(&t, reader, 0, cols);
	while (text_rows_next(&t, &r) && n + 80 < sizeof(out)) {
		size_t len = strlen(r.text);
		checks++;
		if (len > (size_t)cols || r.key > len) {
			failures++;
			printf("FAIL too wide: \"%s\"\n", r.text);
		}
		if (r.mark != '\0') {
			out[n++] = r.mark == 1 ? '<' : '!';
		}
		memcpy(out + n, r.text, r.key);
		n += r.key;
		if (r.key > 0) {
			out[n++] = '|';
		}
		memcpy(out + n, r.text + r.key, len - r.key);
		n += len - r.key;
		out[n++] = '\n';
	}
	out[n] = '\0';
	return out;
}

static void is(int line, const char *s, int cols, const char *want)
{
	const char *got = rows(s, cols);
	checks++;
	if (strcmp(got, want) != 0) {
		failures++;
		printf("FAIL line %d, got:\n%swant:\n%s", line, got, want);
	}
}
#define IS(s, cols, want) is(__LINE__, s, cols, want)

int main(void)
{
	// A help: the explanation goes on moved in, also where the mailbox broke it itself
	IS("Commands:\n"
	   "  A          Abort output (stop a long list or message)\n"
	   "  B          Bye (log off)\n"
	   "  C board    Chat: join a board (name or number)\n"
	   "  L          List messages. TSF = Type (P private),\n"
	   "             Status (N new, Y read)\n"
	   "  LM         List messages to you\n"
	   "Capital letters: enough to type, e.g. MYL.\n", 29,
	   "Commands:\n"
	   "A|  Abort output (stop a long\n"
	   "  list or message)\n"
	   "B|  Bye (log off)\n"
	   "C board|  Chat: join a board\n"
	   "  (name or number)\n"
	   "L|  List messages. TSF = Type\n"
	   "  (P private), Status (N new,\n"
	   "  Y read)\n"
	   "LM|  List messages to you\n"
	   "Capital letters: enough to\n"
	   "type, e.g. MYL.\n");
	// A list of mails
	IS(" MSG# TSF  SIZE TO        @BBS    FROM      DATE   UTC   SUBJECT\n"
	   "   10 BN     77 ALL               Q9BOX-1   270101 21:34 Notes\n", 29,
	   "MSG# TSF|  SIZE TO @BBS FROM\n"
	   "  DATE UTC SUBJECT\n"
	   "10 BN|  77 ALL Q9BOX-1 270101\n"
	   "  21:34 Notes\n");
	// A table that fits stays as it is, and so does plain text
	IS("Call       Last\nQ1ABC      16:47\nQ1ABC-10   16:48\n", 29, "Call       Last\nQ1ABC      16:47\nQ1ABC-10   16:48\n");
	IS("One sentence.  And another one that is long\n", 29, "One sentence.  And another\none that is long\n");
	IS("One\n\nTwo", 29, "One\n\nTwo\n");
	// A paragraph keeps its indent, a line across the page gets one row
	IS("    Dear all, the repeater is off until Friday\n", 29, "    Dear all, the repeater is\n    off until Friday\n");
	IS("-----------------------------------------\nText\n", 29, "-----------------------------\nText\n");
	// What we typed and what happened stand alone
	IS("  A          Abort output (stop a long list)\n\1  ?\n\2" "1\n             Status\n", 29,
	   "A|  Abort output (stop a long\n  list)\n<  ?\n!1\n             Status\n");
	// Nowhere to break, and spaces only
	IS("abcdefghijklmnopqrstuvwxyz\n", 10, "abcdefghij\nklmnopqrst\nuvwxyz\n");
	IS("                    \n", 10, "\n");
	IS("\1                    x\n", 10, "<\n<x\n");

	// Anything else: it ends, no row is too wide, and no letter is lost
	uint32_t lfsr = 1;
	for (int k = 0; k < 20000; k++) {
		static const char set[] = "ab.  \n-  \1c   \n";
		char s[200];
		size_t n = 0, in = 0, out = 0;
		lfsr = (lfsr >> 1) ^ ((lfsr & 1u) ? 0xEDB88320u : 0u);
		for (size_t len = lfsr % 199u; n < len; n++) {
			lfsr = (lfsr >> 1) ^ ((lfsr & 1u) ? 0xEDB88320u : 0u);
			s[n] = set[lfsr % (sizeof(set) - 1u)];
			in += s[n] >= 'a';
		}
		s[n] = '\0';
		for (const char *p = rows(s, 8 + k % 30); *p != '\0'; p++) {
			out += *p >= 'a' && *p != '|';
		}
		checks++;
		if (in != out) {
			failures++;
			printf("FAIL letters lost: %zu, %zu\n", in, out);
			break;
		}
	}
	printf("textRowsTest: %d checks, %s\n", checks, failures ? "FAILED" : "PASSED");
	return failures != 0;
}
