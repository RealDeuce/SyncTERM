/* Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "st_emoji_catalog.h"
#include "st_emoji_fonts.h"
#include "st_unicode_grapheme.h"
#include "st_utf8.h"
#define CHECK(e)                                                                \
	do {                                                                    \
		if (!(e)) {                                                     \
			fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #e); \
			return 1;                                               \
		}                                                               \
	} while (0)

static bool
has_artwork(const struct st_console_font *font, uint32_t glyph, bool color_only)
{
	if (glyph < st_emoji_first_color_only)
		return !color_only;
	if (!color_only || glyph < font->glyph_count)
		return false;
	for (size_t i = 0; i < font->color_glyph_count; ++i)
		if (font->color_glyphs[i].glyph == glyph)
			return true;
	return false;
}

static bool
covered(const struct st_console_font *font, const struct st_emoji_entry *entry)
{
	const char *text = entry->text;
	size_t      size = strlen(text), consumed;
	uint32_t    scalar;
	if (st_utf8_decode_one(&scalar, &consumed, text, size) == 0 && consumed == size)
		for (size_t i = 0; i < font->mapping_count; i++)
			if (font->mapping[i].codepoint == scalar)
				return has_artwork(font, font->mapping[i].glyph, entry->color_only);
	for (size_t i = 0; i < font->cluster_mapping_count; i++)
		if (font->cluster_mapping[i].text_size == size
		    && memcmp(font->cluster_mapping[i].text, text, size) == 0)
			return has_artwork(font, font->cluster_mapping[i].glyph, entry->color_only);
	return false;
}

int
st_emoji_catalog_test_main(void)
{
	CHECK(st_emoji_entry_count == 3963);
	size_t                        color_only = 0;
	const struct st_console_font *fonts[]    = {&st_emoji_8_font, &st_emoji_14_font, &st_emoji_16_font};
	for (size_t i = 0; i < st_emoji_entry_count; i++) {
		const struct st_emoji_entry *entry = &st_emoji_entries[i];
		if (entry->color_only)
			color_only++;
		CHECK(entry->name[0] != '\0' && entry->base < st_emoji_entry_count);
		CHECK(st_emoji_entries[entry->base].base == entry->base);
		CHECK(st_emoji_find(entry->text) == i);
		uint32_t scalars[64];
		size_t   count = 0, offset = 0, size = strlen(entry->text);
		while (offset < size) {
			size_t used;
			CHECK(count < 64
			      && st_utf8_decode_one(&scalars[count], &used, entry->text + offset, size - offset)
			             == 0);
			offset += used;
			count++;
		}
		CHECK(st_unicode_rgi_emoji_prefix(scalars, count) == count);
		for (size_t f = 0; f < 3; f++)
			CHECK(covered(fonts[f], entry));
	}
	CHECK(color_only == 174);
	CHECK(st_emoji_find("not emoji") == st_emoji_entry_count);
	return 0;
}
