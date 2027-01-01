// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// SHA-512 (FIPS 180-4), small and portable: the hash inside Ed25519 (ed25519.h)
#ifndef SHA512_H
#define SHA512_H

#include <stddef.h>
#include <stdint.h>

#define SHA512_LEN	64u

typedef struct {
	uint64_t h[8];
	uint32_t bytes;		// message bytes so far: the messages here are short
	uint8_t block[128];
} sha512_t;

void sha512_init(sha512_t *s);
void sha512_update(sha512_t *s, const void *data, size_t len);
void sha512_final(sha512_t *s, uint8_t out[SHA512_LEN]);

#endif
