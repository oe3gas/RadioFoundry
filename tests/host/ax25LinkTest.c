// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// One AX.25 connection (core/packet/ax25_link.c): the frames of a connection byte by byte as AX.25 2.2 has them, then
// two links over a channel that loses frames, whose queue fills, and that a digipeater repeats
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "packet/ax25_link.h"

static int failures, checks;
#define CHECK(c) do { checks++; if (!(c)) { failures++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

typedef struct {
	uint8_t f[32][AX25_FRAME_MAX];	// frames sent, oldest first
	size_t n[32];
	int count;
	int room;			// -1: unlimited
	char got[20000];
	size_t ngot;
	int ev[AX25_LINK_EV_LOST + 1];
	int last;
} side_t;

static side_t A, B;
static ax25_link_t la, lb;
static uint32_t now;

static bool s_send(const uint8_t *f, size_t n, void *ctx)
{
	side_t *s = ctx;
	if (s->room == 0 || s->count >= 32) {
		return false;
	}
	if (s->room > 0) {
		s->room--;
	}
	memcpy(s->f[s->count], f, n);
	s->n[s->count++] = n;
	return true;
}
static void s_data(const uint8_t *p, size_t n, void *ctx)
{
	side_t *s = ctx;
	if (s->ngot + n <= sizeof(s->got)) {
		memcpy(s->got + s->ngot, p, n);
		s->ngot += n;
	}
}
static void s_event(ax25_link_event_t ev, void *ctx)
{
	side_t *s = ctx;
	s->ev[ev]++;
	s->last = (int)ev;
}
static const ax25_link_ops_t oa = { s_send, s_data, s_event, &A }, ob = { s_send, s_data, s_event, &B };

static ax25_addr_t adr(const char *t)
{
	ax25_addr_t a;
	memset(&a, 0, sizeof(a));
	CHECK(ax25_addr_parse(t, strlen(t), &a));
	return a;
}

static void begin(void)
{
	memset(&A, 0, sizeof(A));
	memset(&B, 0, sizeof(B));
	A.room = B.room = -1;
	A.last = B.last = -1;
	ax25_link_init(&la, &oa);
	ax25_link_init(&lb, &ob);
	now = 1000;
}

static void dial(const char *digi)
{
	ax25_addr_t me = adr("Q1TST-5"), box = adr("Q9BOX-8"), d = { .call = "" };
	if (digi != NULL) {
		d = adr(digi);
	}
	CHECK(ax25_link_connect(&la, &me, &box, &d, digi != NULL ? 1 : 0, now));
}

// A frame from the box to us: control, then the rest as given
static void box_says(uint8_t control, bool cmd, const char *info)
{
	ax25_frame_t f;
	uint8_t b[AX25_FRAME_MAX];
	memset(&f, 0, sizeof(f));
	f.dst = adr("Q1TST-5");
	f.src = adr("Q9BOX-8");
	f.dst.h = cmd;
	f.src.h = !cmd;
	f.control = control;
	f.pid = AX25_PID_NONE;
	f.info = (const uint8_t *)info;
	f.info_len = (uint16_t)(info != NULL ? strlen(info) : 0);
	size_t n = ax25_encode(&f, b, sizeof(b));
	(void)ax25_link_frame(&la, b, info != NULL ? n : n - 1u, now);
}

// The i-th frame we sent: its control byte, and whether it was a command
static int ctl(int i)
{
	return i < A.count ? A.f[i][14] : -1;
}
static bool is_cmd(int i)
{
	return (A.f[i][6] & 0x80) != 0 && (A.f[i][13] & 0x80) == 0;
}
static bool is_rsp(int i)
{
	return (A.f[i][6] & 0x80) == 0 && (A.f[i][13] & 0x80) != 0;
}
static void wait_ms(uint32_t ms)
{
	for (uint32_t t = 0; t < ms; t += 100) {
		now += 100;
		ax25_link_tick(&la, false, now);
	}
}

static void up(void)
{
	begin();
	dial(NULL);
	box_says(0x73, false, NULL);	// UA, F
	A.count = 0;
}

static bool answer(const char *from, const char *to, uint8_t control, bool cmd, const char *digi, const char *digi2,
		   bool take)
{
	ax25_frame_t f;
	uint8_t b[AX25_FRAME_MAX];
	ax25_addr_t me = adr("Q1TST-5");
	memset(&f, 0, sizeof(f));
	f.dst = adr(to);
	f.src = adr(from);
	f.dst.h = cmd;
	f.src.h = !cmd;
	if (digi != NULL) {
		f.digi[f.ndigi] = adr(digi);
		f.digi[f.ndigi++].h = true;
	}
	if (digi2 != NULL) {
		f.digi[f.ndigi] = adr(digi2);
		f.digi[f.ndigi++].h = take;
	}
	f.control = control;
	f.pid = AX25_PID_NONE;
	size_t n = ax25_encode(&f, b, sizeof(b));
	return ax25_link_answer(&la, &me, b, n - 1u, take, now);
}

// Calls to us
static void test_answer(void)
{
	ax25_frame_t f;
	begin();
	CHECK(!answer("Q9BOX-8", "Q1TST-6", 0x3F, true, NULL, NULL, true) && A.count == 0);	// another station's
	CHECK(!answer("Q1TST-5", "Q1TST-5", 0x3F, true, NULL, NULL, true) && A.count == 0);
	CHECK(answer("Q9BOX-8", "Q1TST-5", 0x3F, true, NULL, NULL, true));
	CHECK(A.count == 1 && ctl(0) == 0x73 && is_rsp(0) && A.n[0] == 15 && A.last == AX25_LINK_EV_UP && la.state == AX25_LINK_UP);
	// Our answer was lost: it asks again and gets it again
	box_says(0x3F, true, NULL);
	CHECK(A.count == 2 && ctl(1) == 0x73 && la.state == AX25_LINK_UP);
	box_says(0x00, true, "hi");
	CHECK(A.ngot == 2);
	CHECK(ax25_link_write(&la, (const uint8_t *)"yo", 2, now) && ctl(A.count - 1) == 0x20);
	// Busy for a second one, whether it may be taken or not; the connection stays
	int n = A.count;
	CHECK(!answer("Q3XYZ-1", "Q1TST-5", 0x3F, true, NULL, NULL, true) && ctl(n) == 0x1F && is_rsp(n));
	(void)ax25_decode(A.f[n], A.n[n], &f);
	CHECK(strcmp(f.dst.call, "Q3XYZ") == 0 && f.dst.ssid == 1 && la.state == AX25_LINK_UP);
	box_says(0x53, true, NULL);
	CHECK(ctl(A.count - 1) == 0x73 && A.last == AX25_LINK_EV_PEER_CLOSED && la.state == AX25_LINK_OFF);
	// Over two digipeaters: back the other way round, not before the second has passed it on
	begin();
	CHECK(answer("Q9BOX-8", "Q1TST-5", 0x3F, true, "Q3DIG-1", "Q3DIG-2", true) && A.count == 1);
	(void)ax25_decode(A.f[0], A.n[0], &f);
	CHECK(f.ndigi == 2 && f.digi[0].ssid == 2 && f.digi[1].ssid == 1 && !f.digi[0].h && !f.digi[1].h);
	begin();
	CHECK(!answer("Q9BOX-8", "Q1TST-5", 0x3F, true, "Q3DIG-1", "Q3DIG-2", false) && A.count == 0);
	// Modulo 128 is refused, then the caller asks for modulo 8. A poll or DISC of a connection we don't know: not connected
	CHECK(!answer("Q9BOX-8", "Q1TST-5", 0x7F, true, NULL, NULL, true) && ctl(0) == 0x97 && is_rsp(0) && A.n[0] == 18 && A.f[0][15] == 0x7F && A.f[0][17] == 0x01 && la.state == AX25_LINK_OFF);
	CHECK(!answer("Q9BOX-8", "Q1TST-5", 0x31, true, NULL, NULL, true) && ctl(1) == 0x1F);
	CHECK(!answer("Q9BOX-8", "Q1TST-5", 0x53, true, NULL, NULL, true) && ctl(2) == 0x1F);
	// Never an answer to an answer
	CHECK(!answer("Q9BOX-8", "Q1TST-5", 0x31, false, NULL, NULL, true) &&
	      !answer("Q9BOX-8", "Q1TST-5", 0x1F, false, NULL, NULL, true) &&
	      !answer("Q9BOX-8", "Q1TST-5", 0x73, false, NULL, NULL, true) && A.count == 3);
	CHECK(!answer("Q9BOX-8", "Q1TST-5", 0x3F, true, NULL, NULL, false) && ctl(3) == 0x1F && la.state == AX25_LINK_OFF);
	// No room for our answer: it follows
	begin();
	A.room = 0;
	CHECK(answer("Q9BOX-8", "Q1TST-5", 0x3F, true, NULL, NULL, true) && A.count == 0);
	A.room = -1;
	wait_ms(200);
	CHECK(A.count == 1 && ctl(0) == 0x73);
	// Somebody else has it: not another frame, not even for its goodbye
	ax25_link_drop(&la);
	box_says(0x53, true, NULL);
	wait_ms(1000);
	CHECK(A.count == 1 && A.last == AX25_LINK_EV_CLOSED && la.state == AX25_LINK_OFF);
}

static void test_frames(void)
{
	begin();
	dial(NULL);
	CHECK(A.count == 1 && A.n[0] == 15 && ctl(0) == 0x3F && is_cmd(0));	// SABM, P
	CHECK(la.state == AX25_LINK_CONNECTING && !ax25_link_write(&la, (const uint8_t *)"L\r", 2, now));
	box_says(0x73, false, NULL);
	CHECK(la.state == AX25_LINK_UP && A.last == AX25_LINK_EV_UP);
	// Received: one acknowledgment for two frames, once it is quiet
	A.count = 0;
	box_says(0x00, true, "Hello ");
	box_says(0x02, true, "there\r");
	CHECK(A.ngot == 12 && memcmp(A.got, "Hello there\r", 12) == 0 && A.count == 0);
	wait_ms(1900);
	CHECK(A.count == 0);
	wait_ms(200);
	CHECK(A.count == 1 && ctl(0) == 0x41 && is_rsp(0) && A.n[0] == 15);	// RR 2
	// A poll is answered at once
	box_says(0x14, true, "x");		// I 2, P
	CHECK(A.count == 2 && ctl(1) == 0x71 && is_rsp(1));	// RR 3, F
	box_says(0x11, true, NULL);	// RR 0, P
	CHECK(A.count == 3 && ctl(2) == 0x71);
	wait_ms(3000);
	CHECK(A.count == 3);		// nothing left to acknowledge
	// Ours: N(S) 0, N(R) 3, PID F0; the acknowledgment ends the wait
	CHECK(ax25_link_write(&la, (const uint8_t *)"L\r", 2, now));
	CHECK(A.count == 4 && ctl(3) == 0x60 && is_cmd(3) && A.n[3] == 18 && A.f[3][15] == 0xF0 && A.f[3][16] == 'L');
	box_says(0x21, false, NULL);	// RR 1
	CHECK(la.nseg == 0 && !la.t1_on);
	// A frame carries the acknowledgment
	box_says(0x26, true, "ok");	// I 3, N(R) 1
	CHECK(ax25_link_write(&la, (const uint8_t *)"B\r", 2, now) && ctl(4) == 0x82);
	wait_ms(3000);
	CHECK(A.count == 5);
	box_says(0x53, true, NULL);	// DISC, P
	CHECK(A.count == 6 && ctl(5) == 0x73 && is_rsp(5) && A.last == AX25_LINK_EV_PEER_CLOSED && la.state == AX25_LINK_OFF);
	box_says(0x53, true, NULL);	// our UA was lost
	CHECK(A.count == 7 && ctl(6) == 0x1F && la.state == AX25_LINK_OFF);
	box_says(0x3F, true, NULL);	// called: not ours to answer
	CHECK(A.count == 7);
}

static void test_gaps(void)
{
	up();
	box_says(0x00, true, "0");
	box_says(0x04, true, "2");
	CHECK(A.count == 1 && ctl(0) == 0x29 && is_rsp(0));	// REJ 1
	box_says(0x06, true, "3");
	CHECK(A.count == 1);		// reported once
	box_says(0x02, true, "1");
	box_says(0x04, true, "2");
	box_says(0x06, true, "3");
	CHECK(A.ngot == 4 && memcmp(A.got, "0123", 4) == 0);
	// The same frame again isn't shown twice
	box_says(0x06, true, "3");
	CHECK(A.ngot == 4 && A.count == 2 && ctl(1) == 0x89);	// REJ 4
}

static void test_sending(void)
{
	uint8_t text[600];
	memset(text, 'a', sizeof(text));
	up();
	CHECK(ax25_link_write(&la, text, sizeof(text), now));	// 5 segments, 4 ahead
	CHECK(A.count == 4 && ctl(0) == 0x00 && ctl(3) == 0x06 && A.n[0] == 16 + 128);
	CHECK(!ax25_link_write(&la, text, sizeof(text), now));	// no room for all of it
	box_says(0x49, false, NULL);	// REJ 2
	CHECK(A.count == 7 && ctl(4) == 0x04 && ctl(5) == 0x06 && ctl(6) == 0x08);
	box_says(0x65, false, NULL);	// RNR 3
	CHECK(la.peer_busy && A.count == 7);
	wait_ms(8100);
	CHECK(A.count == 8 && ctl(7) == 0x11 && is_cmd(7) && la.state == AX25_LINK_RECOVERING);	// RR 0, P
	box_says(0x75, false, NULL);	// RNR 3, F: still busy
	CHECK(la.state == AX25_LINK_UP && A.count == 8);
	wait_ms(8100);
	box_says(0xB1, false, NULL);	// RR 5, F
	CHECK(la.nseg == 0 && la.state == AX25_LINK_UP && !la.peer_busy);
	// An acknowledgment of what was never sent: set up again
	box_says(0xE1, false, NULL);
	CHECK(A.last == AX25_LINK_EV_RESET && ctl(A.count - 1) == 0x3F);
	box_says(0x73, false, NULL);
	CHECK(la.state == AX25_LINK_UP && la.va == 0);
}

static void test_ends(void)
{
	begin();
	dial(NULL);
	wait_ms(400000);
	CHECK(A.count == (int)AX25_LINK_CONNECT_TRIES && A.last == AX25_LINK_EV_NO_ANSWER && la.state == AX25_LINK_OFF);
	begin();
	dial(NULL);
	box_says(0x1F, false, NULL);	// DM, F
	CHECK(A.last == AX25_LINK_EV_REFUSED);
	up();
	CHECK(ax25_link_write(&la, (const uint8_t *)"x", 1, now));
	wait_ms(1000000);
	CHECK(A.last == AX25_LINK_EV_LOST && la.state == AX25_LINK_OFF && A.count == (int)AX25_LINK_TRIES);	// the frame, 9 polls
	up();
	ax25_link_disconnect(&la, now);
	CHECK(ctl(0) == 0x53 && is_cmd(0) && la.state == AX25_LINK_RELEASING);
	box_says(0x73, false, NULL);
	CHECK(A.last == AX25_LINK_EV_CLOSED);
	up();
	ax25_link_disconnect(&la, now);
	ax25_link_disconnect(&la, now);		// twice: now
	CHECK(A.last == AX25_LINK_EV_CLOSED && la.state == AX25_LINK_OFF);
	// Quiet for long: asked, and up again with the answer
	up();
	wait_ms(AX25_LINK_T3_MS + 200);
	CHECK(A.count == 1 && ctl(0) == 0x11 && is_cmd(0));
	box_says(0x11, false, NULL);
	CHECK(la.state == AX25_LINK_UP && la.tries == 0);
	box_says(0x7F, true, NULL);	// SABME
	CHECK(ctl(1) == 0x97 && is_rsp(1) && la.state == AX25_LINK_UP);
	box_says(0x3F, true, NULL);	// SABM
	CHECK(ctl(2) == 0x73 && la.state == AX25_LINK_UP && A.last != AX25_LINK_EV_RESET);	// our answer was lost: as new
	box_says(0x10, true, "y");
	box_says(0x3F, true, NULL);
	CHECK(la.state == AX25_LINK_UP && A.last == AX25_LINK_EV_RESET);	// text was exchanged: some may be missing
	A.count = 3;
	box_says(0x97, false, "abc");	// FRMR
	CHECK(la.state == AX25_LINK_CONNECTING && ctl(3) == 0x3F);
}

// Our own frames waiting for the channel hold the wait for an answer, and a full queue delays a frame, nothing more
static void test_queue(void)
{
	up();
	CHECK(ax25_link_write(&la, (const uint8_t *)"x", 1, now));
	for (int i = 0; i < 1000; i++) {
		now += 100;
		ax25_link_tick(&la, true, now);
	}
	CHECK(A.count == 1 && la.state == AX25_LINK_UP);
	up();
	A.room = 0;
	CHECK(ax25_link_write(&la, (const uint8_t *)"x", 1, now));
	box_says(0x10, true, "y");
	wait_ms(500);
	CHECK(A.count == 0 && la.nseg == 1);
	A.room = -1;
	wait_ms(100);
	CHECK(A.count == 2 && ctl(0) == 0x31 && ctl(1) == 0x20);
}

static void test_other_frames(void)
{
	up();
	uint8_t b[AX25_FRAME_MAX];
	ax25_frame_t f;
	memset(&f, 0, sizeof(f));
	f.dst = adr("Q1TST-5");
	f.src = adr("Q9BOX-7");		// another SSID
	f.pid = AX25_PID_NONE;
	size_t n = ax25_encode(&f, b, sizeof(b));
	CHECK(!ax25_link_frame(&la, b, n, now));
	f.src = adr("Q9BOX-8");
	f.digi[0] = adr("Q3DIG");	// not repeated yet
	f.ndigi = 1;
	n = ax25_encode(&f, b, sizeof(b));
	CHECK(!ax25_link_frame(&la, b, n, now) && la.vr == 0);
	f.digi[0].h = true;
	n = ax25_encode(&f, b, sizeof(b));
	CHECK(ax25_link_frame(&la, b, n, now) && la.vr == 1);
	for (size_t k = 0; k < n; k++) {	// cut short anywhere: no crash
		(void)ax25_link_frame(&la, b, k, now);
	}
	f.control = AX25_CONTROL_UI;
	n = ax25_encode(&f, b, sizeof(b));
	CHECK(!ax25_link_frame(&la, b, n, now));
}

// Half duplex: each side's frames go out together, each lost with a chance of loss in 100
static void air(side_t *from, ax25_link_t *to, int loss, bool digi)
{
	for (int i = 0; i < from->count; i++) {
		now += 300;
		if (rand() % 100 < loss) {
			continue;
		}
		if (digi) {
			CHECK(!ax25_link_frame(to, from->f[i], from->n[i], now));
			from->f[i][20] |= 0x80;		// the digipeater's H bit
		}
		(void)ax25_link_frame(to, from->f[i], from->n[i], now);
	}
	from->count = 0;
}

static void run_pair(int loss, bool digi, unsigned seed)
{
	static char want[8000];
	srand(seed);
	begin();
	ax25_addr_t me = adr("Q1TST-5"), box = adr("Q9BOX-8"), d = adr("Q3DIG-1");
	CHECK(ax25_link_connect(&la, &me, &box, &d, digi, now));
	CHECK(ax25_link_connect(&lb, &box, &me, &d, digi, now));
	for (size_t i = 0; i < sizeof(want); i++) {
		want[i] = (char)(' ' + rand() % 90);
	}
	size_t wa = 0, wb = 0;
	for (int t = 0; t < 60000 && (A.ngot < sizeof(want) || B.ngot < 600); t++) {
		now += 100;
		if (wb < sizeof(want) && ax25_link_write(&lb, (const uint8_t *)want + wb, 100, now)) {
			wb += 100;
		}
		if (wa < 600 && ax25_link_write(&la, (const uint8_t *)want + wa, 20, now)) {
			wa += 20;
		}
		ax25_link_tick(&la, false, now);
		ax25_link_tick(&lb, false, now);
		air(&A, &lb, loss, digi);
		air(&B, &la, loss, digi);
	}
	CHECK(A.ngot == sizeof(want) && memcmp(A.got, want, A.ngot) == 0);
	CHECK(B.ngot == 600 && memcmp(B.got, want, B.ngot) == 0);
	CHECK(A.ev[AX25_LINK_EV_LOST] == 0 && B.ev[AX25_LINK_EV_LOST] == 0);
	CHECK(A.ev[AX25_LINK_EV_RESET] + B.ev[AX25_LINK_EV_RESET] <= 2);
}

int main(void)
{
	test_frames();
	test_answer();
	test_gaps();
	test_sending();
	test_ends();
	test_queue();
	test_other_frames();
	run_pair(0, false, 1);
	run_pair(0, true, 2);
	for (unsigned s = 0; s < 40; s++) {
		run_pair(20, s & 1u, 100 + s);
	}
	printf("# ax25LinkTest: %d checks, %s\n", checks, failures ? "FAILED" : "PASSED");
	return failures ? 1 : 0;
}
