/* OpenGL window presentation. All callbacks run on the window owner thread. */
/* Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause */
#ifndef ST_CONSOLE_GL_H_
#define ST_CONSOLE_GL_H_

#include "console_internal.h"

struct st_gl_host {
	void       *window;
	int         (*current)(void *window, uint32_t width, uint32_t height);
	const void *(*symbol)(const char *name);
	int         (*swap)(void *window);
	void        (*close)(void *window);
};

struct st_gl_renderer;
int  st_gl_create(struct st_gl_renderer **result, const struct st_gl_host *host);
void st_gl_destroy(struct st_gl_renderer *renderer);
int  st_gl_upload(void *context, const struct st_rgb_buffer *pixels, const struct st_console_rect *rect,
    const void *identity, uint64_t generation);
int  st_gl_select(struct st_gl_renderer *renderer, const char *preset, const char *parameters);
void st_gl_layout(struct st_gl_renderer *renderer, struct st_console_bitmap_frame *frame,
    enum st_console_monitor bezel, enum st_console_monitor monitor);
int  st_gl_draw(struct st_gl_renderer *renderer, const struct st_console_bitmap_frame *frame, uint32_t width,
    uint32_t height, uint32_t now, bool reset_history, const char *parameters);
bool st_gl_animated(const struct st_gl_renderer *renderer);

void st_console_bitmap_gl_host(struct st_console_bitmap_presenter *presenter, struct st_gl_host host);
/* A host may need extra edge pixels to fill a whole native surface unit. */
void st_console_bitmap_gl_drawable_size(struct st_console_bitmap_presenter *presenter, uint32_t width,
    uint32_t height);
void st_console_bitmap_gl_close(struct st_console_bitmap_presenter *presenter);
#endif
