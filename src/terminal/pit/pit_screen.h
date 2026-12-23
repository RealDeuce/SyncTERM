/* Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause */
#ifndef ST_PIT_SCREEN_H
#define ST_PIT_SCREEN_H
#include <stdbool.h>

#include "pit_resources.h"

enum {
	PIT_WIDTH  = 640,
	PIT_HEIGHT = 200
};

enum pit_offer_type {
	PIT_OFFER_MELEE,
	PIT_OFFER_RANGED,
	PIT_OFFER_ARMOR,
	PIT_OFFER_MAGIC
};

struct pit_shop_item {
	char     name[64];
	uint32_t price;
	bool     haggled;
};

struct pit_pointer {
	uint8_t mask[8][16], arrow[8][16];
};

struct pit_choice;

struct pit_class_names {
	uint8_t arena[12][15], magic[6][17];
};

struct pit_screen {
	uint8_t  pixels[4][PIT_HEIGHT][PIT_WIDTH];
	unsigned visible, drawing, menu;
	void *display_context;
	int (*display)(void *, const struct pit_screen *);
	const struct pit_class_names *class_names;
	/* GLF buttons refer to immutable arguments in the current scene. */
	const uint8_t  *buttons[16], *dismiss_button;
	unsigned        button_count;
	const struct pit_choice *choices;
	size_t choice_count;
	int choice_top;
	bool            menu_hits, dismiss_on_click, pointer_hidden;
	enum { PIT_EDIT_NONE, PIT_EDIT_TEXT, PIT_EDIT_NUMBER } editing;
	struct pit_data font;
	unsigned        text_mode, shadow_fg, shadow_bg;
	int             shadow_depth;
};
struct pit_button_outline {
	int left, top, right, bottom;
	unsigned style;
};
bool pit_find_outline(const struct pit_screen *, unsigned key, bool any_key, struct pit_button_outline *);
void pit_draw_outline(struct pit_screen *, const struct pit_button_outline *, bool pressed);
struct pit_data pit_entry_index(struct pit_data library, unsigned index);
struct pit_data pit_entry(struct pit_data library, const char *name);
void            pit_copy_page(struct pit_screen *, unsigned from, unsigned to);
void    pit_center(struct pit_screen *, unsigned page, int x, int y, int width, const char *text, unsigned colour);
void    pit_menu_text(struct pit_screen *, unsigned menu, unsigned line, int x, int y, int width, unsigned colour);
void    pit_option_caption(struct pit_screen *, unsigned page, unsigned index, const uint8_t *text, size_t length);
void    pit_field(struct pit_screen *, unsigned page, int x, int y, int right, int bottom, unsigned colour);
void    pit_panel(struct pit_screen *, unsigned page, int x, int y, int right, int bottom, unsigned style);
void    pit_caption(struct pit_screen *, int x, int y, int right, int bottom, unsigned colour, unsigned style,
       const char *text);
void    pit_magic_title(struct pit_screen *, int x, int y, int right, const char *prefix, unsigned category,
           const char *suffix);
void    pit_put(struct pit_screen *, unsigned page, int x, int y, const char *text, unsigned colour);
void pit_sprite(struct pit_screen *, int x, int y, struct pit_data library, unsigned index, unsigned cell);
int  pit_scene(struct pit_screen *, struct pit_data library, unsigned scene);
int  pit_scene_layer(struct pit_screen *, struct pit_data library, unsigned scene);
uint8_t pit_pointer_colour(const struct pit_pointer *, int x, int y, uint8_t background);
int  pit_load_pointer(struct pit_pointer *);
int  pit_image(struct pit_screen *, unsigned page, int x, int y, struct pit_data image, unsigned operation);
void pit_text(struct pit_screen *, unsigned page, int x, int y, const uint8_t *, size_t, unsigned fg, unsigned bg);
void pit_aligned_text(struct pit_screen *, unsigned page, int x, int y, int width, bool right, const uint8_t *,
    size_t length, unsigned fg, unsigned bg);
void pit_menu_option(struct pit_screen *, unsigned page, unsigned index, unsigned highlight, unsigned fg);
void pit_recovery_dialog(struct pit_screen *, const char *title, const char *taunt, bool resurrect);
void    pit_fill(struct pit_screen *, unsigned page, int x, int y, int right, int bottom, unsigned colour);
void    pit_catalog_arrows(struct pit_screen *, int x, int upper, int lower);
void pit_catalog_controls(struct pit_screen *, const char *title);
void pit_catalog_row(struct pit_screen *, unsigned row, bool selected, const struct pit_shop_item *,
    const char *currency);
void pit_offer_details(struct pit_screen *, enum pit_offer_type, const uint8_t *found, const uint8_t *owned);
void pit_signup_menu_choices(struct pit_screen *);
void pit_challenge_choices(struct pit_screen *);
void pit_option_choices(struct pit_screen *, bool menu_type);
int  pit_mouse_key(const struct pit_screen *, int x, int y);
#endif
