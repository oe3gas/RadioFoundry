// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// The packet terminal (packet.h)
#include "config.h"
#if CONFIG_PACKET_TERM
#include <string.h>
#include "packet/packet.h"
#include "aprs/aprs_int.h"
#include "codeplug/codeplug_kv.h"
#include "ui/fmt.h"
#if CONFIG_PACKET_TBC
#include "packet/tbc.h"
#endif

#define HOST_MS		600000u	// how long after its last frame from our address a computer still answers the calls to it

#define PROBE_OFF	0xFEu	// another line
#define PROBE_LINE	0xFFu	// such a line: left out to its end

static struct {
	ax25_link_t link;
	bool called;			// the connection is a station's that called us
	uint8_t probe;			// characters of its program's line held back, or one of the two below
	bool host;			// a computer uses our address, since host_ms
	uint32_t host_ms;
	uint32_t serial;
	uint8_t last;
	bool ended;
	uint32_t up_ms;
	char path[PACKET_PEER_MAX + 1];
	char text[PACKET_TEXT_MAX];
	uint32_t text_end;
	bool line_open;			// the last line has no end yet
	bool was_cr;			// a line feed after a carriage return is the same line end
	uint8_t utf_left;		// bytes still to come of a UTF-8 character
	uint8_t utf_lead;		// its first byte, 0 once another came
	uint32_t utf;
	packet_mon_t mon[PACKET_MONITOR];
	uint8_t mon_head, mon_n;	// the newest, how many
	uint32_t rx_frames, tx_frames;
	char peers[PACKET_PEERS][PACKET_PEER_MAX + 1];
	bool peers_loaded, peers_dirty;
} pk;

// --- The text ---

static void put(char c)
{
	pk.text[pk.text_end % PACKET_TEXT_MAX] = c;
	pk.text_end++;
	pk.line_open = c != '\n';
}

static void end_line(void)
{
	if (pk.line_open) {
		put('\n');
	}
}

// A character past ASCII as the fonts have it (Latin-1), the usual typographic ones as ASCII
static char latin(uint32_t c)
{
	if (c >= 0xA0u && c <= 0xFFu) {
		return (char)c;
	}
	switch (c) {
	case 0x2013u: case 0x2014u: case 0x2022u: return '-';
	case 0x2018u: case 0x2019u: case 0x201Au: return '\'';
	case 0x201Cu: case 0x201Du: case 0x201Eu: return '"';
	default: return '?';
	}
}

// A received character: the mailbox client takes what is its own (tbc.h), the terminal the rest
static void take(char c)
{
	// A caller's program says what it is before its user writes ("//TB? CLIENT v=..."): not for the reader
	static const char probe[] = "//TB?";
	if (pk.called && pk.probe < PROBE_OFF) {
		if (c == probe[pk.probe]) {
			if (++pk.probe == sizeof(probe) - 1u) {
				pk.probe = PROBE_LINE;
			}
			return;
		}
		for (uint8_t i = 0; i < pk.probe; i++) {	// it only began like one
			put(probe[i]);
		}
		pk.probe = PROBE_OFF;
	}
	if (pk.called && pk.probe == PROBE_LINE) {
		pk.probe = c == '\n' ? 0u : PROBE_LINE;
		return;
	}
	if (c == '\n') {
		pk.probe = 0;
	}
#if CONFIG_PACKET_TBC
	if (tbc_char(c, aprs_s.now)) {
		return;
	}
#endif
	put(c);
}

// Received bytes: UTF-8 or Latin-1, lines ended by CR, LF or both
static void put_received(uint8_t b)
{
	if (pk.utf_left > 0) {
		if ((b & 0xC0u) == 0x80u) {
			pk.utf = (pk.utf << 6) | (b & 0x3Fu);
			pk.utf_lead = 0;
			if (--pk.utf_left == 0) {
				take(latin(pk.utf));
			}
			return;
		}
		pk.utf_left = 0;
		take(latin(pk.utf_lead));	// a Latin-1 letter on its own, 0: cut short
	}
	bool lf_of_cr = b == '\n' && pk.was_cr;
	pk.was_cr = b == '\r';
	if (lf_of_cr) {
		return;
	}
	if (b == '\r' || b == '\n') {
		take('\n');
	} else if (b == '\t') {
		take(' ');
	} else if (b >= 0xC2u && b <= 0xF4u) {
		pk.utf_left = b < 0xE0u ? 1u : b < 0xF0u ? 2u : 3u;
		pk.utf_lead = b;
		pk.utf = b & (b < 0xE0u ? 0x1Fu : b < 0xF0u ? 0x0Fu : 0x07u);
	} else if (b >= 0x20u && b != 0x7Fu) {
		take(b < 0x80u ? (char)b : latin(b));
	}
}

static void note(ax25_link_event_t ev)
{
	end_line();
	put(PACKET_MARK_NOTE);
	put((char)('0' + ev));
	put('\n');
}

#if CONFIG_PACKET_TBC
// --- The mailbox client's side ---

void tbc_lock(void)
{
	LOCK();
}

void tbc_unlock(void)
{
	UNLOCK();
}

static bool client_write(const uint8_t *p, size_t n)
{
	return ax25_link_write(&pk.link, p, n, aprs_s.now);
}

static void client_text(const char *line)
{
	end_line();
	while (*line != '\0') {
		put(*line++);
	}
	put('\n');
}

static const tbc_ops_t client_ops = { client_write, client_text };
#endif

// --- The link's side ---

static bool link_send(const uint8_t *frame, size_t n, void *ctx)
{
	(void)ctx;
	return aprs_term_queue(frame, n);
}

static void link_data(const uint8_t *p, size_t n, void *ctx)
{
	(void)ctx;
	for (size_t i = 0; i < n; i++) {
		put_received(p[i]);
	}
	pk.serial++;
}

// The station just connected to, at the top of the list
static void remember(void)
{
	uint8_t i = 0;
	while (i < PACKET_PEERS - 1u && strcmp(pk.peers[i], pk.path) != 0) {
		i++;
	}
	if (i == 0 && strcmp(pk.peers[0], pk.path) == 0) {
		return;
	}
	memmove(pk.peers[1], pk.peers[0], i * sizeof(pk.peers[0]));
	memcpy(pk.peers[0], pk.path, sizeof(pk.path));
	pk.peers_dirty = true;
}

static void link_event(ax25_link_event_t ev, void *ctx)
{
	(void)ctx;
	note(ev);
	if (ev == AX25_LINK_EV_UP) {
		pk.up_ms = aprs_s.now;
		pk.utf_left = 0;
		pk.was_cr = false;
		pk.probe = 0;
		if (!pk.called) {	// callers would push the user's own stations out of that list
			remember();
		}
#if CONFIG_PACKET_TBC
		char me[AX25_CALL_LEN + 4];
		ax25_addr_format(&aprs_s.me, false, me);
		if (pk.called) {
			tbc_called(aprs_s.now);
		} else {
			tbc_up(me, aprs_s.now);
		}
#endif
	} else if (ev != AX25_LINK_EV_RESET) {
#if CONFIG_PACKET_TBC
		tbc_down(aprs_s.now);
#endif
		pk.last = (uint8_t)ev;
		pk.ended = true;
	}
	pk.serial++;
}

static const ax25_link_ops_t ops = { link_send, link_data, link_event, NULL };

// --- The monitor ---

static void mon_add(const uint8_t *frame, size_t n, bool tx, uint32_t now_ms)
{
	ax25_frame_t f;
	size_t at = ax25_control_at(frame, n);
	if (at == 0) {
		return;
	}
	(void)ax25_decode(frame, n, &f);	// fills the addresses whatever it makes of the rest
	pk.mon_head = (uint8_t)((pk.mon_head + 1u) % PACKET_MONITOR);
	if (pk.mon_n < PACKET_MONITOR) {
		pk.mon_n++;
	}
	packet_mon_t *m = &pk.mon[pk.mon_head];
	memset(m, 0, sizeof(*m));
	m->ms = now_ms;
	m->tx = tx;
	for (uint8_t i = 0; i < f.ndigi; i++) {
		m->via = m->via || f.digi[i].h;
	}
	ax25_addr_format(&f.src, false, m->from);
	ax25_addr_format(&f.dst, false, m->to);
	m->control = frame[at];
	if ((m->control & 1u) == 0 || (m->control & 0xEFu) == AX25_CONTROL_UI) {
		const uint8_t *p = frame + at + 1u;
		size_t left = n - at - 1u;
		if (left > 0) {
			m->pid = *p++;
			left--;
		}
		m->len = (uint16_t)left;
		for (size_t i = 0; i < left && i < PACKET_MON_TEXT; i++) {
			m->text[i] = p[i] >= 0x20u && p[i] < 0x7Fu ? (char)p[i] : ' ';
		}
	}
	pk.serial++;
	aprs_changed();
}

// --- From core/aprs (lock held) ---

void packet_init(void)
{
	memset(&pk, 0, sizeof(pk));
	ax25_link_init(&pk.link, &ops);
#if CONFIG_PACKET_TBC
	tbc_init(&client_ops);
#endif
}

void packet_rx(const uint8_t *frame, size_t n, uint32_t now_ms)
{
	pk.rx_frames++;
	mon_add(frame, n, false, now_ms);
	if (ax25_link_frame(&pk.link, frame, n, now_ms) || !aprs_s.me_ok || !aprs_packet_on()) {
		return;
	}
	// Somebody calls us. Not answered where no answer can go out, nor in a computer's place
	if (aprs_s.pk_away || aprs_s.pk_block != APRS_OK || pk.host) {
		return;
	}
	bool was = pk.called;
	pk.called = pk.called || pk.link.state == AX25_LINK_OFF;	// for link_event
	if (!ax25_link_answer(&pk.link, &aprs_s.me, frame, n, true, now_ms)) {
		pk.called = was;
	}
}

void packet_host(const uint8_t *frame, size_t n, uint32_t now_ms)
{
	ax25_frame_t f;
	if (ax25_control_at(frame, n) == 0) {
		return;
	}
	(void)ax25_decode(frame, n, &f);
	if (!aprs_s.me_ok || !ax25_addr_equal(&f.src, &aprs_s.me)) {
		return;
	}
	pk.host = true;
	pk.host_ms = now_ms;
	if (pk.called && pk.link.state != AX25_LINK_OFF && ax25_addr_equal(&f.dst, &pk.link.peer)) {
		// Both of us took the call. The computer keeps it
		ax25_link_drop(&pk.link);
	}
}

void packet_tx(const uint8_t *frame, size_t n, uint32_t now_ms)
{
	pk.tx_frames++;
	mon_add(frame, n, true, now_ms);
}

bool packet_busy(void)
{
	return pk.link.state != AX25_LINK_OFF;
}

void packet_tick(uint8_t waiting, uint32_t now_ms)
{
	uint8_t state = pk.link.state, left = pk.link.nseg;
	if (now_ms - pk.host_ms >= HOST_MS) {
		pk.host = false;	// not compared again 49.7 days later
	}
	if (!aprs_packet_on()) {	// turned off: nothing would reach the other station any more
		ax25_link_disconnect(&pk.link, now_ms);
		ax25_link_disconnect(&pk.link, now_ms);
	}
	ax25_link_tick(&pk.link, waiting > 0, now_ms);
#if CONFIG_PACKET_TBC
	tbc_tick(now_ms);
#endif
	if (pk.link.state != state || pk.link.nseg != left) {
		pk.serial++;
	}
}

// --- Any task ---

void packet_get_view(packet_view_t *v)
{
	LOCK();
	memset(v, 0, sizeof(*v));
	v->serial = pk.serial;
	v->state = pk.link.state;
	v->last = pk.last;
	v->ended = pk.ended;
	if (pk.link.peer.call[0] != '\0') {
		ax25_addr_format(&pk.link.peer, false, v->peer);
	}
	v->called = pk.called;
	v->up_ms = pk.up_ms;
	v->waiting = pk.link.nseg;
	v->retries = pk.link.retries;
	v->text_end = pk.text_end;
	v->text_start = pk.text_end > PACKET_TEXT_MAX ? pk.text_end - PACKET_TEXT_MAX : 0u;
	v->rx_frames = pk.rx_frames;
	v->tx_frames = pk.tx_frames;
	v->monitored = pk.mon_n;
	UNLOCK();
}

packet_result_t packet_connect(const char *path, uint32_t now_ms)
{
	ax25_addr_t a[3];
	uint8_t n = 0;
	sbuf_t b;
	char clean[PACKET_PEER_MAX + 1];
	sb_init(&b, clean, sizeof(clean));
	while (*path != '\0') {
		size_t k = strcspn(path, " ,");
		if (k > 0) {
			char word[AX25_CALL_LEN + 4];
			if (n >= sizeof(a) / sizeof(a[0]) || !ax25_addr_parse(path, k, &a[n])) {
				return PACKET_BAD_CALL;
			}
			ax25_addr_format(&a[n], false, word);
			if (n > 0) {
				sb_chr(&b, ' ');
			}
			sb_str(&b, word);
			n++;
		}
		path += k;
		path += *path != '\0' ? 1 : 0;
	}
	if (n == 0) {
		return PACKET_BAD_CALL;
	}
	packet_result_t r = PACKET_OK;
	LOCK();
	aprs_s.now = now_ms;
	if (!aprs_s.me_ok) {
		r = PACKET_NO_CALL;
	} else if (ax25_addr_equal(&a[0], &aprs_s.me)) {
		r = PACKET_BAD_CALL;
	} else {
		if (pk.link.state == AX25_LINK_RELEASING) {
			ax25_link_disconnect(&pk.link, now_ms);		// the old one's goodbye isn't worth waiting for
		}
		memcpy(pk.path, clean, sizeof(clean));
		if (!ax25_link_connect(&pk.link, &aprs_s.me, &a[0], &a[1], (uint8_t)(n - 1u), now_ms)) {
			r = PACKET_IN_USE;
		} else {
			pk.called = false;
		}
		pk.serial++;
	}
	UNLOCK();
	return r;
}

void packet_disconnect(uint32_t now_ms)
{
	LOCK();
	aprs_s.now = now_ms;
	ax25_link_disconnect(&pk.link, now_ms);
	pk.serial++;
	UNLOCK();
}

bool packet_send(const char *line, uint32_t now_ms)
{
	uint8_t buf[2u * PACKET_LINE_MAX + 1u];
	size_t n = strnlen(line, PACKET_LINE_MAX), k = 0;
	for (size_t i = 0; i < n; i++) {	// UTF-8, what mailboxes of today take
		uint8_t c = (uint8_t)line[i];
		if (c < 0x80u) {
			buf[k++] = c;
		} else {
			buf[k++] = (uint8_t)(0xC0u | (c >> 6));
			buf[k++] = (uint8_t)(0x80u | (c & 0x3Fu));
		}
	}
	buf[k++] = '\r';
	LOCK();
	aprs_s.now = now_ms;
#if CONFIG_PACKET_TBC
	bool ok = tbc_terminal_ours() ? tbc_terminal(line) : ax25_link_write(&pk.link, buf, k, now_ms);
#else
	bool ok = ax25_link_write(&pk.link, buf, k, now_ms);
#endif
	if (ok) {
		end_line();
		put(PACKET_MARK_OURS);
		for (size_t i = 0; i < n; i++) {
			put(line[i]);
		}
		put('\n');
		pk.serial++;
	}
	UNLOCK();
	return ok;
}

size_t packet_text(uint32_t at, char *out, size_t max)
{
	size_t n = 0;
	LOCK();
	if (pk.text_end - at <= PACKET_TEXT_MAX) {
		while (n < max && at != pk.text_end) {
			out[n++] = pk.text[at++ % PACKET_TEXT_MAX];
		}
	}
	UNLOCK();
	return n;
}

bool packet_monitor(uint8_t i, packet_mon_t *out)
{
	LOCK();
	bool ok = i < pk.mon_n;
	if (ok) {
		*out = pk.mon[(pk.mon_head + PACKET_MONITOR - i) % PACKET_MONITOR];
	}
	UNLOCK();
	return ok;
}

uint8_t packet_peers(void)
{
	uint8_t n = 0;
	LOCK();
	while (n < PACKET_PEERS && pk.peers[n][0] != '\0') {
		n++;
	}
	UNLOCK();
	return n;
}

bool packet_peer(uint8_t i, char out[PACKET_PEER_MAX + 1])
{
	LOCK();
	bool ok = i < PACKET_PEERS && pk.peers[i][0] != '\0';
	if (ok) {
		memcpy(out, pk.peers[i], PACKET_PEER_MAX + 1u);
	}
	UNLOCK();
	return ok;
}

// Once after power-up: later changes are ours
void packet_peers_load(void)
{
	char in[PACKET_PEERS][PACKET_PEER_MAX + 1];
	LOCK();
	bool done = pk.peers_loaded;
	pk.peers_loaded = true;
	UNLOCK();
	if (done) {
		return;
	}
	memset(in, 0, sizeof(in));
	for (uint8_t i = 0; i < PACKET_PEERS; i++) {
		if (codeplug_kv_get((uint16_t)(CODEPLUG_KEY_PACKET_PEER + i), in[i], PACKET_PEER_MAX) <= 0) {
			break;
		}
	}
	LOCK();
	if (!pk.peers_dirty) {
		memcpy(pk.peers, in, sizeof(in));
	}
	UNLOCK();
}

bool packet_peers_changed(void)
{
	return pk.peers_dirty;	// one byte: no lock
}

void packet_peers_store(void)
{
	char all[PACKET_PEERS][PACKET_PEER_MAX + 1];
	codeplug_kv_op_t op[PACKET_PEERS];
	uint8_t n = 0;
	LOCK();
	memcpy(all, pk.peers, sizeof(all));
	pk.peers_dirty = false;		// a write that fails keeps them in RAM only, until the next change
	UNLOCK();
	while (n < PACKET_PEERS && all[n][0] != '\0') {
		op[n].key = (uint16_t)(CODEPLUG_KEY_PACKET_PEER + n);
		op[n].value = all[n];
		op[n].len = (uint16_t)strlen(all[n]);
		n++;
	}
	if (n > 0) {
		(void)codeplug_kv_write(op, n);
	}
}
#endif
