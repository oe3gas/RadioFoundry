// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// The mailbox client (tbc.h)
#include "config.h"
#if CONFIG_PACKET_TBC
#include <string.h>
#include "packet/tbc.h"
#include "support/sha256.h"
#include "ui/fmt.h"

#define OUT_MAX		1700u	// bytes for the connection: the longest mail with its command and signature
#define SIGN_MAX	1400u
#define LINE_MAX	300u	// a protocol line; a mail's text goes past it, straight into the pool
#define SEGMENT		128u
#define PROBE_MS	30000u	// no answer to "are you a TinyBox": taken for another station ...
#define PROBE_LATE_MS	90000u	// ... though an answer still counts until here
#define PROBE_OLD_MS	20000u	// its greeting alone, no answer: an older one
#define ANSWER_MS	120000u	// nothing at all from the mailbox for this long: the request is given up
#define TELL_MS		20000u	// what was read is told once nothing more was for this long
#define SYNC_HEADERS	20u	// a time
#define SYNC_TEXT	800u	// bytes of short texts sent along with them
#define SYNC_LIST	10u	// mails told read or deleted at once
#define BULLETIN_BACK	60u	// numbers before a rubric's newest to start from
#define BULLETIN_HEADERS	12u
#define HISTORY		12u	// lines asked for on entering a board

typedef enum { RQ_NONE, RQ_SEND, RQ_SYNC, RQ_GET, RQ_READ, RQ_BOARDS, RQ_RUBRICS, RQ_BULLETINS, RQ_HISTORY, RQ_JOIN } request_t;
typedef enum { SIG_NONE, SIG_LOGIN, SIG_COMMAND } sig_kind_t;

static struct {
	const tbc_ops_t *ops;
	uint32_t serial, now;
	// Over connections
	bool has_key;
	uint8_t pub[TBC_KEY_LEN], device[4];
	char print[16];
	char me[TBC_CALL_MAX + 1], box[TBC_CALL_MAX + 1];
	uint32_t mail_seq;		// the mailbox's change counter at our last exchange
	tbc_mail_t mail[TBC_MAILS];	// by number, the lowest first
	uint8_t nmail;
	char pool[TBC_POOL];
	uint16_t pooled;
	tbc_draft_t draft[TBC_DRAFTS];
	uint32_t draft_id;
	uint32_t new_mail;
	tbc_board_t board[TBC_BOARDS];
	tbc_rubric_t rubric[TBC_RUBRICS];
	uint8_t nboard, nrubric;
	bool boards_known, rubrics_known;
	tbc_line_t line[TBC_LINES];	// the oldest first
	uint8_t nline, line_board;	// the board they are from
	uint16_t older;
	uint8_t chat_new, mentions;
	uint32_t box_time, box_ms;
	// This connection
	uint8_t state;
	bool called;			// the station called us: no mailbox to log in to, whatever it says
	char why[24];
	uint32_t up_ms, heard_ms;
	bool greeted, can_cmd;
	char challenge[32];
	bool login_due;			// a challenge waits for our key or the signature before
	uint32_t count;			// signed commands since the login
	uint8_t in_board, want_board;
	tbc_member_t member[TBC_MEMBERS];
	uint8_t nmember;
	// What to ask the mailbox, one at a time
	uint8_t rq;
	bool want_sync, want_boards, want_rubrics, want_history;
	uint32_t want_mail;
	uint8_t want_bulletins, bulletin_rounds;	// rubric + 1
	uint32_t bulletin_from;
	uint8_t history_n;
	bool history_older;
	uint32_t told[SYNC_LIST];	// read mails in the running request
	uint8_t ntold;
	bool kill_asked;		// deletions went out, none is answered yet
	uint32_t tell_ms;
	uint8_t sync, sent, got;
	uint16_t left;
	uint32_t sync_bytes, sync_ms;
	// A mail's text coming in
	uint32_t body_nr;
	uint16_t body_left;		// its lines
	bool body_any;			// of it is stored
	char in[LINE_MAX + 1];
	uint16_t nin;
	uint8_t out[OUT_MAX];
	uint16_t nout;
	// To be signed: the text, and where the command line is in it
	uint8_t sig_kind;
	bool sig_busy;			// the signer reads the text: it must stay
	bool sig_done;
	uint16_t sig_len, sig_cmd, sig_cmd_len;
	uint8_t sig[TBC_SIG_LEN];
	char sig_text[SIGN_MAX];
} tb;

static void changed(void)
{
	tb.serial++;
}

// --- Text ---

// The next word (spaces between) into out, cut to it; false at the end
static bool word(const char **p, char *out, size_t cap)
{
	size_t n = 0;
	while (**p == ' ') {
		(*p)++;
	}
	if (**p == '\0') {
		out[0] = '\0';
		return false;
	}
	for (; **p != '\0' && **p != ' '; (*p)++) {
		if (n + 1u < cap) {
			out[n++] = **p;
		}
	}
	out[n] = '\0';
	return true;
}

static uint32_t number(const char *s)
{
	uint32_t n = 0;
	while (*s >= '0' && *s <= '9') {
		n = n * 10u + (uint32_t)(*s++ - '0');
	}
	return n;
}

static bool is_number(const char *s)
{
	size_t n = strspn(s, "0123456789");
	return n > 0 && n < 11u && s[n] == '\0';
}

static uint32_t next_number(const char **p)
{
	char w[12];
	(void)word(p, w, sizeof(w));
	return number(w);
}

// The value of "name=..." among the words of s
static bool value_of(const char *s, const char *name, char *out, size_t cap)
{
	size_t n = strlen(name);
	while (*s != '\0') {
		while (*s == ' ') {
			s++;
		}
		if (strncmp(s, name, n) == 0 && s[n] == '=') {
			s += n + 1u;
			size_t k = 0;
			while (*s != '\0' && *s != ' ' && k + 1u < cap) {
				out[k++] = *s++;
			}
			out[k] = '\0';
			return true;
		}
		while (*s != '\0' && *s != ' ') {
			s++;
		}
	}
	return false;
}

static bool starts(const char *s, const char *with)
{
	return strncmp(s, with, strlen(with)) == 0;
}

static char upper(char c)
{
	return c >= 'a' && c <= 'z' ? (char)(c - 'a' + 'A') : c;
}

// A callsign without its SSID, in capitals
static void base_call(char *out, size_t cap, const char *call)
{
	size_t n = 0;
	while (n + 1u < cap && call[n] != '\0' && call[n] != '-' && call[n] != ' ') {
		out[n] = upper(call[n]);
		n++;
	}
	out[n] = '\0';
}

static bool same_station(const char *a, const char *b)
{
	char x[TBC_CALL_MAX + 1], y[TBC_CALL_MAX + 1];
	base_call(x, sizeof(x), a);
	base_call(y, sizeof(y), b);
	return x[0] != '\0' && strcmp(x, y) == 0;
}

static void base64url(sbuf_t *b, const uint8_t *p, size_t n)
{
	static const char digits[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
	uint32_t v = 0;
	unsigned bits = 0;
	for (size_t i = 0; i < n; i++) {
		v = (v << 8) | p[i];
		bits += 8;
		while (bits >= 6u) {
			bits -= 6u;
			sb_chr(b, digits[(v >> bits) & 63u]);
		}
	}
	if (bits > 0) {
		sb_chr(b, digits[(v << (6u - bits)) & 63u]);
	}
}

// Latin-1 as UTF-8, what the mailbox reads
static void sb_utf8(sbuf_t *b, char c)
{
	uint8_t u = (uint8_t)c;
	if (u < 0x80u) {
		sb_chr(b, c);
	} else if (u >= 0xA0u) {
		sb_chr(b, (char)(0xC0u | (u >> 6)));
		sb_chr(b, (char)(0x80u | (u & 0x3Fu)));
	}
}

// --- To the other station ---

static void pump(void)
{
	while (tb.nout > 0) {
		size_t n = tb.nout < SEGMENT ? tb.nout : SEGMENT;
		if (!tb.ops->write(tb.out, n)) {
			return;
		}
		tb.nout = (uint16_t)(tb.nout - n);
		memmove(tb.out, tb.out + n, tb.nout);
	}
}

static bool room(size_t n)
{
	return tb.nout + n <= OUT_MAX;
}

static void put(const char *s, size_t n)
{
	for (size_t i = 0; i < n && tb.nout < OUT_MAX; i++) {
		tb.out[tb.nout++] = (uint8_t)(s[i] == '\n' ? '\r' : s[i]);
	}
}

// A line, its end added
static bool put_line(const char *s)
{
	size_t n = strlen(s);
	if (!room(n + 1u)) {
		return false;
	}
	put(s, n);
	put("\n", 1);
	pump();
	return true;
}

// --- The signature ---

static bool sign_idle(void)
{
	return tb.has_key && tb.sig_kind == SIG_NONE && !tb.sig_busy;
}

static void sign_login(void)
{
	sbuf_t b;
	sb_init(&b, tb.sig_text, sizeof(tb.sig_text));
	sb_str(&b, "TINYBOX-AUTH1|");
	sb_str(&b, tb.box);
	sb_chr(&b, '|');
	sb_str(&b, tb.me);
	sb_chr(&b, '|');
	sb_str(&b, tb.challenge);
	tb.sig_len = (uint16_t)strlen(tb.sig_text);
	tb.sig_done = false;
	tb.sig_kind = SIG_LOGIN;
}

// Starts a signed command: *b takes the command line, sign_command_end its following lines and the rest
static void sign_command(sbuf_t *b)
{
	sb_init(b, tb.sig_text, sizeof(tb.sig_text));
	sb_str(b, "TINYBOX-CMD1|");
	sb_str(b, tb.box);
	sb_chr(b, '|');
	sb_str(b, tb.me);
	sb_chr(b, '|');
	sb_str(b, tb.challenge);
	sb_chr(b, '|');
	sb_u32(b, ++tb.count, 1);
	sb_chr(b, '|');
	tb.sig_cmd = (uint16_t)strlen(tb.sig_text);
}

static void sign_command_end(void)
{
	tb.sig_len = (uint16_t)strlen(tb.sig_text);
	tb.sig_cmd_len = (uint16_t)strcspn(tb.sig_text + tb.sig_cmd, "\n");
	tb.sig_done = false;
	tb.sig_kind = SIG_COMMAND;
}

// The signature is there: what it was for goes out, once there is room
static void send_signed(void)
{
	char t[200];
	sbuf_t b;
	sb_init(&b, t, sizeof(t));
	if (tb.sig_kind == SIG_LOGIN) {
		sb_str(&b, "//AUTH sig=");
		base64url(&b, tb.sig, sizeof(tb.sig));
		sb_str(&b, " pub=");
		base64url(&b, tb.pub, sizeof(tb.pub));
		sb_str(&b, " dev=");
		for (unsigned i = 0; i < sizeof(tb.device); i++) {
			sb_hex(&b, tb.device[i], 2);
		}
		if (put_line(t)) {
			tb.sig_kind = SIG_NONE;
		}
		return;
	}
	sb_str(&b, " c=");
	sb_u32(&b, tb.count, 1);
	sb_str(&b, " sig=");
	base64url(&b, tb.sig, sizeof(tb.sig));
	size_t n = strlen(t);
	if (!room(tb.sig_len - tb.sig_cmd + n + 1u)) {
		return;
	}
	put(tb.sig_text + tb.sig_cmd, tb.sig_cmd_len);
	put(t, n);
	size_t rest = (size_t)tb.sig_cmd + tb.sig_cmd_len;
	put(tb.sig_text + rest, tb.sig_len - rest);	// starts with the command line's end
	put("\n", 1);
	tb.sig_kind = SIG_NONE;
	pump();
}

const uint8_t *tbc_to_sign(size_t *len)
{
	const uint8_t *p = NULL;
	tbc_lock();
	if (tb.sig_kind != SIG_NONE && !tb.sig_done && !tb.sig_busy) {
		tb.sig_busy = true;
		*len = tb.sig_len;
		p = (const uint8_t *)tb.sig_text;
	}
	tbc_unlock();
	return p;
}

bool tbc_signing(void)
{
	return tb.sig_kind != SIG_NONE && !tb.sig_done && !tb.sig_busy;	// no lock: tbc_to_sign looks again
}

void tbc_signed(const uint8_t sig[TBC_SIG_LEN])
{
	tbc_lock();
	tb.sig_busy = false;
	if (tb.sig_kind != SIG_NONE) {		// else the connection has ended since
		memcpy(tb.sig, sig, sizeof(tb.sig));
		tb.sig_done = true;
	}
	tbc_unlock();
}

// --- The mails ---

static int find(uint32_t nr)
{
	for (int i = 0; i < tb.nmail; i++) {
		if (tb.mail[i].nr == nr) {
			return i;
		}
	}
	return -1;
}

static void drop_text(tbc_mail_t *m)
{
	if (m->len > 0) {
		memmove(&tb.pool[m->at], &tb.pool[m->at + m->len], (size_t)(tb.pooled - m->at - m->len));
		tb.pooled = (uint16_t)(tb.pooled - m->len);
		for (uint8_t i = 0; i < tb.nmail; i++) {
			if (tb.mail[i].len > 0 && tb.mail[i].at > m->at) {
				tb.mail[i].at = (uint16_t)(tb.mail[i].at - m->len);
			}
		}
	}
	m->len = 0;
	m->flags &= (uint8_t)~(TBC_MAIL_TEXT | TBC_MAIL_CUT);
}

static void drop_mail(int i)
{
	drop_text(&tb.mail[i]);
	tb.nmail--;
	memmove(&tb.mail[i], &tb.mail[i + 1], (size_t)(tb.nmail - i) * sizeof(tb.mail[0]));
}

static void drop_mails(bool bulletins_too)
{
	for (int i = tb.nmail - 1; i >= 0; i--) {
		if (bulletins_too || !(tb.mail[i].flags & TBC_MAIL_BULLETIN)) {
			drop_mail(i);
		}
	}
}

// Room for one byte more at the pool's end: the text longest here goes, kept ones last
static bool pool_room(uint32_t not_nr)
{
	while (tb.pooled >= TBC_POOL) {
		int best = -1;
		for (int i = 0; i < tb.nmail; i++) {
			const tbc_mail_t *m = &tb.mail[i];
			if (m->len == 0 || m->nr == not_nr) {
				continue;
			}
			bool keep = (m->flags & TBC_MAIL_KEEP) != 0;
			bool best_keep = best >= 0 && (tb.mail[best].flags & TBC_MAIL_KEEP) != 0;
			if (best < 0 || (best_keep && !keep) || (best_keep == keep && m->at < tb.mail[best].at)) {
				best = i;
			}
		}
		if (best < 0) {
			return false;
		}
		drop_text(&tb.mail[best]);
	}
	return true;
}

// A place for mail nr, its number filled in; NULL: older than all that are here and no room
static tbc_mail_t *new_mail(uint32_t nr, bool bulletin)
{
	if (tb.nmail == TBC_MAILS) {
		int victim = -1;
		for (int pass = 0; victim < 0 && pass < 3; pass++) {	// bulletins, read mails, any
			for (int i = 0; victim < 0 && i < tb.nmail; i++) {
				uint8_t f = tb.mail[i].flags;
				if (pass == 2 || (!(f & TBC_MAIL_KEEP) && (f & (pass == 0 ? TBC_MAIL_BULLETIN : TBC_MAIL_READ)))) {
					victim = i;
				}
			}
		}
		bool victim_bulletin = (tb.mail[victim].flags & TBC_MAIL_BULLETIN) != 0;
		if ((bulletin && !victim_bulletin) || (bulletin == victim_bulletin && nr < tb.mail[victim].nr)) {
			return NULL;
		}
		drop_mail(victim);
	}
	int i = tb.nmail;
	while (i > 0 && tb.mail[i - 1].nr > nr) {
		i--;
	}
	memmove(&tb.mail[i + 1], &tb.mail[i], (size_t)(tb.nmail - i) * sizeof(tb.mail[0]));
	tb.nmail++;
	memset(&tb.mail[i], 0, sizeof(tb.mail[0]));
	tb.mail[i].nr = nr;
	return &tb.mail[i];
}

// "<nr> <P|B> <N|Y> <fwd> <size> <from> <to> <@addr> <bid> <time> <subject>"
static void header(const char *s)
{
	char w[24];
	uint32_t nr = next_number(&s);
	if (!word(&s, w, sizeof(w)) || nr == 0) {
		return;
	}
	bool bulletin = w[0] == 'B';
	(void)word(&s, w, sizeof(w));
	bool read = w[0] == 'Y';
	(void)word(&s, w, sizeof(w));
	uint32_t size = next_number(&s);
	int i = find(nr);
	tbc_mail_t *m;
	if (i >= 0) {
		m = &tb.mail[i];
		if (m->size != size && !(m->flags & TBC_MAIL_MINE)) {	// another text under the same number
			drop_text(m);
		}
	} else {
		m = new_mail(nr, bulletin);
		if (m == NULL) {
			return;
		}
	}
	m->size = (uint16_t)(size > 0xFFFFu ? 0xFFFFu : size);
	(void)word(&s, m->from, sizeof(m->from));
	(void)word(&s, m->to, sizeof(m->to));
	(void)word(&s, w, sizeof(w));
	(void)word(&s, w, sizeof(w));
	m->time = next_number(&s);
	while (*s == ' ') {
		s++;
	}
	str_copy(m->subject, sizeof(m->subject), s);
	m->flags |= bulletin ? TBC_MAIL_BULLETIN : 0u;
	if (!bulletin && same_station(m->from, tb.me)) {
		m->flags |= TBC_MAIL_MINE;
	}
	if (read && !bulletin) {
		m->flags |= TBC_MAIL_READ;
	}
	if (!bulletin && (m->flags & TBC_MAIL_MINE) && !same_station(m->to, tb.me)) {
		m->flags |= TBC_MAIL_READ;	// for its addressee to read, not for us
	}
	if (i < 0) {
		tb.got++;
		if (!bulletin && !(m->flags & TBC_MAIL_READ)) {
			tb.new_mail++;
		}
	}
}

static void body_start(const char *s)
{
	tb.body_nr = next_number(&s);
	tb.body_left = (uint16_t)next_number(&s);
	tb.body_any = false;
	int i = find(tb.body_nr);
	if (i >= 0) {
		drop_text(&tb.mail[i]);
		tb.mail[i].flags |= TBC_MAIL_TEXT;	// an empty one is one too
	}
}

static void body_char(char c)
{
	int i = find(tb.body_nr);
	if (i >= 0 && !(tb.mail[i].flags & TBC_MAIL_CUT)) {
		if (tb.mail[i].len >= TBC_TEXT_MAX || !pool_room(tb.body_nr)) {
			tb.mail[i].flags |= TBC_MAIL_CUT;
		} else {
			tbc_mail_t *m = &tb.mail[i];
			if (m->len == 0) {
				m->at = tb.pooled;
			}
			tb.pool[tb.pooled++] = c;
			m->len++;
		}
	}
	if (c == '\n' && --tb.body_left == 0) {
		changed();
	}
}

// --- The outbox ---

static int draft_in(uint8_t state)
{
	for (int i = 0; i < (int)TBC_DRAFTS; i++) {
		if (tb.draft[i].state == state) {
			return i;
		}
	}
	return -1;
}

// s as UTF-8 up to its end or line end, no spaces at the end
static const char *sb_line(sbuf_t *b, const char *s)
{
	size_t n = strcspn(s, "\n"), k = n;
	while (k > 0 && s[k - 1u] == ' ') {
		k--;
	}
	for (size_t i = 0; i < k; i++) {
		sb_utf8(b, s[i]);
	}
	return s[n] == '\n' ? s + n + 1u : s + n;
}

static void send_draft(tbc_draft_t *d)
{
	sbuf_t b;
	uint16_t lines = 1;
	for (const char *p = d->text; *p != '\0'; p++) {
		lines = (uint16_t)(lines + (*p == '\n' ? 1 : 0));
	}
	sign_command(&b);
	sb_str(&b, "//SEND P ");
	sb_str(&b, d->to);
	sb_chr(&b, ' ');
	sb_u32(&b, lines, 1);
	sb_str(&b, " mid=rf");
	sb_hex(&b, d->id, 8);
	sb_chr(&b, '\n');
	(void)sb_line(&b, d->subject);
	const char *p = d->text;
	while (lines-- > 0) {
		sb_chr(&b, '\n');
		p = sb_line(&b, p);
	}
	sign_command_end();
	d->state = TBC_DRAFT_SENDING;
	tb.rq = RQ_SEND;
}

static void draft_sent(const char *s)
{
	int d = draft_in(TBC_DRAFT_SENDING);
	uint32_t nr = next_number(&s);
	if (d < 0) {
		return;
	}
	tbc_draft_t *o = &tb.draft[d];
	tbc_mail_t *m = find(nr) < 0 ? new_mail(nr, false) : NULL;
	if (m != NULL) {
		m->flags = TBC_MAIL_MINE | TBC_MAIL_TEXT;
		if (same_station(o->to, tb.me)) {
			tb.new_mail++;
		} else {
			m->flags |= TBC_MAIL_READ;
		}
		m->time = tb.box_time != 0 ? tb.box_time + (tb.now - tb.box_ms) / 1000u : 0u;
		str_copy(m->from, sizeof(m->from), tb.me);
		str_copy(m->to, sizeof(m->to), o->to);
		str_copy(m->subject, sizeof(m->subject), o->subject);
		size_t n = strlen(o->text);
		m->size = (uint16_t)n;
		for (size_t i = 0; i < n && pool_room(nr); i++) {
			if (m->len == 0) {
				m->at = tb.pooled;
			}
			tb.pool[tb.pooled++] = o->text[i];
			m->len++;
		}
	}
	memset(o, 0, sizeof(*o));
	tb.sent++;
	tb.rq = RQ_NONE;
}

static void draft_failed(const char *why)
{
	int d = draft_in(TBC_DRAFT_SENDING);
	if (d >= 0) {
		tb.draft[d].state = TBC_DRAFT_FAILED;
		str_copy(tb.draft[d].why, sizeof(tb.draft[d].why), why);
	}
}

// --- The chat ---

static tbc_line_t *find_line(uint32_t seq)
{
	for (uint8_t i = tb.nline; i-- > 0;) {
		if (tb.line[i].seq == seq) {
			return &tb.line[i];
		}
	}
	return NULL;
}

// What a line says, as the radio can show it: a picture, a sticker of the clients' own and a loud line have codes that
// start with ~
static void readable(char *out, size_t cap, const char *s)
{
	sbuf_t b;
	sb_init(&b, out, cap);
	if (s[0] == '~' && s[1] == '!') {
		s += 2;
	} else if (s[0] == '~' && s[1] == '^') {	// an answer: whom it is to
		uint32_t seq = 0;
		s += 2;
		for (; *s != '\0' && *s != ' '; s++) {
			char c = upper(*s);
			seq = seq * 16u + (uint32_t)(c >= 'A' ? c - 'A' + 10 : c - '0');
		}
		const tbc_line_t *l = find_line(seq);
		if (l != NULL) {
			sb_chr(&b, '@');
			sb_str(&b, l->who);
			sb_chr(&b, ':');
		}
		s += *s == ' ' && l == NULL ? 1 : 0;
	} else if (s[0] == '~' && s[1] == '#') {
		sb_str(&b, "[#]");
		s += strcspn(s, " ");
	}
	while (*s != '\0') {
		if (*s != '~') {
			sb_chr(&b, *s++);
		} else if (s[1] == '~') {
			sb_chr(&b, '~');
			s += 2;
		} else {
			sb_chr(&b, '*');
			s += s[1] == '\0' ? 1 : s[2] == '\0' ? 2 : 3;
		}
	}
}

static bool mentions_us(const char *s)
{
	size_t n = strlen(tb.me);
	for (; *s != '\0'; s++) {
		if (*s != '@') {
			continue;
		}
		size_t i = 0;
		while (i < n && upper(s[i + 1u]) == tb.me[i]) {
			i++;
		}
		if (i == n && n > 0) {
			return true;
		}
	}
	return false;
}

static uint32_t box_now(void)
{
	return tb.box_time != 0 ? tb.box_time + (tb.now - tb.box_ms) / 1000u : 0u;
}

// A line by its time: history comes after the first live ones. NULL: older than all and no room
static tbc_line_t *new_line(uint32_t time)
{
	uint8_t i = tb.nline;
	while (time != 0 && i > 0 && tb.line[i - 1u].time > time) {
		i--;
	}
	if (tb.nline == TBC_LINES) {
		if (i == 0) {
			return NULL;
		}
		memmove(&tb.line[0], &tb.line[1], (size_t)(i - 1u) * sizeof(tb.line[0]));
		i--;
		tb.nline--;
	} else {
		memmove(&tb.line[i + 1u], &tb.line[i], (size_t)(tb.nline - i) * sizeof(tb.line[0]));
	}
	tb.nline++;
	tbc_line_t *l = &tb.line[i];
	memset(l, 0, sizeof(*l));
	l->time = time;
	l->seq = TBC_NO_SEQ;
	return l;
}

static void said(uint32_t seq, const char *who, const char *s)
{
	char text[TBC_SAY_MAX + 1];
	readable(text, sizeof(text), s);
	bool mine = same_station(who, tb.me);
	if (mine) {		// ours comes back: the first one still waiting
		for (uint8_t i = 0; i < tb.nline; i++) {
			if (tb.line[i].waiting) {
				tb.line[i].waiting = false;
				tb.line[i].seq = (uint16_t)seq;
				return;
			}
		}
	}
	tbc_line_t *l = new_line(box_now());
	if (l == NULL) {
		return;
	}
	l->seq = (uint16_t)seq;
	l->mine = mine;
	l->mention = !mine && mentions_us(text);
	str_copy(l->who, sizeof(l->who), who);
	str_copy(l->text, sizeof(l->text), text);
	if (!mine && tb.chat_new < 99u) {
		tb.chat_new++;
	}
	if (l->mention) {
		tb.mentions++;
	}
}

// "<time> <call>: <text>"
static void history_line(const char *s)
{
	char who[TBC_CALL_MAX + 2], text[TBC_SAY_MAX + 1];
	uint32_t time = next_number(&s);
	if (!word(&s, who, sizeof(who)) || time == 0) {
		return;
	}
	who[strcspn(who, ":")] = '\0';
	readable(text, sizeof(text), *s == ' ' ? s + 1 : s);
	for (uint8_t i = 0; i < tb.nline; i++) {
		const tbc_line_t *l = &tb.line[i];
		uint32_t apart = l->time > time ? l->time - time : time - l->time;
		if (apart < 120u && strcmp(l->text, text) == 0 && same_station(l->who, who)) {
			return;		// already here
		}
	}
	tbc_line_t *l = new_line(time);
	if (l != NULL) {
		l->mine = same_station(who, tb.me);
		l->mention = !l->mine && mentions_us(text);
		str_copy(l->who, sizeof(l->who), who);
		str_copy(l->text, sizeof(l->text), text);
	}
}

static tbc_member_t *find_member(const char *w)
{
	for (uint8_t i = 0; i < tb.nmember; i++) {
		if (is_number(w) ? tb.member[i].tn == number(w) : strcmp(tb.member[i].call, w) == 0) {
			return &tb.member[i];
		}
	}
	return NULL;
}

static void add_member(const char *call, uint32_t tn)
{
	tbc_member_t *m = find_member(call);
	if (m == NULL && tb.nmember < TBC_MEMBERS) {
		m = &tb.member[tb.nmember++];
		memset(m, 0, sizeof(*m));
		str_copy(m->call, sizeof(m->call), call);
		m->bars = 0xFFu;
	}
	if (m != NULL) {
		m->tn = (uint8_t)tn;
	}
}

// "[<number>] <call>[=<symbol>]" ...
static void members(const char *s, bool one)
{
	char w[TBC_CALL_MAX + 4];
	uint32_t tn = 0;
	while (word(&s, w, sizeof(w))) {
		if (is_number(w)) {
			tn = number(w);
			continue;
		}
		w[strcspn(w, "=")] = '\0';
		add_member(w, tn);
		tn = 0;
		if (one) {
			return;
		}
	}
}

// "#<number> ...": what happened in the board
static void event(const char *s)
{
	char w[TBC_CALL_MAX + 3];
	uint32_t seq = 0;
	for (s++; *s != '\0' && *s != ' '; s++) {
		char c = upper(*s);
		if (!((c >= '0' && c <= '9') || (c >= 'A' && c <= 'F'))) {
			return;
		}
		seq = seq * 16u + (uint32_t)(c >= 'A' ? c - 'A' + 10 : c - '0');
	}
	if (*s != ' ' || tb.in_board == 0) {
		return;
	}
	s++;
	switch (*s) {
	case '+': members(s + 1, true); return;
	case '-': {
		s++;
		(void)word(&s, w, sizeof(w));
		tbc_member_t *m = find_member(w);
		if (m != NULL) {
			tb.nmember--;
			*m = tb.member[tb.nmember];
		}
		return;
	}
	case '%':
		s++;
		while (word(&s, w, sizeof(w))) {
			tbc_member_t *m = find_member(w);
			if (!word(&s, w, sizeof(w))) {
				return;
			}
			if (m != NULL) {
				m->bars = w[0] >= '0' && w[0] <= '5' ? (uint8_t)(w[0] - '0') : 0xFFu;
			}
		}
		return;
	case '!': {
		tbc_line_t *l = new_line(box_now());
		if (l != NULL) {
			l->kind = TBC_LINE_SYSTEM;
			l->seq = (uint16_t)seq;
			readable(l->text, sizeof(l->text), s + 1);
		}
		return;
	}
	case '=': case '^': return;	// a symbol chosen, a picture on its way
	default: break;
	}
	if (!word(&s, w, sizeof(w))) {
		return;
	}
	size_t n = strlen(w);
	if (w[n - 1u] == ':') {
		w[n - 1u] = '\0';
		said(seq, w, *s == ' ' ? s + 1 : s);
	} else if (*s == ' ' && s[1] == '*') {	// a reaction to an event
		uint32_t ref = 0;
		for (s += 2; *s != '\0' && *s != ' '; s++) {
			char c = upper(*s);
			ref = ref * 16u + (uint32_t)(c >= 'A' ? c - 'A' + 10 : c - '0');
		}
		tbc_line_t *l = find_line(ref);
		if (l != NULL && word(&s, w, sizeof(w))) {
			readable(l->reaction, sizeof(l->reaction), w);
			l->reactions++;
		}
	}
}

// "<n> <name> <keep> <last event> hist=... last=... now=..."
static void entered(const char *s)
{
	char w[12];
	uint8_t n = (uint8_t)next_number(&s);
	(void)word(&s, w, sizeof(w));
	(void)word(&s, w, sizeof(w));
	bool live = strcmp(w, "live") == 0;
	if (value_of(s, "now", w, sizeof(w))) {
		tb.box_time = number(w);
		tb.box_ms = tb.now;
	}
	if (tb.line_board != n) {
		tb.nline = 0;
		tb.chat_new = 0;
		tb.line_board = n;
	}
	for (uint8_t i = 0; i < tb.nline; i++) {
		tb.line[i].seq = TBC_NO_SEQ;	// the numbers go on, but not over a new start of the mailbox
		tb.line[i].waiting = false;
	}
	tb.in_board = n;
	tb.want_board = 0;
	tb.nmember = 0;
	tb.older = 0;
	if (value_of(s, "hist", w, sizeof(w)) && !live && number(w) > 0) {
		uint32_t have = number(w);
		tb.older = (uint16_t)(have > 0xFFFFu ? 0xFFFFu : have);
		tb.want_history = true;
		tb.history_n = HISTORY;
		tb.history_older = false;
	}
	if (tb.rq == RQ_JOIN) {
		tb.rq = RQ_NONE;
	}
}

// --- Requests ---

static void sync_ended(uint8_t how)
{
	tb.want_sync = false;
	tb.sync = how;
	tb.sync_ms = tb.now;
	tb.ntold = 0;
}

static void request_failed(const char *why)
{
	str_copy(tb.why, sizeof(tb.why), why);
	if (tb.rq == RQ_SEND) {
		draft_failed(why);
	} else if (tb.rq == RQ_SYNC) {
		sync_ended(TBC_SYNC_FAILED);
	} else if (tb.rq == RQ_JOIN) {
		tb.want_board = 0;
	}
	tb.rq = RQ_NONE;
}

// " k=1,2" or " r=1,2": the mails with a flag set
static uint8_t sb_numbers(sbuf_t *b, const char *name, uint8_t flag, uint32_t *list)
{
	uint8_t n = 0;
	for (uint8_t i = 0; i < tb.nmail && n < SYNC_LIST; i++) {
		if (tb.mail[i].flags & flag) {
			if (n == 0) {
				sb_str(b, name);
			} else {
				sb_chr(b, ',');
			}
			sb_u32(b, tb.mail[i].nr, 1);
			if (list != NULL) {
				list[n] = tb.mail[i].nr;
			}
			n++;
		}
	}
	return n;
}

static bool any_flag(uint8_t flag)
{
	for (uint8_t i = 0; i < tb.nmail; i++) {
		if (tb.mail[i].flags & flag) {
			return true;
		}
	}
	return false;
}

static void ask_sync(void)
{
	char t[300];
	sbuf_t b;
	bool kill = any_flag(TBC_MAIL_KILL);
	if (kill && !sign_idle()) {
		return;
	}
	if (kill) {
		sign_command(&b);
	} else {
		sb_init(&b, t, sizeof(t));
	}
	sb_str(&b, "//SYNC seq=");
	sb_u32(&b, tb.mail_seq, 1);
	(void)sb_numbers(&b, " k=", TBC_MAIL_KILL, NULL);
	tb.ntold = sb_numbers(&b, " r=", TBC_MAIL_TELL, tb.told);
	sb_str(&b, " max=");
	sb_u32(&b, SYNC_HEADERS, 1);
	sb_str(&b, " want=");
	sb_u32(&b, SYNC_TEXT, 1);
	if (kill) {
		sign_command_end();
	} else if (!put_line(t)) {
		return;
	}
	tb.kill_asked = kill;
	tb.sync = TBC_SYNC_MAIL;
	tb.rq = RQ_SYNC;
}

static void ask_read(void)
{
	char t[140];
	sbuf_t b;
	sb_init(&b, t, sizeof(t));
	tb.ntold = 0;
	sb_str(&b, "//READ");
	for (uint8_t i = 0; i < tb.nmail && tb.ntold < SYNC_LIST; i++) {
		if (tb.mail[i].flags & TBC_MAIL_TELL) {
			sb_chr(&b, ' ');
			sb_u32(&b, tb.mail[i].nr, 1);
			tb.told[tb.ntold++] = tb.mail[i].nr;
		}
	}
	if (put_line(t)) {
		tb.rq = RQ_READ;
	}
}

static void told_read(void)
{
	for (uint8_t k = 0; k < tb.ntold; k++) {
		int i = find(tb.told[k]);
		if (i >= 0) {
			tb.mail[i].flags &= (uint8_t)~TBC_MAIL_TELL;
		}
	}
	tb.ntold = 0;
}

static bool ask(const char *s, uint32_t n, bool with_n, uint8_t rq)
{
	char t[40];
	sbuf_t b;
	sb_init(&b, t, sizeof(t));
	sb_str(&b, s);
	if (with_n) {
		sb_u32(&b, n, 1);
	}
	if (!put_line(t)) {
		return false;
	}
	tb.rq = rq;
	return true;
}

static void ask_bulletins(void)
{
	char t[64];
	sbuf_t b;
	sb_init(&b, t, sizeof(t));
	sb_str(&b, "//BLIST ");
	sb_str(&b, tb.rubric[tb.want_bulletins - 1u].name);
	sb_chr(&b, '=');
	sb_u32(&b, tb.bulletin_from, 1);
	sb_str(&b, " max=");
	sb_u32(&b, BULLETIN_HEADERS, 1);
	if (put_line(t)) {
		tb.rq = RQ_BULLETINS;
	}
}

static void ask_history(void)
{
	char t[64];
	sbuf_t b;
	sb_init(&b, t, sizeof(t));
	sb_str(&b, "//HIST max=");
	sb_u32(&b, tb.history_n, 1);
	if (tb.nline > 0 && tb.line[0].time != 0) {	// from the oldest here back, or the newest here on
		sb_str(&b, tb.history_older ? " before=" : " since=");
		sb_u32(&b, tb.line[tb.history_older ? 0u : tb.nline - 1u].time, 1);
	}
	if (put_line(t)) {
		tb.rq = RQ_HISTORY;
		tb.want_history = false;
	}
}

// The next thing to ask for
static void next_request(void)
{
	if (tb.rq != RQ_NONE || tb.sig_kind != SIG_NONE) {
		return;
	}
	if (tb.want_board != 0) {
		if (tb.want_board == tb.in_board) {
			tb.want_board = 0;
		} else {
			(void)ask(tb.in_board != 0 ? "/J " : "C ", tb.want_board, true, RQ_JOIN);
		}
	} else if (tb.want_history && tb.in_board != 0) {
		ask_history();
	} else if (tb.want_boards) {
		(void)ask("//BOARDS", 0, false, RQ_BOARDS);
		tb.nboard = tb.rq == RQ_BOARDS ? 0u : tb.nboard;
	} else if (tb.want_mail != 0) {
		if (find(tb.want_mail) >= 0) {
			(void)ask("//GET ", tb.want_mail, true, RQ_GET);
		} else {
			tb.want_mail = 0;
		}
	} else if (tb.want_sync && draft_in(TBC_DRAFT_WAITING) >= 0) {
		if (sign_idle()) {
			tb.sync = TBC_SYNC_SENDING;
			send_draft(&tb.draft[draft_in(TBC_DRAFT_WAITING)]);
		}
	} else if (tb.want_sync) {
		ask_sync();
	} else if (tb.want_rubrics) {
		(void)ask("//RUBRICS", 0, false, RQ_RUBRICS);
		tb.nrubric = tb.rq == RQ_RUBRICS ? 0u : tb.nrubric;
	} else if (tb.want_bulletins != 0) {
		ask_bulletins();
	} else if (any_flag(TBC_MAIL_TELL) && tb.now - tb.tell_ms >= TELL_MS) {
		ask_read();
	}
	if (tb.rq != RQ_NONE) {
		tb.heard_ms = tb.now;
		changed();
	}
}

// --- Lines from the mailbox ---

static void hello(void)
{
	// What we can do; SYNC2: changes since the last exchange, CMD: the terminal's lines marked as such
	if (put_line("//CLIENT TB1 v=" TBC_VERSION " caps=CHAT,SYNC,SYNC2,CMD")) {
		tb.state = TBC_LOGIN;
		tb.heard_ms = tb.now;
		tb.login_due = false;
	}
}

static void set_box(const char *call)
{
	char base[TBC_CALL_MAX + 1];
	base_call(base, sizeof(base), call);
	if (strcmp(base, tb.box) == 0) {
		return;
	}
	if (tb.box[0] != '\0') {	// another mailbox: its mails and boards, not the last one's
		drop_mails(true);
		tb.mail_seq = 0;
		tb.nboard = tb.nrubric = tb.nline = 0;
		tb.boards_known = tb.rubrics_known = false;
		tb.line_board = 0;
		tb.box_time = 0;
		tb.sync = TBC_SYNC_NEVER;
	}
	str_copy(tb.box, sizeof(tb.box), base);
}

static void login_ok(const char *s)
{
	char caps[64];
	tb.state = TBC_READY;
	tb.why[0] = '\0';
	tb.can_cmd = false;
	if (value_of(s, "caps", caps, sizeof(caps))) {
		for (const char *c = caps; c != NULL; c = strchr(c, ',')) {
			c += *c == ',' ? 1 : 0;
			tb.can_cmd = tb.can_cmd || (starts(c, "CMD") && (c[3] == ',' || c[3] == '\0'));
		}
	}
	tb.count = 0;
	tb.want_sync = true;
	tb.sent = tb.got = 0;
	tb.sync_bytes = 0;
}

// The login's lines, maybe after an older mailbox's prompt
static bool login_line(const char *line)
{
	char w[32];
	const char *s = strstr(line, "//");
	if (strstr(line, "TinyBox") != NULL) {
		tb.greeted = true;
	}
	if (s == NULL) {
		return false;
	}
	if (starts(s, "//TB BOX") && (tb.state == TBC_PROBING || tb.state == TBC_OTHER) &&
	    tb.now - tb.up_ms < PROBE_LATE_MS) {
		if (value_of(s, "call", w, sizeof(w))) {
			set_box(w);
		}
		hello();
	} else if (starts(s, "//AUTH? ") && tb.state == TBC_LOGIN) {
		if (value_of(s, "box", w, sizeof(w))) {
			set_box(w);
		}
		tb.login_due = value_of(s, "n", tb.challenge, sizeof(tb.challenge));
	} else if (starts(s, "//AUTHWAIT") && tb.state == TBC_LOGIN) {
		tb.state = TBC_WAITING;
	} else if (starts(s, "//OK TB1") && tb.state == TBC_LOGIN) {
		login_ok(s);
	} else if (starts(s, "//ERR auth") && tb.state == TBC_LOGIN) {
		tb.state = TBC_REFUSED;
		str_copy(tb.why, sizeof(tb.why), s[10] == ' ' ? s + 11 : "auth");
	} else {
		return false;
	}
	changed();
	return true;
}

static void box_error(const char *s)
{
	char what[12];
	(void)word(&s, what, sizeof(what));
	while (*s == ' ') {
		s++;
	}
	if (strcmp(what, "seq") == 0 && tb.rq == RQ_SYNC) {	// its counter started again: everything once more
		tb.rq = RQ_NONE;
		if (tb.mail_seq == 0) {
			sync_ended(TBC_SYNC_FAILED);
		}
		tb.mail_seq = 0;
		drop_mails(false);
	} else if (tb.rq != RQ_NONE) {
		request_failed(*s != '\0' ? s : what);
	}
}

static void sync_end(const char *s)
{
	char w[12];
	uint32_t from = tb.mail_seq;
	tb.left = (uint16_t)next_number(&s);
	if (value_of(s, "seq", w, sizeof(w))) {
		tb.mail_seq = number(w);
	}
	// Asked for again only while it gets somewhere: a mailbox that answers oddly must not keep the radio sending
	if (tb.mail_seq == from) {
		tb.left = 0;
	}
	if (tb.kill_asked) {
		for (uint8_t i = 0; i < tb.nmail; i++) {
			tb.mail[i].flags &= (uint8_t)~TBC_MAIL_KILL;
		}
		tb.kill_asked = false;
	}
	told_read();
	tb.rq = RQ_NONE;
	if (tb.left == 0 && !any_flag(TBC_MAIL_KILL) && draft_in(TBC_DRAFT_WAITING) < 0) {
		sync_ended(TBC_SYNC_DONE);
	}
}

static void killed(const char *s)
{
	char w[16];
	int i = find(next_number(&s));
	(void)word(&s, w, sizeof(w));
	tb.kill_asked = false;
	if (i < 0) {
		return;
	}
	if (strcmp(w, "ok") == 0) {
		drop_mail(i);
	} else {
		tb.mail[i].flags &= (uint8_t)~TBC_MAIL_KILL;	// it stays, and is shown again
	}
}

static void board_line(const char *s)
{
	char w[8];
	if (tb.nboard == TBC_BOARDS) {
		return;
	}
	tbc_board_t *b = &tb.board[tb.nboard++];
	memset(b, 0, sizeof(*b));
	b->n = (uint8_t)next_number(&s);
	(void)word(&s, b->name, sizeof(b->name));
	(void)word(&s, w, sizeof(w));
	b->live = strcmp(w, "live") == 0;
	b->users = (uint8_t)next_number(&s);
	str_copy(b->about, sizeof(b->about), *s == ' ' ? s + 1 : s);
}

static void rubric_line(const char *s)
{
	char name[TBC_CALL_MAX + 1], w[12];
	(void)word(&s, name, sizeof(name));
	if (!word(&s, w, sizeof(w)) || !is_number(w) || tb.nrubric == TBC_RUBRICS) {
		return;		// its description, or where a user may write
	}
	tbc_rubric_t *r = &tb.rubric[tb.nrubric++];
	str_copy(r->name, sizeof(r->name), name);
	r->count = (uint16_t)number(w);
	r->last = next_number(&s);
}

static void bulletins_end(const char *s)
{
	(void)next_number(&s);
	uint32_t left = next_number(&s);
	uint32_t from = tb.bulletin_from;
	const char *name = tb.want_bulletins != 0 ? tb.rubric[tb.want_bulletins - 1u].name : "";
	for (uint8_t i = 0; i < tb.nmail; i++) {
		if ((tb.mail[i].flags & TBC_MAIL_BULLETIN) && strcmp(tb.mail[i].to, name) == 0 && tb.mail[i].nr > from) {
			from = tb.mail[i].nr;
		}
	}
	if (left == 0 || from == tb.bulletin_from || ++tb.bulletin_rounds >= 3u) {
		tb.want_bulletins = 0;
	}
	tb.bulletin_from = from;
	tb.rq = RQ_NONE;
}

static void statuses(const char *s)	// "<nr> <N|Y> <fwd>"
{
	char w[4];
	int i = find(next_number(&s));
	if (i >= 0 && word(&s, w, sizeof(w)) && w[0] == 'Y') {
		tb.mail[i].flags |= TBC_MAIL_READ;
	}
}

static void deleted(const char *s)
{
	char w[12];
	while (word(&s, w, sizeof(w))) {
		int i = find(number(w));
		if (i >= 0 && !(tb.mail[i].flags & TBC_MAIL_KEEP)) {
			drop_mail(i);
		}
	}
}

static void box_line(const char *s)
{
	static const struct { const char *name; uint8_t rq; } ends[] = {
		{ "//GEND", RQ_GET }, { "//REND", RQ_READ }, { "//BEND", RQ_BOARDS }, { "//RUEND", RQ_RUBRICS } };
	for (unsigned i = 0; i < sizeof(ends) / sizeof(ends[0]); i++) {
		if (strcmp(s, ends[i].name) == 0) {
			if (tb.rq == ends[i].rq) {
				tb.rq = RQ_NONE;
				tb.want_mail = ends[i].rq == RQ_GET ? 0u : tb.want_mail;
				if (ends[i].rq == RQ_READ) {
					told_read();
				} else if (ends[i].rq == RQ_BOARDS) {
					tb.want_boards = false;
					tb.boards_known = true;
				} else if (ends[i].rq == RQ_RUBRICS) {
					tb.want_rubrics = false;
					tb.rubrics_known = true;
				}
			}
			return;
		}
	}
	if (starts(s, "//M ")) {
		header(s + 4);
	} else if (starts(s, "//S ")) {
		statuses(s + 4);
	} else if (starts(s, "//D ")) {
		deleted(s + 4);
	} else if (starts(s, "//K ")) {
		killed(s + 4);
	} else if (starts(s, "//MSG ")) {
		body_start(s + 6);
	} else if (starts(s, "//NOMSG ")) {
		deleted(s + 8);
	} else if (starts(s, "//SYNCEND ")) {
		sync_end(s + 10);
	} else if (starts(s, "//SENT ")) {
		draft_sent(s + 7);
	} else if (starts(s, "//B ")) {
		board_line(s + 4);
	} else if (starts(s, "//RU ")) {
		rubric_line(s + 5);
	} else if (starts(s, "//MEND ")) {
		bulletins_end(s + 7);
	} else if (starts(s, "//IN ")) {
		entered(s + 5);
	} else if (starts(s, "//WHO")) {
		members(s + 5, false);
	} else if (starts(s, "//H ")) {
		history_line(s + 4);
	} else if (starts(s, "//HEND ")) {
		s += 7;
		(void)next_number(&s);
		tb.older = (uint16_t)next_number(&s);
		tb.rq = tb.rq == RQ_HISTORY ? RQ_NONE : tb.rq;
	} else if (starts(s, "//OUT")) {
		tb.in_board = 0;
		tb.nmember = 0;
	} else if (starts(s, "//SYS ")) {
		tb.ops->text(s + 6);
	} else if (starts(s, "//AUTH? ")) {		// it asks again: a new login
		tb.state = TBC_LOGIN;
		(void)login_line(s);
	} else if (starts(s, "//ERR ")) {
		box_error(s + 6);
	}
}

bool tbc_char(char c, uint32_t now_ms)
{
	tb.now = now_ms;
	tb.heard_ms = now_ms;
	bool ours = tb.state == TBC_READY;
	if (tb.state == TBC_OFF || tb.called) {
		return false;
	}
	tb.sync_bytes += tb.want_sync ? 1u : 0u;
	if (ours && tb.body_left > 0) {
		body_char(c);
		return true;
	}
	if (c != '\n') {
		if (tb.nin < LINE_MAX) {
			tb.in[tb.nin++] = c;
		}
		return ours;
	}
	tb.in[tb.nin] = '\0';
	tb.nin = 0;
	if (!ours) {
		(void)login_line(tb.in);
		return false;
	}
	if (starts(tb.in, "//")) {
		box_line(tb.in);
	} else if (tb.in[0] == '#' && tb.in_board != 0) {
		event(tb.in);
	} else if (!(tb.in[0] == '%' && tb.in[1] == 'Q')) {
		tb.ops->text(tb.in);
	}
	changed();
	return true;
}

// --- The connection ---

void tbc_init(const tbc_ops_t *ops)
{
	memset(&tb, 0, sizeof(tb));
	tb.ops = ops;
}

void tbc_identity(const uint8_t pub[TBC_KEY_LEN], const uint8_t device[4])
{
	sha256_t h;
	uint8_t sum[SHA256_LEN];
	sbuf_t b;
	memcpy(tb.pub, pub, sizeof(tb.pub));
	memcpy(tb.device, device, sizeof(tb.device));
	tb.has_key = true;
	sha256_init(&h);
	sha256_update(&h, pub, TBC_KEY_LEN);
	sha256_final(&h, sum);
	sb_init(&b, tb.print, sizeof(tb.print));
	for (unsigned i = 0; i < 6u; i++) {
		if (i == 2u || i == 4u) {
			sb_chr(&b, '-');
		}
		sb_hex(&b, sum[i], 2);
	}
	changed();
}

static void end_session(void)
{
	draft_failed("");
	int d = draft_in(TBC_DRAFT_FAILED);
	while (d >= 0 && tb.draft[d].why[0] == '\0') {	// cut off on the way: again next time, the mailbox takes it once
		tb.draft[d].state = TBC_DRAFT_WAITING;
		d = draft_in(TBC_DRAFT_FAILED);
	}
	if (tb.sync == TBC_SYNC_SENDING || tb.sync == TBC_SYNC_MAIL) {
		tb.sync = TBC_SYNC_FAILED;
	}
	tb.state = TBC_OFF;
	tb.called = false;
	tb.rq = RQ_NONE;
	tb.sig_kind = SIG_NONE;
	tb.login_due = tb.greeted = false;
	tb.in_board = tb.want_board = tb.nmember = 0;
	tb.want_sync = tb.want_boards = tb.want_rubrics = tb.want_history = false;
	tb.want_mail = 0;
	tb.want_bulletins = 0;
	tb.ntold = 0;
	tb.body_left = 0;
	tb.nin = 0;
	tb.nout = 0;
	changed();
}

void tbc_up(const char *me, uint32_t now_ms)
{
	char base[TBC_CALL_MAX + 1];
	end_session();
	base_call(base, sizeof(base), me);
	if (strcmp(base, tb.me) != 0) {		// another callsign on this radio: not its mails
		drop_mails(true);
		tb.mail_seq = 0;
		str_copy(tb.me, sizeof(tb.me), base);
	}
	tb.now = tb.up_ms = tb.heard_ms = now_ms;
	tb.why[0] = '\0';
	tb.state = TBC_PROBING;
	(void)put_line("//TB? CLIENT v=" TBC_VERSION);
}

void tbc_called(uint32_t now_ms)
{
	end_session();
	tb.now = tb.heard_ms = now_ms;
	tb.why[0] = '\0';
	tb.called = true;
	tb.state = TBC_OTHER;
}

void tbc_down(uint32_t now_ms)
{
	tb.now = now_ms;
	end_session();
}

void tbc_tick(uint32_t now_ms)
{
	tb.now = now_ms;
	if (tb.state == TBC_OFF) {
		return;
	}
	pump();
	uint32_t up = now_ms - tb.up_ms;
	if (tb.state == TBC_PROBING && tb.greeted && up >= PROBE_OLD_MS) {
		hello();
		changed();
	} else if (tb.state == TBC_PROBING && up >= PROBE_MS) {
		tb.state = TBC_OTHER;
		changed();
	} else if (tb.state == TBC_LOGIN) {
		if (tb.login_due && sign_idle()) {
			sign_login();
			tb.login_due = false;
			tb.heard_ms = now_ms;
			changed();
		} else if (!tb.login_due && now_ms - tb.heard_ms >= ANSWER_MS) {
			tb.state = TBC_OTHER;
			changed();
		}
	}
	if (tb.sig_kind != SIG_NONE && tb.sig_done) {
		send_signed();
	}
	if (tb.state != TBC_READY) {
		return;
	}
	if (tb.rq != RQ_NONE && tb.sig_kind == SIG_NONE && tb.nout == 0 && now_ms - tb.heard_ms >= ANSWER_MS) {
		tb.body_left = 0;
		if (tb.rq == RQ_GET) {
			tb.want_mail = 0;
		}
		tb.want_boards = tb.want_boards && tb.rq != RQ_BOARDS;
		tb.want_rubrics = tb.want_rubrics && tb.rq != RQ_RUBRICS;
		tb.want_bulletins = tb.rq == RQ_BULLETINS ? 0u : tb.want_bulletins;
		request_failed("timeout");
		changed();
	}
	next_request();
}

bool tbc_terminal_ours(void)
{
	return tb.state == TBC_READY;
}

bool tbc_terminal(const char *line)
{
	char t[200];
	sbuf_t b;
	sb_init(&b, t, sizeof(t));
	if (tb.can_cmd && !starts(line, "//")) {
		sb_str(&b, "//CMD ");
	} else if (tb.in_board != 0 && line[0] != '/') {
		return false;		// everyone in the board would read it
	}
	while (*line != '\0') {
		sb_utf8(&b, *line++);
	}
	return put_line(t);
}

// --- Any task ---

void tbc_view(tbc_view_t *v)
{
	memset(v, 0, sizeof(*v));
	tbc_lock();
	v->serial = tb.serial;
	v->state = tb.state;
	v->sync = tb.sync;
	v->busy = tb.rq != RQ_NONE || tb.sig_kind != SIG_NONE;
	v->key = tb.has_key;
	memcpy(v->box, tb.box, sizeof(v->box));
	memcpy(v->why, tb.why, sizeof(v->why));
	memcpy(v->print, tb.print, sizeof(v->print));
	for (uint8_t i = 0; i < tb.nmail; i++) {
		v->unread = (uint8_t)(v->unread + ((tb.mail[i].flags & (TBC_MAIL_READ | TBC_MAIL_BULLETIN | TBC_MAIL_KILL)) == 0));
	}
	for (uint8_t i = 0; i < TBC_DRAFTS; i++) {
		v->drafts = (uint8_t)(v->drafts + (tb.draft[i].state != TBC_DRAFT_FREE));
	}
	v->sent = tb.sent;
	v->got = tb.got;
	v->left = tb.left;
	v->sync_bytes = tb.sync_bytes;
	v->sync_ms = tb.sync_ms;
	v->boards = tb.nboard;
	v->rubrics = tb.nrubric;
	v->members = tb.nmember;
	v->lines = tb.nline;
	v->boards_known = tb.boards_known;
	v->rubrics_known = tb.rubrics_known;
	v->board = tb.in_board;
	v->joining = tb.want_board != 0;
	v->chat_new = tb.chat_new;
	v->mentions = tb.mentions;
	v->older = tb.older;
	v->new_mail = tb.new_mail;
	tbc_unlock();
}

uint32_t tbc_time(uint32_t now_ms)
{
	tbc_lock();
	uint32_t t = tb.box_time != 0 ? tb.box_time + (now_ms - tb.box_ms) / 1000u : 0u;
	tbc_unlock();
	return t;
}

void tbc_sync(void)
{
	tbc_lock();
	if (tb.state == TBC_READY) {
		if (!tb.want_sync) {
			tb.want_sync = true;
			tb.sync = TBC_SYNC_SENDING;
			tb.sent = tb.got = 0;
			tb.sync_bytes = 0;
		}
	} else if (tb.state == TBC_WAITING || tb.state == TBC_REFUSED) {
		hello();		// released by now?
	}
	changed();
	tbc_unlock();
}

void tbc_abort(void)
{
	tbc_lock();
	if (tb.want_sync) {
		tb.want_sync = false;	// the running request still gets its answer
		tb.sync = TBC_SYNC_FAILED;
		str_copy(tb.why, sizeof(tb.why), "");
	}
	changed();
	tbc_unlock();
}

static bool in_box(const tbc_mail_t *m, tbc_box_t box, const char *rubric)
{
	if (m->flags & TBC_MAIL_KILL) {
		return false;
	}
	bool bulletin = (m->flags & TBC_MAIL_BULLETIN) != 0;
	if (box == TBC_BOX_BULLETINS) {
		return bulletin && (rubric == NULL || strcmp(rubric, m->to) == 0);
	}
	bool out = (m->flags & TBC_MAIL_MINE) && !same_station(m->to, tb.me);
	return !bulletin && out == (box == TBC_BOX_SENT);
}

uint8_t tbc_mail_count(tbc_box_t box, const char *rubric)
{
	uint8_t n = 0;
	tbc_lock();
	for (uint8_t i = 0; i < tb.nmail; i++) {
		n = (uint8_t)(n + in_box(&tb.mail[i], box, rubric));
	}
	tbc_unlock();
	return n;
}

bool tbc_mail(tbc_box_t box, const char *rubric, uint8_t i, tbc_mail_t *out)
{
	bool ok = false;
	tbc_lock();
	for (uint8_t k = tb.nmail; !ok && k-- > 0;) {
		if (in_box(&tb.mail[k], box, rubric) && i-- == 0) {
			*out = tb.mail[k];
			ok = true;
		}
	}
	tbc_unlock();
	return ok;
}

bool tbc_mail_nr(uint32_t nr, tbc_mail_t *out)
{
	tbc_lock();
	int i = find(nr);
	if (i >= 0) {
		*out = tb.mail[i];
	}
	tbc_unlock();
	return i >= 0;
}

size_t tbc_mail_text(uint32_t nr, size_t from, char *out, size_t max)
{
	size_t n = 0;
	tbc_lock();
	int i = find(nr);
	if (i >= 0 && from < tb.mail[i].len) {
		n = tb.mail[i].len - from;
		n = n < max ? n : max;
		memcpy(out, &tb.pool[tb.mail[i].at + from], n);
	}
	tbc_unlock();
	return n;
}

void tbc_mail_fetch(uint32_t nr)
{
	tbc_lock();
	if (tb.state == TBC_READY && (tb.rq != RQ_GET || tb.want_mail == 0)) {
		tb.want_mail = nr;
	}
	tbc_unlock();
}

void tbc_mail_mark(uint32_t nr, bool read)
{
	tbc_lock();
	int i = find(nr);
	if (i >= 0) {
		tbc_mail_t *m = &tb.mail[i];
		if (!read) {
			m->flags &= (uint8_t)~(TBC_MAIL_READ | TBC_MAIL_TELL);
		} else if (!(m->flags & TBC_MAIL_READ)) {
			m->flags |= TBC_MAIL_READ;
			if (!(m->flags & TBC_MAIL_BULLETIN)) {
				m->flags |= TBC_MAIL_TELL;
				tb.tell_ms = tb.now;
			}
		}
		changed();
	}
	tbc_unlock();
}

void tbc_mail_keep(uint32_t nr, bool keep)
{
	tbc_lock();
	int i = find(nr);
	if (i >= 0) {
		tb.mail[i].flags = (uint8_t)(keep ? tb.mail[i].flags | TBC_MAIL_KEEP : tb.mail[i].flags & ~TBC_MAIL_KEEP);
		changed();
	}
	tbc_unlock();
}

void tbc_mail_kill(uint32_t nr)
{
	tbc_lock();
	int i = find(nr);
	if (i >= 0) {
		if (tb.mail[i].flags & TBC_MAIL_BULLETIN) {
			drop_mail(i);		// everyone's: only here
		} else {
			tb.mail[i].flags |= TBC_MAIL_KILL;
			tb.mail[i].flags &= (uint8_t)~TBC_MAIL_TELL;
		}
		changed();
	}
	tbc_unlock();
}

static bool is_call(const char *s)
{
	size_t n = strspn(s, "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789");
	if (n < 3u || n > 6u || strcspn(s, "0123456789") >= n || strspn(s, "0123456789") >= n) {
		return false;
	}
	return s[n] == '\0' || (s[n] == '-' && is_number(s + n + 1u) && number(s + n + 1u) <= 15u);
}

bool tbc_draft_add(const char *to, const char *subject, const char *text)
{
	char call[TBC_CALL_MAX + 1];
	size_t n = 0;
	while (to[n] != '\0' && n < TBC_CALL_MAX) {
		call[n] = upper(to[n]);
		n++;
	}
	call[n] = '\0';
	size_t len = strlen(text);
	while (len > 0 && (text[len - 1u] == '\n' || text[len - 1u] == ' ')) {
		len--;
	}
	if (!is_call(call) || to[n] != '\0' || len == 0 || len > TBC_DRAFT_MAX) {
		return false;
	}
	tbc_lock();
	int i = draft_in(TBC_DRAFT_FREE);
	if (i >= 0) {
		tbc_draft_t *d = &tb.draft[i];
		memset(d, 0, sizeof(*d));
		d->state = TBC_DRAFT_WAITING;
		memcpy(d->to, call, sizeof(d->to));
		str_copy(d->subject, sizeof(d->subject), subject[0] != '\0' ? subject : "-");
		memcpy(d->text, text, len);
		// Unlike any sent before, also before the radio was last off: the text, and the time of day by the clock
		sha256_t h;
		uint8_t sum[SHA256_LEN];
		sha256_init(&h);
		sha256_update(&h, tb.pub, sizeof(tb.pub));
		sha256_update(&h, tb.challenge, sizeof(tb.challenge));
		sha256_update(&h, d, sizeof(*d));
		sha256_update(&h, &tb.now, sizeof(tb.now));
		tb.draft_id++;
		sha256_update(&h, &tb.draft_id, sizeof(tb.draft_id));
		sha256_final(&h, sum);
		memcpy(&d->id, sum, sizeof(d->id));
		changed();
	}
	tbc_unlock();
	return i >= 0;
}

static int draft_at(uint8_t i)
{
	for (uint8_t k = 0; k < TBC_DRAFTS; k++) {
		if (tb.draft[k].state != TBC_DRAFT_FREE && i-- == 0) {
			return k;
		}
	}
	return -1;
}

bool tbc_draft(uint8_t i, tbc_draft_t *out)
{
	tbc_lock();
	int k = draft_at(i);
	if (k >= 0) {
		*out = tb.draft[k];
	}
	tbc_unlock();
	return k >= 0;
}

void tbc_draft_drop(uint8_t i)
{
	tbc_lock();
	int k = draft_at(i);
	if (k >= 0 && tb.draft[k].state != TBC_DRAFT_SENDING) {
		memset(&tb.draft[k], 0, sizeof(tb.draft[k]));
		changed();
	}
	tbc_unlock();
}

void tbc_draft_retry(uint8_t i)
{
	tbc_lock();
	int k = draft_at(i);
	if (k >= 0 && tb.draft[k].state == TBC_DRAFT_FAILED) {
		tb.draft[k].state = TBC_DRAFT_WAITING;
		changed();
	}
	tbc_unlock();
}

void tbc_ask_boards(void)
{
	tbc_lock();
	tb.want_boards = tb.state == TBC_READY;
	tbc_unlock();
}

void tbc_ask_rubrics(void)
{
	tbc_lock();
	tb.want_rubrics = tb.state == TBC_READY;
	tbc_unlock();
}

void tbc_ask_bulletins(uint8_t rubric)
{
	tbc_lock();
	if (tb.state == TBC_READY && rubric < tb.nrubric && tb.want_bulletins == 0) {
		const tbc_rubric_t *r = &tb.rubric[rubric];
		tb.want_bulletins = (uint8_t)(rubric + 1u);
		tb.bulletin_rounds = 0;
		tb.bulletin_from = r->last > BULLETIN_BACK ? r->last - BULLETIN_BACK : 0u;
		for (uint8_t i = 0; i < tb.nmail; i++) {	// those here aren't asked for again
			if ((tb.mail[i].flags & TBC_MAIL_BULLETIN) && strcmp(tb.mail[i].to, r->name) == 0 &&
			    tb.mail[i].nr > tb.bulletin_from) {
				tb.bulletin_from = tb.mail[i].nr;
			}
		}
		if (tb.bulletin_from >= r->last) {
			tb.want_bulletins = 0;
		}
	}
	tbc_unlock();
}

bool tbc_board(uint8_t i, tbc_board_t *out)
{
	tbc_lock();
	bool ok = i < tb.nboard;
	if (ok) {
		*out = tb.board[i];
	}
	tbc_unlock();
	return ok;
}

bool tbc_rubric(uint8_t i, tbc_rubric_t *out)
{
	tbc_lock();
	bool ok = i < tb.nrubric;
	if (ok) {
		*out = tb.rubric[i];
	}
	tbc_unlock();
	return ok;
}

bool tbc_member(uint8_t i, tbc_member_t *out)
{
	tbc_lock();
	bool ok = i < tb.nmember;
	if (ok) {
		*out = tb.member[i];
	}
	tbc_unlock();
	return ok;
}

void tbc_join(uint8_t board)
{
	tbc_lock();
	if (tb.state == TBC_READY && board != tb.in_board) {
		tb.want_board = board;
		if (board != tb.line_board) {	// nothing of the last board under the new one's name
			tb.nline = 0;
			tb.line_board = board;
			tb.chat_new = 0;
			tb.older = 0;
		}
	}
	changed();
	tbc_unlock();
}

void tbc_leave(void)
{
	tbc_lock();
	tb.want_board = 0;
	if (tb.in_board != 0) {
		(void)put_line("/Q");
	}
	tbc_unlock();
}

void tbc_history(uint8_t lines)
{
	tbc_lock();
	if (tb.in_board != 0) {
		tb.want_history = true;
		tb.history_older = true;
		tb.history_n = lines;
	}
	tbc_unlock();
}

bool tbc_line(uint8_t i, tbc_line_t *out)
{
	tbc_lock();
	bool ok = i < tb.nline;
	if (ok) {
		*out = tb.line[tb.nline - 1u - i];
	}
	tbc_unlock();
	return ok;
}

void tbc_chat_seen(void)
{
	tbc_lock();
	tb.chat_new = 0;
	tbc_unlock();
}

bool tbc_say(const char *text, uint16_t ref)
{
	char t[2u * TBC_SAY_MAX + 16u];
	sbuf_t b;
	sb_init(&b, t, sizeof(t));
	tbc_lock();
	bool ok = tb.state == TBC_READY && tb.in_board != 0 && text[0] != '\0';
	if (ok) {
		if (ref != TBC_NO_SEQ) {
			sb_str(&b, "~^");
			sb_hex(&b, ref, ref > 0xFFu ? 3 : ref > 0xFu ? 2 : 1);
			sb_chr(&b, ' ');
		} else if (text[0] == '/' || text[0] == '#') {
			sb_chr(&b, ' ');	// not a command
		}
		for (const char *p = text; *p != '\0'; p++) {
			if (*p == '~') {
				sb_chr(&b, '~');	// a single one starts a code
			}
			sb_utf8(&b, *p);
		}
		ok = put_line(t);
	}
	if (ok) {
		const tbc_line_t *to = ref != TBC_NO_SEQ ? find_line(ref) : NULL;
		char who[TBC_CALL_MAX + 1] = "";
		if (to != NULL) {
			memcpy(who, to->who, sizeof(who));
		}
		tbc_line_t *l = new_line(tb.nline > 0 && box_now() != 0 && tb.line[tb.nline - 1u].time > box_now() ?
			tb.line[tb.nline - 1u].time : box_now());
		if (l != NULL) {
			l->mine = l->waiting = true;
			str_copy(l->who, sizeof(l->who), tb.me);
			sb_init(&b, l->text, sizeof(l->text));
			if (who[0] != '\0') {
				sb_chr(&b, '@');
				sb_str(&b, who);
				sb_str(&b, ": ");
			}
			sb_str(&b, text);
		}
		changed();
	}
	tbc_unlock();
	return ok;
}

bool tbc_react(uint16_t seq, const char *code)
{
	char t[24];
	sbuf_t b;
	sb_init(&b, t, sizeof(t));
	sb_str(&b, "/R ");
	sb_hex(&b, seq, seq > 0xFFu ? 3 : seq > 0xFu ? 2 : 1);
	sb_chr(&b, ' ');
	sb_str(&b, code);
	tbc_lock();
	bool ok = tb.state == TBC_READY && tb.in_board != 0 && seq != TBC_NO_SEQ && put_line(t);
	tbc_unlock();
	return ok;
}
#endif
