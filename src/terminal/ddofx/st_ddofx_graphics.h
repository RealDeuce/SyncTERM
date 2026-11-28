/* Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause */
#ifndef ST_DDOFX_GRAPHICS_H_
#define ST_DDOFX_GRAPHICS_H_

#include "st_cterm.h"
#include "st_ddofx.h"

void        st_ddofx_slide(struct st_ddofx *, const struct st_ddofx_sink *, bool up, bool bounce);
bool        st_ddofx_slide_step(struct st_ddofx *, const struct st_ddofx_sink *);
void        st_ddofx_slide_restore(struct st_ddofx *);
void        st_ddofx_slide_suspend(struct st_ddofx *, bool);
void st_ddofx_restore_lite_palette(struct st_ddofx *);
bool st_ddofx_lite_fade_step(struct st_ddofx *, uint64_t now);
void st_ddofx_lite_fade(struct st_ddofx *, const struct st_ddofx_sink *, bool fade_in, int32_t duration);
void st_ddofx_display_raw(const struct st_ddofx *, const struct st_ddofx_sink *, const char *member);
void        st_ddofx_text_scale(struct st_ddofx *, const struct st_ddofx_sink *, char *args);
void st_ddofx_load_vga_font(struct st_ddofx *, const struct st_ddofx_sink *, const char *);
const char *st_ddofx_vga_font_name(const struct st_ddofx *);
void st_ddofx_release_vga_font(struct st_ddofx *);
uint32_t st_ddofx_pointer_wait_ms(const struct st_ddofx *);
void st_ddofx_pointer_poll(struct st_ddofx *);
void st_ddofx_mouse_command(struct st_ddofx *, const struct st_ddofx_sink *, char *);
uint32_t st_ddofx_mouse_wait_ms(const struct st_ddofx *);
void st_ddofx_mouse_poll(struct st_ddofx *);
bool st_ddofx_fade_step(struct st_ddofx *, uint64_t now);
void st_ddofx_gadget_command(struct st_ddofx *, const struct st_ddofx_sink *, char *body);
uint32_t st_ddofx_animation_wait_ms(const struct st_ddofx *);
void st_ddofx_animation_poll(struct st_ddofx *, const struct st_ddofx_sink *);
uint32_t st_ddofx_ray_wait_ms(const struct st_ddofx *);
void st_ddofx_ray_poll(struct st_ddofx *);
uint32_t st_ddofx_polygon_wait_ms(const struct st_ddofx *);
void st_ddofx_polygon_poll(struct st_ddofx *);
uint32_t st_ddofx_landscape_wait_ms(const struct st_ddofx *);
void st_ddofx_landscape_poll(struct st_ddofx *);
uint32_t st_ddofx_movie_wait_ms(const struct st_ddofx *);
void st_ddofx_movie_poll(struct st_ddofx *);
uint32_t st_ddofx_clock_wait_ms(const struct st_ddofx *);
void st_ddofx_clock_poll(struct st_ddofx *);
uint32_t st_ddofx_marquee_wait_ms(const struct st_ddofx *);
void st_ddofx_marquee_poll(struct st_ddofx *);
uint32_t st_ddofx_grid_wait_ms(const struct st_ddofx *);
void st_ddofx_grid_poll(struct st_ddofx *);
bool st_ddofx_bar_command(struct st_ddofx *, char *body);
uint32_t st_ddofx_bar_wait_ms(const struct st_ddofx *);
void st_ddofx_bar_poll(struct st_ddofx *);

void     st_ddofx_sleep_arm(struct st_ddofx *);
void     st_ddofx_sleep_close(struct st_ddofx *);
bool     st_ddofx_sleep_key(struct st_ddofx *, const struct st_console_event *);
uint32_t st_ddofx_sleep_wait_ms(const struct st_ddofx *);
bool     st_ddofx_sleep_poll(struct st_ddofx *, const struct st_ddofx_sink *);

bool          st_ddofx_svga(const struct st_ddofx_sink *);
void          st_ddofx_present_origin(struct st_ddofx *);
uint32_t      st_ddofx_shake_wait_ms(const struct st_ddofx *);
void          st_ddofx_shake_poll(struct st_ddofx *);
void          st_ddofx_graphics_reset(struct st_ddofx_graphics *);
void          st_ddofx_graphics_enter(struct st_ddofx *, const struct st_ddofx_sink *);
void          st_ddofx_graphics_exit(struct st_ddofx *);
void st_ddofx_discard_previous_page(struct st_ddofx *);
void          st_ddofx_graphics_command(struct st_ddofx *, const struct st_ddofx_sink *, char *);
st_cterm_t   *st_ddofx_graphics_text(struct st_ddofx_graphics *);
st_console_t *st_ddofx_graphics_view(struct st_ddofx_graphics *, uint64_t *, uint64_t *, uint32_t *, uint32_t *,
    struct st_console_rect *);
void          st_ddofx_text_window_command(struct st_ddofx *, const struct st_ddofx_sink *, char *);

#endif
