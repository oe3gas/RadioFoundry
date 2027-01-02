// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// The mailbox client (docs/spec/aprs.md 9.5, CONFIG_PACKET_TBC): what a TinyBox mailbox and its clients say to each other
// over a packet connection, protocol TB1: the login with a key, mail, bulletins and chat boards. Written from the
// protocol's published description. No RTOS, no radio, no clock of its own: the connection's side gives lines and time and
// takes bytes, and a signature is asked for and given later, since making one takes too long for the caller.
#ifndef RFOUNDRY_TBC_H
#define RFOUNDRY_TBC_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

#define TBC_VERSION		"2027.01.01"	// a client's version is its date
#define TBC_CALL_MAX		9u		// "Q9BOX-10"
#define TBC_MAILS		48u
#define TBC_SUBJECT_MAX		47u
#define TBC_POOL		8192u		// the mails' texts
#define TBC_TEXT_MAX		4000u		// of one mail, the rest is left out
#define TBC_DRAFTS		4u
#define TBC_DRAFT_MAX		480u
#define TBC_BOARDS		8u
#define TBC_LINES		24u		// of the chat
#define TBC_SAY_MAX		160u
#define TBC_MEMBERS		12u
#define TBC_RUBRICS		12u
#define TBC_SIG_LEN		64u
#define TBC_KEY_LEN		32u

typedef enum {
	TBC_OFF,		// not connected
	TBC_PROBING,		// connected: is it a TinyBox?
	TBC_OTHER,		// no: a terminal's connection
	TBC_LOGIN,
	TBC_WAITING,		// a new key: the mailbox's operator has to release it
	TBC_REFUSED,		// why: tbc_view_t.why
	TBC_READY,
} tbc_state_t;

typedef enum { TBC_SYNC_NEVER, TBC_SYNC_SENDING, TBC_SYNC_MAIL, TBC_SYNC_DONE, TBC_SYNC_FAILED } tbc_sync_t;

// Mail flags
#define TBC_MAIL_BULLETIN	0x01u
#define TBC_MAIL_READ		0x02u
#define TBC_MAIL_MINE		0x04u	// from us
#define TBC_MAIL_TEXT		0x08u	// its text is here
#define TBC_MAIL_CUT		0x10u	// ... but not all of it
#define TBC_MAIL_KILL		0x20u	// deleted here, the mailbox doesn't know yet: never shown
#define TBC_MAIL_TELL		0x40u	// read here, the mailbox doesn't know yet
#define TBC_MAIL_KEEP		0x80u	// marked by the user

typedef struct {
	uint32_t nr;
	uint32_t time;		// Unix time
	uint16_t size;		// of the text, as the mailbox has it
	uint16_t at, len;	// where the text is in the pool
	uint8_t flags;
	char from[TBC_CALL_MAX + 1], to[TBC_CALL_MAX + 1];
	char subject[TBC_SUBJECT_MAX + 1];
} tbc_mail_t;

typedef enum { TBC_BOX_IN, TBC_BOX_SENT, TBC_BOX_BULLETINS } tbc_box_t;

typedef enum { TBC_DRAFT_FREE, TBC_DRAFT_WAITING, TBC_DRAFT_SENDING, TBC_DRAFT_FAILED } tbc_draft_state_t;

typedef struct {
	uint8_t state;		// tbc_draft_state_t
	uint32_t id;		// the mailbox keeps a mail sent twice with the same one only once
	char to[TBC_CALL_MAX + 1];
	char subject[TBC_SUBJECT_MAX + 1];
	char text[TBC_DRAFT_MAX + 1];	// lines ended by '\n'
	char why[24];		// TBC_DRAFT_FAILED: the mailbox's word for it
} tbc_draft_t;

typedef struct {
	uint8_t n;		// its number, what joins it
	uint8_t users;
	bool live;		// nothing is kept
	char name[TBC_CALL_MAX + 1];
	char about[30];
} tbc_board_t;

typedef enum { TBC_LINE_SAID, TBC_LINE_SYSTEM } tbc_line_kind_t;

typedef struct {
	uint32_t time;		// Unix time, 0 unknown
	uint16_t seq;		// the event's number, TBC_NO_SEQ: none (history, or ours not confirmed yet)
	uint8_t kind;		// tbc_line_kind_t
	bool mine, waiting;	// ours; the mailbox hasn't confirmed it
	bool mention;		// it has our callsign with an @
	uint8_t reactions;
	char reaction[5];	// the last one
	char who[TBC_CALL_MAX + 1];
	char text[TBC_SAY_MAX + 1];
} tbc_line_t;
#define TBC_NO_SEQ	0xFFFFu

typedef struct {
	char call[TBC_CALL_MAX + 1];
	uint8_t tn;		// its number in the board, 0 none
	uint8_t bars;		// how well the mailbox hears it: 0-5, 0xFF unknown
} tbc_member_t;

typedef struct {
	char name[TBC_CALL_MAX + 1];
	uint16_t count;
	uint32_t last;		// its highest number
} tbc_rubric_t;

typedef struct {
	uint32_t serial;	// moves on with every change
	uint8_t state;		// tbc_state_t
	uint8_t sync;		// tbc_sync_t
	bool busy;		// a request is running
	bool key;		// we have one
	char box[TBC_CALL_MAX + 1];
	char why[24];		// what the mailbox refused with
	char print[16];		// our key's fingerprint, "7F3A-91C2-44E0"
	uint8_t unread;		// mails to us
	uint8_t drafts;		// in the outbox
	uint8_t sent;		// sent in the last exchange
	uint8_t got;		// new headers in it
	uint16_t left;		// ... the mailbox still has
	uint32_t sync_bytes;	// received in it
	uint32_t sync_ms;	// when it ended
	uint8_t boards, rubrics, members, lines;
	bool boards_known, rubrics_known;
	uint8_t board;		// the one we are in, 0 none
	bool joining;
	uint8_t chat_new;	// lines said since tbc_chat_seen
	uint8_t mentions;	// counts up: a line with our callsign came in
	uint16_t older;		// lines of history the mailbox has beyond those here
	uint32_t new_mail;	// counts up with each unread mail to us that comes in
} tbc_view_t;

typedef struct {
	bool (*write)(const uint8_t *p, size_t n);	// to the other station, all or nothing; n at most 128
	void (*text)(const char *line);			// a line that is none of ours: for the terminal
} tbc_ops_t;

// Given by who links this in: held around every call below that reads or changes the client's state, and never for long
void tbc_lock(void);
void tbc_unlock(void);

// --- The connection's side, lock held ---
void tbc_init(const tbc_ops_t *ops);
// Our key: the public one and the device's mark. Kept over connections
void tbc_identity(const uint8_t pub[TBC_KEY_LEN], const uint8_t device[4]);
void tbc_up(const char *me, uint32_t now_ms);	// connected, me: our callsign, its SSID is left out
void tbc_called(uint32_t now_ms);		// connected by a station that called us: a talk in the terminal
void tbc_down(uint32_t now_ms);
// A received character (Latin-1, '\n' ends a line). True: it was ours, the terminal gets what it needs by ops->text
bool tbc_char(char c, uint32_t now_ms);
void tbc_tick(uint32_t now_ms);
// A terminal's line while logged in. False: no room now, or not possible here
bool tbc_terminal(const char *line);
bool tbc_terminal_ours(void);	// ... is what the terminal has to use

// --- The signature, no lock needed ---
// Something to sign: its bytes stay where they are until tbc_signed
const uint8_t *tbc_to_sign(size_t *len);
void tbc_signed(const uint8_t sig[TBC_SIG_LEN]);
bool tbc_signing(void);		// one waits to be made

// --- Any task (takes the lock) ---
void tbc_view(tbc_view_t *v);
uint32_t tbc_time(uint32_t now_ms);	// Unix time by the mailbox's clock, 0 unknown
void tbc_sync(void);			// send the outbox, tell what was read and deleted, get what is new
void tbc_abort(void);			// stop asking for more
// Mails, the newest first; b: a bulletins' rubric, or NULL for all
uint8_t tbc_mail_count(tbc_box_t box, const char *rubric);
bool tbc_mail(tbc_box_t box, const char *rubric, uint8_t i, tbc_mail_t *out);
bool tbc_mail_nr(uint32_t nr, tbc_mail_t *out);
size_t tbc_mail_text(uint32_t nr, size_t from, char *out, size_t max);	// at most max, without an end
void tbc_mail_fetch(uint32_t nr);
void tbc_mail_mark(uint32_t nr, bool read);
void tbc_mail_keep(uint32_t nr, bool keep);
void tbc_mail_kill(uint32_t nr);
// The outbox. False: full, or the addressee is no callsign
bool tbc_draft_add(const char *to, const char *subject, const char *text);
bool tbc_draft(uint8_t i, tbc_draft_t *out);
void tbc_draft_drop(uint8_t i);
void tbc_draft_retry(uint8_t i);
void tbc_ask_boards(void);
void tbc_ask_rubrics(void);
void tbc_ask_bulletins(uint8_t rubric);	// the headers of its newest ones
bool tbc_board(uint8_t i, tbc_board_t *out);
bool tbc_rubric(uint8_t i, tbc_rubric_t *out);
bool tbc_member(uint8_t i, tbc_member_t *out);
void tbc_join(uint8_t board);
void tbc_leave(void);
void tbc_history(uint8_t lines);
bool tbc_line(uint8_t i, tbc_line_t *out);	// 0: the newest
void tbc_chat_seen(void);
// Say something in the board; ref: the line it answers, TBC_NO_SEQ none. False: not in a board, or no room now
bool tbc_say(const char *text, uint16_t ref);
bool tbc_react(uint16_t seq, const char *code);

#endif
