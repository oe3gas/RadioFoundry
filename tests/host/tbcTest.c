// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// The mailbox client (docs/spec/aprs.md 9.5): its signatures against the vectors of their standards, its key made from
// receive audio, then the client against a small mailbox (sim/tbc_box.h)
#include <stdio.h>
#include <string.h>
#include "packet/tbc.h"
#include "packet/packet_key.h"
#include "codeplug/codeplug_kv.h"
#include "support/ed25519.h"
#include "support/sha512.h"
#include "board.h"
#include "hal_time.h"
#include "sim/tbc_box.h"

static int failures, checks;
#define CHECK(c) do { checks++; if (!(c)) { failures++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

// --- What the client's parts need around them ---
static uint32_t now;
uint32_t hal_millis(void) { return now; }
uint32_t hal_micros(void) { return now * 1000u + 17u; }

static uint8_t uid = 1;
static bool chip(hal_chip_t *c)
{
	memset(c, 0, sizeof(*c));
	c->uid[0] = uid;
	return true;
}
static const hal_system_t sys = { .chip = chip };
const board_t board = { .system = &sys };

static uint8_t kv[32];
static bool kv_there, kv_fails;
static int kv_writes;
int codeplug_kv_get(uint16_t k, void *buf, uint16_t max)
{
	if (k != CODEPLUG_KEY_PACKET_ID || !kv_there || max < sizeof(kv)) {
		return -1;
	}
	memcpy(buf, kv, sizeof(kv));
	return (int)sizeof(kv);
}
bool codeplug_kv_set(uint16_t k, const void *v, uint16_t len)
{
	if (kv_fails || k != CODEPLUG_KEY_PACKET_ID || len != sizeof(kv)) {
		return false;
	}
	memcpy(kv, v, sizeof(kv));
	kv_there = true;
	kv_writes++;
	return true;
}

static int locked;
void tbc_lock(void) { CHECK(locked == 0); locked++; }
void tbc_unlock(void) { locked--; }

static char term[4000];		// what the terminal got
static void text(const char *line)
{
	if (strlen(term) + strlen(line) + 2 < sizeof(term)) {
		strcat(strcat(term, line), "\n");
	}
}
static const tbc_ops_t ops = { .write = box_write, .text = text };

// --- Ed25519 and SHA-512 ---
static void unhex(const char *s, uint8_t *out)
{
	for (; *s != '\0'; s += 2) {
		unsigned v;
		sscanf(s, "%2x", &v);
		*out++ = (uint8_t)v;
	}
}

static void signatures(void)
{
	// FIPS 180-4's "abc", and a message longer than a block given in two parts
	static const char *const sums[] = {
		"ddaf35a193617abacc417349ae20413112e6fa4e89a97ea20a9eeee64b55d39a2192992a274fc1a836ba3c23a3feebbd454d4423643ce80e2a9ac94fa54ca49f",
		"4b11459c33f52a22ee8236782714c150a3b2c60994e9acee17fe68947a3e6789f31e7668394592da7bef827cddca88c4e6f86e4df7ed1ae6cba71f3e98faee9f",
	};
	uint8_t want[64], got[64], a[200];
	sha512_t h;
	sha512_init(&h);
	sha512_update(&h, "abc", 3);
	sha512_final(&h, got);
	unhex(sums[0], want);
	CHECK(memcmp(got, want, 64) == 0);
	memset(a, 'a', sizeof(a));
	sha512_init(&h);
	sha512_update(&h, a, 57);
	sha512_update(&h, a + 57, sizeof(a) - 57);
	sha512_final(&h, got);
	unhex(sums[1], want);
	CHECK(memcmp(got, want, 64) == 0);

	// RFC 8032, 7.1, tests 1 to 3
	static const struct { const char *secret, *pub, *msg, *sig; } v[] = {
		{ "9d61b19deffd5a60ba844af492ec2cc44449c5697b326919703bac031cae7f60",
		  "d75a980182b10ab7d54bfed3c964073a0ee172f3daa62325af021a68f707511a", "",
		  "e5564300c360ac729086e2cc806e828a84877f1eb8e5d974d873e065224901555fb8821590a33bacc61e39701cf9b46bd25bf5f0595bbe24655141438e7a100b" },
		{ "4ccd089b28ff96da9db6c346ec114e0f5b8a319f35aba624da8cf6ed4fb8a6fb",
		  "3d4017c3e843895a92b70aa74d1b7ebc9c982ccf2ec4968cc0cd55f12af4660c", "72",
		  "92a009a9f0d4cab8720e820b5f642540a2b27b5416503f8fb3762223ebdb69da085ac1e43e15996e458f3613d0f11d8c387b2eaeb4302aeeb00d291612bb0c00" },
		{ "c5aa8df43f9f837bedb7442f31dcb7b166d38535076f094b85ce3a2e0b4458f7",
		  "fc51cd8e6218a1a38da47ed00230f0580816ed13ba3303ac5deb911548908025", "af82",
		  "6291d657deec24024827e69c3abe01a30ce548a284743a445e3680d7db5ac3ac18ff9b538d16f290ae67f760984dc6594a7c15e9716ed28dc027beceea1ec40a" },
	};
	for (size_t i = 0; i < sizeof(v) / sizeof(v[0]); i++) {
		uint8_t secret[32], pub[32], msg[4], sig[64];
		unhex(v[i].secret, secret);
		unhex(v[i].msg, msg);
		unhex(v[i].pub, want);
		ed25519_public_key(secret, pub);
		CHECK(memcmp(pub, want, 32) == 0);
		unhex(v[i].sig, want);
		ed25519_sign(secret, pub, msg, strlen(v[i].msg) / 2, sig);
		CHECK(memcmp(sig, want, 64) == 0);
	}
}

// --- The key ---
static void key_work(void)	// as the housekeeping task does it
{
	for (int i = 0; i < 4 && packet_key_due(now); i++) {
		packet_key_job();
	}
}

static uint32_t lfsr = 1;
static void noise(int blocks, int range)
{
	for (; blocks > 0; blocks--) {
		int16_t s[160];
		for (size_t i = 0; i < 160; i++) {
			lfsr = (lfsr >> 1) ^ ((lfsr & 1u) ? 0xEDB88320u : 0u);
			s[i] = (int16_t)(range == 0 ? 0 : (int)(lfsr % (unsigned)range) - range / 2);
		}
		packet_key_noise(s, 160);
		now += 20;
		key_work();
	}
}

static void key_made(void)
{
	tbc_view_t v;
	tbc_init(&ops);
	packet_key_reset();
	CHECK(packet_key_state() == PACKET_KEY_UNKNOWN);
	key_work();
	CHECK(packet_key_state() == PACKET_KEY_NOISE);
	noise(200, 0);				// a muted receiver gives no key
	noise(200, 20);				// nor one that hardly moves
	CHECK(packet_key_state() == PACKET_KEY_NOISE && !kv_there);
	kv_fails = true;			// not used before it is kept
	noise(110, 4000);
	CHECK(packet_key_state() == PACKET_KEY_UNSAVED);
	tbc_view(&v);
	CHECK(!v.key);
	kv_fails = false;
	CHECK(!packet_key_due(now));		// not every time round
	now += 15000;
	key_work();
	CHECK(packet_key_state() == PACKET_KEY_READY && kv_writes == 1);
	tbc_view(&v);
	CHECK(v.key && strlen(v.print) == 14 && v.print[4] == '-');
	CHECK(!packet_key_due(now));

	// The next start has the same one
	char print[16];
	strcpy(print, v.print);
	packet_key_reset();
	tbc_init(&ops);
	key_work();
	tbc_view(&v);
	CHECK(packet_key_state() == PACKET_KEY_READY && strcmp(print, v.print) == 0 && kv_writes == 1);
}

// --- The client ---
static tbc_view_t V;
static void run(uint32_t ms)
{
	for (uint32_t end = now + ms; now < end; now += 50) {
		tbc_lock();
		box_read(now, NULL);
		tbc_tick(now);
		tbc_unlock();
		key_work();
	}
	tbc_view(&V);
}

static void up(void)
{
	memset(&box, 0, sizeof(box));
	term[0] = '\0';
	tbc_lock();
	tbc_up("Q0SIM-7", now);
	tbc_unlock();
}

static void down(void)
{
	tbc_lock();
	tbc_down(now);
	tbc_unlock();
	tbc_view(&V);
}

static void say(const char *s)	// the other station, of its own accord
{
	box_say(s);
	run(200);
}

static bool logged(const char *s) { return strstr(box.log, s) != NULL; }

static void login(void)
{
	up();
	run(3000);
	CHECK(V.state == TBC_READY);
	CHECK(strcmp(V.box, "Q9BOX") == 0 && V.sync == TBC_SYNC_DONE);
	CHECK(logged("//TB? ") && logged("//CLIENT TB1"));
	CHECK(!logged("Q0SIM-7"));			// the mailbox's users have no SSID
	CHECK(V.unread == 2);
	CHECK(tbc_mail_count(TBC_BOX_IN, NULL) == 3 && tbc_mail_count(TBC_BOX_SENT, NULL) == 1);

	// What is signed has the other's random number in it
	const char *sig = strstr(box.log, "//AUTH sig=");
	CHECK(sig != NULL && strcspn(sig + 11, " \n") >= 86);

	tbc_mail_t m;
	char t[200] = "";
	CHECK(tbc_mail(TBC_BOX_IN, NULL, 0, &m) && m.nr == 41 && strcmp(m.from, "Q1ABC") == 0);
	CHECK(strcmp(m.subject, "Meeting on Friday") == 0 && (m.flags & TBC_MAIL_TEXT));
	tbc_mail_text(41, 0, t, sizeof(t) - 1);
	CHECK(strncmp(t, "Hello,\nwe meet", 14) == 0);
	CHECK(!tbc_mail(TBC_BOX_IN, NULL, 3, &m));
	CHECK(tbc_time(now) >= BOX_TIME - 2000000u || tbc_time(now) == 0);
}

static void mail(void)
{
	tbc_mail_t m;
	tbc_mail_fetch(40);
	run(1000);
	CHECK(logged("//GET 40") && tbc_mail_nr(40, &m) && (m.flags & TBC_MAIL_TEXT) && m.len > 1000);
	tbc_mail_mark(41, true);
	tbc_mail_kill(40);
	CHECK(!tbc_mail_nr(40, &m) || (m.flags & TBC_MAIL_KILL));
	CHECK(tbc_mail_count(TBC_BOX_IN, NULL) == 2);

	// The outbox: lines and umlauts arrive as they were written, and the same mail has one id
	CHECK(!tbc_draft_add("nobody!", "x", "y"));
	CHECK(tbc_draft_add("Q1ABC", "Re: Meeting", "Gr\xFC\xDF""e\nsecond line"));
	CHECK(tbc_draft_add("Q9NO", "No such user", "z"));
	tbc_sync();
	run(3000);
	CHECK(logged("//SEND P Q1ABC") && V.sync == TBC_SYNC_DONE && V.sent == 1);
	tbc_draft_t d;
	CHECK(V.drafts == 1 && tbc_draft(0, &d) && d.state == TBC_DRAFT_FAILED && strstr(d.why, "invalid_call") != NULL);
	tbc_draft_drop(0);
	CHECK(!tbc_draft(0, &d));
	CHECK(tbc_mail_count(TBC_BOX_SENT, NULL) == 2);
	CHECK(logged("seq=77"));		// only what is new since the last time

	CHECK(!tbc_mail_nr(40, &m));
	box.log[0] = '\0';			// deletions nobody answers are asked for once, and the mail is back
	box.deaf = true;
	tbc_mail_kill(37);
	tbc_sync();
	run(5000);
	CHECK(logged(" k=37") && strstr(strstr(box.log, "//SYNC") + 1, "//SYNC") == NULL);
	CHECK(V.sync == TBC_SYNC_DONE && tbc_mail_count(TBC_BOX_IN, NULL) == 2);
	box.deaf = false;

	// Full: the fifth is refused, none is lost
	for (unsigned i = 0; i < TBC_DRAFTS; i++) {
		CHECK(tbc_draft_add("Q1ABC", "s", "t"));
	}
	CHECK(!tbc_draft_add("Q1ABC", "s", "t"));
	box.busy = true;			// a slow channel takes nothing for a while
	tbc_sync();
	run(2000);
	CHECK(V.drafts == TBC_DRAFTS);
	box.busy = false;
	run(4000);
	CHECK(V.drafts == 0);
}

static void chat(void)
{
	tbc_board_t b;
	tbc_ask_boards();
	run(500);
	CHECK(V.boards == 3 && tbc_board(0, &b) && strcmp(b.name, "MEET") == 0 && b.users == 4);
	CHECK(tbc_board(2, &b) && b.live);
	CHECK(!tbc_say("too early", TBC_NO_SEQ));
	tbc_join(1);
	run(1500);
	CHECK(V.board == 1 && V.lines >= 3 && V.members == 4);
	CHECK(tbc_time(now) >= BOX_TIME && tbc_time(now) < BOX_TIME + 10);
	tbc_chat_seen();
	CHECK(tbc_say("Hello all", TBC_NO_SEQ));
	tbc_line_t l;
	CHECK(tbc_line(0, &l) && l.mine && l.waiting);
	run(500);
	CHECK(tbc_line(0, &l) && l.mine && !l.waiting && strcmp(l.text, "Hello all") == 0);

	uint8_t mentions = V.mentions;
	box_chat("Q1ABC: Hello @Q0SIM, are you there?");
	run(200);
	CHECK(tbc_line(0, &l) && l.mention && strcmp(l.who, "Q1ABC") == 0);
	CHECK(V.mentions == (uint8_t)(mentions + 1) && V.chat_new == 1);
	CHECK(tbc_react(l.seq, ":+1"));
	run(500);
	CHECK(tbc_line(0, &l) && l.reactions == 1);
	tbc_leave();
	run(500);
	CHECK(V.board == 0);
}

static void bulletins(void)
{
	tbc_rubric_t r;
	tbc_ask_rubrics();
	run(500);
	CHECK(V.rubrics == 2 && tbc_rubric(1, &r) && strcmp(r.name, "TECH") == 0 && r.last == 35);
	tbc_ask_bulletins(0);
	run(500);
	CHECK(tbc_mail_count(TBC_BOX_BULLETINS, "ALL") == 2 && tbc_mail_count(TBC_BOX_BULLETINS, "TECH") == 0);
	CHECK(tbc_mail_count(TBC_BOX_IN, NULL) == 2);
}

static void terminal(void)
{
	CHECK(tbc_terminal_ours() && tbc_terminal("LM"));
	run(500);
	CHECK(strstr(term, "You typed LM") != NULL);
}

// A station may send anything: nothing of it may write where it shouldn't (the test is built with the sanitizers)
static void nonsense(void)
{
	static const char *const bad[] = {
		"//", "//M", "//M 1", "//M 99999999999 P N - 1 A", "//MSG", "//MSG 41", "//MSG 41 -5", "//MSG 41 99999", "//GEND",
		"//IN", "//IN 999999 X", "//WHO", "//WHO 1", "//WHO 1 = 2", "#", "#ZZZZ", "#1", "#FFFF +", "#2 %", "#3 *", "#4 99: x", "//H",
		"//H 1 :", "//HEND", "//B", "//B 300 X", "//RU", "//RU A", "//SYNCEND", "//SYNCEND 99999999999 seq=x", "//SENT",
		"//ERR", "//MEND", "//AUTH?", "//OK", "//BEND", "//RUEND", "//OUT",
	};
	for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
		say(bad[i]);
	}
	char longest[2000];
	memset(longest, 'x', sizeof(longest));
	longest[sizeof(longest) - 1] = '\0';
	memcpy(longest, "//M 50 P N - 9 ", 15);
	say(longest);
	memcpy(longest, "#30 Q1ABC: ", 11);
	say(longest);
	for (int i = 0; i < 200; i++) {		// and a flood of mails and bytes
		char t[200];
		snprintf(t, sizeof(t), "//M %d P N - 500 Q1ABC Q0SIM - b%d 18299%05d Mail %d", 100 + i, i, i, i);
		say(t);
		for (size_t k = 0; k < 60; k++) {
			lfsr = (lfsr >> 1) ^ ((lfsr & 1u) ? 0xEDB88320u : 0u);
			t[k] = (char)(lfsr | 1u);
		}
		t[60] = '\0';
		say(t);
	}
	CHECK(tbc_mail_count(TBC_BOX_IN, NULL) <= TBC_MAILS);
}

static void new_key(void)
{
	down();
	CHECK(V.state == TBC_OFF);
	CHECK(tbc_mail_count(TBC_BOX_IN, NULL) > 0);	// the mails stay to be read
	up();
	box.unknown_key = true;
	run(3000);
	CHECK(V.state == TBC_WAITING);
	box.unknown_key = false;
	tbc_sync();				// "OK" on the page: ask again
	run(3000);
	CHECK(V.state == TBC_READY);
	down();
}

static void other_station(void)
{
	memset(&box, 0, sizeof(box));
	term[0] = '\0';
	box.busy = false;
	tbc_lock();
	tbc_up("Q0SIM", now);
	tbc_unlock();
	for (int i = 0; i < 33; i++) {		// a node that knows nothing of it
		box.from = box.to = 0;
		if (i == 2) {
			box_say("Invalid command");
		}
		run(1000);
	}
	CHECK(V.state == TBC_OTHER && !tbc_terminal_ours());
	CHECK(!logged("//CLIENT"));
	down();
}

int main(void)
{
	signatures();
	key_made();
	login();
	mail();
	chat();
	bulletins();
	terminal();
	nonsense();
	new_key();
	other_station();
	printf("tbcTest: %d checks, %s\n", checks, failures ? "FAILED" : "PASSED");
	return failures != 0;
}
