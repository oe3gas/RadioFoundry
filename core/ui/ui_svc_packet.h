// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// The UI's way into the packet terminal (core/packet/packet.h, CONFIG_PACKET_TERM): ui_svc_packet.c in the firmware,
// the UI simulator's own in the host tests
#ifndef UI_SVC_PACKET_H
#define UI_SVC_PACKET_H

#include "packet/packet.h"

void ui_svc_packet_view(packet_view_t *v);
size_t ui_svc_packet_text(uint32_t at, char *out, size_t max);	// as packet_text
bool ui_svc_packet_monitor(uint8_t i, packet_mon_t *out);
// Connect; the packet TNC is switched on for it. A packet_result_t
uint8_t ui_svc_packet_connect(const char *path);
void ui_svc_packet_disconnect(void);
bool ui_svc_packet_send(const char *line);
bool ui_svc_packet_peer(uint8_t i, char out[PACKET_PEER_MAX + 1]);	// stations connected to, the last first
// The user's own texts for a station that called (the digits 1-9, then 0), written to the codeplug by a computer. _load
// reads them, as often as the page that shows them opens; "" where there is none
#define UI_PACKET_TEXTS	10u
void ui_svc_packet_texts_load(void);
const char *ui_svc_packet_own_text(uint8_t i);
#if CONFIG_PACKET_TBC
// The language of the phrases mails are made of: 0 English, 1 German. Kept in the codeplug's settings area
uint8_t ui_svc_packet_phrases(void);
void ui_svc_packet_set_phrases(uint8_t language);
#endif
void ui_svc_packet_poll(void);	// every UI tick: stores that list once it changed

#endif
