// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// One AX.25 connection (docs/spec/aprs.md 9.3): connected mode modulo 8, as AX.25 2.2 describes it and version 2.0
// stations speak it. Frames go out through a callback that may refuse one (the transmit queue is full): it is offered
// again on the next tick. No RTOS, no clock of its own, no board: the caller gives the time and the received frames.
#ifndef RFOUNDRY_AX25_LINK_H
#define RFOUNDRY_AX25_LINK_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include "aprs/ax25.h"

#define AX25_LINK_SEGS		8u	// information frames kept until the other station has them
#define AX25_LINK_SEG_MAX	128u	// bytes in one
#define AX25_LINK_WINDOW	4u	// frames sent ahead of the acknowledgment
#define AX25_LINK_T1_MS		8000u	// wait for an answer; longer by one for each digipeater, and with each retry
#define AX25_LINK_T2_MS		2000u	// wait for more frames before acknowledging
#define AX25_LINK_T3_MS		180000u	// quiet this long: ask whether the other station is still there
#define AX25_LINK_TRIES		10u	// retries before the connection is given up
#define AX25_LINK_CONNECT_TRIES	6u
#define AX25_LINK_RELEASE_TRIES	3u

typedef enum {
	AX25_LINK_OFF,
	AX25_LINK_CONNECTING,	// SABM sent
	AX25_LINK_UP,
	AX25_LINK_RECOVERING,	// no acknowledgment in time: asked with a poll, waiting for the answer
	AX25_LINK_RELEASING,	// DISC sent
} ax25_link_state_t;

typedef enum {
	AX25_LINK_EV_UP,
	AX25_LINK_EV_RESET,	// set up again by either side: a line may be missing or come twice
	AX25_LINK_EV_CLOSED,	// we ended it
	AX25_LINK_EV_PEER_CLOSED,
	AX25_LINK_EV_REFUSED,	// the other station is busy or takes no connections
	AX25_LINK_EV_NO_ANSWER,	// never connected
	AX25_LINK_EV_LOST,	// connected, then no answer any more
} ax25_link_event_t;

typedef struct {
	// A frame for the air, without the FCS. False: no room now, offered again on the next tick
	bool (*send)(const uint8_t *frame, size_t n, void *ctx);
	void (*data)(const uint8_t *p, size_t n, void *ctx);	// received, in order, each byte once
	void (*event)(ax25_link_event_t ev, void *ctx);
	void *ctx;
} ax25_link_ops_t;

typedef struct {
	const ax25_link_ops_t *ops;
	ax25_addr_t me, peer, digi[AX25_MAX_DIGIS];
	uint8_t ndigi;
	uint8_t state;		// ax25_link_state_t
	uint8_t vr;		// next frame expected
	uint8_t va;		// oldest frame not acknowledged: seg[0]
	uint8_t next;		// seg[] index of the next frame to send: V(S) = va + next
	uint8_t sent;		// seg[] sent at least once, from the start: what an acknowledgment may cover
	uint8_t nseg;
	struct {
		uint8_t len;
		uint8_t data[AX25_LINK_SEG_MAX];
	} seg[AX25_LINK_SEGS];
	uint8_t tries;
	bool used;		// text went over it either way since it was set up
	bool peer_gone;		// dropped: its frames are somebody else's to answer
	bool peer_busy;		// it sent RNR
	bool rej_sent;		// a gap reported, not filled yet
	bool ack_due;		// frames received and not acknowledged
	// Frames owed, sent as soon as there is room
	bool owe_ua, owe_ua_f, owe_dm, owe_dm_f, owe_final, owe_rej, owe_rej_f, owe_poll, owe_setup;
	bool t1_on, t2_on;
	uint32_t t1_ms, t2_ms, t3_ms;	// when each was started
	uint32_t retries;	// for the display: polls and repeated frames since the connection was asked for
} ax25_link_t;

void ax25_link_init(ax25_link_t *l, const ax25_link_ops_t *ops);
// Connect from me to peer over ndigi digipeaters. False unless the link is off
bool ax25_link_connect(ax25_link_t *l, const ax25_addr_t *me, const ax25_addr_t *peer, const ax25_addr_t *digi,
		       uint8_t ndigi, uint32_t now_ms);
// Disconnect; while connecting or disconnecting already, give up at once
void ax25_link_disconnect(ax25_link_t *l, uint32_t now_ms);
// Bytes to send, all or none: false when not connected or no room
bool ax25_link_write(ax25_link_t *l, const uint8_t *p, size_t n, uint32_t now_ms);
// Any received frame (without the FCS). True when it was this connection's
bool ax25_link_frame(ax25_link_t *l, const uint8_t *frame, size_t n, uint32_t now_ms);
// A received frame that ax25_link_frame didn't take, in case it is for me: a station's connect request becomes this
// connection (AX25_LINK_EV_UP) when take is set and the link is off, over the same digipeaters the other way round. Any
// other is refused, so the station isn't left waiting. True when a connection came up
bool ax25_link_answer(ax25_link_t *l, const ax25_addr_t *me, const uint8_t *frame, size_t n, bool take, uint32_t now_ms);
// End the connection without another frame: somebody else with our address has it
void ax25_link_drop(ax25_link_t *l);
// Often (every 100 ms or so). on_air: frames of this link still wait for the transmitter or are being sent, which holds
// the wait for an answer and collects acknowledgments into one
void ax25_link_tick(ax25_link_t *l, bool on_air, uint32_t now_ms);

// A control field as a monitor shows it: "SABM", "I 3/2" (its number / the next one expected), "RR 2", "UI"
void ax25_link_kind(uint8_t control, char out[8]);

#endif
