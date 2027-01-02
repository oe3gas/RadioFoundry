// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// The radio's key for mailboxes (docs/spec/aprs.md 9.5, CONFIG_PACKET_TBC): made once from the receiver's noise, kept in
// the codeplug's settings area, and the signatures with it. The slow parts run in the housekeeping task.
#ifndef RFOUNDRY_PACKET_KEY_H
#define RFOUNDRY_PACKET_KEY_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

typedef enum {
	PACKET_KEY_UNKNOWN,	// not looked for yet
	PACKET_KEY_NOISE,	// none: taking up noise for one
	PACKET_KEY_MAKING,	// enough of it
	PACKET_KEY_UNSAVED,	// the settings area takes no write now: tried again
	PACKET_KEY_READY,
} packet_key_state_t;

uint8_t packet_key_state(void);		// any task
void packet_key_noise(const int16_t *s, size_t n);	// the receive audio, in its own task
// From one task: whether packet_key_job has something to do, which the housekeeping task then runs
bool packet_key_due(uint32_t now_ms);
void packet_key_job(void);
#ifdef PACKET_KEY_TEST
void packet_key_reset(void);
#endif

#endif
