// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Ed25519 signing, written from RFC 8032 (ed25519.h). Field elements are 8 little endian 32-bit words modulo
// 2^256 - 38 = 2 (2^255 - 19), brought into range only when a point is encoded
#include <string.h>
#include "ed25519.h"
#include "sha512.h"

typedef uint32_t fe_t[8];

typedef struct {
	fe_t x, y, z, t;	// extended coordinates: x/z, y/z, t = xy/z
} point_t;

static const fe_t base_x = { 0x8f25d51au, 0xc9562d60u, 0x9525a7b2u, 0x692cc760u, 0xfdd6dc5cu, 0xc0a4e231u, 0xcd6e53feu,
	0x216936d3u };
static const fe_t base_y = { 0x66666658u, 0x66666666u, 0x66666666u, 0x66666666u, 0x66666666u, 0x66666666u, 0x66666666u,
	0x66666666u };
// 2d of the curve equation
static const fe_t d2 = { 0x26b2f159u, 0xebd69b94u, 0x8283b156u, 0x00e0149au, 0xeef3d130u, 0x198e80f2u, 0x56dffce7u,
	0x2406d9dcu };
// The group's order
static const uint32_t order[8] = { 0x5cf5d3edu, 0x5812631au, 0xa2f79cd6u, 0x14def9deu, 0, 0, 0, 0x10000000u };

// --- The field ---

// r + 38 carry: 2^256 is 38 here
static void fold(fe_t r, uint32_t carry)
{
	for (unsigned pass = 0; pass < 2u; pass++) {
		uint64_t c = (uint64_t)carry * 38u;
		for (unsigned i = 0; i < 8u; i++) {
			c += r[i];
			r[i] = (uint32_t)c;
			c >>= 32;
		}
		carry = (uint32_t)c;
	}
}

static void fe_add(fe_t r, const fe_t a, const fe_t b)
{
	uint64_t c = 0;
	for (unsigned i = 0; i < 8u; i++) {
		c += (uint64_t)a[i] + b[i];
		r[i] = (uint32_t)c;
		c >>= 32;
	}
	fold(r, (uint32_t)c);
}

static void fe_sub(fe_t r, const fe_t a, const fe_t b)
{
	uint32_t borrow = 0;
	for (unsigned i = 0; i < 8u; i++) {
		uint64_t d = (uint64_t)a[i] - b[i] - borrow;
		r[i] = (uint32_t)d;
		borrow = (uint32_t)(d >> 32) & 1u;
	}
	for (unsigned pass = 0; pass < 2u; pass++) {	// a borrow of 2^256 takes 38 more
		uint32_t take = borrow * 38u;
		borrow = 0;
		for (unsigned i = 0; i < 8u; i++) {
			uint64_t d = (uint64_t)r[i] - take - borrow;
			r[i] = (uint32_t)d;
			borrow = (uint32_t)(d >> 32) & 1u;
			take = 0;
		}
	}
}

static void fe_mul(fe_t r, const fe_t a, const fe_t b)
{
	uint32_t w[16] = { 0 };
	for (unsigned i = 0; i < 8u; i++) {
		uint64_t c = 0;
		for (unsigned j = 0; j < 8u; j++) {
			c += (uint64_t)a[i] * b[j] + w[i + j];
			w[i + j] = (uint32_t)c;
			c >>= 32;
		}
		w[i + 8u] = (uint32_t)c;
	}
	uint64_t c = 0;
	for (unsigned i = 0; i < 8u; i++) {
		c += (uint64_t)w[i + 8u] * 38u + w[i];
		r[i] = (uint32_t)c;
		c >>= 32;
	}
	fold(r, (uint32_t)c);
}

// 1/a = a^(p - 2), p - 2 = 2^255 - 21: all ones but bits 2 and 4
static void fe_invert(fe_t r, const fe_t a)
{
	fe_t x;
	memcpy(x, a, sizeof(x));
	for (int i = 253; i >= 0; i--) {
		fe_mul(x, x, x);
		if (i != 2 && i != 4) {
			fe_mul(x, x, a);
		}
	}
	memcpy(r, x, sizeof(x));
}

// a with m subtracted if that leaves it positive
static void reduce_once(uint32_t a[8], const uint32_t m[8])
{
	uint32_t t[8], borrow = 0;
	for (unsigned i = 0; i < 8u; i++) {
		uint64_t d = (uint64_t)a[i] - m[i] - borrow;
		t[i] = (uint32_t)d;
		borrow = (uint32_t)(d >> 32) & 1u;
	}
	uint32_t keep = 0u - borrow;
	for (unsigned i = 0; i < 8u; i++) {
		a[i] = (a[i] & keep) | (t[i] & ~keep);
	}
}

static void fe_canonical(fe_t a)
{
	static const uint32_t p[8] = { 0xffffffedu, 0xffffffffu, 0xffffffffu, 0xffffffffu, 0xffffffffu, 0xffffffffu, 0xffffffffu,
		0x7fffffffu };
	reduce_once(a, p);
	reduce_once(a, p);
}

static void to_bytes(uint8_t out[32], const uint32_t w[8])
{
	for (unsigned i = 0; i < 32u; i++) {
		out[i] = (uint8_t)(w[i / 4u] >> (8u * (i % 4u)));
	}
}

// --- Points ---

// r = p + q, for any two points, p == q too (RFC 8032 5.1.4)
static void add(point_t *r, const point_t *p, const point_t *q)
{
	fe_t a, b, c, d, e, f, g, h;
	fe_sub(a, p->y, p->x);
	fe_sub(b, q->y, q->x);
	fe_mul(a, a, b);
	fe_add(b, p->y, p->x);
	fe_add(c, q->y, q->x);
	fe_mul(b, b, c);
	fe_mul(c, p->t, q->t);
	fe_mul(c, c, d2);
	fe_mul(d, p->z, q->z);
	fe_add(d, d, d);
	fe_sub(e, b, a);
	fe_sub(f, d, c);
	fe_add(g, d, c);
	fe_add(h, b, a);
	fe_mul(r->x, e, f);
	fe_mul(r->y, g, h);
	fe_mul(r->t, e, h);
	fe_mul(r->z, f, g);
}

// scalar * the base point, encoded
static void base_multiple(const uint8_t scalar[32], uint8_t out[32])
{
	point_t sum, base, t;
	memset(&sum, 0, sizeof(sum));
	sum.y[0] = sum.z[0] = 1;
	memset(&base, 0, sizeof(base));
	memcpy(base.x, base_x, sizeof(fe_t));
	memcpy(base.y, base_y, sizeof(fe_t));
	base.z[0] = 1;
	fe_mul(base.t, base.x, base.y);
	for (int i = 255; i >= 0; i--) {
		add(&sum, &sum, &sum);
		add(&t, &sum, &base);
		uint32_t take = 0u - ((uint32_t)(scalar[i / 8] >> (i % 8)) & 1u);	// the same work for a 0 as for a 1
		uint32_t *s = (uint32_t *)(void *)&sum;
		const uint32_t *n = (const uint32_t *)(const void *)&t;
		for (unsigned k = 0; k < sizeof(sum) / sizeof(*s); k++) {
			s[k] ^= (s[k] ^ n[k]) & take;
		}
	}
	fe_t z;
	fe_invert(z, sum.z);
	fe_mul(sum.x, sum.x, z);
	fe_mul(sum.y, sum.y, z);
	fe_canonical(sum.x);
	fe_canonical(sum.y);
	to_bytes(out, sum.y);
	out[31] |= (uint8_t)((sum.x[0] & 1u) << 7);
}

// --- Scalars modulo the order ---

// r = r * 2^n + the n bits of v (the high one first), reduced
static void shift_in(uint32_t r[8], uint32_t v, unsigned n)
{
	while (n-- > 0) {
		uint32_t carry = (v >> n) & 1u;
		for (unsigned i = 0; i < 8u; i++) {
			uint32_t next = r[i] >> 31;
			r[i] = (r[i] << 1) | carry;
			carry = next;
		}
		reduce_once(r, order);
	}
}

static void hash_scalar(const uint8_t hash[SHA512_LEN], uint32_t r[8])
{
	memset(r, 0, 32);
	for (unsigned i = SHA512_LEN; i-- > 0;) {
		shift_in(r, hash[i], 8);
	}
}

static void from_bytes(uint32_t w[8], const uint8_t in[32])
{
	memset(w, 0, 32);
	for (unsigned i = 0; i < 32u; i++) {
		w[i / 4u] |= (uint32_t)in[i] << (8u * (i % 4u));
	}
}

// The secret scalar, and the prefix its signatures are made with
static void expand(const uint8_t secret[32], uint8_t az[SHA512_LEN])
{
	sha512_t h;
	sha512_init(&h);
	sha512_update(&h, secret, 32);
	sha512_final(&h, az);
	az[0] &= 248u;
	az[31] = (uint8_t)((az[31] & 127u) | 64u);
}

void ed25519_public_key(const uint8_t secret[32], uint8_t pub[32])
{
	uint8_t az[SHA512_LEN];
	expand(secret, az);
	base_multiple(az, pub);
}

void ed25519_sign(const uint8_t secret[32], const uint8_t pub[32], const void *msg, size_t len, uint8_t sig[64])
{
	uint8_t az[SHA512_LEN], hash[SHA512_LEN];
	uint32_t r[8], k[8], a[8];
	sha512_t h;
	expand(secret, az);
	sha512_init(&h);
	sha512_update(&h, az + 32, 32);
	sha512_update(&h, msg, len);
	sha512_final(&h, hash);
	hash_scalar(hash, r);
	to_bytes(hash, r);
	base_multiple(hash, sig);
	sha512_init(&h);
	sha512_update(&h, sig, 32);
	sha512_update(&h, pub, 32);
	sha512_update(&h, msg, len);
	sha512_final(&h, hash);
	hash_scalar(hash, k);
	from_bytes(a, az);
	// s = r + k a: bit by bit from k's highest, a (already below 2^255, reduced here) added for every one
	for (unsigned i = 0; i < 8u; i++) {
		reduce_once(a, order);
	}
	uint32_t s[8] = { 0 };
	for (int i = 252; i >= 0; i--) {
		shift_in(s, 0, 1);
		uint32_t take = 0u - ((k[i / 32] >> (i % 32)) & 1u);
		uint64_t c = 0;
		for (unsigned j = 0; j < 8u; j++) {
			c += (uint64_t)s[j] + (a[j] & take);
			s[j] = (uint32_t)c;
			c >>= 32;
		}
		reduce_once(s, order);
	}
	uint64_t c = 0;
	for (unsigned j = 0; j < 8u; j++) {
		c += (uint64_t)s[j] + r[j];
		s[j] = (uint32_t)c;
		c >>= 32;
	}
	reduce_once(s, order);
	to_bytes(sig + 32, s);
}
