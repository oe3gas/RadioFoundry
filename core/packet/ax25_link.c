// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// One AX.25 connection (ax25_link.h, docs/spec/aprs.md 9.3)
#include "config.h"
#if CONFIG_PACKET_TERM
#include <string.h>
#include "packet/ax25_link.h"

// Control fields, without the poll / final bit
#define PF		0x10u
#define U_SABM		0x2Fu
#define U_SABME		0x6Fu
#define U_DISC		0x43u
#define U_DM		0x0Fu
#define U_UA		0x63u
#define U_FRMR		0x87u
#define S_RR		0x01u
#define S_RNR		0x05u
#define S_REJ		0x09u

static uint32_t t1_wait(const ax25_link_t *l)
{
	uint32_t step = l->tries < 3u ? l->tries : 3u;	// at most four times the first wait
	return AX25_LINK_T1_MS * (1u + l->ndigi) * (1u + step);
}

static void t1_start(ax25_link_t *l, uint32_t now_ms)
{
	l->t1_on = true;
	l->t1_ms = now_ms;
}

static uint8_t clear_seq(ax25_link_t *l)
{
	uint8_t had = l->sent;
	l->va = l->vr = l->next = l->sent = 0;
	l->peer_busy = l->rej_sent = l->ack_due = l->t2_on = false;
	l->owe_final = l->owe_rej = l->owe_poll = false;
	return had;
}

static void link_off(ax25_link_t *l, ax25_link_event_t ev)
{
	(void)clear_seq(l);
	l->state = AX25_LINK_OFF;
	l->nseg = 0;
	l->t1_on = false;
	l->owe_setup = false;
	l->ops->event(ev, l->ops->ctx);
}

// Frames back to the other station use the addresses as we set them up. cmd: a command (AX.25 2.2 6.1.2)
static bool emit(ax25_link_t *l, uint8_t control, bool cmd, const uint8_t *info, size_t n)
{
	ax25_frame_t f;
	uint8_t buf[AX25_ADDR_BYTES * (2 + AX25_MAX_DIGIS) + 2 + AX25_LINK_SEG_MAX];
	memset(&f, 0, sizeof(f));
	f.dst = l->peer;
	f.dst.h = cmd;
	f.src = l->me;
	f.src.h = !cmd;
	memcpy(f.digi, l->digi, sizeof(f.digi));
	f.ndigi = l->ndigi;
	f.control = control;
	f.pid = AX25_PID_NONE;
	f.info = info;
	f.info_len = (uint16_t)n;
	size_t len = ax25_encode(&f, buf, sizeof(buf));
	if (len == 0) {
		return false;
	}
	if (info == NULL) {
		len--;		// only information frames have a PID, which ax25_encode always writes
	}
	return l->ops->send(buf, len, l->ops->ctx);
}

static uint8_t nr_bits(const ax25_link_t *l)
{
	return (uint8_t)(l->vr << 5);
}

static void acked(ax25_link_t *l)
{
	l->ack_due = false;
	l->t2_on = false;
}

// Everything owed, in the order it matters, until the queue refuses
static void flush(ax25_link_t *l, bool on_air, uint32_t now_ms)
{
	if (l->owe_ua && emit(l, (uint8_t)(U_UA | (l->owe_ua_f ? PF : 0u)), false, NULL, 0)) {
		l->owe_ua = false;
	}
	if (l->owe_dm && emit(l, (uint8_t)(U_DM | (l->owe_dm_f ? PF : 0u)), false, NULL, 0)) {
		l->owe_dm = false;
	}
	if (l->owe_setup && emit(l, (uint8_t)((l->state == AX25_LINK_RELEASING ? U_DISC : U_SABM) | PF), true, NULL, 0)) {
		l->owe_setup = false;
		t1_start(l, now_ms);
	}
	if (l->state != AX25_LINK_UP && l->state != AX25_LINK_RECOVERING) {
		return;
	}
	if (l->owe_rej && emit(l, (uint8_t)(S_REJ | nr_bits(l) | (l->owe_rej_f ? PF : 0u)), false, NULL, 0)) {
		l->owe_rej = false;
		acked(l);
	}
	if (l->owe_final && emit(l, (uint8_t)(S_RR | nr_bits(l) | PF), false, NULL, 0)) {
		l->owe_final = false;
		acked(l);
	}
	if (l->owe_poll && emit(l, (uint8_t)(S_RR | nr_bits(l) | PF), true, NULL, 0)) {
		l->owe_poll = false;
		acked(l);
		t1_start(l, now_ms);
	}
	while (l->state == AX25_LINK_UP && !l->peer_busy && l->next < l->nseg && l->next < AX25_LINK_WINDOW) {
		uint8_t ns = (uint8_t)((l->va + l->next) & 7u);
		if (!emit(l, (uint8_t)(nr_bits(l) | (ns << 1)), true, l->seg[l->next].data, l->seg[l->next].len)) {
			return;
		}
		if (l->next < l->sent) {
			l->retries++;
		}
		l->next++;
		if (l->sent < l->next) {
			l->sent = l->next;
		}
		acked(l);		// N(R) went with it
		t1_start(l, now_ms);
	}
	// The plain acknowledgment waits for the transmitter: while one of our frames still waits for a clear channel, more
	// may come in that it can cover
	if (l->ack_due && !on_air && now_ms - l->t2_ms >= AX25_LINK_T2_MS && emit(l, (uint8_t)(S_RR | nr_bits(l)), false, NULL, 0)) {
		acked(l);
	}
}

void ax25_link_init(ax25_link_t *l, const ax25_link_ops_t *ops)
{
	memset(l, 0, sizeof(*l));
	l->ops = ops;
}

bool ax25_link_connect(ax25_link_t *l, const ax25_addr_t *me, const ax25_addr_t *peer, const ax25_addr_t *digi,
		       uint8_t ndigi, uint32_t now_ms)
{
	if (l->state != AX25_LINK_OFF || ndigi > AX25_MAX_DIGIS) {
		return false;
	}
	ax25_link_init(l, l->ops);
	l->me = *me;
	l->peer = *peer;
	l->ndigi = ndigi;
	for (uint8_t i = 0; i < ndigi; i++) {
		l->digi[i] = digi[i];
		l->digi[i].h = false;
	}
	l->state = AX25_LINK_CONNECTING;
	l->owe_setup = true;
	l->t3_ms = now_ms;
	flush(l, false, now_ms);
	return true;
}

void ax25_link_disconnect(ax25_link_t *l, uint32_t now_ms)
{
	switch (l->state) {
	case AX25_LINK_OFF:
		return;
	case AX25_LINK_CONNECTING:
	case AX25_LINK_RELEASING:
		link_off(l, AX25_LINK_EV_CLOSED);
		return;
	default:
		(void)clear_seq(l);
		l->nseg = 0;
		l->state = AX25_LINK_RELEASING;
		l->tries = 0;
		l->owe_setup = true;
		flush(l, false, now_ms);
		return;
	}
}

bool ax25_link_write(ax25_link_t *l, const uint8_t *p, size_t n, uint32_t now_ms)
{
	if ((l->state != AX25_LINK_UP && l->state != AX25_LINK_RECOVERING) || n == 0 ||
	    (n + AX25_LINK_SEG_MAX - 1u) / AX25_LINK_SEG_MAX > (size_t)(AX25_LINK_SEGS - l->nseg)) {
		return false;
	}
	while (n > 0) {
		size_t k = n < AX25_LINK_SEG_MAX ? n : AX25_LINK_SEG_MAX;
		memcpy(l->seg[l->nseg].data, p, k);
		l->seg[l->nseg].len = (uint8_t)k;
		l->nseg++;
		p += k;
		n -= k;
	}
	flush(l, false, now_ms);
	return true;
}

// Set up again with nothing lost on our side: what wasn't acknowledged is sent once more
static void set_up_again(ax25_link_t *l)
{
	(void)clear_seq(l);
	l->state = AX25_LINK_CONNECTING;
	l->tries = 0;
	l->owe_setup = true;
	l->t1_on = false;
	l->ops->event(AX25_LINK_EV_RESET, l->ops->ctx);
}

// An N(R): false when it acknowledges frames we never sent
static bool take_nr(ax25_link_t *l, uint8_t nr, uint32_t now_ms)
{
	uint8_t n = (uint8_t)((nr - l->va) & 7u);
	if (n > l->sent) {
		return false;
	}
	if (n == 0) {
		return true;
	}
	l->used = true;
	l->nseg = (uint8_t)(l->nseg - n);
	memmove(&l->seg[0], &l->seg[n], l->nseg * sizeof(l->seg[0]));
	l->va = nr;
	l->sent = (uint8_t)(l->sent - n);
	l->next = l->next > n ? (uint8_t)(l->next - n) : 0u;
	if (l->state == AX25_LINK_UP) {
		l->tries = 0;
		l->t1_on = l->sent > 0;		// the rest gets a full wait of its own
		l->t1_ms = now_ms;
	}
	return true;
}

static void take_s(ax25_link_t *l, uint8_t control, bool cmd, uint32_t now_ms)
{
	uint8_t kind = control & 0x0Fu;
	bool pf = (control & PF) != 0;
	l->peer_busy = kind == S_RNR;
	if (!take_nr(l, (uint8_t)(control >> 5), now_ms)) {
		set_up_again(l);
		return;
	}
	if (cmd && pf) {
		l->owe_final = true;
		l->rej_sent = false;	// it asks where we are: another gap is reported again
	}
	if (l->state == AX25_LINK_RECOVERING) {
		if (cmd || !pf) {
			return;		// not the answer to our poll
		}
		l->state = AX25_LINK_UP;
		l->tries = 0;
		l->t1_on = false;
		l->next = 0;		// it has all it will get: the rest again
	} else if (kind == S_REJ) {
		l->next = 0;
		l->t1_on = false;
	}
	if (l->peer_busy) {
		t1_start(l, now_ms);	// asked again until it takes frames
	}
}

static void take_i(ax25_link_t *l, uint8_t control, uint8_t pid, const uint8_t *info, size_t n, uint32_t now_ms)
{
	bool poll = (control & PF) != 0;
	if (!take_nr(l, (uint8_t)(control >> 5), now_ms)) {
		set_up_again(l);
		return;
	}
	if (((control >> 1) & 7u) == l->vr) {
		l->used = true;
		l->vr = (uint8_t)((l->vr + 1u) & 7u);
		l->rej_sent = false;
		l->owe_rej = false;
		l->ack_due = true;
		l->t2_ms = now_ms;	// from the last frame, so a run of them gets one acknowledgment
		l->owe_final = l->owe_final || poll;
		if (pid == AX25_PID_NONE && n > 0) {
			l->ops->data(info, n, l->ops->ctx);
		}
	} else if (!l->rej_sent) {
		l->rej_sent = true;
		l->owe_rej = true;
		l->owe_rej_f = poll;
	} else if (poll) {
		l->owe_final = true;
	}
}

// True when every digipeater has passed it on: it is for its destination now
static bool arrived(const ax25_frame_t *f)
{
	for (uint8_t i = 0; i < f->ndigi; i++) {
		if (!f->digi[i].h) {
			return false;
		}
	}
	return true;
}

// The way back is the way it came
static void way_back(const ax25_frame_t *f, ax25_addr_t *digi)
{
	for (uint8_t i = 0; i < f->ndigi; i++) {
		digi[i] = f->digi[f->ndigi - 1u - i];
		digi[i].h = false;
	}
}

// A call or a frame of another connection's turned down: "not connected" (DM). To a SABME it is a frame reject instead, as
// stations give that don't know modulo 128: the caller then goes on with SABM, where a DM would end its attempt (AX.25 2.2,
// the data link's state "awaiting v2.2 connection"). Not kept when there is no room: the other station asks again
static void refuse(ax25_link_t *l, const ax25_frame_t *f, uint8_t control)
{
	ax25_frame_t r;
	uint8_t buf[AX25_ADDR_BYTES * (2 + AX25_MAX_DIGIS) + 5];
	bool reject = (control & (uint8_t)~PF) == U_SABME;
	memset(&r, 0, sizeof(r));
	r.dst = f->src;
	r.dst.h = false;
	r.src = f->dst;
	r.src.h = true;
	r.ndigi = f->ndigi;
	way_back(f, r.digi);
	r.control = (uint8_t)((reject ? U_FRMR : U_DM) | (control & PF));
	r.pid = AX25_PID_NONE;
	size_t len = ax25_encode(&r, buf, sizeof(buf));
	if (len == 0) {
		return;
	}
	len--;			// the PID goes, as in emit
	if (reject) {		// the frame's control field, no sequence numbers, W: a control field we don't know
		buf[len++] = control;
		buf[len++] = 0;
		buf[len++] = 0x01u;
	}
	(void)l->ops->send(buf, len, l->ops->ctx);
}

static void take_u(ax25_link_t *l, uint8_t control, uint32_t now_ms)
{
	bool pf = (control & PF) != 0;
	bool up = l->state == AX25_LINK_UP || l->state == AX25_LINK_RECOVERING;
	switch (control & (uint8_t)~PF) {
	case U_SABM:
		if (l->state == AX25_LINK_RELEASING) {
			l->owe_dm = true;
			l->owe_dm_f = pf;
			return;
		}
		(void)clear_seq(l);
		l->owe_ua = true;
		l->owe_ua_f = pf;
		l->owe_setup = false;
		l->state = AX25_LINK_UP;
		l->tries = 0;
		l->t1_on = false;
		if (!up) {
			l->used = false;
			l->ops->event(AX25_LINK_EV_UP, l->ops->ctx);
		} else if (l->used) {	// else it only asks again, as our answer was lost
			l->ops->event(AX25_LINK_EV_RESET, l->ops->ctx);
		}
		return;
	case U_DISC:
		l->owe_ua = true;
		l->owe_ua_f = pf;
		flush(l, false, now_ms);
		link_off(l, l->state == AX25_LINK_RELEASING ? AX25_LINK_EV_CLOSED : AX25_LINK_EV_PEER_CLOSED);
		return;
	case U_UA:
		if (l->state == AX25_LINK_CONNECTING) {
			(void)clear_seq(l);
			l->state = AX25_LINK_UP;
			l->tries = 0;
			l->t1_on = false;
			l->owe_setup = false;
			l->used = false;
			l->ops->event(AX25_LINK_EV_UP, l->ops->ctx);
		} else if (l->state == AX25_LINK_RELEASING) {
			link_off(l, AX25_LINK_EV_CLOSED);
		}
		return;
	case U_DM:
		link_off(l, l->state == AX25_LINK_CONNECTING ? AX25_LINK_EV_REFUSED :
			    l->state == AX25_LINK_RELEASING ? AX25_LINK_EV_CLOSED : AX25_LINK_EV_PEER_CLOSED);
		return;
	case U_FRMR:
		if (up) {
			set_up_again(l);
		}
		return;
	default:
		return;
	}
}

bool ax25_link_answer(ax25_link_t *l, const ax25_addr_t *me, const uint8_t *frame, size_t n, bool take, uint32_t now_ms)
{
	ax25_frame_t f;
	size_t at = ax25_control_at(frame, n);
	if (at == 0) {
		return false;
	}
	(void)ax25_decode(frame, n, &f);	// fills the addresses whatever it makes of the rest
	if (!ax25_addr_equal(&f.dst, me) || ax25_addr_equal(&f.src, me) || !arrived(&f)) {
		return false;
	}
	uint8_t control = frame[at], kind = control & (uint8_t)~PF;
	if (kind == U_SABM && take && l->state == AX25_LINK_OFF) {
		ax25_link_init(l, l->ops);
		l->me = *me;
		l->peer = f.src;
		l->ndigi = f.ndigi;
		way_back(&f, l->digi);
		l->t3_ms = now_ms;
		take_u(l, control, now_ms);
		flush(l, false, now_ms);
		return true;
	}
	// A poll comes from a station that believes it is
	// connected, to this radio before it was switched off: now it knows
	bool poll = f.dst.h && !f.src.h && (control & PF) != 0 && (control & 3u) != 3u;
	if (kind == U_SABM || kind == U_SABME || kind == U_DISC || poll) {
		refuse(l, &f, control);
	}
	return false;
}

void ax25_link_drop(ax25_link_t *l)
{
	if (l->state != AX25_LINK_OFF) {
		l->owe_ua = l->owe_dm = false;
		link_off(l, AX25_LINK_EV_CLOSED);
	}
	l->peer_gone = true;
}

bool ax25_link_frame(ax25_link_t *l, const uint8_t *frame, size_t n, uint32_t now_ms)
{
	ax25_frame_t f;
	size_t at = ax25_control_at(frame, n);
	if (at == 0 || l->peer.call[0] == '\0') {
		return false;
	}
	(void)ax25_decode(frame, n, &f);	// fills the addresses whatever it makes of the rest
	if (!ax25_addr_equal(&f.src, &l->peer) || !ax25_addr_equal(&f.dst, &l->me)) {
		return false;
	}
	if (!arrived(&f)) {
		return false;		// on its way to a digipeater: it comes again from there
	}
	uint8_t control = frame[at];
	if ((control & 0xEFu) == AX25_CONTROL_UI) {
		return false;		// not part of the connection
	}
	if (l->state == AX25_LINK_OFF) {
		// Our answer to its disconnect was lost: told again that we are gone, for a while
		if (!l->peer_gone && (control & (uint8_t)~PF) == U_DISC && now_ms - l->t3_ms < AX25_LINK_T3_MS) {
			l->owe_dm = true;
			l->owe_dm_f = (control & PF) != 0;
			flush(l, false, now_ms);
			return true;
		}
		return false;
	}
	bool up = l->state == AX25_LINK_UP || l->state == AX25_LINK_RECOVERING;
	l->t3_ms = now_ms;
	if (up && l->t1_on) {
		l->t1_ms = now_ms;	// it is there and may be sending more: the answer comes after that
	}
	if ((control & (uint8_t)~PF) == U_SABME) {
		refuse(l, &f, control);
	} else if ((control & 3u) == 3u) {
		take_u(l, control, now_ms);
	} else if (!up) {
		return true;		// left over from before
	} else if ((control & 1u) != 0) {
		// Version 1 stations set both C bits alike: a poll then, unless we wait for the answer to ours
		bool cmd = f.dst.h != f.src.h ? f.dst.h : l->state != AX25_LINK_RECOVERING;
		take_s(l, control, cmd, now_ms);
	} else if (n > at + 1u) {
		take_i(l, control, frame[at + 1u], frame + at + 2u, n - at - 2u, now_ms);
	}
	if (l->state != AX25_LINK_OFF) {
		flush(l, false, now_ms);
	}
	return true;
}

void ax25_link_tick(ax25_link_t *l, bool on_air, uint32_t now_ms)
{
	if (l->state == AX25_LINK_OFF) {
		if (l->owe_ua || l->owe_dm) {
			flush(l, on_air, now_ms);
		}
		return;
	}
	if (on_air) {
		l->t1_ms = now_ms;
		l->t3_ms = now_ms;
	}
	if (l->t1_on && now_ms - l->t1_ms >= t1_wait(l)) {
		uint8_t max = l->state == AX25_LINK_CONNECTING ? AX25_LINK_CONNECT_TRIES :
			      l->state == AX25_LINK_RELEASING ? AX25_LINK_RELEASE_TRIES : AX25_LINK_TRIES;
		l->t1_on = false;
		l->tries++;
		l->retries++;
		if (l->tries >= max) {
			link_off(l, l->state == AX25_LINK_CONNECTING ? AX25_LINK_EV_NO_ANSWER :
				    l->state == AX25_LINK_RELEASING ? AX25_LINK_EV_CLOSED : AX25_LINK_EV_LOST);
			return;
		}
		if (l->state == AX25_LINK_CONNECTING || l->state == AX25_LINK_RELEASING) {
			l->owe_setup = true;
		} else {
			l->state = AX25_LINK_RECOVERING;
			l->owe_poll = true;
		}
	}
	if (l->state == AX25_LINK_UP && !l->t1_on && now_ms - l->t3_ms >= AX25_LINK_T3_MS) {
		l->t3_ms = now_ms;
		l->state = AX25_LINK_RECOVERING;
		l->owe_poll = true;
	}
	flush(l, on_air, now_ms);
}

void ax25_link_kind(uint8_t control, char out[8])
{
	static const struct { uint8_t c; char name[6]; } kinds[] = { { U_SABM, "SABM" }, { U_SABME, "SABME" }, { U_DISC, "DISC" },
		{ U_DM, "DM" }, { U_UA, "UA" }, { U_FRMR, "FRMR" }, { AX25_CONTROL_UI, "UI" }, { 0xAFu, "XID" }, { 0xE3u, "TEST" },
		{ S_RR, "RR" }, { S_RNR, "RNR" }, { S_REJ, "REJ" }, { 0x0Du, "SREJ" } };
	size_t n = 0;
	char nr = (char)('0' + (control >> 5));
	memset(out, 0, 8);
	if ((control & 1u) == 0) {
		memcpy(out, "I 0/", 4);
		out[2] = (char)('0' + ((control >> 1) & 7u));
		out[4] = nr;
		return;
	}
	bool s = (control & 3u) == 1u;
	uint8_t c = control & (s ? 0x0Fu : (uint8_t)~PF);
	out[0] = '?';
	for (size_t i = 0; i < sizeof(kinds) / sizeof(kinds[0]); i++) {
		if (kinds[i].c == c) {
			n = strlen(kinds[i].name);
			memcpy(out, kinds[i].name, n);
		}
	}
	if (s) {
		out[n] = ' ';
		out[n + 1u] = nr;
	}
}
#endif
