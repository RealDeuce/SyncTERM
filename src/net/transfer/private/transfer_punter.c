/* Punter C1 and the CCGMS Multi-Punter batch envelope. */
/* Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause */
#include "st_codepage.h"
#include "st_utf8.h"
#include "string_util.h"
#include "transfer_internal.h"

enum {
	HEADER     = 7,
	PAYLOAD    = 248,
	NAME_BYTES = 16,
	RETRIES    = 10,
	TOKEN_MS   = 2000
};

enum token {
	GOOD        = 1,
	BAD         = 2,
	ACKNOWLEDGE = 4,
	SEND_BLOCK  = 8,
	SYNC        = 16
};

static const struct {
	enum token id;
	char       text[4];
} tokens[] = {
    {GOOD,        "GOO"},
    {BAD,         "BAD"},
    {ACKNOWLEDGE, "ACK"},
    {SEND_BLOCK,  "S/B"},
    {SYNC,        "SYN"}
};

static void
phase(st_transfer_t *t, const char *name, int64_t offset)
{
	strlcpy(t->detail, name, sizeof(t->detail));
	st_transfer_progress(t, offset, t->current_size);
}

static int
read_byte(st_transfer_t *t, unsigned timeout)
{
	int value = st_transfer_recv_ms(t, timeout);
	if (value >= 0)
		return value;
	return st_transfer_connected(t) ? IO_ERROR_TIMED_OUT : IO_ERROR_NOT_CONNECTED;
}

/* Search across byte boundaries. Line noise must not extend a handshake forever. */
static int
wait_token(st_transfer_t *t, unsigned allowed)
{
	struct st_deadline deadline;
	int                status    = st_deadline_start(&deadline, TOKEN_MS);
	uint8_t            window[3] = {0};
	while (status == 0) {
		int64_t remaining;
		status = st_deadline_remaining_ms(&deadline, &remaining);
		if (status != 0 || remaining == 0)
			break;
		int byte = read_byte(t, (unsigned)remaining);
		if (byte < 0)
			return byte;
		window[0] = window[1];
		window[1] = window[2];
		window[2] = (uint8_t)byte;
		for (size_t i = 0; i < sizeof(tokens) / sizeof(tokens[0]); ++i)
			if ((allowed & tokens[i].id) && memcmp(window, tokens[i].text, 3) == 0)
				return tokens[i].id;
	}
	return status ? status : IO_ERROR_TIMED_OUT;
}

static int
exchange(st_transfer_t *t, const char *send, unsigned expect)
{
	for (unsigned i = 0; i < RETRIES; ++i) {
		int status = send ? st_transfer_send_bytes(t, send, 3, TOKEN_MS) : 0;
		if (status != 0)
			return status;
		status = wait_token(t, expect);
		if (status != IO_ERROR_TIMED_OUT)
			return status;
		st_transfer_log_message(t, LOG_WARNING, "%s: handshake timeout (%u/%u)", t->detail, i + 1,
		    RETRIES);
	}
	return IO_ERROR_TIMED_OUT;
}

static void
checksums(const uint8_t *block, size_t size, uint8_t result[4])
{
	uint16_t sum = 0, cyclic = 0;
	for (size_t i = 4; i < size; ++i) {
		sum += block[i];
		cyclic ^= block[i];
		cyclic = (uint16_t)((cyclic << 1) | (cyclic >> 15));
	}
	result[0] = (uint8_t)sum;
	result[1] = (uint8_t)(sum >> 8);
	result[2] = (uint8_t)cyclic;
	result[3] = (uint8_t)(cyclic >> 8);
}

static int
send_block(st_transfer_t *t, uint8_t *block, size_t size, unsigned number, uint8_t following)
{
	block[4] = following;
	block[5] = (uint8_t)number;
	block[6] = (uint8_t)(number >> 8);
	checksums(block, size, block);
	for (unsigned i = 0; i < RETRIES; ++i) {
		int status = exchange(t, "ACK", SEND_BLOCK);
		if (status < 0)
			return status;
		status = st_transfer_send_bytes(t, block, size, 10000);
		if (status != 0)
			return status;
		status = exchange(t, NULL, GOOD | BAD | SEND_BLOCK);
		if (status == GOOD)
			return 0;
		if (status > 0)
			st_transfer_log_message(t, LOG_WARNING, "%s: peer requested block %u again (%s)",
			    t->detail, number, status == BAD ? "BAD" : "S/B");
		if (status < 0)
			return status;
	}
	return IO_ERROR_PROTOCOL;
}

/* Leave early GOO tokens queued while the Commodore peer changes phase. */
static int
settle(st_transfer_t *t, unsigned ms)
{
	struct timespec deadline;
	int             status = st_time_utc_deadline_after_ms(&deadline, ms);
	if (status != 0)
		return status;
	(void)st_mutex_lock(&t->mutex);
	while (!t->abort && !t->eof) {
		int wait = st_condition_timedwait(&t->changed, &t->mutex, &deadline);
		if (wait == ST_THREAD_TIMED_OUT)
			break;
		if (wait != ST_THREAD_SUCCESS) {
			status = IO_ERROR_IO;
			break;
		}
	}
	if (t->eof || t->abort)
		status = IO_ERROR_NOT_CONNECTED;
	(void)st_mutex_unlock(&t->mutex);
	return status;
}

static int
end_send_phase(st_transfer_t *t)
{
	int status = exchange(t, "ACK", SEND_BLOCK);
	if (status > 0)
		status = exchange(t, "SYN", SYNC);
	if (status < 0)
		return status;
	/* CCGMS sends this token three times. Some receivers wait for all
	 * three, while others are already waiting for the next phase. */
	for (unsigned i = 0; i < 3; ++i) {
		if (i != 0 && (status = settle(t, 1000)) != 0)
			return status;
		status = st_transfer_send_bytes(t, "S/B", 3, TOKEN_MS);
		if (status != 0)
			return status;
	}
	return 0;
}

static size_t
next_payload(int64_t remaining)
{
	return remaining > PAYLOAD ? PAYLOAD : (size_t)remaining;
}

static int
send_file(st_transfer_t *t, FILE *file, uint8_t type, int64_t length)
{
	uint8_t block[255];
	st_transfer_log_message(t, LOG_INFO, "Sending %s (%s)", t->current_name, type == 2 ? "SEQ" : "PRG");
	phase(t, "File type", 0);
	int status = exchange(t, "GOO", GOOD);
	if (status < 0)
		return status;
	block[HEADER] = type;
	status        = send_block(t, block, HEADER + 1, 0xffff, 4);
	if (status == 0) {
		phase(t, "File type handshake", 0);
		status = end_send_phase(t);
	}
	if (status != 0)
		return status;
	phase(t, "Block zero", 0);
	status = exchange(t, NULL, GOOD);
	if (status < 0)
		return status;
	int64_t left = length;
	status       = send_block(t, block, HEADER, 0, (uint8_t)(HEADER + next_payload(left)));
	if (status == 0)
		phase(t, "Data blocks", 0);
	for (unsigned number = 1; status == 0; ++number) {
		size_t size = next_payload(left);
		if (fread(block + HEADER, 1, size, file) != size)
			return IO_ERROR_IO;
		left -= (int64_t)size;
		unsigned index = left ? number : (0xff00 | (number & 0xff));
		status = send_block(t, block, HEADER + size, index, (uint8_t)(HEADER + next_payload(left)));
		if (status == 0) {
			t->block_number = number;
			t->block_size   = (unsigned)(HEADER + size);
			st_transfer_progress(t, length - left, length);
		}
		if (left == 0)
			break;
	}
	if (status != 0)
		return status;
	phase(t, "Final handshake", length);
	return end_send_phase(t);
}

/* A lost block request makes the sender repeat ACK. An ACK prefix can
 * also be valid binary data, so classify it as a token only on timeout. */
static int
read_block(st_transfer_t *t, uint8_t *block, size_t size)
{
	for (unsigned attempt = 0; attempt < RETRIES; ++attempt) {
		int status = st_transfer_send_bytes(t, "S/B", 3, TOKEN_MS);
		if (status != 0)
			return status;
		size_t got = 0;
		while (got < size) {
			int byte = read_byte(t, TOKEN_MS);
			if (byte == IO_ERROR_TIMED_OUT)
				break;
			if (byte < 0)
				return byte;
			block[got++] = (uint8_t)byte;
		}
		if (got == size)
			return 0;
		if (got != 0 && (got != 3 || memcmp(block, "ACK", 3) != 0)) {
			st_transfer_log_message(t, LOG_WARNING, "%s: received %zu of %zu bytes", t->detail, got,
			    size);
			return IO_ERROR_INVALID_FORMAT;
		}
		st_transfer_log_message(t, LOG_WARNING, "%s: %s, repeating S/B", t->detail,
		    got == 0 ? "block timeout" : "repeated ACK");
	}
	return IO_ERROR_TIMED_OUT;
}

/* A block's length comes from the preceding accepted block, even on a retry. */
static int
receive_block(st_transfer_t *t, uint8_t block[255], size_t size, unsigned number, bool allow_final)
{
	for (unsigned attempt = 0; attempt < RETRIES; ++attempt) {
		int status = exchange(t, attempt == 0 ? "GOO" : "BAD", ACKNOWLEDGE);
		if (status < 0)
			return status;
		status = read_block(t, block, size);
		if (status == IO_ERROR_INVALID_FORMAT)
			continue;
		if (status != 0)
			return status;
		uint8_t expected[4];
		checksums(block, size, expected);
		unsigned index = block[5] | ((unsigned)block[6] << 8);
		bool     final = block[6] == 0xff;
		if (memcmp(block, expected, 4) != 0)
			st_transfer_log_message(t, LOG_WARNING, "%s: checksum mismatch on block %u", t->detail,
			    number);
		else if (final ? allow_final : index == number && block[4] >= HEADER)
			return 0;
		else
			st_transfer_log_message(t, LOG_WARNING,
			    "%s: invalid header for block %u (index %u, next size %u)", t->detail, number, index,
			    block[4]);
	}
	return IO_ERROR_PROTOCOL;
}

static int
end_receive_phase(st_transfer_t *t)
{
	int status = exchange(t, "GOO", ACKNOWLEDGE);
	if (status > 0)
		status = exchange(t, "S/B", SYNC);
	if (status > 0)
		status = exchange(t, "SYN", SEND_BLOCK);
	return status < 0 ? status : 0;
}

/* Original senders repeat the final S/B twice about a second apart. Peek so
 * even a fragmented terminal suffix starting with S or S/ stays in order. */
static void
consume_end_repeats(st_transfer_t *t)
{
	for (unsigned repeat = 0; repeat < 2; ++repeat) {
		struct timespec deadline;
		if (st_time_utc_deadline_after_ms(&deadline, TOKEN_MS) != 0)
			return;
		(void)st_mutex_lock(&t->mutex);
		size_t matched = 0;
		while (matched < 3) {
			if (matched < t->input_size) {
				if (t->input[(t->input_head + matched) % sizeof(t->input)] != "S/B"[matched])
					break;
				++matched;
			}
			else if (t->abort || t->eof
				 || st_condition_timedwait(&t->changed, &t->mutex, &deadline) != ST_THREAD_SUCCESS)
				break;
		}
		if (matched == 3) {
			t->input_head = (t->input_head + 3) % sizeof(t->input);
			t->input_size -= 3;
		}
		(void)st_mutex_unlock(&t->mutex);
		if (matched != 3)
			break;
	}
}

static int
receive_file(st_transfer_t *t, const char *name)
{
	uint8_t block[255];
	st_transfer_begin_file(t, name, 0);
	phase(t, "File type", 0);
	int status = receive_block(t, block, 8, 0xffff, true);
	if (status != 0)
		return status;
	if (block[HEADER] == 1 || block[HEADER] == 2)
		st_transfer_log_message(t, LOG_INFO, "Receiving %s (%s)", name, block[HEADER] == 2 ? "SEQ" : "PRG");
	else
		st_transfer_log_message(t, LOG_INFO, "Receiving %s (file type %u)", name, block[HEADER]);
	phase(t, "File type handshake", 0);
	status = end_receive_phase(t);
	if (status != 0)
		return status;
	char *path = NULL;
	FILE *file = NULL;
	status     = st_transfer_destination(t, name, &path, false);
	if (status < 0)
		return status;
	bool skip = status == 1;
	if (!skip && !t->config.discard) {
		status = fs_open(&file, path, "wb");
		if (status != 0) {
			free(path);
			return status;
		}
	}
	strlcpy(t->current_name, path ? path_basename(path) : name, sizeof(t->current_name));
	phase(t, "Block zero", 0);
	status           = skip ? 0 : st_transfer_received(t, ST_TRANSFER_RECEIVE_BEGIN, NULL, 0, false);
	int64_t received = 0;
	size_t  size     = HEADER;
	for (unsigned number = 0; status == 0; ++number) {
		status = receive_block(t, block, size, number, number != 0);
		if (status != 0)
			break;
		size_t count = size - HEADER;
		if (file && fwrite(block + HEADER, 1, count, file) != count) {
			status = IO_ERROR_IO;
			break;
		}
		if (count && !skip)
			status = st_transfer_received(t, ST_TRANSFER_RECEIVE_DATA, block + HEADER, count, false);
		received += (int64_t)count;
		t->block_number = number;
		t->block_size   = (unsigned)size;
		phase(t, "Data blocks", received);
		if (block[6] == 0xff)
			break;
		size = block[4];
	}
	bool opened = file != NULL;
	if (opened && fclose(file) != 0 && status == 0)
		status = IO_ERROR_IO;
	if (status == 0) {
		phase(t, "Final handshake", received);
		status = end_receive_phase(t);
	}
	if (status == 0) {
		consume_end_repeats(t);
		const bool batch = t->config.protocol == ST_TRANSFER_MULTI_PUNTER;
		phase(t, batch ? "Waiting for batch filename" : "File received", received);
	}
	else if (opened && (received == 0 || t->config.remove_incomplete))
		(void)fs_remove_file(path);
	if (!skip) {
		int event = st_transfer_received(t, ST_TRANSFER_RECEIVE_END, NULL, 0, status == 0);
		if (status == 0)
			status = event;
	}
	free(path);
	return status;
}

static uint8_t
file_type(const char *name, size_t *length)
{
	const char *ext = strrchr(name, '.');
	bool        seq = ext && ascii_case_compare(ext, ".seq") == 0;
	if (length != NULL)
		*length =
		    seq || (ext && ascii_case_compare(ext, ".prg") == 0) ? (size_t)(ext - name) : strlen(name);
	return seq ? 2 : 1;
}

static int
batch_header(const char *name, uint8_t header[35], size_t *length)
{
	size_t  bytes;
	uint8_t type = file_type(name, &bytes);
	size_t  n    = 16;
	memset(header, 9, n);
	if (bytes == 0)
		return IO_ERROR_INVALID_ARGUMENT;
	while (bytes) {
		uint32_t scalar;
		size_t   used;
		if (n == 16 + NAME_BYTES)
			return IO_ERROR_NAME_TOO_LONG;
		if (st_utf8_decode_one(&scalar, &used, name, bytes) != 0)
			return IO_ERROR_INVALID_ENCODING;
		if (scalar < 128)
			scalar = ascii_to_upper((uint8_t)scalar);
		if (!st_codepage_from_unicode(&header[n], ST_CODEPAGE_PETSCII_UPPER, scalar) || scalar < 32
		    || (scalar < 128 && strchr("/\\:,*?\"", (int)scalar)))
			return IO_ERROR_INVALID_ARGUMENT;
		++n;
		name += used;
		bytes -= used;
	}
	header[n++] = ',';
	header[n++] = type == 2 ? 'S' : 'P';
	header[n++] = '\r';
	*length     = n;
	return 0;
}

static int
upload(st_transfer_t *t, bool batch)
{
	uint8_t header[35];
	size_t  length = 0;
	for (size_t i = 0; i < t->file_count; ++i) {
		struct fs_info info;
		int            status = fs_get_info(&info, t->paths[i]);
		if (status == 0 && info.kind != FS_ENTRY_FILE)
			status = IO_ERROR_INVALID_ARGUMENT;
		/* Normal blocks have high bytes 00..FE. The last uses FF. */
		if (status == 0 && info.size > UINT64_C(0xff00) * PAYLOAD)
			status = IO_ERROR_OUT_OF_RANGE;
		if (status != 0) {
			st_transfer_log_message(t, LOG_ERR, "Cannot send %s (%d)", t->paths[i], status);
			return status;
		}
		if (batch) {
			status = batch_header(path_basename(t->paths[i]), header, &length);
			if (status != 0) {
				st_transfer_log_message(t, LOG_ERR,
				    "%s needs a valid Commodore filename of 1 to 16 PETSCII bytes", t->paths[i]);
				return status;
			}
		}
	}
	for (size_t i = 0; i < t->file_count; ++i) {
		FILE       *file   = NULL;
		const char *name   = path_basename(t->paths[i]);
		int         status = fs_open(&file, t->paths[i], "rb");
		if (status != 0)
			return status;
		int64_t size = fs_stream_size(file);
		if (size < 0 || size > INT64_C(0xff00) * PAYLOAD)
			status = IO_ERROR_OUT_OF_RANGE;
		t->file_number = i + 1;
		st_transfer_begin_file(t, name, size);
		if (batch && status == 0) {
			phase(t, "Batch filename", 0);
			status = batch_header(name, header, &length);
			if (status == 0)
				status = st_transfer_send_bytes(t, header, length, TOKEN_MS);
		}
		if (status == 0)
			status = send_file(t, file, file_type(name, NULL), size);
		if (fclose(file) != 0 && status == 0)
			status = IO_ERROR_IO;
		if (status != 0)
			return status;
		phase(t, "File sent", size);
		if (batch) {
			/* Give a Commodore receiver time to close its disk file and
			 * re-enter its batch-header loop before the unacknowledged header. */
			status = settle(t, 2000);
			if (status != 0)
				return status;
		}
	}
	if (!batch)
		return 0;
	memset(header, 9, 16);
	memset(header + 16, 4, 16);
	header[32] = '\r';
	return st_transfer_send_bytes(t, header, 33, TOKEN_MS);
}

static bool
valid_destination_name(const char *name)
{
	if (!path_untrusted_component_valid(name))
		return false;
	size_t stem = strcspn(name, ".");
	while (stem && name[stem - 1] == ' ')
		--stem;
	const char *const devices[] = {"CON", "PRN", "AUX", "NUL", "CONIN$", "CONOUT$"};
	for (size_t i = 0; i < sizeof(devices) / sizeof(devices[0]); ++i)
		if (ascii_case_span_equal(name, stem, devices[i]))
			return false;
	return !(stem == 4 && ascii_is_digit((unsigned char)name[3])
		 && (ascii_case_ncompare(name, "COM", 3) == 0 || ascii_case_ncompare(name, "LPT", 3) == 0));
}

static int
receive_header(st_transfer_t *t, bool intro_seen, char name[NAME_BYTES * 4 + 5])
{
	for (unsigned i = intro_seen ? 16 : 0; i < 16; ++i) {
		int byte = read_byte(t, i == 0 ? 30000 : TOKEN_MS);
		if (byte != 9)
			return byte < 0 ? byte : IO_ERROR_PROTOCOL;
	}
	uint8_t header[NAME_BYTES + 2];
	size_t  n = 0;
	for (;;) {
		int byte = read_byte(t, TOKEN_MS);
		if (byte < 0)
			return byte;
		if (byte == '\r')
			break;
		if (n == sizeof(header))
			return IO_ERROR_PROTOCOL;
		header[n++] = (uint8_t)byte;
	}
	if (n == 16) {
		size_t i = 0;
		while (i < n && header[i] == 4)
			++i;
		if (i == n)
			return 1;
	}
	if (n < 3 || header[n - 2] != ',' || (header[n - 1] != 'P' && header[n - 1] != 'S'))
		return IO_ERROR_PROTOCOL;
	size_t out = 0;
	for (size_t i = 0; i < n - 2; ++i) {
		uint32_t scalar = st_codepage_to_unicode(ST_CODEPAGE_PETSCII_UPPER, header[i], false);
		if (scalar == 0xfffd || scalar < 32 || (scalar < 128 && strchr("/\\:*?\"<>|", (int)scalar)))
			return IO_ERROR_INVALID_ARGUMENT;
		ptrdiff_t used = st_utf8_encode_one(name + out, 4, scalar);
		if (used < 0)
			return (int)used;
		out += (size_t)used;
	}
	name[out] = 0;
	if (!valid_destination_name(name))
		return IO_ERROR_INVALID_ARGUMENT;
	strcpy(name + out, header[n - 1] == 'P' ? ".prg" : ".seq");
	return 0;
}

int
st_transfer_run_punter(st_transfer_t *t)
{
	bool batch = t->config.protocol == ST_TRANSFER_MULTI_PUNTER;
	if (t->config.upload)
		return upload(t, batch);
	if (!batch)
		return receive_file(t, t->filename);
	phase(t, "Waiting for batch filename", 0);
	bool seen = t->config.punter_intro_seen;
	for (;;) {
		char name[NAME_BYTES * 4 + 5];
		int  status = receive_header(t, seen, name);
		if (status != 0)
			return status == 1 ? 0 : status;
		status = receive_file(t, name);
		if (status != 0)
			return status;
		seen = false;
		++t->file_number;
	}
}
