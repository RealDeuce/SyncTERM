/* Adapted from Steve Reid's public-domain SHA-1 in Synchronet src/hash.
 * Only the 60-byte WebSocket handshake input is needed here. */
#include <stdint.h>
#include <string.h>

#include "connection_websocket_sha1.h"

static uint32_t
rotate_left(uint32_t value, unsigned count)
{
	return (value << count) | (value >> (32 - count));
}

static void
transform(uint32_t state[5], const uint8_t block[64])
{
	uint32_t word[80];
	for (size_t i = 0; i < 16; ++i) {
		const uint8_t *p = block + 4 * i;
		word[i]          = (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
	}
	for (size_t i = 16; i < 80; ++i)
		word[i] = rotate_left(word[i - 3] ^ word[i - 8] ^ word[i - 14] ^ word[i - 16], 1);

	uint32_t a = state[0], b = state[1], c = state[2], d = state[3], e = state[4];
	for (size_t i = 0; i < 80; ++i) {
		uint32_t part, constant;
		if (i < 20) {
			part     = (b & c) | (~b & d);
			constant = UINT32_C(0x5a827999);
		}
		else if (i < 40) {
			part     = b ^ c ^ d;
			constant = UINT32_C(0x6ed9eba1);
		}
		else if (i < 60) {
			part     = (b & c) | (b & d) | (c & d);
			constant = UINT32_C(0x8f1bbcdc);
		}
		else {
			part     = b ^ c ^ d;
			constant = UINT32_C(0xca62c1d6);
		}
		uint32_t next = rotate_left(a, 5) + part + e + constant + word[i];
		e             = d;
		d             = c;
		c             = rotate_left(b, 30);
		b             = a;
		a             = next;
	}
	state[0] += a;
	state[1] += b;
	state[2] += c;
	state[3] += d;
	state[4] += e;
}

void
st_websocket_sha1(const char input[60], uint8_t result[20])
{
	uint32_t state[] = {UINT32_C(0x67452301), UINT32_C(0xefcdab89), UINT32_C(0x98badcfe), UINT32_C(0x10325476),
	    UINT32_C(0xc3d2e1f0)};
	uint8_t  blocks[128] = {0};

	memcpy(blocks, input, 60);
	blocks[60] = 0x80;
	/* 60 bytes is 480 (0x01e0) bits in big-endian form. */
	blocks[126] = 0x01;
	blocks[127] = 0xe0;
	transform(state, blocks);
	transform(state, blocks + 64);
	for (size_t i = 0; i < 20; ++i)
		result[i] = (uint8_t)(state[i / 4] >> (24 - 8 * (i % 4)));
}
