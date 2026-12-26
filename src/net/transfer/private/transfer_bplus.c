/* CompuServe B Plus file transfer, terminal (responder) side. */
/* Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause */
#include "transfer_internal.h"

enum {
	MAX_BODY         = 2048,
	TIMEOUT_MS       = 10000,
	RETRIES          = 10,
	RECORD_SEPARATOR = 30,
	PACKET           = 256
};

struct bplus {
	st_transfer_t *transfer;
	size_t         block;
	uint8_t        sequence, method, quotes[8];
	unsigned       dles;
	bool           started, negotiated;
};

struct packet {
	uint8_t sequence, type;
	uint8_t body[MAX_BODY + 1]; /* spare terminator for a transfer request */
	size_t  size;
};

/* Both directions share one decimal sequence counter. */
static uint8_t
next_sequence(uint8_t sequence)
{
	return sequence == '9' ? '0' : (uint8_t)(sequence + 1);
}

/* B Plus section C.3. Check the logical bytes before quoting, including ETX. */
static uint32_t
check_byte(uint8_t method, uint32_t value, uint8_t byte)
{
	switch (method) {
		case 0:
			value = ((value << 1) & 255) | (value >> 7);
			value += byte;
			return value > 255 ? value - 255 : value;
		case 1:
			return st_transfer_crc16_byte(byte, (uint16_t)value);
		case 2:
			value ^= byte;
			for (unsigned bit = 0; bit < 8; ++bit)
				value = (value >> 1) ^ ((value & 1) ? 0x8408 : 0);
			return value;
		default:
			return st_transfer_crc32_byte(byte, value);
	}
}

static size_t
check_value(uint8_t method, const struct packet *p, uint8_t check[4])
{
	uint32_t crc = method == 0 ? 0 : method == 3 ? UINT32_MAX : UINT16_MAX;
	crc          = check_byte(method, crc, p->sequence);
	crc          = check_byte(method, crc, p->type);
	for (size_t i = 0; i < p->size; ++i)
		crc = check_byte(method, crc, p->body[i]);
	crc = check_byte(method, crc, ETX);
	if (method == 1) {
		check[0] = (uint8_t)(crc >> 8);
		check[1] = (uint8_t)crc;
		return 2;
	}
	if (method >= 2)
		crc = ~crc;
	size_t count = method == 0 ? 1 : method == 2 ? 2 : 4;
	for (size_t i = 0; i < count; ++i)
		check[i] = (uint8_t)(crc >> (8 * i));
	return count;
}

static size_t
quote(uint8_t *out, const uint8_t mask[8], uint8_t byte)
{
	if ((byte & 0x7f) < 32) {
		unsigned index = (byte & 31) + (byte >= 128 ? 32 : 0);
		if (mask[index / 8] & (0x80 >> (index % 8))) {
			out[0] = DLE;
			out[1] = (uint8_t)(index + 0x40);
			return 2;
		}
	}
	out[0] = byte;
	return 1;
}

static int
write_packet(struct bplus *b, const struct packet *p)
{
	uint8_t wire[4 + MAX_BODY * 2 + 1 + 8 + 1] = {DLE, 'B', p->sequence, p->type};
	size_t  size                               = 4;
	for (size_t i = 0; i < p->size; ++i)
		size += quote(wire + size, b->quotes, p->body[i]);
	wire[size++] = ETX;
	uint8_t check[4];
	size_t  count = check_value(b->method, p, check);
	for (size_t i = 0; i < count; ++i)
		size += quote(wire + size, b->quotes, check[i]);
	if (b->method >= 2)
		wire[size++] = RECORD_SEPARATOR;
	return st_transfer_send_bytes(b->transfer, wire, size, TIMEOUT_MS);
}

static int
read_byte(struct bplus *b)
{
	int byte = st_transfer_recv_ms(b->transfer, TIMEOUT_MS);
	if (byte < 0) {
		if (st_transfer_cancelled(b->transfer))
			return IO_ERROR_CANCELLED;
		return st_transfer_connected(b->transfer) ? IO_ERROR_TIMED_OUT : IO_ERROR_NOT_CONNECTED;
	}
	b->dles = byte == DLE ? b->dles + 1 : 0;
	return b->dles == 4 ? IO_ERROR_CANCELLED : byte;
}

static int
unquote(struct bplus *b, int byte)
{
	if (byte != DLE)
		return byte;
	byte = read_byte(b);
	if (byte < 0)
		return byte;
	if (byte < 0x40 || byte > 0x7f)
		return IO_ERROR_INVALID_FORMAT;
	return byte < 0x60 ? byte - 0x40 : byte + 0x20;
}

static int
read_packet(struct bplus *b, struct packet *p)
{
	int seq = read_byte(b);
	if (seq == ENQ)
		return ENQ;
	if (seq < 0)
		return seq;
	int type = read_byte(b);
	if (type < 0)
		return type;
	if (seq < '0' || seq > '9')
		return IO_ERROR_INVALID_FORMAT;
	p->sequence = (uint8_t)seq;
	p->type     = (uint8_t)type;
	p->size     = 0;
	for (;;) {
		int byte = read_byte(b);
		if (byte == ETX)
			break;
		if (byte == ENQ)
			return ENQ;
		byte = unquote(b, byte);
		if (byte < 0)
			return byte;
		if (p->size == MAX_BODY)
			return IO_ERROR_INVALID_FORMAT;
		p->body[p->size++] = (uint8_t)byte;
	}
	uint8_t check[4];
	size_t  count = check_value(b->method, p, check);
	bool    valid = p->type != 'N' || p->size <= b->block;
	for (size_t i = 0; i < count; ++i) {
		int byte = unquote(b, read_byte(b));
		if (byte < 0)
			return byte;
		if (byte != check[i])
			valid = false;
	}
	return valid ? PACKET : IO_ERROR_INVALID_FORMAT;
}

static int
acknowledge(struct bplus *b, uint8_t sequence)
{
	const uint8_t ack[] = {DLE, sequence};
	return st_transfer_send_bytes(b->transfer, ack, sizeof(ack), TIMEOUT_MS);
}

/* Read either an ACK digit, NAK or a checked packet. ENQ synchronizes to
 * the last completed exchange. A failure packet overrides any sequence. */
static int
read_event(struct bplus *b, struct packet *p)
{
	for (;;) {
		int event = read_byte(b);
		if (event == DLE) {
			event = read_byte(b);
			if (event >= '0' && event <= '9')
				return event;
			if (event == 'B')
				event = read_packet(b, p);
		}
		if (event == PACKET && p->type == 'F') {
			(void)acknowledge(b, p->sequence);
			st_transfer_log_message(b->transfer, LOG_ERR, "CompuServe B+ failure (%02X)",
			    p->size ? (unsigned)p->body[0] : 0u);
			return IO_ERROR_PROTOCOL;
		}
		if (event == ENQ) {
			int status = b->started
			                 ? acknowledge(b, b->sequence)
			                 : st_transfer_send_bytes(b->transfer, "\020++\0200", 5, TIMEOUT_MS);
			if (status != 0)
				return status;
		}
		else if (event < 0 || event == PACKET || event == NAK)
			return event;
		/* Ignore Wait, optional RS and unrelated terminal bytes. */
	}
}

static int
receive_packet(struct bplus *b, struct packet *p)
{
	for (unsigned attempt = 0; attempt < RETRIES; ++attempt) {
		int event = read_event(b, p);
		if (event == PACKET && p->sequence == next_sequence(b->sequence)) {
			b->sequence = p->sequence;
			b->started  = true;
			return 0;
		}
		if (event == IO_ERROR_TIMED_OUT) {
			if (attempt + 1 == RETRIES)
				return event;
			continue;
		}
		if (event < 0 && event != IO_ERROR_INVALID_FORMAT)
			return event;
		int status = 0;
		if (event == PACKET && b->started && p->sequence == b->sequence)
			status = acknowledge(b, b->sequence);
		else if (event == PACKET || event == IO_ERROR_INVALID_FORMAT)
			status = st_transfer_send_bytes(b->transfer, "\025", 1, TIMEOUT_MS);
		if (status != 0)
			return status;
	}
	return IO_ERROR_PROTOCOL;
}

/* Advertise WS=0 so only one outbound packet needs to be retained. QuickB
 * and B+ resynchronize on two matching ACKs before replaying a lost frame. */
static int
send_packet(struct bplus *b, struct packet *p)
{
	p->sequence = next_sequence(b->sequence);
	struct packet incoming;
	bool          sync = false;
	for (unsigned attempt = 0; attempt < RETRIES; ++attempt) {
		int status =
		    sync ? st_transfer_send_bytes(b->transfer, "\005\005", 2, TIMEOUT_MS) : write_packet(b, p);
		if (status != 0)
			return status;
		int previous = -1;
		for (unsigned count = 0; count < RETRIES; ++count) {
			int event = read_event(b, &incoming);
			if (event == IO_ERROR_TIMED_OUT || event == NAK) {
				sync = b->negotiated || p->type == '+';
				break;
			}
			if (event == IO_ERROR_INVALID_FORMAT) {
				status = st_transfer_send_bytes(b->transfer, "\025", 1, TIMEOUT_MS);
				if (status != 0)
					return status;
				continue;
			}
			if (event < 0)
				return event;
			if (event == PACKET) {
				if (incoming.sequence == b->sequence)
					break; /* Repeat the response to a repeated request. */
				continue;
			}
			if (sync && previous != event) {
				previous = event;
				continue;
			}
			if (event == p->sequence) {
				b->sequence = p->sequence;
				return 0;
			}
			if (sync && event == b->sequence) {
				sync = false;
				break;
			}
		}
	}
	return IO_ERROR_TIMED_OUT;
}

static int
negotiate(struct bplus *b, const struct packet *offer)
{
	/* WS WR BS CM DQ TL Q1..Q8. Missing parameters default to zero.
	 * Omit resume and file information to request plain file transfers. */
	struct packet reply = {
	    .type = '+',
	    .body = {0, 1, 16, 3, 0, 0, 0x14, 0, 0xd4, 2, 0, 0, 0x50, 0},
	    .size = 14
        };
	uint8_t peer[14] = {0};
	memcpy(peer, offer->body, offer->size < sizeof(peer) ? offer->size : sizeof(peer));
	bool quick = offer->size <= 5;
	if (quick) {
		reply.size    = 5;
		reply.body[3] = 1;
		reply.body[4] = peer[4] <= 3 ? peer[4] : 0;
	}
	else
		memset(b->quotes, 0xff, sizeof(b->quotes));
	int status = send_packet(b, &reply);
	if (status != 0)
		return status;

	b->negotiated = true;
	b->block      = peer[2] == 0 ? 512 : peer[2] > 16 ? MAX_BODY : peer[2] * 128;
	b->method     = peer[3] < reply.body[3] ? peer[3] : reply.body[3];
	if (quick) {
		uint8_t level = reply.body[4];
		memset(b->quotes, level == 3 ? 0xff : 0, sizeof(b->quotes));
		if (level != 3) {
			b->quotes[0] = level == 0 ? 0x94 : 0x14;
			b->quotes[2] = 0xd4;
			b->quotes[6] = level == 2 ? 0x50 : 0;
		}
	}
	else {
		for (size_t i = 0; i < sizeof(b->quotes); ++i)
			b->quotes[i] = reply.body[6 + i] | peer[6 + i];
	}
	return 0;
}

static int
fail(struct bplus *b, uint8_t reason, int error)
{
	struct packet failure = {.type = 'F', .body = {reason}, .size = 1};
	(void)send_packet(b, &failure);
	return error;
}

static void
begin_file(struct bplus *b, const char *path, int64_t total)
{
	st_transfer_t *t = b->transfer;
	st_transfer_begin_file(t, path_basename(path), total);
	t->block_size = (unsigned)b->block;
	t->crc_bits   = b->method == 0 ? 0 : b->method == 3 ? 32 : 16;
	strlcpy(t->detail, b->negotiated ? "CompuServe B+" : "CompuServe B", sizeof(t->detail));
	st_transfer_progress(t, 0, total);
}

static int
upload(struct bplus *b)
{
	st_transfer_t *t = b->transfer;
	/* Only the local selection authorizes a source. Never open a host path. */
	FILE *file   = NULL;
	int   status = fs_open(&file, t->paths[0], "rb");
	if (status != 0)
		return fail(b, status == IO_ERROR_NOT_FOUND ? 'M' : 'I', status);
	int64_t total = fs_stream_size(file);
	if (total < 0) {
		fclose(file);
		return fail(b, 'I', IO_ERROR_IO);
	}
	begin_file(b, t->paths[0], total);
	struct packet data   = {.type = 'N'};
	int64_t       offset = 0;
	while (offset < total) {
		size_t count = total - offset < (int64_t)b->block ? (size_t)(total - offset) : b->block;
		data.size    = fread(data.body, 1, count, file);
		if (data.size != count) {
			status = IO_ERROR_IO;
			break;
		}
		status = send_packet(b, &data);
		if (status != 0)
			break;
		offset += (int64_t)count;
		++t->block_number;
		st_transfer_progress(t, offset, total);
	}
	if (fclose(file) != 0 && status == 0)
		status = IO_ERROR_IO;
	if (status == IO_ERROR_IO)
		return fail(b, 'I', status);
	if (status != 0)
		return status;
	struct packet close_packet = {.type = 'T', .body = {'C'}, .size = 1};
	return send_packet(b, &close_packet);
}

static int
download(struct bplus *b, const char *name)
{
	st_transfer_t *t = b->transfer;
	if (!path_untrusted_component_valid(name))
		return fail(b, 'A', IO_ERROR_INVALID_ARGUMENT);
	char *path   = NULL;
	int   status = st_transfer_destination(t, name, &path, false);
	if (status != 0)
		return fail(b, 'A', status > 0 ? IO_ERROR_CANCELLED : status);
	FILE *file = NULL;
	if (t->config.discard) {
		file = tmpfile();
		if (file == NULL)
			status = IO_ERROR_IO;
	}
	else
		status = fs_open(&file, path, "wb");
	if (status != 0) {
		free(path);
		return fail(b, 'I', status);
	}
	begin_file(b, path, 0);
	int64_t offset = 0;
	status         = st_transfer_received(t, ST_TRANSFER_RECEIVE_BEGIN, NULL, 0, false);
	while (status == 0) {
		status = acknowledge(b, b->sequence);
		if (status != 0)
			break;
		struct packet p;
		status = receive_packet(b, &p);
		if (status != 0)
			break;
		if (p.type == 'T' && p.size == 1 && p.body[0] == 'C')
			break;
		if (p.type != 'N') {
			status = fail(b, 'N', IO_ERROR_PROTOCOL);
			break;
		}
		if (offset > INT64_MAX - (int64_t)p.size || fwrite(p.body, 1, p.size, file) != p.size) {
			status = IO_ERROR_IO;
			break;
		}
		status = st_transfer_received(t, ST_TRANSFER_RECEIVE_DATA, p.body, p.size, false);
		offset += (int64_t)p.size;
		++t->block_number;
		st_transfer_progress(t, offset, 0);
	}
	/* Commit the close before telling the host its last packet succeeded. */
	if (fclose(file) != 0 && status == 0)
		status = IO_ERROR_IO;
	if (status == 0) {
		/* A final RS may share the input queue with terminal output.
		 * Never wait for it or consume a non-RS byte. */
		static const uint8_t separator[256] = {[RECORD_SEPARATOR] = 1};
		uint8_t              ignored;
		(void)st_transfer_recv_span(t, &ignored, 1, separator);
		status = acknowledge(b, b->sequence);
	}
	else if (status == IO_ERROR_IO)
		status = fail(b, 'I', status);
	if (status != 0 && !t->config.discard && (offset == 0 || t->config.remove_incomplete))
		(void)fs_remove_file(path);
	free(path);
	int event = st_transfer_received(t, ST_TRANSFER_RECEIVE_END, NULL, 0, status == 0);
	return status == 0 ? event : status;
}

static int
run(struct bplus *b)
{
	struct packet p;
	int           status = receive_packet(b, &p);
	if (status == 0 && p.type == '+') {
		status = negotiate(b, &p);
		if (status == 0)
			status = receive_packet(b, &p);
	}
	if (status != 0)
		return status;
	if (p.type != 'T' || p.size < 2 || (p.body[0] != 'U' && p.body[0] != 'D')
	    || (p.body[1] != 'B' && p.body[1] != 'I' && p.body[1] != 'A'))
		return fail(b, 'N', IO_ERROR_NOT_SUPPORTED);
	if ((p.body[0] == 'U') != b->transfer->config.upload)
		return fail(b, 'A', IO_ERROR_PROTOCOL);
	if (b->transfer->config.upload)
		return upload(b);
	for (size_t i = 2; i < p.size; ++i)
		if (p.body[i] < 32 || p.body[i] == 127 || p.body[i] == ':')
			return fail(b, 'A', IO_ERROR_INVALID_ARGUMENT);
	p.body[p.size] = 0;
	return download(b, (const char *)p.body + 2);
}

int
st_transfer_run_bplus(st_transfer_t *t)
{
	struct bplus b = {
	    .transfer = t,
	    .block    = 512,
	    .sequence = '0',
	    .quotes   = {255, 255, 255, 255}
        };
	strlcpy(t->detail, "Waiting for CompuServe B+ host", sizeof(t->detail));
	st_transfer_progress(t, 0, 0);
	int status = run(&b);
	if (st_transfer_cancelled(t)) {
		/* Cancellation has already interrupted the normal send loop. */
		static const uint8_t panic[] = {DLE, DLE, DLE, DLE};
		(void)t->config.send(t->config.send_context, panic, sizeof(panic), 100);
	}
	return status;
}
