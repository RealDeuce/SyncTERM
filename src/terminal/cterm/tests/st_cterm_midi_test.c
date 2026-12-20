/* Channel 0 and 16 APC/capture paths with pull-only PCM and a recording MIDI sink. */
/* Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause */
#include <stdlib.h>
#include <string.h>

#include "cterm.h"
#include "cterm_apc.h"
#include "cterm_apc_cache.h"
#include "filesystem.h"
#include "music_internal.h"
#include "st_audio_file.h"
#include "st_threads.h"
#include "st_time.h"
#define CHECK(e)                                                   \
	do {                                                       \
		if (!(e)) {                                        \
			fprintf(stderr, "%d: %s\n", __LINE__, #e); \
			exit(1);                                   \
		}                                                  \
	} while (0)

struct recording {
	st_mutex_t mutex;
	size_t     on, off, closed;
	bool       held;
	uint8_t    key, program, note_program;
	float      left, right;
};

static char   reply[256];
static size_t reply_size;

static int
send(void *context, const uint8_t *b, size_t size)
{
	(void)size;
	struct recording *r = context;
	st_mutex_lock(&r->mutex);
	if (b[0] == 0xc0)
		r->program = b[1];
	if ((b[0] & 0xf0) == 0x90 && b[2]) {
		++r->on;
		r->held         = true;
		r->key          = b[1];
		r->note_program = r->program;
	}
	if ((b[0] & 0xf0) == 0x80) {
		++r->off;
		r->held = false;
	}
	if (b[0] == 0xb0 && b[1] == 120)
		r->held = false;
	st_mutex_unlock(&r->mutex);
	return 0;
}

static int
gain(void *context, float left, float right)
{
	struct recording *r = context;
	st_mutex_lock(&r->mutex);
	r->left  = left;
	r->right = right;
	st_mutex_unlock(&r->mutex);
	return 0;
}

static void
close_sink(void *context)
{
	++((struct recording *)context)->closed;
}

static void
response(void *context, enum st_cterm_output_origin origin, const uint8_t *bytes, size_t size)
{
	(void)context;
	CHECK(origin == ST_CTERM_OUTPUT_RESPONSE && size <= sizeof(reply) - reply_size);
	memcpy(reply + reply_size, bytes, size);
	reply_size += size;
}

static void
feed(st_cterm_t *t, const char *text)
{
	/* Every request crosses input-call boundaries, including the ST. */
	for (size_t i = 0; text[i] != 0; ++i) {
		size_t used;
		CHECK(st_cterm_write(t, text + i, 1, &used) == 0 && used == 1);
	}
}

static void
expect(const char *text)
{
	CHECK(reply_size == strlen(text) && memcmp(reply, text, reply_size) == 0);
	reply_size = 0;
}

static void
wait_on(struct recording *r, size_t count)
{
	uint64_t start, now;
	CHECK(st_time_monotonic_ms(&start) == 0);
	for (;;) {
		st_mutex_lock(&r->mutex);
		bool done = r->on >= count;
		st_mutex_unlock(&r->mutex);
		if (done)
			return;
		CHECK(st_time_monotonic_ms(&now) == 0 && now - start < 3000);
		const struct timespec pause = {0, 2000000};
		st_thread_sleep(&pause, NULL);
	}
}

static void
wait_idle(st_music_t *music)
{
	uint64_t start, now;
	CHECK(st_time_monotonic_ms(&start) == 0);
	while (st_music_busy(music)) {
		CHECK(st_time_monotonic_ms(&now) == 0 && now - start < 3000);
		const struct timespec pause = {0, 1000000};
		st_thread_sleep(&pause, NULL);
	}
}

static void
wait_frames(st_music_t *music, size_t count)
{
	uint64_t start, now;
	CHECK(st_time_monotonic_ms(&start) == 0);
	while (audio_stream_buffered_frames(st_music_pcm_stream(music)) < count) {
		CHECK(st_music_busy(music));
		CHECK(st_time_monotonic_ms(&now) == 0 && now - start < 3000);
		const struct timespec pause = {0, 1000000};
		st_thread_sleep(&pause, NULL);
	}
}

static void
wave(const char *name, int16_t sample)
{
	/* 64 constant mono frames at 44100 Hz. */
	uint8_t wav[44 + 128] =
	    "RIFF\xa4\0\0\0WAVEfmt \x10\0\0\0\1\0\1\0\x44\xac\0\0\x88\x58\1\0\2\0\x10\0data\x80";
	for (size_t i = 44; i < sizeof(wav); i += 2) {
		wav[i]     = (uint8_t)sample;
		wav[i + 1] = (uint8_t)((uint16_t)sample >> 8);
	}
	FILE *file;
	CHECK(fs_open(&file, name, "wb") == 0);
	CHECK(fwrite(wav, 1, sizeof(wav), file) == sizeof(wav) && fclose(file) == 0);
}

static int
pull_track(st_cterm_t *t, st_audio_runtime_t *runtime)
{
	int16_t pcm[128];
	wait_frames(t->apc->ambient, 64);
	CHECK(st_audio_runtime_pull(runtime, pcm, 64) == 0);
	for (size_t i = 1; i < 128; ++i)
		CHECK(pcm[i] == pcm[0]);
	return pcm[0];
}

static FILE *
open_fixture(const char *directory, const char *name)
{
	return cterm_apc_cache_open(directory, name, false);
}

static void
ambient_midi(st_cterm_t *t, st_audio_runtime_t *runtime)
{
	struct recording r = {0};
	CHECK(st_mutex_init(&r.mutex, ST_MUTEX_PLAIN) == ST_THREAD_SUCCESS);
	const struct st_midi_sink sink = {.state = &r, .send = send, .gain = gain, .close = close_sink};
	CHECK(st_music_create_with_sink(&t->apc->ambient, runtime, &t->apc->ambient_stream, &sink) == 0);
	st_music_t *player = t->apc->ambient;
	CHECK(st_music_playlist_init(player, open_fixture, ST_MIDI_TEST_DIRECTORY, t->music_player) == 0);
	CHECK(st_music_volume(player, -15, -15, 0) == 0);
	feed(t,
	    "\x1b_SyncTERM:A;AmbientMIDI;fixture.mid\x1b\\"
	    "\x1b_SyncTERM:A;AmbientSequence\x1b\\");
	wait_on(&r, 1);
	feed(t, "\x1b_SyncTERM:A;Flush;C=0\x1b\\\x1b[=7n");
	expect("\x1b[=7;16;1n");
	st_mutex_lock(&r.mutex);
	CHECK(r.held && r.left == -15 && r.right == -15);
	st_mutex_unlock(&r.mutex);
	if (st_audio_file_available())
		feed(t, "\x1b_SyncTERM:A;AmbientPCM;positive.wav\x1b\\");
	feed(t, "\x1b_SyncTERM:A;AmbientSkip;O=10ms\x1b\\");
	if (st_audio_file_available()) {
		wait_frames(player, 64);
		st_mutex_lock(&r.mutex);
		CHECK(!r.held && r.on == 1);
		st_mutex_unlock(&r.mutex);
		CHECK(pull_track(t, runtime) > 0);
	}
	wait_on(&r, 2);
	feed(t, "\x1b_SyncTERM:A;AmbientRemove;positive.wav\x1b\\");
	const char *names[ST_MUSIC_PLAYLIST_LIMIT];
	size_t      current;
	CHECK(st_music_playlist_tracks(player, names, &current) == 1 && current == 0);
	CHECK(strcmp(names[0], "fixture.mid") == 0);
	feed(t, "\x1b_SyncTERM:A;AmbientRemove;fixture.mid\x1b\\");
	CHECK(st_music_playlist_tracks(player, names, &current) == 0 && current == SIZE_MAX);
	CHECK(!r.held && !st_music_busy(player));
	st_music_destroy(player);
	t->apc->ambient = NULL;
	CHECK(r.closed == 1);
	st_mutex_destroy(&r.mutex);
}

static void
ambient(st_console_t *console, st_font_catalog_t *fonts, bool utf8, bool modules)
{
	st_audio_runtime_t *runtime;
	CHECK(st_audio_runtime_create_pull(&runtime) == 0);
	st_cterm_t                  *t;
	const struct st_cterm_config config = {
	    .console       = console,
	    .fonts         = fonts,
	    .audio         = runtime,
	    .emulation     = ST_CTERM_ANSI_BBS,
	    .encoding      = utf8 ? ST_CTERM_ENCODING_UTF8 : ST_CTERM_ENCODING_CODEPAGE,
	    .codepage      = ST_CODEPAGE_CP437,
	    .apc_directory = ST_MIDI_TEST_DIRECTORY,
	    .output        = response,
	};
	CHECK(st_cterm_create(&t, &config) == 0);
	ambient_midi(t, runtime);
	feed(t,
	    "\x1b_SyncTERM:A;Synth;S=9;W=SIN;F=440;T=20\x1b\\"
	    "\x1b_SyncTERM:A;Queue;C=16;S=9\x1b\\");
	CHECK(t->apc->patches[9].frames != NULL);
	feed(t,
	    "\x1b_SyncTERM:A;AmbientMIDI;../fixture.mid\x1b\\"
	    "\x1b_SyncTERM:A;AmbientMIDI;bad.mid\x1b\\"
	    "\x1b_SyncTERM:A;AmbientSequence\x1b\\");
	wait_idle(t->apc->ambient);
	feed(t, "\x1b[=7;16n\x1b_SyncTERM:A;Flush;C=16\x1b\\");
	expect("\x1b[=7;16;0n");
	if (modules) {
		feed(t,
		    "\x1b_SyncTERM:A;AmbientModule;intro.xm\x1b\\"
		    "\x1b_SyncTERM:A;AmbientSequence\x1b\\");
		wait_frames(t->apc->ambient, 1024);
		feed(t, "\x1b_SyncTERM:A;Flush;C=16\x1b\\");
		CHECK(!st_music_busy(t->apc->ambient));
	}
	if (st_audio_file_available()) {
		feed(t, "\x1b_SyncTERM:A;AmbientPCM;positive.wav\x1b\\\x1b[=7;16n");
		expect("\x1b[=7;16;0n");
		feed(t,
		    "\x1b_SyncTERM:A;AmbientSequence\x1b\\\x1b[=7;16n\x1b[=7n"
		    "\x1b_SyncTERM:A;Flush;C=17\x1b\\\x1b_SyncTERM:A;Flush;O=1f\x1b\\"
		    "\x1b_SyncTERM:A;Update;C=16\x1b\\\x1b_SyncTERM:A;Wait;C=16\x1b\\");
		expect("\x1b[=7;16;1n\x1b[=7;16;1n");
		wait_frames(t->apc->ambient, 64);
		feed(t,
		    "\x1b_SyncTERM:A;AmbientPCM;bad.mid\x1b\\"
		    "\x1b_SyncTERM:A;AmbientPCM;negative.wav\x1b\\");
		int positive = pull_track(t, runtime);
		CHECK(positive >= 1774 && positive <= 1777); /* 10000 at -15 dB */
		CHECK(pull_track(t, runtime) == -positive);
		wait_frames(t->apc->ambient, 64);
		feed(t, "\x1b_SyncTERM:A;AmbientSkip\x1b\\");
		CHECK(pull_track(t, runtime) == -positive);
		wait_frames(t->apc->ambient, 64);
		feed(t, "\x1b_SyncTERM:A;AmbientRemove;negative.wav\x1b\\");
		CHECK(pull_track(t, runtime) == positive);
		CHECK(pull_track(t, runtime) == positive);
		wait_frames(t->apc->ambient, 64);
		feed(t,
		    "\x1b_SyncTERM:A;AmbientPCM;negative.wav\x1b\\"
		    "\x1b_SyncTERM:A;AmbientRemove;O=8f\x1b\\");
		int16_t faded[128];
		CHECK(st_audio_runtime_pull(runtime, faded, 2) == 0);
		CHECK(st_audio_runtime_pull(runtime, faded + 4, 4) == 0);
		CHECK(st_audio_runtime_pull(runtime, faded + 12, 58) == 0);
		CHECK(faded[0] > faded[8] && faded[16] == 0);
		CHECK(pull_track(t, runtime) == -positive);
		feed(t, "\x1b_SyncTERM:A;Flush;C=16\x1b\\\x1b_SyncTERM:A;AmbientSequence\x1b\\");
		CHECK(!st_music_busy(t->apc->ambient));
		feed(t,
		    "\x1b_SyncTERM:A;Flush;C=16\x1b\\\x1b_SyncTERM:A;AmbientPCM;positive.wav\x1b\\"
		    "\x1b_SyncTERM:A;AmbientPCM;negative.wav\x1b\\\x1b_SyncTERM:A;AmbientShuffle\x1b\\");
		for (unsigned i = 0; i < 4; ++i) {
			int first = pull_track(t, runtime);
			CHECK(abs(first) == positive && pull_track(t, runtime) == -first);
		}
		wait_frames(t->apc->ambient, 64);
		feed(t,
		    "\x1b_SyncTERM:A;Volume;C=16;VL=-192dB;VR=0dB;T=8f\x1b\\"
		    "\x1b_SyncTERM:A;AmbientSequence\x1b\\");
		int16_t pcm[128];
		CHECK(st_audio_runtime_pull(runtime, pcm, 16) == 0);
		CHECK(pcm[30] == 0 && abs(pcm[31]) >= 9698 && abs(pcm[31]) <= 9702);
		feed(t, "\x1b_SyncTERM:A;Flush;C=16;O=16f\x1b\\");
		for (size_t i = 0; i < 48; ++i)
			CHECK(st_audio_runtime_pull(runtime, pcm + 2 * i, 1) == 0);
		CHECK(abs(pcm[1]) > abs(pcm[17]) && pcm[33] == 0);
		wait_idle(t->apc->ambient);
		CHECK(st_cterm_poll(t) == 0 && !reply_size);
		feed(t, "\x1b_SyncTERM:A;AmbientPCM;positive.wav\x1b\\\x1b_SyncTERM:A;AmbientSequence\x1b\\");
		wait_frames(t->apc->ambient, 64);
		feed(t,
		    "\x1b"
		    "c\x1b[=7;16n");
		expect("\x1b[=7;16;0n");
		feed(t, "\x1b_SyncTERM:A;AmbientPCM;positive.wav\x1b\\\x1b_SyncTERM:A;AmbientSequence\x1b\\");
		wait_frames(t->apc->ambient, 64);
		if (utf8) {
			st_audio_runtime_stop(runtime);
			wait_idle(t->apc->ambient);
		}
	}
	st_cterm_destroy(&t);
	st_audio_runtime_destroy(runtime);
}

static void
exercise(st_console_t *console, st_font_catalog_t *fonts, bool utf8)
{
	st_audio_runtime_t *runtime;
	st_cterm_t         *t;
	CHECK(st_audio_runtime_create(&runtime, 0) == 0);
	const struct st_cterm_config config = {.console = console,
	    .fonts                                      = fonts,
	    .audio                                      = runtime,
	    .emulation                                  = ST_CTERM_ANSI_BBS,
	    .encoding      = utf8 ? ST_CTERM_ENCODING_UTF8 : ST_CTERM_ENCODING_CODEPAGE,
	    .codepage      = ST_CODEPAGE_CP437,
	    .apc_directory = ST_MIDI_TEST_DIRECTORY,
	    .output        = response};
	CHECK(st_cterm_create(&t, &config) == 0);
	struct recording r = {0};
	CHECK(st_mutex_init(&r.mutex, ST_MUTEX_PLAIN) == ST_THREAD_SUCCESS);
	const struct st_midi_sink sink = {.state = &r, .send = send, .gain = gain, .close = close_sink};
	CHECK(st_music_create_with_sink(&t->music_player, runtime, &t->music_stream, &sink) == 0);
	feed(t, "\x1b_SyncTERM:Q;midi\x1b\\");
	expect("\x1b[=7;102;1n");
	feed(t, "\x1b_SyncTERM:A;QueueMIDI;fixture.mid\x1b\\");
	wait_on(&r, 1);
	CHECK(st_music_busy(t->music_player) && t->music_stream == NULL);
	CHECK(r.note_program == 0);
	feed(t, "\x1b_SyncTERM:A;Update;C=0\x1b\\\x1b[=7;0n");
	expect("\x1b[=7;0;1n");
	feed(t, "\x1b_SyncTERM:A;QueueMIDI;../fixture.mid\x1b\\");
	feed(t, "\x1b_SyncTERM:A;QueueMIDI;syncterm-cache-name.txt\x1b\\");
	feed(t, "\x1b_SyncTERM:A;QueueMIDI;bad.mid\x1b\\");
	CHECK(st_music_busy(t->music_player));
	feed(t, "\x1b[|MBMLT255L64N83\x0e"); /* queued behind the file */
	feed(t, "\x1b_SyncTERM:A;Volume;C=0;VL=-3dB;VR=-6dB\x1b\\");
	float left, right;
	CHECK(st_music_get_volume(t->music_player, &left, &right) == 0 && left == -3 && right == -6);
	feed(t, "\x1b_SyncTERM:A;Flush;C=0\x1b\\");
	CHECK(!st_music_busy(t->music_player) && r.on == 1);
	CHECK(st_cterm_poll(t) == 0);
	expect("\x1b[=7;0;0n");
	CHECK(st_cterm_poll(t) == 0 && reply_size == 0);
	feed(t, "\x1b[|MBMLT255L64N0N83\x0e\x1b_SyncTERM:A;Wait;C=0\x1b\\");
	CHECK(!st_music_busy(t->music_player) && r.on == 3 && r.key == 119);
	CHECK(r.note_program == 81);
	feed(t, "\x1b_SyncTERM:A;QueueMIDI;fixture.mid\x1b\\");
	wait_on(&r, 4);
	CHECK(r.note_program == 0);
	feed(t,
	    "\x1b"
	    "c");
	CHECK(!st_music_busy(t->music_player));
	t->quiet = true;
	feed(t, "\x1b_SyncTERM:Q;midi\x1b\\");
	expect("\x1b[=7;102;0n");
	feed(t, "\x1b_SyncTERM:A;QueueMIDI;fixture.mid\x1b\\\x1b[|MBN0\x0e");
	CHECK(!st_music_busy(t->music_player));
	t->quiet = false;
	feed(t, "\x1b_SyncTERM:A;QueueMIDI;fixture.mid\x1b\\");
	wait_on(&r, 5);
	st_cterm_destroy(&t);
	CHECK(r.closed == 1);
	st_audio_runtime_destroy(runtime);
	st_mutex_destroy(&r.mutex);
}

static void
exercise_modules(st_console_t *console, st_font_catalog_t *fonts, bool available, bool native_midi)
{
	st_audio_runtime_t *runtime;
	CHECK(st_audio_runtime_create_pull(&runtime) == 0);
	st_cterm_t *t;
	const struct st_cterm_config config = {
	    .console = console, .fonts = fonts, .audio = runtime, .emulation = ST_CTERM_ANSI_BBS,
	    .encoding = native_midi ? ST_CTERM_ENCODING_UTF8 : ST_CTERM_ENCODING_CODEPAGE,
	    .codepage = ST_CODEPAGE_CP437, .apc_directory = ST_MIDI_TEST_DIRECTORY, .output = response,
	};
	CHECK(st_cterm_create(&t, &config) == 0);
	struct recording r = {0};
	CHECK(st_mutex_init(&r.mutex, ST_MUTEX_PLAIN) == ST_THREAD_SUCCESS);
	if (native_midi) {
		const struct st_midi_sink sink = {.state = &r, .send = send, .gain = gain, .close = close_sink};
		CHECK(st_music_create_with_sink(&t->music_player, runtime, &t->music_stream, &sink) == 0);
	}
	feed(t, "\x1b_SyncTERM:Q;module\x1b\\");
	expect(available ? "\x1b[=7;103;1n" : "\x1b[=7;103;0n");
	t->quiet = true;
	feed(t, "\x1b_SyncTERM:Q;module\x1b\\\x1b_SyncTERM:A;QueueModule;tracker.bin\x1b\\");
	expect("\x1b[=7;103;0n");
	CHECK(!st_music_busy(t->music_player));
	t->quiet = false;
	feed(t, "\x1b_SyncTERM:A;QueueModule;../tracker.bin\x1b\\\x1b_SyncTERM:A;QueueModule;bad.mid\x1b\\");
	CHECK(!st_music_busy(t->music_player));
	feed(t, "\x1b_SyncTERM:A;QueueModule;intro.xm\x1b\\");
	CHECK(st_music_busy(t->music_player) == available);
	if (available) {
		feed(t, "\x1b_SyncTERM:A;Volume;C=0;VL=-192dB;VR=0dB\x1b\\");
		feed(t, "\x1b_SyncTERM:A;QueueModule;tracker.bin\x1b\\\x1b_SyncTERM:Q;midi\x1b\\");
		expect(native_midi ? "\x1b[=7;102;1n" : "\x1b[=7;102;0n");
		if (native_midi)
			feed(t, "\x1b[|MBMLT255L64N0\x0e");
		feed(t, "\x1b_SyncTERM:A;Update;C=0\x1b\\\x1b[=7;0n");
		expect("\x1b[=7;0;1n");
		uint64_t start, now;
		CHECK(st_time_monotonic_ms(&start) == 0);
		size_t consumed = 0;
		bool heard_mod = false;
		audio_stream_t *stream = st_music_pcm_stream(t->music_player);
		while (st_music_busy(t->music_player)) {
			size_t count = audio_stream_buffered_frames(stream);
			if (count > 1024)
				count = 1024;
			if (count) {
				int16_t pcm[1024 * AUDIO_CHANNELS];
				CHECK(st_audio_runtime_pull(runtime, pcm, count) == 0);
				for (size_t i = 0; i < count * AUDIO_CHANNELS; ++i) {
					if (i % AUDIO_CHANNELS == 0)
						CHECK(pcm[i] == 0);
					if (abs(pcm[i]) > 16) {
						CHECK(consumed + i / AUDIO_CHANNELS >= 4096); /* silent XM plays first */
						heard_mod = true;
					}
				}
				consumed += count;
			}
			else {
				const struct timespec pause = {0, 1000000};
				st_thread_sleep(&pause, NULL);
			}
			CHECK(st_time_monotonic_ms(&now) == 0 && now - start < 5000);
		}
		CHECK(heard_mod && r.on == (native_midi ? 1U : 0U));
		feed(t, "\x1b_SyncTERM:A;Wait;C=0\x1b\\");
		CHECK(st_cterm_poll(t) == 0);
		expect("\x1b[=7;0;0n");
		if (native_midi) {
			const uint8_t note[] = {0x90, 60, 100};
			CHECK(st_music_queue_midi(t->music_player, note, sizeof(note)) == 0);
			CHECK(st_music_wait(t->music_player) == 0 && r.held);
		}
		feed(t, "\x1b_SyncTERM:A;QueueModule;tracker.bin\x1b\\");
		CHECK(st_time_monotonic_ms(&start) == 0);
		while (audio_stream_buffered_frames(stream) < 256) {
			const struct timespec pause = {0, 1000000};
			st_thread_sleep(&pause, NULL);
			CHECK(st_time_monotonic_ms(&now) == 0 && now - start < 3000);
		}
		if (native_midi) {
			CHECK(!r.held);
			feed(t, "\x1b_SyncTERM:A;QueueMIDI;fixture.mid\x1b\\");
		}
		feed(t, "\x1b_SyncTERM:A;Flush;C=0;O=128f\x1b\\");
		CHECK(st_music_busy(t->music_player));
		int16_t fade[256 * AUDIO_CHANNELS];
		CHECK(st_audio_runtime_pull(runtime, fade, 256) == 0);
		feed(t, "\x1b_SyncTERM:A;Wait;C=0\x1b\\");
		CHECK(!st_music_busy(t->music_player) && r.on == (native_midi ? 2U : 0U));
		feed(t, "\x1b_SyncTERM:A;QueueModule;tracker.bin\x1b\\\x1b_SyncTERM:A;QueueModule;intro.xm\x1b\\");
	}
	st_cterm_destroy(&t);
	st_audio_runtime_destroy(runtime);
	st_mutex_destroy(&r.mutex);
}

int
st_cterm_midi_test_main(int argc, char **argv)
{
	static const uint8_t song[] = {'M', 'T', 'h', 'd', 0, 0, 0, 6, 0, 0, 0, 1, 0, 96, 'M', 'T', 'r', 'k', 0, 0,
	    0, 13, 0, 0x90, 60, 100, 0x87, 0x40, 0x80, 60, 0, 0, 0xff, 0x2f, 0};
	CHECK(fs_create_directories(ST_MIDI_TEST_DIRECTORY) == 0);
	FILE *file;
	CHECK(fs_open(&file, ST_MIDI_TEST_DIRECTORY "/fixture.mid", "wb") == 0);
	CHECK(fwrite(song, 1, sizeof(song), file) == sizeof(song) && fclose(file) == 0);
	CHECK(fs_open(&file, ST_MIDI_TEST_DIRECTORY "/syncterm-cache-name.txt", "wb") == 0);
	CHECK(fwrite(song, 1, sizeof(song), file) == sizeof(song) && fclose(file) == 0);
	CHECK(fs_open(&file, ST_MIDI_TEST_DIRECTORY "/bad.mid", "wb") == 0);
	CHECK(fputs("invalid", file) >= 0 && fclose(file) == 0);
	/* FastTracker II XM 1.04: one empty one-row pattern, six ticks at 125 BPM. */
	uint8_t xm[345] = {
	    [37] = 0x1a, [58] = 4, [59] = 1,           /* XM signature suffix and version 1.04 */
	    [60] = 0x14, [61] = 1,                    /* 276-byte song header */
	    [64] = 1, [68] = 2, [70] = 1,              /* one order, two channels, one pattern */
	    [76] = 6, [78] = 125,                      /* ticks per row and tempo */
	    [336] = 9, [341] = 1,                      /* 9-byte pattern header, one row */
	};
	memcpy(xm, "Extended Module: ", 17);
	CHECK(fs_open(&file, ST_MIDI_TEST_DIRECTORY "/intro.xm", "wb") == 0);
	CHECK(fwrite(xm, 1, sizeof(xm), file) == sizeof(xm) && fclose(file) == 0);
	const struct st_console_display_config display = {.backend = ST_CONSOLE_BACKEND_HEADLESS};
	const struct st_console_config geometry = {.columns = 80, .rows = 25, .cell_width = 8, .cell_height = 16};
	st_console_t                  *console;
	st_font_catalog_t             *fonts;
	CHECK(st_console_create(&console, &display, &geometry) == 0);
	CHECK(st_font_catalog_create(&fonts, console) == 0);
	exercise(console, fonts, false);
	exercise(console, fonts, true);
	bool available = ST_TEST_OPENMPT && !(argc == 2 && !strcmp(argv[1], "--without-openmpt"));
	wave(ST_MIDI_TEST_DIRECTORY "/positive.wav", 10000);
	wave(ST_MIDI_TEST_DIRECTORY "/negative.wav", -10000);
	ambient(console, fonts, false, available);
	ambient(console, fonts, true, available);
	exercise_modules(console, fonts, available, false);
	exercise_modules(console, fonts, available, true);
	st_font_catalog_destroy(fonts);
	st_console_destroy(console);
	return 0;
}
