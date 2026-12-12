/* SPDX-License-Identifier: BSD-2-Clause */
#include <stdlib.h>
#include <string.h>

#include "io_error.h"
#include "turbo_internal.h"

/* Numbers returned by QUERY_COMMAND. SIDORD receives its order table as
 * stream data after dispatch, so its reported fixed parameter count is zero. */
static uint8_t
arity(uint8_t cmd)
{
	switch (cmd) {
	case 0x83: case 0x84: case 0x85: case 0x86: case 0x98: case 0xa0: case 0xa2: case 0xb4:
		return 0;
	case 0x81: case 0xa3: case 0xa4: case 0xb2: case 0xb6: case 0xb7:
		return 1;
	case 0x80: case 0x82: case 0x91: case 0x99: case 0xb0: case 0xb1: case 0xb3: case 0xb5:
		return 2;
	case 0x90: case 0x92:
		return 3;
	case 0x9a: case 0x9e:
		return 5;
	case 0x9b: case 0x9d:
		return 9;
	case 0x9c:
		return 10;
	default:
		return 0x80;
	}
}

void
turbo_reply(struct st_turbo56k *t, uint8_t byte)
{
	t->config.reply(t->config.context, &byte, 1);
}

static int
execute(struct st_turbo56k *t)
{
	const uint8_t *a = t->args;
	t->phase         = TURBO_COMMAND;
	switch (t->cmd) {
		case 0x80:
			t->raw     = true;
			t->address = a[0] | ((unsigned)a[1] << 8);
			break;
		case 0x81:
			t->raw = false;
			switch (a[0]) {
				case 0:
					t->address = 0x0400;
					break;
				case 16:
					t->address = 0x2000;
					break;
				case 32:
					t->address = 0xd800;
					break;
				default:
					t->address = 0x0801;
					break;
			}
			break;
		case 0x82:
			t->block_size = a[0] | ((unsigned)a[1] << 8);
			if (!t->block_size)
				t->block_size = sizeof(t->block);
			t->count = 0;
			t->phase = TURBO_BLOCK;
			break;
		case 0x83:
		case 0x84:
			turbo_audio_start(t, t->cmd == 0x84);
			break;
		case 0x85:
			for (unsigned i = 0; i < 25; ++i)
				t->sound.order[i] = a[i];
			break;
		case 0x86:
			t->phase = TURBO_FILE_TYPE;
			break;
		case 0xa0:
			t->phase = TURBO_TEXT;
			break;
		case 0xa2:
		{
			static const uint8_t id[] = "RTSYNCTERM            \x00\x08";
			t->config.reply(t->config.context, id, sizeof(id) - 1);
			break;
		}
		case 0xa3:
			turbo_reply(t, (a[0] == 0x86 && !t->config.pick_save)
			    || (turbo_video_bitmap_command(a[0]) && !t->video.pixels) ? 0x80 : arity(a[0]));
			break;
		case 0xa4:
		{
			static const uint8_t setup[][3] = {
			    {1, 0},       /* C64, PAL */
			    {2, 40, 25},  /* text geometry */
			    {1, 11},      /* equivalent 57600 bps serial rate */
			    {2, 64, 0},   /* RAM, KiB */
			    {2, 0, 0},    /* no separate VRAM */
			    {1, 0},       /* standard VIC-II graphics modes */
			    {2, 0, 9},    /* one SID, 4-bit mono, serial-rate PCM */
			};
			if (a[0] >= sizeof(setup) / sizeof(setup[0]))
				turbo_reply(t, 0);
			else
				t->config.reply(t->config.context, setup[a[0]], 1 + setup[a[0]][0]);
			break;
		}
		default:
			return turbo_video_command(t);
	}
	return 0;
}

static int
command(struct st_turbo56k *t, uint8_t byte)
{
	t->cmd = byte;
	/* A recording can contain a file offer even without a local picker.
	 * Consume its framing and decline it through the usual transfer path. */
	t->needed = arity(byte);
	if (t->needed == 0x80) {
		t->phase = TURBO_TEXT;
		return 0;
	}
	if (byte == 0x85)
		t->needed = sizeof(t->sound.order);
	t->count = 0;
	if (!t->needed)
		return execute(t);
	t->phase = TURBO_ARGS;
	return 0;
}

size_t
st_turbo56k_binary_span(const struct st_turbo56k *t, const uint8_t *data, size_t size)
{
	if (!t || !size)
		return 0;
	size_t span = 1;
	switch (t->phase) {
	case TURBO_TEXT:
		return *data >= 0xfe;
	case TURBO_ARGS:
		span = t->needed - t->count;
		break;
	case TURBO_BLOCK:
		span = t->block_size - t->count;
		break;
	case TURBO_PCM: {
		/* Check mixer backpressure at least once per PCM output buffer. */
		span = size < 128 ? size : 128;
		const uint8_t *end = memchr(data, 0, span);
		return end ? (size_t)(end - data) + 1 : span;
	}
	case TURBO_SID_DATA:
		span = t->sound.length - t->sound.used;
		break;
	case TURBO_FILE_BLOCK:
		span = t->file.length - t->file.used;
		break;
	default:
		break;
	}
	return span < size ? span : size;
}

int
st_turbo56k_feed(struct st_turbo56k *t, const uint8_t *data, size_t size)
{
	while (size) {
		uint8_t byte = *data++;
		--size;
		int status = 0;
		switch (t->phase) {
			case TURBO_TEXT:
				if (byte == 0xff) {
					status   = turbo_video_sync(t);
					t->phase = TURBO_COMMAND;
				}
				else if (byte == 14 || byte == 142) {
					status = turbo_video_sync(t);
					if (!status) {
						size_t used;
						status = st_cterm_write(t->config.text, &byte, 1, &used);
					}
					if (!status)
						status = turbo_video_show(t);
				}
				else if (byte != 0xfe) {
					size_t extra = 0;
					while (extra < size && data[extra] < 0xfe && data[extra] != 14
					       && data[extra] != 142)
						++extra;
					status = turbo_video_text(t, data - 1, extra + 1);
					data += extra;
					size -= extra;
				}
				break;
			case TURBO_COMMAND:
				status = command(t, byte);
				break;
			case TURBO_ARGS:
				t->args[t->count++] = byte;
				if (t->count == t->needed)
					status = execute(t);
				break;
			case TURBO_BLOCK:
				t->block[t->count++] = byte;
				if (t->count == t->block_size) {
					bool visible = false;
					for (size_t i = 0; i < t->count; ++i) {
						uint16_t addr      = (uint16_t)(t->address + i);
						t->video.ram[addr] = t->block[i];
						visible |= (addr >= 0x400 && addr < 0x400 + 1000)
						           || (addr >= 0x2000 && addr < 0x2000 + 8000)
						           || (addr >= 0xd800 && addr < 0xd800 + 1000);
					}
					if (t->raw) {
						memcpy(t->saved, t->block, t->count);
						t->saved_size    = t->count;
						t->saved_address = t->address;
					}
					t->phase = TURBO_COMMAND;
					if (visible)
						status = turbo_video_show(t);
				}
				break;
			case TURBO_PCM:
			case TURBO_SID_SIZE:
			case TURBO_SID_DATA:
				turbo_audio_byte(t, byte);
				break;
			default:
				turbo_file_byte(t, byte);
				break;
		}
		if (status)
			return status;
	}
	return 0;
}

void
st_turbo56k_finish(struct st_turbo56k *t)
{
	if (t) {
		turbo_file_close(&t->file);
		turbo_audio_close(t);
		t->phase = TURBO_TEXT;
	}
}

int
st_turbo56k_reset(struct st_turbo56k *t)
{
	st_turbo56k_finish(t);
	t->address = 0;
	t->raw     = false;
	for (unsigned i = 0; i < 25; ++i)
		t->sound.order[i] = i;
	int status = st_cterm_reset_terminal(t->config.text);
	if (!status)
		status = st_cterm_start_text(t->config.text);
	if (!status) {
		turbo_video_init(t);
		status = turbo_video_show(t);
	}
	return status;
}

int
st_turbo56k_create(struct st_turbo56k **out, const struct st_turbo56k_config *config)
{
	struct st_turbo56k *t = calloc(1, sizeof(*t));
	if (!t)
		return IO_ERROR_OUT_OF_MEMORY;
	t->config  = *config;
	int status = st_turbo56k_reset(t);
	if (status) {
		free(t);
		return status;
	}
	*out = t;
	return 0;
}

void
st_turbo56k_destroy(struct st_turbo56k *t)
{
	st_turbo56k_finish(t);
	free(t);
}

const uint8_t *
st_turbo56k_load(const struct st_turbo56k *t, uint16_t *address, size_t *size)
{
	if (!t || !t->saved_size)
		return NULL;
	*address = t->saved_address;
	*size    = t->saved_size;
	return t->saved;
}
