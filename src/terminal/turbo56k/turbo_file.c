/* SPDX-License-Identifier: BSD-2-Clause */
#include <stdlib.h>
#include <string.h>

#include "cterm_render.h"
#include "filesystem_directory_internal.h"
#include "path.h"
#include "turbo_internal.h"

void
turbo_file_close(struct turbo_file *f)
{
	if (f->stream)
		fclose(f->stream);
	if (f->temporary)
		(void)fs_remove_file(f->temporary);
	free(f->temporary);
	free(f->path);
	*f = (struct turbo_file) {0};
}

static int
publish(struct turbo_file *f)
{
	int status = fclose(f->stream);
	f->stream  = NULL;
	if (status)
		return IO_ERROR_IO;
	if (f->overwrite)
		return fs_rename(f->temporary, f->path);
	size_t capacity = strlen(f->path) + 2;
	char  *parent   = malloc(capacity);
	if (!parent)
		return IO_ERROR_OUT_OF_MEMORY;
	ptrdiff_t       length    = path_parent(parent, capacity, f->path);
	fs_directory_t *directory = NULL;
	status                    = length < 0 ? (int)length : fs_directory_open(&directory, parent);
	if (!status)
		status = fs_directory_move_file(directory, path_basename(f->temporary), path_basename(f->path));
	if (directory)
		fs_directory_close(directory);
	free(parent);
	return status;
}

static void
start_file(struct st_turbo56k *t)
{
	struct turbo_file *f = &t->file;
	char               name[24];
	int                status = IO_ERROR_INVALID_ARGUMENT;
	if (t->config.pick_save && !f->rejected && path_untrusted_component_valid(f->name)) {
		snprintf(name, sizeof(name), "%s.%s", f->name, f->type & 128 ? "prg" : "seq");
		status = t->config.pick_save(t->config.ui_context, name, &f->path, &f->overwrite);
		if (!status && f->path)
			status = fs_create_sibling_temp(&f->temporary, &f->stream, f->path);
	}
	f->rejected = status || !f->stream;
	turbo_reply(t, f->rejected ? 0x42 : 0x81);
	t->phase = TURBO_FILE_HEADER;
	f->used  = 0;
}

void
turbo_file_byte(struct st_turbo56k *t, uint8_t byte)
{
	struct turbo_file *f = &t->file;
	switch (t->phase) {
		case TURBO_FILE_TYPE:
			f->type  = byte;
			t->phase = TURBO_FILE_NAME;
			break;
		case TURBO_FILE_NAME:
			if (!byte)
				start_file(t);
			else if (f->used < sizeof(f->name) - 1) {
				/* Use a single printable host filename component as a suggestion. */
				f->name[f->used++] = byte >= 32 && byte < 127 ? (char)byte : '_';
			}
			else
				f->rejected = true;
			break;
		case TURBO_FILE_HEADER:
			f->header[f->used++] = byte;
			if (f->used < 4)
				break;
			f->length = (size_t)f->header[0] * 256 + f->header[1];
			f->used   = 0;
			if (!f->length) {
				if (f->stream && !f->rejected && !f->retry) {
					int status = publish(f);
					if (status) {
						/* The sender reads no reply after its end marker. */
						if (t->config.alert)
							t->config.alert(t->config.ui_context, "Turbo56K download",
							    status == IO_ERROR_ALREADY_EXISTS ? "The destination already exists."
							    : "Could not save the completed download.");
					}
					else {
						free(f->temporary);
						f->temporary = NULL;
					}
				}
				turbo_file_close(f);
				t->phase = TURBO_TEXT;
			}
			else
				t->phase = TURBO_FILE_BLOCK;
			break;
		case TURBO_FILE_BLOCK:
			if (f->used < sizeof(f->data))
				f->data[f->used] = byte;
			if (++f->used < f->length)
				break;
			f->retry = f->length > sizeof(f->data)
			           || cterm_render_crc16(f->data, f->length, 0xffff)
			                  != (uint16_t)(f->header[2] * 256 + f->header[3]);
			if (!f->rejected && !f->retry)
				f->rejected =
				    fwrite(f->data, 1, f->length, f->stream) != f->length || fflush(f->stream);
			turbo_reply(t, f->rejected ? 0x42 : f->retry ? 0xaa : 0x81);
			f->used  = 0;
			t->phase = TURBO_FILE_HEADER;
			break;
		default:
			break;
	}
}
