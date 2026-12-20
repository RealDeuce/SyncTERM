/* Copyright (c) 2026 Stephen Hurd
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <stdlib.h>
#include <string.h>

#include "io_error.h"
#include "st_audio_file.h"
#include "st_audio_file_config.h"

bool
st_audio_file_supported(void)
{
	return ST_AUDIO_FILE_HAVE_SNDFILE != 0;
}

#if ST_AUDIO_FILE_HAVE_SNDFILE
 #include <sndfile.h>

 #include "dynamic_library.h"
 #include "filesystem.h"
 #include "st_threads.h"

struct sndfile_api {
	SNDFILE   *(*open_virtual)(SF_VIRTUAL_IO *, int, SF_INFO *, void *);
	sf_count_t (*read_frames)(SNDFILE *, short *, sf_count_t);
	int        (*close_file)(SNDFILE *);
	int        (*format_check)(const SF_INFO *);
};
 #if ST_AUDIO_FILE_SNDFILE_LINKED
static const struct sndfile_api api = {
    .open_virtual = sf_open_virtual,
    .read_frames  = sf_readf_short,
    .close_file   = sf_close,
    .format_check = sf_format_check,
};
 #else
static struct sndfile_api api;
static dynamic_library_t *library;
static st_once_flag_t     load_once = ST_ONCE_FLAG_INIT;

static void
load_sndfile(void)
{
	const char *names[] = {"sndfile", "libsndfile"};

	if (dynamic_library_open(&library, names, 2, 1, DYNAMIC_LIBRARY_LOCAL) != 0)
		return;
	api.open_virtual = (SNDFILE * (*)(SF_VIRTUAL_IO *, int, SF_INFO *, void *))
	    dynamic_library_symbol(library, "sf_open_virtual");
	api.read_frames =
	    (sf_count_t (*)(SNDFILE *, short *, sf_count_t))dynamic_library_symbol(library, "sf_readf_short");
	api.close_file   = (int (*)(SNDFILE *))dynamic_library_symbol(library, "sf_close");
	api.format_check = (int (*)(const SF_INFO *))dynamic_library_symbol(library, "sf_format_check");
	if (api.open_virtual == NULL || api.read_frames == NULL || api.close_file == NULL
	    || api.format_check == NULL) {
		(void)dynamic_library_close(library);
		library = NULL;
		memset(&api, 0, sizeof(api));
	}
}

 #endif

bool
st_audio_file_available(void)
{
 #if ST_AUDIO_FILE_SNDFILE_LINKED
	return true;
 #else
	st_call_once(&load_once, load_sndfile);
	return library != NULL;
 #endif
}

bool
st_audio_file_format_available(uint32_t major, uint32_t subtype)
{
	SF_INFO info = {.samplerate = 44100, .channels = 2};

	if (!st_audio_file_available() || major == 0 || major > 0x0fff || subtype == 0 || subtype > 0xffff)
		return false;
	info.format = (int)((major << 16) | subtype);
	return api.format_check(&info) != 0;
}

struct audio_source {
	const uint8_t *memory;
	FILE          *stream;
	sf_count_t     length;
	sf_count_t     position;
};

static sf_count_t
source_length(void *context)
{
	return ((struct audio_source *)context)->length;
}

static sf_count_t
source_seek(sf_count_t offset, int whence, void *context)
{
	struct audio_source *source = context;
	sf_count_t           base, position;

	if (whence == SEEK_SET)
		base = 0;
	else if (whence == SEEK_CUR)
		base = source->position;
	else if (whence == SEEK_END)
		base = source->length;
	else
		return -1;
	if (offset < -base || offset > source->length - base)
		return -1;
	position = base + offset;
	if (source->stream != NULL && fs_stream_seek(source->stream, position) != 0)
		return -1;
	source->position = position;
	return position;
}

static sf_count_t
source_read(void *destination, sf_count_t count, void *context)
{
	struct audio_source *source = context;
	size_t               size;

	if (count <= 0)
		return 0;
	if (count > source->length - source->position)
		count = source->length - source->position;
	size = (uint64_t)count > SIZE_MAX ? SIZE_MAX : (size_t)count;
	if (source->stream != NULL)
		size = fread(destination, 1, size, source->stream);
	else if (size != 0)
		memcpy(destination, source->memory + (size_t)source->position, size);
	source->position += (sf_count_t)size;
	return (sf_count_t)size;
}

static sf_count_t
source_write(const void *data, sf_count_t count, void *context)
{
	(void)data;
	(void)count;
	(void)context;
	return 0;
}

static sf_count_t
source_position(void *context)
{
	return ((struct audio_source *)context)->position;
}

static int16_t
interpolate(int16_t a, int16_t b, uint32_t fraction)
{
	int64_t product = (int64_t)((int32_t)b - a) * fraction;
	/* The reference uses arithmetic right shift. Specify its floor
	 * rounding explicitly instead of depending on signed >> semantics. */
	int64_t delta = product >= 0 ? product / INT64_C(4294967296)
	                             : -((-product + INT64_C(4294967295)) / INT64_C(4294967296));

	return (int16_t)(a + delta);
}

static uint64_t
output_frames(uint64_t count, unsigned rate)
{
	if (count > (UINT64_MAX - rate / 2) / 44100)
		return 0;
	uint64_t frames = (count * 44100 + rate / 2) / rate;
	return frames ? frames : 1;
}

static void
convert_frame(int16_t *output, const int16_t *raw, size_t count, size_t channels, uint64_t position)
{
	size_t   index    = (size_t)(position / 44100);
	size_t   left     = index * channels;
	size_t   next     = index + 1 < count ? left + channels : left;
	size_t   right    = channels > 1 ? 1 : 0;
	uint32_t fraction = (uint32_t)(((position % 44100) << 32) / 44100);
	output[0]         = interpolate(raw[left], raw[next], fraction);
	output[1]         = interpolate(raw[left + right], raw[next + right], fraction);
}

static int
convert(int16_t **result, size_t *result_count, const int16_t *raw, size_t count, unsigned channels, unsigned rate)
{
	uint64_t output_count = output_frames(count, rate);
	if (!output_count || output_count > SIZE_MAX / (2 * sizeof(int16_t)))
		return IO_ERROR_OUT_OF_RANGE;
	int16_t *output = malloc((size_t)output_count * 2 * sizeof(int16_t));
	if (output == NULL)
		return IO_ERROR_OUT_OF_MEMORY;
	for (size_t j = 0; j < (size_t)output_count; ++j)
		convert_frame(output + 2 * j, raw, count, channels, (uint64_t)j * rate);
	*result       = output;
	*result_count = (size_t)output_count;
	return 0;
}

/* Keep one frame across input blocks so interpolation across a boundary
 * uses exactly the same two samples and absolute phase as whole-file decode. */
static int
decode_blocks(SNDFILE *file, const SF_INFO *info, int (*emit)(void *, const int16_t *, size_t), void *context)
{
	int16_t raw[8192], output[2048];
	size_t  channels = (size_t)info->channels;
	if (channels > sizeof(raw) / sizeof(*raw) / 2)
		return IO_ERROR_OUT_OF_RANGE;
	size_t   capacity = sizeof(raw) / sizeof(*raw) / channels;
	unsigned rate     = (unsigned)info->samplerate;
	uint64_t base = 0, frame = 0;
	uint64_t limit = output_frames((uint64_t)info->frames, rate);
	if (!limit)
		return IO_ERROR_OUT_OF_RANGE;
	size_t retained = 0;
	for (;;) {
		size_t     want = capacity - retained;
		sf_count_t got  = api.read_frames(file, raw + retained * channels, (sf_count_t)want);
		if (got < 0 || (uint64_t)got > want)
			return IO_ERROR_IO;
		size_t count = retained + (size_t)got;
		if (!count)
			return IO_ERROR_INVALID_FORMAT;
		uint64_t end  = base + count;
		bool     last = (size_t)got < want || end >= (uint64_t)info->frames;
		if (last && end < (uint64_t)info->frames)
			limit = output_frames(end, rate);
		while (frame < limit) {
			size_t n = 0;
			while (n < sizeof(output) / sizeof(*output) / 2 && frame < limit) {
				uint64_t position = frame * rate;
				uint64_t index    = position / 44100;
				if (!last && index + 1 >= end)
					break;
				convert_frame(output + 2 * n, raw, count, channels, position - base * 44100);
				++n;
				++frame;
			}
			if (!n)
				break;
			int status = emit(context, output, n);
			if (status)
				return status;
		}
		if (last)
			return 0;
		base = end - 1;
		memcpy(raw, raw + (count - 1) * channels, channels * sizeof(*raw));
		retained = 1;
	}
}

static int
decode(int16_t **frames, size_t *frame_count, struct audio_source *source,
    int (*emit)(void *, const int16_t *, size_t), void *context)
{
	SF_VIRTUAL_IO io = {
	    .get_filelen = source_length,
	    .seek        = source_seek,
	    .read        = source_read,
	    .write       = source_write,
	    .tell        = source_position,
	};
	SF_INFO    info = {0};
	SNDFILE   *file;
	int16_t   *raw;
	sf_count_t count;
	int        status;

	if (!st_audio_file_available())
		return IO_ERROR_NOT_SUPPORTED;
	file = api.open_virtual(&io, SFM_READ, &info, source);
	if (file == NULL)
		return IO_ERROR_INVALID_FORMAT;
	if (info.frames <= 0 || info.channels <= 0 || info.samplerate <= 0
	    || (uint64_t)info.frames > SIZE_MAX / sizeof(int16_t) / (unsigned)info.channels) {
		(void)api.close_file(file);
		return IO_ERROR_INVALID_FORMAT;
	}
	if (emit != NULL) {
		status = decode_blocks(file, &info, emit, context);
		(void)api.close_file(file);
		return status;
	}
	raw = malloc((size_t)info.frames * (unsigned)info.channels * sizeof(int16_t));
	if (raw == NULL) {
		(void)api.close_file(file);
		return IO_ERROR_OUT_OF_MEMORY;
	}
	count = api.read_frames(file, raw, info.frames);
	(void)api.close_file(file);
	status = count > 0 && count <= info.frames ? convert(frames, frame_count, raw, (size_t)count,
							 (unsigned)info.channels, (unsigned)info.samplerate)
	                                           : IO_ERROR_INVALID_FORMAT;
	free(raw);
	return status;
}

int
st_audio_file_decode_memory(int16_t **frames, size_t *frame_count, const void *data, size_t size)
{
	struct audio_source source = {.memory = data, .length = (sf_count_t)size};

	if (frames == NULL || frame_count == NULL || data == NULL || size > INT64_MAX)
		return IO_ERROR_INVALID_ARGUMENT;
	return decode(frames, frame_count, &source, NULL, NULL);
}

static int
decode_stream(int16_t **frames, size_t *frame_count, FILE *stream, int (*emit)(void *, const int16_t *, size_t),
    void *context)
{
	struct audio_source source = {.stream = stream};
	int64_t             size;
	int                 status;

	if (stream == NULL || (!emit && (!frames || !frame_count)))
		return IO_ERROR_INVALID_ARGUMENT;
	if (!st_audio_file_available())
		return IO_ERROR_NOT_SUPPORTED;
	status = fs_stream_seek(stream, 0);
	if (status != 0)
		return status;
	size = fs_stream_size(stream);
	if (size < 0)
		return (int)size;
	source.length = size;
	return decode(frames, frame_count, &source, emit, context);
}

int
st_audio_file_decode_stream(int16_t **frames, size_t *frame_count, FILE *stream)
{
	return decode_stream(frames, frame_count, stream, NULL, NULL);
}

int
st_audio_file_decode_blocks(FILE *stream, int (*emit)(void *, const int16_t *, size_t), void *context)
{
	return decode_stream(NULL, NULL, stream, emit, context);
}
#else
int
st_audio_file_decode_blocks(FILE *stream, int (*emit)(void *, const int16_t *, size_t), void *context)
{
	(void)context;
	return !stream || !emit ? IO_ERROR_INVALID_ARGUMENT : IO_ERROR_NOT_SUPPORTED;
}

bool
st_audio_file_available(void)
{
	return false;
}

bool
st_audio_file_format_available(uint32_t major, uint32_t subtype)
{
	(void)major;
	(void)subtype;
	return false;
}

int
st_audio_file_decode_memory(int16_t **frames, size_t *frame_count, const void *data, size_t size)
{
	(void)size;
	return frames == NULL || frame_count == NULL || data == NULL ? IO_ERROR_INVALID_ARGUMENT
	                                                             : IO_ERROR_NOT_SUPPORTED;
}

int
st_audio_file_decode_stream(int16_t **frames, size_t *frame_count, FILE *stream)
{
	return frames == NULL || frame_count == NULL || stream == NULL ? IO_ERROR_INVALID_ARGUMENT
	                                                               : IO_ERROR_NOT_SUPPORTED;
}
#endif
