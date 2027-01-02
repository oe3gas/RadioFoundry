// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// The packet terminal (docs/spec/aprs.md 9.3, CONFIG_PACKET_TERM): a connection the radio makes itself to a mailbox,
// node or station or takes from one that calls it, the text of it, the stations connected to before, and a monitor of every frame on the channel, a
// computer's too. The frames come from and go to the packet TNC (core/aprs); the state is under its lock. What is said
// to the other station is the UI's (ui_packet.c): nothing here knows a mailbox's commands.
#ifndef RFOUNDRY_PACKET_H
#define RFOUNDRY_PACKET_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include "aprs/ax25.h"
#include "packet/ax25_link.h"
#include "config.h"

#define PACKET_TEXT_MAX		6144u	// characters of the connection kept
#define PACKET_LINE_MAX		80u	// a typed line
#define PACKET_PEER_MAX		24u	// "Q9BOX-8 Q3DIG-1": the station, then the digipeaters
#define PACKET_PEERS		4u
#define PACKET_MONITOR		24u
#define PACKET_MON_TEXT		60u

// In the text: the first character of a line that isn't the other station's (none of its characters is one of these)
#define PACKET_MARK_OURS	'\x01'	// a line we sent
#define PACKET_MARK_NOTE	'\x02'	// then '0' + ax25_link_event_t: what happened to the connection

typedef enum { PACKET_OK, PACKET_BAD_CALL, PACKET_NO_CALL, PACKET_IN_USE } packet_result_t;

typedef struct {
	uint32_t serial;		// moves on with every change
	uint8_t state;			// ax25_link_state_t
	uint8_t last;			// ax25_link_event_t of the last end
	bool ended;			// ... there was one since power-up
	char peer[AX25_CALL_LEN + 4];	// connected to, or last
	bool called;			// the other station called us
	uint32_t up_ms;			// since when
	uint8_t waiting;		// frames of ours the other station hasn't acknowledged
	uint32_t retries;
	uint32_t text_start, text_end;	// the text's first and one past its last character, counted from power-up
	uint32_t rx_frames, tx_frames;	// every frame on the channel, and sent here (the computer's too)
	uint8_t monitored;
} packet_view_t;

typedef struct {
	uint32_t ms;
	bool tx;			// sent here
	bool via;			// over a digipeater
	uint8_t control, pid;
	uint16_t len;			// of the information field
	char from[AX25_CALL_LEN + 4], to[AX25_CALL_LEN + 4];
	char text[PACKET_MON_TEXT + 1];
} packet_mon_t;

// --- Any task ---
void packet_get_view(packet_view_t *v);
// Connect to "CALL[-SSID] [DIGI ...]" (spaces or commas)
packet_result_t packet_connect(const char *path, uint32_t now_ms);
void packet_disconnect(uint32_t now_ms);
// Send a line, its end added. False when not connected, or too much is waiting
bool packet_send(const char *line, uint32_t now_ms);
// Text from character number at on: at most max, returns how many
size_t packet_text(uint32_t at, char *out, size_t max);
bool packet_monitor(uint8_t i, packet_mon_t *out);	// i 0: the newest
// The stations connected to, the last first: kept in the codeplug's settings area (the caller's task reads and writes it)
uint8_t packet_peers(void);
bool packet_peer(uint8_t i, char out[PACKET_PEER_MAX + 1]);
void packet_peers_load(void);
bool packet_peers_changed(void);	// to be stored: packet_peers_store in the housekeeping task
void packet_peers_store(void);

// --- core/aprs, its lock held ---
void packet_init(void);
bool packet_busy(void);		// a connection, or one being made or ended
void packet_rx(const uint8_t *frame, size_t n, uint32_t now_ms);	// a received frame with a valid address field
void packet_tx(const uint8_t *frame, size_t n, uint32_t now_ms);	// a frame that went out
// A computer on the packet TNC sends this frame: with our address on it, calls to that address are its to answer
void packet_host(const uint8_t *frame, size_t n, uint32_t now_ms);
// waiting: frames of packet_queue's still in the queue or on the air
void packet_tick(uint8_t waiting, uint32_t now_ms);

#endif
