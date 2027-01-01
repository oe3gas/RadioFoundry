// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Ed25519 signatures (RFC 8032, 5.1), signing only: the radio proves who it is with them, nothing here is encrypted.
// Small rather than fast, in constant time. About 1.3 KB of stack: not for a task with a small one
#ifndef ED25519_H
#define ED25519_H

#include <stddef.h>
#include <stdint.h>

#define ED25519_KEY_LEN	32u	// the secret key and the public one
#define ED25519_SIG_LEN	64u

void ed25519_public_key(const uint8_t secret[ED25519_KEY_LEN], uint8_t pub[ED25519_KEY_LEN]);
void ed25519_sign(const uint8_t secret[ED25519_KEY_LEN], const uint8_t pub[ED25519_KEY_LEN], const void *msg, size_t len,
		  uint8_t sig[ED25519_SIG_LEN]);

#endif
