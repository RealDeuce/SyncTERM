/* Protocol boundary cases independent of the captured DOS exchanges. */
#include <stdio.h>
#include <string.h>

#include "lod.h"
#define CHECK(x)                                                \
	do {                                                    \
		if (!(x)) {                                     \
			fprintf(stderr, "line %d\n", __LINE__); \
			return 1;                               \
		}                                               \
	} while (0)

struct observations {
	uint8_t replies[64], text[256];
	size_t  nr, nt;
};

static int
reply(void *ctx, uint8_t b)
{
	struct observations *o = ctx;
	o->replies[o->nr++]    = b;
	return 0;
}

static int
display(void *ctx, const uint8_t *p, size_t n)
{
	struct observations *o = ctx;
	memcpy(o->text + o->nt, p, n);
	o->nt += n;
	return 0;
}

static int
feed(struct lod_client *c, const uint8_t *wire, size_t n)
{
	size_t used;
	int status = lod_feed(c, wire, n, &used);
	CHECK(used == n);
	return status;
}

/* Encode only literal runs, independently of the production decoder. */
static int
record(struct lod_client *c, uint8_t id, const uint8_t *body, size_t size)
{
	uint8_t wire[1024] = {1, id};
	size_t  at = 4, length = size + (size + 127) / 128;
	wire[2] = (uint8_t)(length >> 8);
	wire[3] = (uint8_t)length;
	while (size) {
		size_t n   = size < 128 ? size : 128;
		wire[at++] = (uint8_t)n;
		memcpy(wire + at, body, n);
		at += n;
		body += n;
		size -= n;
	}
	unsigned checksum = 0;
	for (size_t i = 1; i < at; ++i)
		checksum += wire[i];
	wire[at++] = (uint8_t)(checksum >> 8);
	wire[at++] = (uint8_t)checksum;
	return feed(c, wire, at);
}

int
main(void)
{
	struct observations o = {0};
	struct lod_client   c = {
	      .host = {&o, reply, display}
        };
	static const uint8_t bytes[] = "\\Gx\\\\GE\b\b\b\\HE\b\b\b";
	for (size_t i = 0; i < sizeof(bytes) - 1; ++i)
		CHECK(feed(&c, bytes + i, 1) == 0);
	CHECK(o.nr == 2 && o.replies[0] == 0xaf && o.replies[1] == 0xb1);
	CHECK(o.nt == 4 && memcmp(o.text, "\\Gx\\", 4) == 0);
	uint8_t out[128], literal[129] = {128};
	CHECK(lod_unpack(literal, 129, out, 128));
	CHECK(!lod_unpack(literal, 128, out, 128));
	CHECK(!lod_unpack((uint8_t[]) {255}, 1, out, 127));
	CHECK(!lod_unpack((uint8_t[]) {255, 0}, 2, out, 126));
	CHECK(lod_unpack((uint8_t[]) {0, 255, 42, 1, 0}, 5, out, 128) && out[126] == 42 && !out[127]);
	/* Valid envelope, malformed compressed FULL. ACK precedes decoding. */
	c.state.general[0]  = 99;
	const uint8_t bad[] = {1, 1, 0, 1, 255, 1, 1, 1, 0x85, 0, 1, 3, 0, 0, 'X', 1, 4};
	CHECK(!feed(&c, bad, sizeof(bad)));
	CHECK(c.state.general[0] == 99 && o.replies[2] == 6 && o.replies[3] == 21 && o.text[4] == 'X');
	CHECK(!lod_timeout(&c) && o.nr == 5 && o.replies[4] == 21);
	CHECK(!feed(&c, (uint8_t[]) {1, 1, 0, 0, 0, 1}, 6) && o.replies[5] == 21);
	/* NOMAP has its own clock on the wire. The original keeps the FULL clock
	 * along with both tile planes and the last saved LR scan. */
	uint8_t full[815] = {0}, partial[631] = {0}, combat[610] = {0};
	full[40]       = 7;
	full[81]       = 2;
	full[82]       = 3;
	full[83]       = 4;
	full[649]      = 9;
	full[652 + 40] = 17;
	full[759]      = 12;
	CHECK(!record(&c, 1, full, sizeof(full)) && c.state.have_lr && c.need_map);
	CHECK(c.state.lr[40] == 7 && !memcmp(c.state.lr + 81, full + 81, 3));
	partial[0]   = 90;
	partial[563] = 8;
	partial[575] = 13;
	partial[583] = 42;
	CHECK(!record(&c, 2, partial, sizeof(partial)));
	CHECK(c.state.general[40] == 7 && c.state.general[692] == 17 && c.state.general[759] == 12);
	CHECK(c.state.general[86] == 90 && c.state.general[767] == 42 && c.state.general[649] == 8);
	combat[24]  = 31;
	combat[26]  = 2;
	combat[50]  = 5;
	combat[122] = 'X';
	combat[582] = 1;
	CHECK(!record(&c, 5, combat, sizeof(combat)));
	CHECK(c.state.combat[582] == 1 && c.state.general[86] == 31 && c.state.general[193] == 'X');
	CHECK(c.state.general[97] == 2 && c.state.general[121] == 5 && c.state.general[40] == 7);

	/* The original door interleaves status with hits before its final
	 * inactive COMBAT record. Neither form of status ends an encounter. */
	CHECK(!record(&c, 2, partial, sizeof(partial)) && c.state.combat[582]);
	CHECK(c.state.general[86] == 90 && c.state.combat[24] == 31);
	CHECK(!record(&c, 1, full, sizeof(full)) && c.state.combat[582]);
	combat[582] = 0;
	CHECK(!record(&c, 5, combat, sizeof(combat)) && !c.state.combat[582]);

	/* An oversized frame carries embedded control bytes, then ordinary ANSI resumes. */
	uint8_t oversized[4097 + 6];
	memset(oversized, 1, sizeof(oversized));
	oversized[1]  = 0x81;
	oversized[2]  = 0x10;
	oversized[3]  = 1;
	size_t before = o.nr;
	CHECK(!feed(&c, oversized, 17) && !feed(&c, oversized + 17, sizeof(oversized) - 17));
	CHECK(o.nr == before + 1 && o.replies[before] == 21 && o.nt == 5);
	CHECK(!feed(&c, (const uint8_t *)"Y", 1) && o.text[5] == 'Y');
	c.need_map = false;
	before     = o.nr;
	for (unsigned i = 0; i < 6; ++i)
		CHECK(!feed(&c, bytes + sizeof(bytes) - 7, 6));
	CHECK(o.nr == before + 3); /* One of the four status requests was sent above. */
	/* The last byte of a fragmented door sign-off releases a coalesced BBS menu. */
	static const uint8_t closing[] = "# Team Name                       Score\r\n"
	    "Please thank your sysop for registering Land Of Devastation.\r";
	for (size_t i = 0; i < sizeof(closing) - 1; ++i)
		CHECK(!feed(&c, closing + i, 1) && !c.door_closed);
	size_t consumed;
	CHECK(!lod_feed(&c, (const uint8_t *)"\nBBS", 4, &consumed));
	CHECK(c.door_closed && consumed == 1 && o.text[o.nt - 1] == '\n');
	return 0;
}
