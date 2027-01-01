// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// The radio's key for mailboxes (packet_key.h)
#include "config.h"
#if CONFIG_PACKET_TBC
#include <string.h>
#include "packet/packet_key.h"
#include "packet/tbc.h"
#include "codeplug/codeplug_kv.h"
#include "support/ed25519.h"
#include "support/sha256.h"
#include "board.h"
#include "hal_time.h"

// A sample of an open receiver has several bits nobody can know; a key needs 256. Far more than enough are taken, and a
// stretch that hardly moves (a muted receiver, a stuck converter) doesn't count
#define NOISE_SAMPLES	8192u
#define NOISE_MOVED	4096u		// ... of them differ from the one before
#define NOISE_SPREAD	64		// ... and they cover this range at least
#define RETRY_MS	15000u

static struct {
	sha256_t mix;
	uint32_t n, moved;
	int16_t last, lo, hi;
	uint8_t secret[ED25519_KEY_LEN], pub[ED25519_KEY_LEN];
	uint32_t tried_ms;
	volatile uint8_t state;		// hands the mix over: the audio's task writes it in PACKET_KEY_NOISE only
} key;

uint8_t packet_key_state(void)
{
	return key.state;
}

#ifdef PACKET_KEY_TEST
void packet_key_reset(void)
{
	memset(&key, 0, sizeof(key));
}
#endif

static void noise_start(void)
{
	sha256_init(&key.mix);
	key.n = key.moved = 0;
	key.lo = INT16_MAX;
	key.hi = INT16_MIN;
}

void packet_key_noise(const int16_t *s, size_t n)
{
	if (key.state != PACKET_KEY_NOISE) {
		return;
	}
	uint32_t us = hal_micros();
	sha256_update(&key.mix, s, n * sizeof(*s));
	sha256_update(&key.mix, &us, sizeof(us));
	for (size_t i = 0; i < n; i++) {
		key.moved += s[i] != key.last ? 1u : 0u;
		key.last = s[i];
		key.lo = s[i] < key.lo ? s[i] : key.lo;
		key.hi = s[i] > key.hi ? s[i] : key.hi;
	}
	key.n += (uint32_t)n;
	if (key.n >= NOISE_SAMPLES) {
		if (key.moved >= NOISE_MOVED && (int32_t)key.hi - key.lo >= NOISE_SPREAD) {
			key.state = PACKET_KEY_MAKING;
		} else {
			key.n = key.moved = 0;	// what is mixed in does no harm, it only doesn't count
			key.lo = INT16_MAX;
			key.hi = INT16_MIN;
		}
	}
}

bool packet_key_due(uint32_t now_ms)
{
	switch (key.state) {
	case PACKET_KEY_NOISE: return false;
	case PACKET_KEY_READY: return tbc_signing();
	case PACKET_KEY_UNSAVED: return now_ms - key.tried_ms >= RETRY_MS;
	default: return true;
	}
}

static void chip_id(sha256_t *h)
{
	hal_chip_t c;
	if (board.system != NULL && board.system->chip != NULL && board.system->chip(&c)) {
		sha256_update(h, c.uid, sizeof(c.uid));
	}
}

static void use(void)
{
	sha256_t h;
	uint8_t sum[SHA256_LEN];
	ed25519_public_key(key.secret, key.pub);
	// The device's mark: a codeplug with the key in it, written to another radio, is told apart
	sha256_init(&h);
	sha256_update(&h, key.pub, sizeof(key.pub));
	chip_id(&h);
	sha256_final(&h, sum);
	tbc_lock();
	tbc_identity(key.pub, sum);
	tbc_unlock();
	key.state = PACKET_KEY_READY;
}

static void make(void)
{
	uint32_t us = hal_micros();
	chip_id(&key.mix);
	sha256_update(&key.mix, &us, sizeof(us));
	sha256_final(&key.mix, key.secret);
	key.state = PACKET_KEY_UNSAVED;
}

static void save(void)
{
	// Used only once it is kept: the mailbox's operator releases a key, and one that is gone at the next start would
	// have to be released again
	uint8_t kept[ED25519_KEY_LEN];
	key.tried_ms = hal_millis();
	if (codeplug_kv_get(CODEPLUG_KEY_PACKET_ID, kept, sizeof(kept)) == (int)sizeof(kept)) {
		memcpy(key.secret, kept, sizeof(kept));		// there is one: the first look came at a bad moment
		use();
	} else if (codeplug_kv_set(CODEPLUG_KEY_PACKET_ID, key.secret, sizeof(key.secret))) {
		use();
	}
}

static void sign(void)
{
	uint8_t sig[ED25519_SIG_LEN];
	size_t len;
	const uint8_t *p = tbc_to_sign(&len);
	if (p != NULL) {
		ed25519_sign(key.secret, key.pub, p, len, sig);
		tbc_signed(sig);
	}
}

void packet_key_job(void)
{
	switch (key.state) {
	case PACKET_KEY_UNKNOWN:
		if (codeplug_kv_get(CODEPLUG_KEY_PACKET_ID, key.secret, sizeof(key.secret)) == (int)sizeof(key.secret)) {
			use();
		} else {
			noise_start();
			key.state = PACKET_KEY_NOISE;
		}
		break;
	case PACKET_KEY_MAKING: make(); save(); break;
	case PACKET_KEY_UNSAVED: save(); break;
	case PACKET_KEY_READY: sign(); break;
	default: break;
	}
}
#endif
