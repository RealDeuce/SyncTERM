/* SPDX-License-Identifier: BSD-2-Clause */
#ifndef TURBO_INTERNAL_H
#define TURBO_INTERNAL_H
#include <stdio.h>

#include "st_sid.h"
#include "st_turbo56k.h"

enum turbo_phase {
	TURBO_TEXT,
	TURBO_COMMAND,
	TURBO_ARGS,
	TURBO_BLOCK,
	TURBO_PCM,
	TURBO_SID_SIZE,
	TURBO_SID_DATA,
	TURBO_FILE_TYPE,
	TURBO_FILE_NAME,
	TURBO_FILE_HEADER,
	TURBO_FILE_BLOCK
};

struct turbo_video {
	uint8_t                ram[65536];
	uint8_t                mode, split, background, split_bg, border, top, bottom, pens[4];
	struct st_console_cell displayed[1000];
	bool                   pending_text, pixels;
};

struct turbo_file {
	FILE   *stream;
	char   *path, *temporary;
	bool    overwrite, rejected, retry;
	uint8_t type, header[4], data[256];
	char    name[17];
	size_t  used, length;
};

enum { TURBO_PCM_FILTER_SECTIONS = 3 };

struct turbo_sound {
	audio_stream_t *stream;
	struct st_sid  *sid;
	uint8_t         order[25], packet[255];
	size_t          length, used, buffered;
	int16_t         samples[2048];
	int16_t         pcm_previous;
	int             pcm_phase;
	struct {
		double z1, z2;
	} pcm_filter[TURBO_PCM_FILTER_SECTIONS];
	uint64_t        frames, next_ack, start_ms;
	bool            start_valid;
	bool            cancelled;
};

struct st_turbo56k {
	struct st_turbo56k_config config;
	enum turbo_phase          phase;
	uint8_t                   cmd, args[25];
	size_t                    count, needed;
	bool                      raw;
	uint16_t                  address, saved_address;
	size_t                    block_size, saved_size;
	uint8_t                   block[65536], saved[65536];
	struct turbo_video        video;
	struct turbo_file         file;
	struct turbo_sound        sound;
};

void turbo_reply(struct st_turbo56k *, uint8_t);
bool turbo_video_bitmap_command(uint8_t cmd);
int  turbo_video_command(struct st_turbo56k *);
int  turbo_video_text(struct st_turbo56k *, const uint8_t *, size_t);
int  turbo_video_sync(struct st_turbo56k *);
int  turbo_video_show(struct st_turbo56k *);
void turbo_video_init(struct st_turbo56k *);
int  turbo_draw(struct st_turbo56k *);
void turbo_audio_start(struct st_turbo56k *, bool sid);
void turbo_audio_byte(struct st_turbo56k *, uint8_t);
void turbo_audio_close(struct st_turbo56k *);
void turbo_file_byte(struct st_turbo56k *, uint8_t);
void turbo_file_close(struct turbo_file *);
#endif
