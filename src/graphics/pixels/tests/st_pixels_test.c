/*
 * Copyright (c) 2026 Stephen Hurd
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "io_error.h"
#include "st_pixels.h"

#define CHECK(expression)                                                                                \
	do {                                                                                             \
		if (!(expression)) {                                                                     \
			fprintf(stderr, "check failed at %s:%d: %s\n", __FILE__, __LINE__, #expression); \
			exit(EXIT_FAILURE);                                                              \
		}                                                                                        \
	} while (false)

extern size_t st_pixels_test_fail_allocation;
extern size_t st_pixels_test_allocations;

static size_t
position(const struct st_pixel_buffer *buffer, uint32_t x, uint32_t y)
{
	return (size_t)y * buffer->width + x;
}

static void
packed_overlap(void)
{
	/* Verify both copying directions, every alignment, and untouched edge bits. */
	for (size_t from = 0; from < 16; ++from) {
		for (size_t to = 0; to < 16; ++to) {
			const uint8_t original[] = {0x96, 0x3d, 0x17, 0xc5};
			uint8_t bits[4];
			memcpy(bits, original, sizeof(bits));
			st_pixel_copy_bits(bits, to, bits, from, 16);
			for (size_t i = 0; i < 32; ++i) {
				size_t expected = i >= to && i < to + 16 ? from + i - to : i;
				CHECK(st_pixel_bit(bits, i) == st_pixel_bit(original, expected));
			}
		}
	}
}

int
main(void)
{
	packed_overlap();
	struct st_pixel_buffer *empty      = NULL;
	struct st_pixel_mask   *empty_mask = NULL;

	CHECK(st_pixel_buffer_create(&empty, 0, 0, false) == 0);
	CHECK(empty != NULL && empty->primary != NULL && empty->width == 0 && empty->height == 0);
	CHECK(st_pixel_buffer_ensure_alternate(empty) == 0);
	CHECK(empty->alternate != NULL);
	st_pixel_buffer_destroy(empty);
	CHECK(st_pixel_mask_create(&empty_mask, 0, 0) == 0);
	CHECK(empty_mask != NULL && empty_mask->bits != NULL && empty_mask->width == 0 && empty_mask->height == 0);
	st_pixel_mask_destroy(empty_mask);

	struct st_pixel_buffer *source      = NULL;
	struct st_pixel_buffer *destination = NULL;
	struct st_pixel_buffer *copy        = NULL;
	struct st_rgb_buffer   *rgb         = NULL;
	struct st_pixel_mask   *mask        = NULL;
	struct st_pixel_blit    blit        = {
	    .source_x      = 0,
	    .source_y      = 0,
	    .width         = 2,
	    .height        = 2,
	    .destination_x = -1,
	    .destination_y = 1,
	    .scale_x       = 2,
	    .scale_y       = 2,
	    .mask_x        = 0,
	    .mask_y        = 0,
	    .flags         = ST_PIXEL_BLIT_FLIP_X,
	};
	bool bit;

	CHECK(st_pixel_buffer_create(&source, 2, 2, true) == 0);
	CHECK(st_rgb_buffer_create(&rgb, 3, 2) == 0);
	CHECK(rgb->width == 3 && rgb->height == 2 && rgb->pixels[5] == 0);
	CHECK(st_pixel_buffer_create(&destination, 4, 4, false) == 0);
	CHECK(st_pixel_mask_create(&mask, 2, 2) == 0);
	for (size_t i = 0; i < 4; ++i) {
		source->primary[i]   = (uint32_t)i + 1;
		source->alternate[i] = (uint32_t)i + 11;
	}
	CHECK(st_pixel_buffer_ensure_fast_blink(source) == 0);
	source->fast_blink[0] = 0x10;
	source->primary_foreground[0] = 0x90;
	source->alternate_foreground[0] = 0x80;
	CHECK(st_pixel_buffer_fill(destination, 9, 19) == 0);
	CHECK(st_pixel_mask_set(mask, 0, 0, true) == 0);
	CHECK(st_pixel_mask_set(mask, 1, 1, true) == 0);
	CHECK(st_pixel_mask_get(mask, 1, 1, &bit) == 0 && bit);
	CHECK(st_pixel_mask_get(mask, 1, 0, &bit) == 0 && !bit);
	CHECK(st_pixel_buffer_blit(destination, source, mask, &blit) == 0);
	CHECK(destination->alternate != NULL);
	/* The clipped first row addresses flipped source (1,0), masked out. */
	CHECK(destination->primary[position(destination, 0, 1)] == 9);
	CHECK(destination->alternate[position(destination, 0, 1)] == 9);
	/* The second source row's flipped x=1 lands in the clipped left pixel. */
	CHECK(destination->primary[position(destination, 0, 3)] == 4);
	CHECK(destination->alternate[position(destination, 0, 3)] == 14);
	CHECK(destination->fast_blink && destination->fast_blink[1] == 0x08);
	/* Source (0,0) covers columns 1 and 2 on both rows 1 and 2. */
	CHECK(destination->primary_foreground[0] == 0x06 && destination->alternate_foreground[0] == 0x06);
	CHECK(destination->primary_foreground[1] == 0x68 && destination->alternate_foreground[1] == 0x60);
	CHECK(destination->primary[position(destination, 1, 3)] == 9);

	CHECK(st_pixel_buffer_clone(&copy, source) == 0);
	CHECK(copy->primary != source->primary);
	CHECK(copy->alternate != source->alternate);
	CHECK(copy->primary[3] == 4 && copy->alternate[3] == 14);
	blit = (struct st_pixel_blit) {
	    .source_x      = 0,
	    .source_y      = 0,
	    .width         = 2,
	    .height        = 2,
	    .destination_x = 0,
	    .destination_y = 0,
	    .scale_x       = 1,
	    .scale_y       = 1,
	    .flags         = ST_PIXEL_BLIT_FLIP_X | ST_PIXEL_BLIT_FLIP_Y,
	};
	CHECK(st_pixel_buffer_blit(copy, copy, NULL, &blit) == 0);
	CHECK(copy->primary[0] == 4 && copy->primary[3] == 1);
	CHECK(copy->fast_blink != source->fast_blink && copy->fast_blink[0] == 0x80);
	CHECK(copy->primary_foreground[0] == 0x90 && copy->alternate_foreground[0] == 0x10);
	CHECK(source->alternate_foreground[0] == 0x80);
	st_pixel_buffer_remove_alternate(copy);
	CHECK(copy->alternate == NULL && copy->fast_blink == NULL);
	CHECK(st_pixel_buffer_ensure_alternate(copy) == 0);
	CHECK(copy->alternate[0] == copy->primary[0]);
	CHECK(copy->alternate_foreground[0] == 0x90);
	st_pixel_buffer_set_solid(copy, 0, copy->primary[0]);
	CHECK(copy->primary_foreground[0] == 0x10 && copy->alternate_foreground[0] == 0x10);
	CHECK(st_pixel_buffer_fill(copy, 1, 1) == 0);
	CHECK(copy->primary_foreground[0] == 0 && copy->alternate_foreground[0] == 0);
	blit.width = 3;
	CHECK(st_pixel_buffer_blit(destination, source, NULL, &blit) == IO_ERROR_OUT_OF_RANGE);

	/* Alternate-plane allocation fails before publication or pixel changes. */
	blit.width = 2;
	st_pixel_buffer_remove_alternate(destination);
	uint32_t saved_pixels[16];
	memcpy(saved_pixels, destination->primary, sizeof(saved_pixels));
	uint32_t *saved_primary        = destination->primary;
	for (size_t allocation = 1; allocation <= 2; ++allocation) {
		st_pixels_test_allocations = 0;
		st_pixels_test_fail_allocation = allocation;
		CHECK(st_pixel_buffer_blit(destination, source, NULL, &blit) == IO_ERROR_OUT_OF_MEMORY);
		CHECK(destination->alternate == NULL && destination->fast_blink == NULL
		    && destination->primary == saved_primary
		    && memcmp(destination->primary, saved_pixels, sizeof(saved_pixels)) == 0);
		CHECK(st_pixels_test_allocations == allocation);
	}
	/* A self-blit snapshots both planes. Fail each real clone allocation. */
	for (size_t allocation = 1; allocation <= 4; ++allocation) {
		st_pixels_test_allocations     = 0;
		st_pixels_test_fail_allocation = allocation;
		CHECK(st_pixel_buffer_blit(source, source, NULL, &blit) == IO_ERROR_OUT_OF_MEMORY);
		for (size_t i = 0; i < 4; ++i)
			CHECK(source->primary[i] == i + 1 && source->alternate[i] == i + 11);
		CHECK(st_pixels_test_allocations == allocation);
	}
	st_pixels_test_fail_allocation = 0;
	st_pixels_test_allocations     = 0;
	CHECK(st_pixel_buffer_blit(source, source, NULL, &blit) == 0);
	CHECK(st_pixels_test_allocations == 4 && source->primary[0] == 4 && source->alternate[0] == 14);
	/* Ordinary distinct-buffer blits without a missing plane allocate nothing. */
	st_pixels_test_allocations = 0;
	CHECK(st_pixel_buffer_blit(destination, copy, NULL, &blit) == 0);
	CHECK(st_pixels_test_allocations == 1); /* First destination alternate plane. */
	st_pixels_test_allocations = 0;
	CHECK(st_pixel_buffer_blit(destination, copy, NULL, &blit) == 0);
	CHECK(st_pixels_test_allocations == 0);

	st_pixel_mask_destroy(mask);
	st_rgb_buffer_destroy(rgb);
	st_pixel_buffer_destroy(copy);
	st_pixel_buffer_destroy(destination);
	st_pixel_buffer_destroy(source);
	return 0;
}
