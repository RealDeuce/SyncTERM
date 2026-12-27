/* Kermit file transactions only. There is no remote command interpreter. */
/* Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause */
#include "kermit.h"
#include "st_codepage.h"
#include "st_utf8.h"
#include "value_convert_time.h"

struct text_codec {
	enum st_kermit_mode    local, wire;
	struct st_utf8_decoder decoder;
	bool                   cr;
};

/* The wire uses US-ASCII or ISO registration 190. CP437 is a local
 * file encoding. Preserve controls, including CP437's C0 range. */
static int
convert(struct text_codec *c, bool sending, uint8_t byte, uint8_t *out)
{
	enum st_kermit_mode from   = sending ? c->local : c->wire;
	enum st_kermit_mode to     = sending ? c->wire : c->local;
	uint32_t            scalar = byte;
	if (from == ST_KERMIT_UTF8) {
		struct st_utf8_decode_event event;
		size_t                      used;
		if (st_utf8_decoder_feed(&c->decoder, &byte, 1, &used, &event) != 0
		    || event.kind == ST_UTF8_DECODE_EVENT_MALFORMED)
			return IO_ERROR_INVALID_ENCODING;
		if (event.kind == ST_UTF8_DECODE_EVENT_NONE)
			return 0;
		scalar = event.data.scalar;
	}
	else if (from == ST_KERMIT_CP437 && byte >= 128)
		scalar = st_codepage_to_unicode(ST_CODEPAGE_CP437, byte, false);
	else if (from == ST_KERMIT_ASCII && byte >= 128)
		return IO_ERROR_INVALID_ENCODING;

	int n = 0;
	if (sending) {
		if (scalar == '\n' && !c->cr)
			out[n++] = '\r';
		c->cr = scalar == '\r';
	}
	else {
		if (c->cr && scalar != '\n')
			out[n++] = '\r';
		c->cr = scalar == '\r';
		if (c->cr)
			return n;
	}
	if (scalar < 128)
		out[n++] = (uint8_t)scalar;
	else if (to == ST_KERMIT_UTF8) {
		ptrdiff_t size = st_utf8_encode_one((char *)out + n, 4, scalar);
		if (size < 0)
			return IO_ERROR_INVALID_ENCODING;
		n += (int)size;
	}
	else if (to == ST_KERMIT_CP437 && st_codepage_from_unicode(out + n, ST_CODEPAGE_CP437, scalar))
		++n;
	else
		return IO_ERROR_INVALID_ENCODING;
	return n;
}

static int
decimal(const uint8_t *data, size_t size, int64_t *number)
{
	int64_t value = 0;
	if (size == 0)
		return IO_ERROR_INVALID_FORMAT;
	for (size_t i = 0; i < size; ++i) {
		int digit = data[i] - '0';
		if (digit < 0 || digit > 9 || value > (INT64_MAX - digit) / 10)
			return IO_ERROR_INVALID_FORMAT;
		value = 10 * value + digit;
	}
	*number = value;
	return 0;
}

static size_t
number_field(uint8_t *data, int64_t number)
{
	data[0] = '1';
	int n   = snprintf((char *)data + 2, 21, "%" PRId64, number);
	data[1] = (uint8_t)(32 + n);
	return (size_t)n + 2;
}

static void
begin_file(struct kermit *k, const char *name, int64_t size, int64_t offset)
{
	st_transfer_t *t = k->t;
	st_transfer_begin_file(t, name, size);
	t->resume_offset = offset;
	t->block_size    = (unsigned)k->limit;
	t->crc_bits      = k->check == '3' ? 16 : 0;
	if (k->stream)
		strlcpy(t->detail, "Kermit streaming", sizeof(t->detail));
	else
		snprintf(t->detail, sizeof(t->detail), "Kermit, window %u", k->window);
	st_transfer_progress(t, offset, size);
}

/* Retain a complete encoded unit when the packet boundary cuts through
 * a run. Read-ahead is bounded independently of the file size. */
struct source {
	FILE             *file;
	struct text_codec codec;
	int64_t           offset;
	uint8_t           buffer[4096];
	size_t            pos, size;
	bool              eof;
};

static int
fill_source(struct source *s)
{
	s->pos = s->size = 0;
	if (!s->codec.local) {
		s->size = fread(s->buffer, 1, sizeof(s->buffer), s->file);
		s->offset += (int64_t)s->size;
	}
	else {
		while (s->size + 5 <= sizeof(s->buffer)) {
			int ch = fgetc(s->file);
			if (ch == EOF)
				break;
			++s->offset;
			int n = convert(&s->codec, true, (uint8_t)ch, s->buffer + s->size);
			if (n < 0)
				return n;
			s->size += (size_t)n;
		}
	}
	if (ferror(s->file))
		return IO_ERROR_IO;
	if (feof(s->file)) {
		s->eof = true;
		if (st_utf8_decoder_incomplete(&s->codec.decoder))
			return IO_ERROR_INVALID_ENCODING;
	}
	return 0;
}

static int
encode_data(struct kermit *k, struct source *s, struct km_slot *slot)
{
	struct km_packet *p = &slot->packet;
	p->type             = 'D';
	p->size             = 0;
	while (p->size < k->limit) {
		if (s->pos == s->size) {
			if (s->eof)
				break;
			int rc = fill_source(s);
			if (rc)
				return rc;
			if (!s->size)
				break;
		}
		uint8_t  value = s->buffer[s->pos];
		unsigned run   = 1;
		if (k->repeat)
			while (run < 94 && s->pos + run < s->size && s->buffer[s->pos + run] == value)
				++run;
		if (run < 3)
			run = 1;
		uint8_t encoded[10];
		bool    shifted = k->shifted;
		size_t  n       = km_encode(k, encoded, value, run);
		if (p->size + n > k->limit) {
			k->shifted = shifted;
			if (!p->size)
				return IO_ERROR_OUT_OF_RANGE;
			break;
		}
		memcpy(p->data + p->size, encoded, n);
		p->size += n;
		s->pos += run;
	}
	slot->offset = s->offset;
	if (!s->codec.local)
		slot->offset -= (int64_t)(s->size - s->pos);
	return 0;
}

static int
send_data(struct kermit *k, struct source *s, uint8_t *interrupt)
{
	unsigned pending = 0, ignored = 0;
	uint8_t  base     = k->seq;
	bool     finished = false;
	while (!finished || pending) {
		if (st_transfer_cancelled(k->t))
			return IO_ERROR_CANCELLED;
		if (!finished && pending < k->window
		    && (!(pending || k->stream) || !st_transfer_waiting(k->t, 0))) {
			struct km_slot *slot = &k->slots[k->seq % KM_WINDOW];
			int             rc   = encode_data(k, s, slot);
			if (rc)
				return rc;
			if (!slot->packet.size) {
				finished = true;
				continue;
			}
			slot->packet.seq = k->seq;
			slot->acked      = false;
			slot->retries    = 0;
			if ((rc = km_send(k, &slot->packet)) != 0)
				return rc;
			k->seq = km_next(k->seq);
			if (k->stream) {
				++k->t->block_number;
				st_transfer_progress(k->t, slot->offset, k->t->current_size);
			}
			else
				++pending;
			continue;
		}

		int               rc = km_read(k);
		struct km_packet *a  = &k->input;
		if (rc != 0 && rc != IO_ERROR_TIMED_OUT && rc != IO_ERROR_INVALID_FORMAT)
			return rc;
		if (rc == 0 && a->type == 'Y' && (k->stream || ((a->seq - base) & 63u) < pending) && a->size
		    && (a->data[0] == 'X' || a->data[0] == 'Z')) {
			*interrupt = a->data[0];
			finished   = true;
		}
		if (k->stream) {
			if (rc || a->type != 'Y')
				return IO_ERROR_PROTOCOL;
			continue;
		}
		uint8_t seq      = rc ? base : a->seq;
		bool    implicit = !rc && a->type == 'N' && pending == 1 && seq == k->seq;
		if (implicit)
			seq = base;
		if (((seq - base) & 63u) >= pending || (!rc && a->type != 'Y' && a->type != 'N')) {
			if (++ignored > KM_RETRIES)
				return IO_ERROR_PROTOCOL;
			continue;
		}
		struct km_slot *slot = &k->slots[seq % KM_WINDOW];
		if (rc || (a->type == 'N' && !implicit)) {
			if (++slot->retries > KM_RETRIES)
				return IO_ERROR_TIMED_OUT;
			if ((rc = km_send(k, &slot->packet)) != 0)
				return rc;
			continue;
		}
		if (slot->acked) {
			if (++ignored > KM_RETRIES)
				return IO_ERROR_PROTOCOL;
			continue;
		}
		ignored     = 0;
		slot->acked = true;
		while (pending && k->slots[base % KM_WINDOW].acked) {
			++k->t->block_number;
			st_transfer_progress(k->t, k->slots[base % KM_WINDOW].offset, k->t->current_size);
			base = km_next(base);
			--pending;
		}
	}
	return 0;
}

static int
send_attributes(struct kermit *k, const struct fs_info *info, struct source *s, uint8_t *interrupt)
{
	bool resume = k->t->config.kermit_mode == ST_KERMIT_RESUME;
	if (resume && (!(k->caps & KM_RESEND) || !(k->caps & KM_ATTR)))
		return IO_ERROR_NOT_SUPPORTED;
	if (!(k->caps & KM_ATTR))
		return 0;
	struct km_packet *p = &k->reply;
	p->type             = 'A';
	const char *type    = !s->codec.local                    ? "\"\"B8"
	                      : s->codec.wire == ST_KERMIT_ASCII ? "\"#AMJ*!A"
	                                                         : "\"#AMJ*%CI190";
	p->size             = strlen(type);
	memcpy(p->data, type, p->size);
	if (resume) {
		memcpy(p->data + p->size, "+!R", 3);
		p->size += 3;
	}
	if (p->size > k->limit)
		return IO_ERROR_NOT_SUPPORTED;
	size_t count = number_field(p->data + p->size, (int64_t)info->size);
	if (p->size + count <= k->limit)
		p->size += count;
	struct tm local;
	if (p->size + 19 <= k->limit && value_convert_localtime((time_t)info->modified_time, &local)) {
		uint8_t *date = p->data + p->size;
		date[0]       = '#';
		date[1]       = 49;
		if (strftime((char *)date + 2, 18, "%Y%m%d %H:%M:%S", &local) == 17)
			p->size += 19;
	}
	if (p->size + 2 <= k->limit) {
		memcpy(p->data + p->size, "@ ", 2);
		p->size += 2;
	}
	int rc = km_request(k, p);
	if (rc)
		return rc;
	struct km_packet *a = &k->input;
	if (a->size && a->data[0] == 'N') {
		*interrupt = 'X';
		st_transfer_log_message(k->t, LOG_WARNING, "Kermit peer refused file attributes");
		return 0;
	}
	if (!resume)
		return 0;
	if (a->size < 3 || a->data[0] != '1' || a->data[1] != a->size + 30
	    || decimal(a->data + 2, a->size - 2, &s->offset) || (uint64_t)s->offset > info->size)
		return IO_ERROR_PROTOCOL;
	return fs_stream_seek(s->file, s->offset);
}

static int
send_file(struct kermit *k, FILE *file, const char *name, uint8_t *interrupt)
{
	struct fs_info info;
	int            rc = fs_get_stream_info(&info, file);
	if (rc)
		return rc;
	if (info.kind != FS_ENTRY_FILE || info.size > INT64_MAX)
		return IO_ERROR_INVALID_ARGUMENT;
	struct km_packet *p = &k->reply;
	p->type             = 'F';
	p->size             = 0;
	k->shifted          = false;
	for (const uint8_t *ch = (const uint8_t *)name; *ch; ++ch) {
		uint8_t encoded[10];
		size_t  count = km_encode(k, encoded, *ch, 1);
		if (p->size + count > k->limit)
			return IO_ERROR_NAME_TOO_LONG;
		memcpy(p->data + p->size, encoded, count);
		p->size += count;
	}
	if ((rc = km_request(k, p)) != 0)
		return rc;
	struct source s = {.file = file};
	if (km_text_mode(k->t->config.kermit_mode)) {
		s.codec.local = k->t->config.kermit_mode;
		s.codec.wire  = s.codec.local == ST_KERMIT_ASCII ? ST_KERMIT_ASCII : ST_KERMIT_UTF8;
	}
	if ((rc = send_attributes(k, &info, &s, interrupt)) != 0)
		return rc;
	begin_file(k, name, (int64_t)info.size, s.offset);
	if (!*interrupt && (rc = send_data(k, &s, interrupt)) != 0)
		return rc;
	p->type    = 'Z';
	p->size    = *interrupt ? 1 : 0;
	p->data[0] = 'D';
	return km_request(k, p);
}

static int
upload(struct kermit *k)
{
	struct km_packet *p = &k->reply;
	p->type             = 'S';
	km_offer(k, p);
	int rc = km_request(k, p);
	if (rc || (rc = km_negotiate(k, &k->input)) != 0)
		return rc;
	st_transfer_t *t = k->t;
	for (size_t i = 0; i < t->file_count; ++i) {
		FILE *file = NULL;
		if ((rc = fs_open(&file, t->paths[i], "rb")) != 0)
			return rc;
		t->file_number    = i + 1;
		uint8_t interrupt = 0;
		rc                = send_file(k, file, path_basename(t->paths[i]), &interrupt);
		if (fclose(file) != 0 && !rc)
			rc = IO_ERROR_IO;
		if (rc)
			return rc;
		if (interrupt == 'Z')
			break;
	}
	p->type = 'B';
	p->size = 0;
	return km_request(k, p);
}

struct destination {
	struct kermit    *k;
	char              name[1024], *path;
	size_t            name_size;
	FILE             *file;
	struct text_codec codec;
	bool              text, skip, resume, has_size, attributes_done, discarding;
	time_t            modified;
	int64_t           size, offset, original;
	uint8_t           buffer[4096];
	size_t            used;
};

static int
name_byte(void *context, uint8_t byte, unsigned count)
{
	struct destination *d = context;
	if (byte < 32 || byte == 127 || byte == ':' || byte == '/' || byte == '\\'
	    || count >= sizeof(d->name) - d->name_size)
		return IO_ERROR_INVALID_ARGUMENT;
	memset(d->name + d->name_size, byte, count);
	d->name_size += count;
	return 0;
}

static int
file_header(struct destination *d, const struct km_packet *p)
{
	struct kermit *k = d->k;
	st_transfer_t *t = k->t;
	if (t->config.destination && t->file_number != 1)
		return IO_ERROR_PROTOCOL;
	k->shifted = false;
	int rc     = km_decode(k, p, name_byte, d);
	if (rc || !path_untrusted_component_valid(d->name))
		return IO_ERROR_INVALID_ARGUMENT;
	for (size_t pos = 0; pos < d->name_size;) {
		uint32_t scalar;
		size_t   consumed;
		if (st_utf8_decode_one(&scalar, &consumed, d->name + pos, d->name_size - pos) != 0)
			return IO_ERROR_INVALID_ENCODING;
		pos += consumed;
	}
	if (t->config.destination) {
		/* A RIP request authorizes only its named cache destination. */
		if (!t->filename || !*t->filename
		    || strlcpy(d->name, t->filename, sizeof(d->name)) >= sizeof(d->name))
			return IO_ERROR_INVALID_ARGUMENT;
	}
	k->shifted     = false;
	d->text        = km_text_mode(t->config.kermit_mode);
	d->codec.local = d->text ? t->config.kermit_mode : ST_KERMIT_UTF8;
	d->codec.wire  = !d->text || d->codec.local == ST_KERMIT_ASCII ? ST_KERMIT_ASCII : ST_KERMIT_UTF8;
	return 0;
}

static int
refuse(struct destination *d, uint8_t tag)
{
	d->skip             = true;
	d->k->reply.data[0] = 'N';
	d->k->reply.data[1] = tag;
	d->k->reply.size    = 2;
	st_transfer_log_message(d->k->t, LOG_WARNING, "Kermit refused file attribute %c", tag);
	return 0;
}

enum { RESUME_OVERLAP = 4096 };

static int
resume_offset(struct destination *d)
{
	st_transfer_t *t = d->k->t;
	if (d->text || d->resume || !(d->k->caps & KM_RESEND) || t->config.kermit_mode != ST_KERMIT_RESUME
	    || t->config.destination || t->config.discard || t->config.receive_events)
		return refuse(d, '+');
	int rc = st_transfer_destination(t, d->name, &d->path, true);
	if (rc)
		return rc;
	struct fs_info info;
	rc = fs_get_link_info(&info, d->path);
	if (rc != IO_ERROR_NOT_FOUND) {
		if (rc)
			return rc;
		if (info.kind != FS_ENTRY_FILE || info.size > INT64_MAX
		    || (d->has_size && info.size > (uint64_t)d->size))
			return refuse(d, '+');
		/* RESEND has no prefix checksum. Ask for the tail again and
		 * compare it before allowing any new bytes to be appended. */
		d->original = (int64_t)info.size;
		d->offset   = d->original > RESUME_OVERLAP ? d->original - RESUME_OVERLAP : 0;
	}
	d->resume        = true;
	d->k->reply.size = number_field(d->k->reply.data, d->offset);
	return 0;
}

static time_t
parse_date(const uint8_t *v, size_t size)
{
	if (size != 17 || v[8] != ' ' || v[11] != ':' || v[14] != ':')
		return 0;
	int64_t year, month, day, hour, minute, second;
	if (decimal(v, 4, &year) || decimal(v + 4, 2, &month) || decimal(v + 6, 2, &day)
	    || decimal(v + 9, 2, &hour) || decimal(v + 12, 2, &minute) || decimal(v + 15, 2, &second)
	    || year < 1970 || month < 1 || month > 12 || day < 1 || day > 31 || hour > 23 || minute > 59
	    || second > 59)
		return 0;
	struct tm when = {.tm_year = (int)year - 1900,
	    .tm_mon                = (int)month - 1,
	    .tm_mday               = (int)day,
	    .tm_hour               = (int)hour,
	    .tm_min                = (int)minute,
	    .tm_sec                = (int)second,
	    .tm_isdst              = -1};
	return mktime(&when);
}

static int
attributes(struct destination *d, const struct km_packet *p)
{
	bool binary = d->k->t->config.kermit_mode == ST_KERMIT_BINARY;
	bool resume = false;
	for (size_t pos = 0; pos < p->size;) {
		if (p->size - pos < 2 || p->data[pos + 1] < 32 || p->data[pos + 1] > 126)
			return IO_ERROR_INVALID_FORMAT;
		uint8_t tag = p->data[pos++];
		size_t  n   = p->data[pos++] - 32u;
		if (n > p->size - pos)
			return IO_ERROR_INVALID_FORMAT;
		const uint8_t *v = p->data + pos;
		pos += n;
		switch (tag) {
			case '"':
				if ((n == 1 && *v == 'A') || (n == 3 && !memcmp(v, "AMJ", 3))
				    || (n == 2 && !memcmp(v, "AJ", 2))) {
					if (d->k->t->config.destination || d->resume)
						return refuse(d, tag);
					d->text = !binary;
				}
				else if ((n == 1 && (*v == 'B' || *v == 'I')) || (n == 2 && !memcmp(v, "B8", 2)))
					d->text = false;
				else
					return refuse(d, tag);
				break;
			case '*':
				/* Ignore character sets in binary mode, but still reject
				 * unsupported wire encodings such as hex or compression. */
				if (binary && n > 1 && *v == 'C')
					break;
				if (n == 5 && !memcmp(v, "CI190", 5))
					d->codec.wire = ST_KERMIT_UTF8;
				else if (n == 1 && *v == 'A')
					d->codec.wire = ST_KERMIT_ASCII;
				else
					return refuse(d, tag);
				break;
			case '1':
				if (decimal(v, n, &d->size) || d->size < d->original)
					return refuse(d, tag);
				d->has_size = true;
				break;
			case '#':
				d->modified = parse_date(v, n);
				break;
			case '+':
				if (n == 1 && *v == 'R')
					resume = true;
				else if (n != 1 || *v != 'S')
					return refuse(d, tag);
				break;
			case '@':
				if (n || pos != p->size)
					return IO_ERROR_INVALID_FORMAT;
				d->attributes_done = true;
				break;
			default:
				/* Ownership, paths and permissions are always local policy. */
				break;
		}
	}
	return resume ? resume_offset(d) : 0;
}

static int
open_destination(struct destination *d)
{
	st_transfer_t *t = d->k->t;
	if (d->file || d->discarding || d->skip)
		return 0;
	if (t->config.kermit_mode == ST_KERMIT_RESUME && !d->resume)
		return IO_ERROR_NOT_SUPPORTED;
	if (!d->path) {
		int rc = st_transfer_destination(t, d->name, &d->path, false);
		if (rc < 0)
			return rc;
		if (rc > 0) {
			d->skip = true;
			return 0;
		}
	}
	if (t->config.discard)
		d->discarding = true;
	else {
		int rc = fs_open(&d->file, d->path, d->resume ? "a+b" : "wb");
		if (rc)
			return rc;
		if (d->resume && fs_stream_size(d->file) != d->original) {
			fclose(d->file);
			d->file = NULL;
			return IO_ERROR_CONFLICT;
		}
		if (d->original && (rc = fs_stream_seek(d->file, d->offset)) != 0)
			return rc;
	}
	begin_file(d->k, path_basename(d->path), d->text ? 0 : d->size, d->offset);
	return st_transfer_received(t, ST_TRANSFER_RECEIVE_BEGIN, NULL, 0, false);
}

static int
flush_destination(struct destination *d)
{
	if (!d->used)
		return 0;
	if (INT64_MAX - d->offset < (int64_t)d->used
	    || (!d->text && d->has_size && d->offset + (int64_t)d->used > d->size))
		return IO_ERROR_INVALID_FORMAT;
	if (d->file && fwrite(d->buffer, 1, d->used, d->file) != d->used)
		return IO_ERROR_IO;
	d->offset += (int64_t)d->used;
	int rc  = st_transfer_received(d->k->t, ST_TRANSFER_RECEIVE_DATA, d->buffer, d->used, false);
	d->used = 0;
	return rc;
}

static int
file_byte(void *context, uint8_t byte, unsigned count)
{
	struct destination *d = context;
	while (count && d->offset < d->original) {
		int ch = fgetc(d->file);
		if (ch == EOF && ferror(d->file))
			return IO_ERROR_IO;
		if (ch != byte) {
			st_transfer_log_message(d->k->t, LOG_ERR, "Kermit resume mismatch at byte %" PRId64, d->offset);
			return IO_ERROR_CONFLICT;
		}
		--count;
		if (++d->offset == d->original) {
			/* An update stream needs a seek between reading and writing. */
			if (fs_stream_size(d->file) != d->original)
				return IO_ERROR_CONFLICT;
			int rc = fs_stream_seek(d->file, d->original);
			if (rc)
				return rc;
		}
	}
	if (d->used + count * 5 > sizeof(d->buffer)) {
		int rc = flush_destination(d);
		if (rc)
			return rc;
	}
	if (!d->text) {
		memset(d->buffer + d->used, byte, count);
		d->used += count;
		return 0;
	}
	while (count--) {
		int n = convert(&d->codec, false, byte, d->buffer + d->used);
		if (n < 0)
			return n;
		d->used += (size_t)n;
	}
	return 0;
}

static int
receive_data(struct destination *d, const struct km_packet *p)
{
	int rc = open_destination(d);
	if (rc || d->skip)
		return rc;
	rc = km_decode(d->k, p, file_byte, d);
	if (!rc)
		rc = flush_destination(d);
	if (!rc) {
		st_transfer_t *t = d->k->t;
		++t->block_number;
		st_transfer_progress(t, d->offset, t->current_size);
	}
	return rc;
}

static int
close_destination(struct destination *d, bool discard, int rc)
{
	st_transfer_t *t = d->k->t;
	if (!discard && !rc)
		rc = open_destination(d);
	if (d->file || d->discarding) {
		if (!discard && !rc) {
			if (d->text && st_utf8_decoder_incomplete(&d->codec.decoder))
				rc = IO_ERROR_INVALID_ENCODING;
			if (d->text && d->codec.cr)
				d->buffer[d->used++] = '\r';
			if (!rc)
				rc = flush_destination(d);
			if (!rc && d->offset < d->original) {
				st_transfer_log_message(t, LOG_ERR, "Kermit file ended before resume verification completed");
				rc = IO_ERROR_CONFLICT;
			}
			if (!rc && !d->text && d->has_size && d->offset != d->size)
				rc = IO_ERROR_INVALID_FORMAT;
		}
		if (d->file) {
			if (discard && d->original && d->offset > d->original
			    && fs_stream_truncate(d->file, (uint64_t)d->original) && !rc)
				rc = IO_ERROR_IO;
			if (fclose(d->file) && !rc)
				rc = IO_ERROR_IO;
			if (!d->original && (discard || (rc && (!d->offset || t->config.remove_incomplete))))
				(void)fs_remove_file(d->path);
			else if (!discard && !rc && d->modified > 0)
				(void)fs_set_modified_time(d->path, (int64_t)d->modified);
		}
		int event = st_transfer_received(t, ST_TRANSFER_RECEIVE_END, NULL, 0, !discard && !rc);
		if (!rc)
			rc = event;
	}
	free(d->path);
	*d = (struct destination) {.k = d->k};
	return rc;
}

static int
confirmation(struct kermit *k, uint8_t type, uint8_t seq)
{
	struct km_packet ack = {.type = type, .seq = seq};
	return km_send(k, &ack);
}

/* Selective repeat. Store encoded packets until the gap closes so text,
 * locking shifts and all filesystem effects are applied in sequence. */
static int
next_packet(struct kermit *k, bool data_allowed, bool streaming, bool *acked)
{
	int rc;
	*acked = false;
	for (unsigned tries = 0; tries < KM_RETRIES;) {
		struct km_slot *slot = &k->slots[k->seq % KM_WINDOW];
		if (slot->present && slot->packet.seq == k->seq) {
			k->input      = slot->packet;
			slot->present = false;
			*acked        = true;
			return 0;
		}
		rc = km_read(k);
		if (streaming && rc == IO_ERROR_TIMED_OUT)
			continue;
		++tries;
		if (rc == IO_ERROR_TIMED_OUT || rc == IO_ERROR_INVALID_FORMAT) {
			if (streaming)
				return IO_ERROR_PROTOCOL;
			if ((rc = confirmation(k, 'N', k->seq)) != 0)
				return rc;
			continue;
		}
		if (rc)
			return rc;
		struct km_packet *p     = &k->input;
		unsigned          ahead = (p->seq - k->seq) & 63u;
		if (ahead == 0)
			return 0;
		if (streaming)
			return IO_ERROR_PROTOCOL;
		if (ahead == 63 && k->reply.type == 'Y') {
			/* Repeat the entire last reply, including init or RESEND data. */
			uint8_t method = k->check;
			if (p->type == 'S' && !k->force3)
				k->check = '1';
			rc       = km_send(k, &k->reply);
			k->check = method;
		}
		else if (data_allowed && p->type == 'D' && ahead < k->window) {
			slot          = &k->slots[p->seq % KM_WINDOW];
			slot->packet  = *p;
			slot->present = true;
			rc            = confirmation(k, 'N', k->seq);
			if (!rc)
				rc = confirmation(k, 'Y', p->seq);
		}
		else if (p->type == 'D' && ahead >= 64 - k->window)
			rc = confirmation(k, 'Y', p->seq);
		else
			rc = confirmation(k, 'N', k->seq);
		if (rc)
			return rc;
	}
	return IO_ERROR_TIMED_OUT;
}

static int
download(struct kermit *k)
{
	enum {
		INIT,
		HEADER,
		ATTRIBUTES,
		DATA
	} state                      = INIT;
	struct destination d         = {.k = k};
	bool               streaming = false;
	int                rc;
	for (;;) {
		bool acked;
		rc = next_packet(k, state == ATTRIBUTES || state == DATA, streaming, &acked);
		if (rc)
			break;
		struct km_packet *p = &k->input;
		struct km_packet *a = &k->reply;
		a->seq              = k->seq;
		a->type             = 'Y';
		a->size             = 0;
		if (state == INIT && p->type == 'S') {
			if ((rc = km_negotiate(k, p)) != 0)
				break;
			km_offer(k, a);
			state = HEADER;
		}
		else if (state == HEADER && p->type == 'B')
			return km_send(k, a);
		else if (state == HEADER && p->type == 'F') {
			rc        = file_header(&d, p);
			state     = ATTRIBUTES;
			streaming = k->stream;
		}
		else if (state == ATTRIBUTES && p->type == 'A' && (k->caps & KM_ATTR) && !d.attributes_done)
			rc = attributes(&d, p);
		else if (state >= ATTRIBUTES && p->type == 'D') {
			state = DATA;
			rc    = receive_data(&d, p);
			if (d.skip) {
				a->data[0] = 'X';
				a->size    = 1;
			}
			else if (streaming)
				acked = true;
		}
		else if (state >= ATTRIBUTES && p->type == 'Z') {
			rc = close_destination(&d, p->size && p->data[0] == 'D', 0);
			++k->t->file_number;
			state = HEADER;
		}
		else
			rc = IO_ERROR_PROTOCOL;
		if (rc)
			break;
		uint8_t method = k->check;
		if (p->type == 'S' && !k->force3)
			k->check = '1';
		if (!acked)
			rc = km_send(k, a);
		k->check = method;
		if (rc)
			break;
		k->seq = km_next(k->seq);
	}
	return close_destination(&d, false, rc);
}

int
st_transfer_run_kermit(st_transfer_t *t)
{
	struct kermit *k = calloc(1, sizeof(*k));
	if (!k)
		return IO_ERROR_OUT_OF_MEMORY;
	km_init(k, t);
	strlcpy(t->detail, "Kermit negotiation", sizeof(t->detail));
	st_transfer_progress(t, 0, 0);
	int rc = t->config.upload ? upload(k) : download(k);
	if (rc && !k->peer_error && rc != IO_ERROR_NOT_CONNECTED) {
		struct km_packet *p = &k->reply;
		p->type             = 'E';
		p->seq              = k->seq;
		const char *message = rc == IO_ERROR_CANCELLED ? "Cancelled" : "Transfer failed";
		p->size             = strlen(message);
		memcpy(p->data, message, p->size);
		(void)km_send(k, p);
	}
	free(k);
	return rc;
}
